#ifndef LYN_RUNTIME_H
#define LYN_RUNTIME_H

#include "lyn_eval.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Active thread-local request context */
void       lyn_set_cur_rc(LynReqCtx *rc);
LynReqCtx *lyn_cur_rc(void);

/* Request-scoped pool allocation helpers (automatically freed at end of request) */
LynVal *lyn_p(LynVal *v);
LynVal *lyn_keep(const LynVal *v);   /* a copy that stays when the request is over, for a static variable */
char   *lyn_pstr(char *s);
char   *lyn_fmt(const char *fmt, ...);

/* Convenience constructors (pool-tracked when inside a request) */
LynVal *lyn_arr1(LynVal *a);
LynVal *lyn_arr2(LynVal *a, LynVal *b);
LynVal *lyn_arr3(LynVal *a, LynVal *b, LynVal *c);
LynVal *lyn_arr4(LynVal *a, LynVal *b, LynVal *c, LynVal *d);
LynVal *lyn_arr5(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e);
LynVal *lyn_arr6(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e, LynVal *f);
LynVal *lyn_arr7(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e, LynVal *f, LynVal *g);
LynVal *lyn_arr8(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e, LynVal *f, LynVal *g, LynVal *h);

/* Page metadata helpers */
void        Page_title(const char *title);
void        Page_head(const char *html);
void        Page_stylesheet(const char *href);
void        Page_status(int status);
void        Page_notFound(void);
void        Page_redirect(const char *url);
void        Page_raw(int status, const char *ctype, const void *data, size_t len);
const char *Page_path(void);

/* Request helpers */
const char *req_param(const char *name);
const char *req_query(const char *name);
const char *req_header(const char *name);
const char *req_method(void);
const char *req_path(void);
LynVal     *req_body(void);
LynVal     *req_files(void);

/* Props helpers */
LynVal     *lyn_prop(const LynVal *props, const char *key);
const char *lyn_prop_str(const LynVal *props, const char *key, const char *fallback);
int64_t     lyn_prop_int(const LynVal *props, const char *key, int64_t fallback);
bool        lyn_prop_bool(const LynVal *props, const char *key, bool fallback);

/* Auth & RBAC helpers */
LynVal     *auth_user(void);
bool        auth_login(const LynVal *user);
void        auth_logout(void);
bool        is_allowed(const char *perm);
const char *csrf_token(void);
bool        is_dev(void);   /* a request from this computer while developing: never on a live site */
void        lyn_throw(int status, const char *msg);
void        lyn_throw_invalid(const LynVal *checked);   /* 422 with what lyn_validate found, shown beside each field */

/* The Admin Console (docs/admin.md): how a tab looks, and functions of plain C++ in it. For app/boot.cpp. */
typedef struct {
    const char *id, *title, *description, *group, *type, *icon;
    const char *params;        /* what a form asks for: "tag, limit:int, dry_run:bool"; run() gets {"tag": ..., ...} */
    const char *fields;        /* JSON, as in @Admin(fields='...') */
    const char *columns;       /* "name,email" */
    const char *ability;       /* the permission it needs */
    const char *confirm, *submit_label;
    int         order;
    bool        danger;
    LynAdminRun run;           /* LynVal *run(const LynVal *args) */
    LynVal   *(*run_with)(void *with, const LynVal *args);   /* instead of run; the app calls drop(with) at its end */
    void       *with;
    void      (*drop)(void *with);
} LynAdminItem;
void        admin_group(const char *name, const char *icon, int order, const char *description);
void        admin_register(LynAdminItem item);

/* DB helpers (using active app's SQLite DB) */
LynVal     *db_query(const char *sql, const LynVal *params);
LynVal     *db_query_one(const char *sql, const LynVal *params);
int64_t     db_exec(const char *sql, const LynVal *params);
int64_t     db_last_id(void);
bool        db_begin(void);
bool        db_commit(void);
bool        db_rollback(void);

/* Passwords: auth_hash gives what is stored; auth_verify(password, NULL) takes as long as with an account that exists */
const char *auth_hash(const char *password);
bool        auth_verify(const char *password, const char *hash);
void        auth_end_sessions(const char *user_id);   /* signs an account out everywhere */

/* Small things about one visitor, also without an account */
LynVal     *session_get(const char *key);
void        session_set(const char *key, LynVal *val);
void        session_del(const char *key);

/* Cache, mail, and the files in storage/ */
LynVal     *cache_get(const char *key);                                  /* NULL: not there */
bool        cache_set(const char *key, const LynVal *val, int seconds);
bool        cache_del(const char *key);
bool        mail_send(const char *to, const char *subject, const char *text);
bool        storage_put(const char *path, const void *data, size_t len);
char       *storage_get(const char *path, size_t *len);                  /* NULL: not there; len may be NULL */
bool        storage_del(const char *path);
const char *storage_url(const char *path, int seconds);                  /* an address that works for so long */

/* Rows of a query as a CSV file the browser saves */
void        Page_csv(const char *filename, const LynVal *rows);

/* Dates as text, 2026-12-30, in the time zone of the server */
const char *date_today(void);
const char *date_add(const char *date, int days);                        /* "" when date isn't one */

/* Live, Queue & Context helpers */
void        live_allow(const char *channel, const char *policy);
int64_t     live_emit(const char *channel, const LynVal *payload);
int64_t     queue_push(const char *job_type, const LynVal *payload, int priority, const char *owner_id);
LynVal     *queue_get(int64_t job_id);
void        queue_progress(int64_t job_id, const char *lease, int percent, const char *message);
void        context_set_val(const char *key, LynVal *val);
LynVal     *context_get_val(const char *key, LynVal *fallback);

/* For components: return lyn_empty(); draws nothing */
char   *lyn_empty(void);

/* Money formatting helper */
char   *lyn_fmt_php(double amount);
char   *lyn_fmt_money_sym(double amount, const char *sym);

#ifdef __cplusplus
}
#endif

#endif /* LYN_RUNTIME_H */
