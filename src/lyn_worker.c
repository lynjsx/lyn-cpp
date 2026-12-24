/* What runs without a visitor: jobs from the queue (@Job) and programs by the clock (@Scheduled). In `lyncpp serve`
 * one thread does both; `lyncpp queue:work` does it in a process of its own. Worker runs jobs and scheduled tasks, so
 * while a job runs in the server, visitors wait for it: long work belongs in queue:work. */
#define _POSIX_C_SOURCE 200809L
#include "lyn_worker.h"
#include "lyn_activity.h"
#include "lyn_core.h"
#include "lyn_http.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void begin(LynReqCtx *rc, LynApp *app, LynVal **req, const char *path) {
    *req = lyn_obj();
    lyn_obj_set_str(*req, "method", "JOB");
    lyn_obj_set_str(*req, "path", path);
    lyn_rt_lock();
    if (app->life) app->life->working = true;
    lyn_req_init(rc, app, *req);
}

static void end(LynReqCtx *rc, LynVal *req, const char *what) {
    if (rc->app->db && lyn_db_end_request(rc->app->db)) fprintf(stderr, "[lyn] %s left a transaction open: rolled back\n", what);
    if (rc->app->life) { rc->app->life->worked = true; rc->app->life->working = false; }
    lyn_req_free(rc);
    lyn_rt_unlock();
    lyn_free(req);
}

/* From taking a job to noting its end the app belongs to it. All use one connection of the database: a job that is taken
 * while a request has a transaction open is back in the queue when that is undone, and would run a second time. */
bool lyn_work_one_job(LynApp *app) {
    lyn_rt_lock();
    LynVal *job = lyn_queue_pop(&app->queue, LYN_QUEUE_LEASE), *req;
    if (!job) { lyn_rt_unlock(); return false; }
    int64_t id = lyn_obj_get_int(job, "id", 0);
    const char *type = lyn_obj_get_str(job, "type", ""), *lease = lyn_obj_get_str(job, "lease", "");
    LynReqCtx rc;
    char err[512] = "", what[160], thrown[600];
    snprintf(what, sizeof(what), "job %lld (%.100s)", (long long)id, type);
    begin(&rc, app, &req, "/_lyn/job");
    LynVal *result = lyn_run_job(&rc, job, err, sizeof(err));
    snprintf(thrown, sizeof(thrown), "%s", rc.err_what);
    end(&rc, req, what);
    bool mine, away;
    /* A job that is done and isn't written down runs again: a database that is busy or away is waited for, and visitors not kept */
    for (int64_t until = (int64_t)time(NULL) + 30; ; lyn_rt_lock()) {
        mine = result ? lyn_queue_complete(&app->queue, id, lease, result) : lyn_queue_fail(&app->queue, id, lease, err, thrown);
        away = !mine && app->queue.away;
        lyn_rt_unlock();
        if (!away || (int64_t)time(NULL) >= until) break;
        nanosleep(&(struct timespec){0, 250 * 1000000L}, NULL);
    }
    if (!result) fprintf(stderr, "[lyn] %s: %s\n", what, err);
    if (away) fprintf(stderr, "[lyn] %s ended, and the database didn't take that in 30 seconds: the job may run again\n", what);
    else if (!mine) fprintf(stderr, "[lyn] %s took longer than its lease and another worker has it now: this result is dropped\n", what);
    lyn_free(result);
    lyn_free(job);
    return true;
}

bool lyn_run_task(LynApp *app, size_t index, const char *name, int lock, double *ms, char *err, size_t cap) {
    LynReqCtx rc;
    LynVal *req;
    int status = 200;
    struct timespec a, b;
    *err = '\0';
    LynRunMark *mark = lyn_activity_run_start(app, index);
    clock_gettime(CLOCK_MONOTONIC, &a);
    begin(&rc, app, &req, "/_lyn/schedule");
    LynVal *r = lyn_call_function(&rc, name, NULL, LYN_CALL_SERVER, &status, err, cap);
    const char *said = r ? NULL : strstr(rc.err_what, ": "); /* the exception itself; visitors would get "Server error" */
    if (said) snprintf(err, cap, "%s", said + 2);
    end(&rc, req, name);
    clock_gettime(CLOCK_MONOTONIC, &b);
    *ms = (double)(int64_t)(((b.tv_sec - a.tv_sec) * 1000.0 + (b.tv_nsec - a.tv_nsec) / 1e6) * 100 + 0.5) / 100;
    if (!r && !*err) snprintf(err, cap, "The task failed");
    if (lock >= 0) close(lock);
    lyn_schedule_release(&app->schedule, index); /* before it shows as ended: "Run now" would still say that it is running */
    lyn_activity_run_end(app, mark, *ms, r ? NULL : err);
    if (!r) {
        char *said_so = lyn_mask_message(&app->env, err);
        fprintf(stderr, "[lyn] @Scheduled %s: %s\n", name, said_so);
        free(said_so);
    }
    lyn_free(r);
    return r != NULL;
}

bool lyn_work_one_task(LynApp *app, int64_t now) {
    size_t index = 0;
    char *name = lyn_schedule_due(&app->schedule, now, &index), err[512];
    double ms = 0;
    if (!name) return false;
    lyn_run_task(app, index, name, -1, &ms, err, sizeof(err));
    free(name);
    return true;
}

struct LynWorker {
    LynApp     *app;
    atomic_bool running;
    pthread_t   thread;
};

static void *work(void *arg) {
    LynWorker *w = arg;
    struct timespec nap = {0, 250 * 1000000L};
    char stack[LYN_LAST_STACK];
    lyn_server_last_stack(stack, sizeof(stack));
    while (atomic_load(&w->running)) {
        while (atomic_load(&w->running) && lyn_work_one_task(w->app, (int64_t)time(NULL))) {}
        if (!lyn_work_one_job(w->app)) nanosleep(&nap, NULL);
    }
    return NULL;
}

LynWorker *lyn_worker_start(LynApp *app) {
    LynWorker *w = calloc(1, sizeof(*w));
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 8 * 1024 * 1024);
    w->app = app;
    atomic_store(&w->running, true);
    if (pthread_create(&w->thread, &at, work, w) != 0) { free(w); w = NULL; }
    pthread_attr_destroy(&at);
    return w;
}

void lyn_worker_stop(LynWorker *w) {
    if (!w) return;
    atomic_store(&w->running, false);
    pthread_join(w->thread, NULL);
    free(w);
}
