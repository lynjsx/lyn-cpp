#define _POSIX_C_SOURCE 200809L
#include "lyn_runtime.h"
#include "lyn_core.h"
#include "lyn_crypto.h"
#include "lyn_http.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* =========================================================================
 * Thread-local active request context & pool allocator
 * ========================================================================= */

static _Thread_local LynReqCtx *g_cur_rc = NULL;

void       lyn_set_cur_rc(LynReqCtx *rc) { g_cur_rc = rc; }
LynReqCtx *lyn_cur_rc(void)              { return g_cur_rc; }

LynVal *lyn_p(LynVal *v) {
    if (!v || !g_cur_rc || (v->own & (LYN_POOLED | LYN_HELD))) return v;
    LynReqCtx *rc = g_cur_rc;
    v->own |= LYN_POOLED;
    if (rc->pool_val_len >= rc->pool_val_cap) {
        size_t nc = rc->pool_val_cap ? rc->pool_val_cap * 2 : 64;
        rc->pool_vals = (LynVal **)realloc(rc->pool_vals, nc * sizeof(LynVal *));
        rc->pool_val_cap = nc;
    }
    rc->pool_vals[rc->pool_val_len++] = v;
    return v;
}

LynVal *lyn_keep(const LynVal *v) { return lyn_clone(v); }

char *lyn_pstr(char *s) {
    if (!s || !g_cur_rc) return s;
    LynReqCtx *rc = g_cur_rc;
    if (rc->pool_str_len >= rc->pool_str_cap) {
        size_t nc = rc->pool_str_cap ? rc->pool_str_cap * 2 : 64;
        rc->pool_strs = (char **)realloc(rc->pool_strs, nc * sizeof(char *));
        rc->pool_str_cap = nc;
    }
    rc->pool_strs[rc->pool_str_len++] = s;
    return s;
}

char *lyn_fmt(const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    char *buf = (char *)malloc((size_t)(n > 0 ? n : 0) + 1);
    if (n > 0) vsnprintf(buf, (size_t)n + 1, fmt, ap2);
    else buf[0] = '\0';
    va_end(ap2);
    return lyn_pstr(buf);
}

static LynVal *mk_arr_n(int n, ...) {
    LynVal *a = lyn_p(lyn_arr());
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) {
        LynVal *v = va_arg(ap, LynVal *);
        lyn_arr_push(a, v ? lyn_clone(v) : lyn_null());
    }
    va_end(ap);
    return a;
}

LynVal *lyn_arr1(LynVal *a) { return mk_arr_n(1, a); }
LynVal *lyn_arr2(LynVal *a, LynVal *b) { return mk_arr_n(2, a, b); }
LynVal *lyn_arr3(LynVal *a, LynVal *b, LynVal *c) { return mk_arr_n(3, a, b, c); }
LynVal *lyn_arr4(LynVal *a, LynVal *b, LynVal *c, LynVal *d) { return mk_arr_n(4, a, b, c, d); }
LynVal *lyn_arr5(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e) { return mk_arr_n(5, a, b, c, d, e); }
LynVal *lyn_arr6(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e, LynVal *f) { return mk_arr_n(6, a, b, c, d, e, f); }
LynVal *lyn_arr7(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e, LynVal *f, LynVal *g) { return mk_arr_n(7, a, b, c, d, e, f, g); }
LynVal *lyn_arr8(LynVal *a, LynVal *b, LynVal *c, LynVal *d, LynVal *e, LynVal *f, LynVal *g, LynVal *h) { return mk_arr_n(8, a, b, c, d, e, f, g, h); }

/* =========================================================================
 * Page, Request, Props, Auth, DB, Live, Queue, Context SDK Wrappers
 * ========================================================================= */

void Page_title(const char *title)      { if (g_cur_rc) lyn_page_set_title(&g_cur_rc->page, title); }
void Page_head(const char *html)        { if (g_cur_rc) lyn_page_add_head(&g_cur_rc->page, html); }
void Page_stylesheet(const char *href)  { if (g_cur_rc) lyn_page_add_stylesheet(&g_cur_rc->page, href); }
void Page_status(int status)            { if (g_cur_rc) g_cur_rc->page.status = status; }
void Page_notFound(void)                { if (g_cur_rc) { g_cur_rc->page.not_found = true; g_cur_rc->page.status = 404; } }
void Page_redirect(const char *url)     { if (g_cur_rc) lyn_page_redirect(&g_cur_rc->page, url, 302, false); }
void Page_raw(int status, const char *ctype, const void *data, size_t len) {
    if (!g_cur_rc) return;
    g_cur_rc->page.is_raw = true;
    g_cur_rc->page.status = status;
    free(g_cur_rc->page.raw_ctype);
    g_cur_rc->page.raw_ctype = lyn_strdup(ctype ? ctype : "text/plain; charset=utf-8");
    free(g_cur_rc->page.raw_body);
    g_cur_rc->page.raw_body = (char *)malloc(len + 1);
    if (data && len) memcpy(g_cur_rc->page.raw_body, data, len);
    g_cur_rc->page.raw_body[len] = '\0';
    g_cur_rc->page.raw_body_len = len;
}
const char *Page_path(void)             { return g_cur_rc ? lyn_obj_get_str(g_cur_rc->req, "path", "/") : "/"; }

const char *req_param(const char *name)  { return g_cur_rc ? lyn_obj_get_str(lyn_obj_get(g_cur_rc->req, "params"), name, "") : ""; }
const char *req_query(const char *name)  { return g_cur_rc ? lyn_obj_get_str(lyn_obj_get(g_cur_rc->req, "query"), name, "") : ""; }
const char *req_header(const char *name) {
    if (!g_cur_rc) return "";
    LynVal *hdrs = lyn_obj_get(g_cur_rc->req, "headers");
    if (!hdrs || hdrs->type != LYN_OBJ) return "";
    for (size_t i = 0; i < hdrs->u.o.len; i++) {
        if (lyn_strcasecmp(hdrs->u.o.entries[i].key, name) == 0) return lyn_as_str(hdrs->u.o.entries[i].val, "");
    }
    return "";
}
const char *req_method(void) { return g_cur_rc ? lyn_obj_get_str(g_cur_rc->req, "method", "GET") : "GET"; }
const char *req_path(void)   { return Page_path(); }
LynVal     *req_body(void)   { return g_cur_rc ? lyn_obj_get(g_cur_rc->req, "body") : NULL; }
LynVal     *req_files(void)  { return g_cur_rc ? lyn_obj_get(g_cur_rc->req, "files") : NULL; }

LynVal     *lyn_prop(const LynVal *props, const char *key) { return props ? lyn_obj_get(props, key) : NULL; }
const char *lyn_prop_str(const LynVal *props, const char *key, const char *fb) { return props ? lyn_obj_get_str(props, key, fb) : fb; }
int64_t     lyn_prop_int(const LynVal *props, const char *key, int64_t fb)     { return props ? lyn_obj_get_int(props, key, fb) : fb; }
bool        lyn_prop_bool(const LynVal *props, const char *key, bool fb)       { return props ? lyn_obj_get_bool(props, key, fb) : fb; }

LynVal     *auth_user(void)                 { return g_cur_rc ? g_cur_rc->user : NULL; }
bool        auth_login(const LynVal *user)  { return g_cur_rc ? lyn_req_login(g_cur_rc, user) : false; }
void        auth_logout(void)               { if (g_cur_rc) lyn_req_logout(g_cur_rc); }
bool is_dev(void) { return g_cur_rc && g_cur_rc->app && g_cur_rc->req && lyn_http_dev_allowed(g_cur_rc->app, g_cur_rc->req, NULL); }
bool        is_allowed(const char *perm)    { return g_cur_rc ? lyn_req_can(g_cur_rc, perm) : false; }
const char *csrf_token(void)                { return g_cur_rc ? lyn_session_csrf(&g_cur_rc->session) : ""; }
void        lyn_throw(int status, const char *msg) {
    if (!g_cur_rc) return;
    g_cur_rc->err_status = status ? status : 400;
    snprintf(g_cur_rc->err_msg, sizeof(g_cur_rc->err_msg), "%s", msg ? msg : "Error");
}

/* checked: what lyn_validate gave, or {field: "message"} or {field: ["message"]} */
void        lyn_throw_invalid(const LynVal *checked) {
    if (!g_cur_rc) return;
    const LynVal *e = lyn_obj_get(checked, "errors");
    if (!e || e->type != LYN_OBJ) e = checked;
    LynVal *fields = lyn_obj();
    const char *first = NULL;
    for (size_t i = 0; e && e->type == LYN_OBJ && i < e->u.o.len; i++) {
        const LynVal *v = e->u.o.entries[i].val;
        LynVal *list = v->type == LYN_ARR ? lyn_clone(v) : lyn_arr();
        if (v->type != LYN_ARR) lyn_arr_push(list, lyn_clone(v));
        lyn_obj_set(fields, e->u.o.entries[i].key, list);
    }
    if (fields->u.o.len) first = lyn_as_str(lyn_arr_get(fields->u.o.entries[0].val, 0), NULL);
    char msg[300];
    snprintf(msg, sizeof(msg), "%s%s%s", first ? fields->u.o.entries[0].key : "", first ? ": " : "", first ? first : "The values are not valid");
    lyn_throw(422, msg);
    lyn_free(g_cur_rc->err_fields);
    g_cur_rc->err_fields = fields;
}

/* The tabs of the Admin Console: their order, icon and the line below the name */
void        admin_group(const char *name, const char *icon, int order, const char *description) {
    if (!g_cur_rc || !g_cur_rc->app || !name || !*name) return;
    LynVal *g = lyn_obj();
    lyn_obj_set_str(g, "name", name);
    lyn_obj_set_str(g, "icon", icon ? icon : "");
    lyn_obj_set_int(g, "order", order);
    lyn_obj_set_str(g, "description", description ? description : "");
    char slug[128];
    lyn_admin_slug(name, slug, sizeof(slug));
    lyn_obj_set(g_cur_rc->app->admin_groups, slug, g);
}

/* "tag, limit:int, dry_run:bool" -> [{name, type}] */
static LynVal *own_params(const char *text) {
    LynVal *out = lyn_arr();
    for (const char *p = text ? text : ""; *p;) {
        size_t n = strcspn(p, ",");
        char one[128], name[80] = "", type[24] = "string";
        snprintf(one, sizeof(one), "%.*s", (int)(n < 127 ? n : 127), p);
        if (sscanf(one, " %79[A-Za-z0-9_] : %23[a-z0-9_]", name, type) >= 1) {
            LynVal *o = lyn_obj();
            bool i = strcmp(type, "int") == 0 || strcmp(type, "int64_t") == 0, d = strcmp(type, "float") == 0 || strcmp(type, "double") == 0;
            lyn_obj_set_str(o, "name", name);
            lyn_obj_set_str(o, "type", i ? "int" : d ? "float" : strcmp(type, "bool") == 0 ? "bool" : strcmp(type, "list") == 0 || strcmp(type, "json") == 0 ? "any" : "string");
            if (i) lyn_obj_set_int(o, "bits", 64);
            lyn_arr_push(out, o);
        }
        p += p[n] ? n + 1 : n;
    }
    return out;
}

/* A function of plain C++ in the Admin Console, for app/boot.cpp. The browser never reaches it any other way. */
void        admin_register(LynAdminItem item) {
    LynApp *app = g_cur_rc ? g_cur_rc->app : NULL;
    if (!app || !item.id || !*item.id || (!item.run && !item.run_with)) { if (item.drop) item.drop(item.with); return; }
    LynVal *o = lyn_obj(), *fields = item.fields ? lyn_json_parse(item.fields, NULL, 0) : NULL;
    if (item.fields && (!fields || fields->type != LYN_OBJ)) {
        fprintf(stderr, "[lyn] admin_register(\"%s\"): .fields isn't a JSON object, so it is left out\n", item.id);
        lyn_free(fields);
        fields = NULL;
    }
    const char *const T[][2] = {{"id", item.id}, {"title", item.title}, {"description", item.description}, {"group", item.group}, {"type", item.type},
                                {"icon", item.icon}, {"columns", item.columns}, {"ability", item.ability}, {"confirm", item.confirm}, {"submitLabel", item.submit_label}};
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++) if (T[i][1] && *T[i][1]) lyn_obj_set_str(o, T[i][0], T[i][1]);
    if (item.order) lyn_obj_set_int(o, "order", item.order);
    if (item.danger) lyn_obj_set_bool(o, "danger", true);
    if (fields) lyn_obj_set(o, "fields", fields);
    lyn_obj_set(o, "params", own_params(item.params));
    size_t n = lyn_arr_len(app->admin_own);
    for (size_t i = 0; i < n; i++) if (strcmp(lyn_obj_get_str(lyn_arr_get(app->admin_own, i), "id", ""), item.id) == 0) { /* the last one wins */
        lyn_free(app->admin_own->u.a.items[i]);
        app->admin_own->u.a.items[i] = o;
        if (app->admin_runs[i].drop) app->admin_runs[i].drop(app->admin_runs[i].with);
        app->admin_runs[i] = (LynAdminCall){item.run, item.run_with, item.with, item.drop};
        return;
    }
    app->admin_runs = (LynAdminCall *)realloc(app->admin_runs, (n + 1) * sizeof(LynAdminCall));
    app->admin_runs[n] = (LynAdminCall){item.run, item.run_with, item.with, item.drop};
    lyn_arr_push(app->admin_own, o);
}

LynVal *db_query(const char *sql, const LynVal *params) {
    if (!g_cur_rc || !g_cur_rc->app || !g_cur_rc->app->db) return lyn_p(lyn_arr());
    return lyn_p(lyn_db_query(g_cur_rc->app->db, sql, params));
}
LynVal *db_query_one(const char *sql, const LynVal *params) {
    if (!g_cur_rc || !g_cur_rc->app || !g_cur_rc->app->db) return NULL;
    return lyn_p(lyn_db_query_one(g_cur_rc->app->db, sql, params));
}
int64_t db_exec(const char *sql, const LynVal *params) {
    if (!g_cur_rc || !g_cur_rc->app || !g_cur_rc->app->db) return -1;
    return lyn_db_exec(g_cur_rc->app->db, sql, params);
}
int64_t db_last_id(void)  { return (g_cur_rc && g_cur_rc->app && g_cur_rc->app->db) ? lyn_db_last_insert_id(g_cur_rc->app->db) : 0; }
bool    db_begin(void)    { return (g_cur_rc && g_cur_rc->app && g_cur_rc->app->db) ? lyn_db_begin(g_cur_rc->app->db) : false; }
bool    db_commit(void)   { return (g_cur_rc && g_cur_rc->app && g_cur_rc->app->db) ? lyn_db_commit(g_cur_rc->app->db) : false; }
bool    db_rollback(void) { return (g_cur_rc && g_cur_rc->app && g_cur_rc->app->db) ? lyn_db_rollback(g_cur_rc->app->db) : false; }

const char *auth_hash(const char *password) { return lyn_pstr(lyn_password_hash(password)); }
bool        auth_verify(const char *password, const char *hash) {
    if (hash && *hash) return lyn_password_verify(password, hash);
    lyn_password_dummy_verify(password);
    return false;
}
void        auth_end_sessions(const char *user_id) { if (g_cur_rc && g_cur_rc->app && g_cur_rc->app->db) lyn_session_end_all(g_cur_rc->app->db, user_id); }

LynVal     *session_get(const char *key) { return g_cur_rc ? lyn_session_get(&g_cur_rc->session, key) : NULL; }
void        session_set(const char *key, LynVal *val) { if (g_cur_rc) lyn_session_set(&g_cur_rc->session, key, lyn_clone(val)); }
void        session_del(const char *key) { if (g_cur_rc) lyn_session_del(&g_cur_rc->session, key); }

static LynApp *cur_app(void) { return g_cur_rc ? g_cur_rc->app : NULL; }
LynVal     *cache_get(const char *key) { LynApp *a = cur_app(); return a ? lyn_p(lyn_cache_get(&a->cache, key)) : NULL; }
bool        cache_set(const char *key, const LynVal *val, int seconds) { LynApp *a = cur_app(); return a && lyn_cache_set(&a->cache, key, val, seconds); }
bool        cache_del(const char *key) { LynApp *a = cur_app(); return a && lyn_cache_del(&a->cache, key); }
bool        mail_send(const char *to, const char *subject, const char *text) {
    LynApp *a = cur_app();
    return a && lyn_mailer_send(&a->mailer, lyn_env_get(&a->env, "MAIL_FROM", "app@localhost"), to, subject, text, false);
}
bool        storage_put(const char *path, const void *data, size_t len) { LynApp *a = cur_app(); return a && lyn_disk_put(&a->disk, path, data, len); }
char       *storage_get(const char *path, size_t *len) { LynApp *a = cur_app(); size_t n; return a ? lyn_pstr(lyn_disk_get(&a->disk, path, len ? len : &n)) : NULL; }
bool        storage_del(const char *path) { LynApp *a = cur_app(); return a && lyn_disk_delete(&a->disk, path); }
const char *storage_url(const char *path, int seconds) { LynApp *a = cur_app(); return a ? lyn_pstr(lyn_disk_signed_url(&a->disk, path, seconds)) : ""; }

void Page_csv(const char *filename, const LynVal *rows) {
    if (!g_cur_rc) return;
    char name[120];
    size_t n = 0;
    for (const char *p = filename ? filename : ""; *p && n < sizeof(name) - 1; p++) if (isalnum((unsigned char)*p) || strchr("._- ", *p)) name[n++] = *p;
    name[n] = '\0';
    char *csv = lyn_csv_from_rows(rows);
    Page_raw(200, "text/csv; charset=utf-8", csv ? csv : "", csv ? strlen(csv) : 0);
    free(csv);
    lyn_page_set_header(&g_cur_rc->page, "Content-Disposition", lyn_fmt("attachment; filename=\"%s\"", n ? name : "data.csv"));
}

const char *date_today(void) {
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    return lyn_fmt("%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}
const char *date_add(const char *date, int days) {
    int y, m, d, n = 0;
    if (!date || sscanf(date, "%4d-%2d-%2d%n", &y, &m, &d, &n) != 3 || n != 10 || date[10] || y < 1900 || m < 1 || m > 12 || d < 1 || d > 31 || days > 4000000 || days < -4000000) return "";
    struct tm tm = {0};
    tm.tm_year = y - 1900; tm.tm_mon = m - 1; tm.tm_mday = d + days; tm.tm_hour = 12; tm.tm_isdst = -1;
    if (mktime(&tm) == (time_t)-1 || tm.tm_year + 1900 < 0 || tm.tm_year + 1900 > 9999) return "";
    return lyn_fmt("%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

void live_allow(const char *channel, const char *policy) {
    if (g_cur_rc && g_cur_rc->app) lyn_live_allow_channel(&g_cur_rc->app->live, channel, policy);
}
int64_t live_emit(const char *channel, const LynVal *payload) {
    if (!g_cur_rc || !g_cur_rc->app) return 0;
    return lyn_live_emit(&g_cur_rc->app->live, channel, payload);
}
int64_t queue_push(const char *job_type, const LynVal *payload, int priority, const char *owner_id) {
    if (!g_cur_rc || !g_cur_rc->app) return 0;
    return lyn_queue_push(&g_cur_rc->app->queue, job_type, payload, priority, 0, NULL, owner_id, 3);
}
LynVal *queue_get(int64_t job_id) {
    if (!g_cur_rc || !g_cur_rc->app) return NULL;
    char *uid = g_cur_rc->user ? lyn_to_cstr_alloc(lyn_obj_get(g_cur_rc->user, "id")) : lyn_strdup("");
    const char *role = g_cur_rc->user ? lyn_obj_get_str(g_cur_rc->user, "role", "") : "";
    bool is_admin = strcmp(role, "admin") == 0 || strcmp(role, "superadmin") == 0;
    LynVal *j = lyn_queue_get_job(&g_cur_rc->app->queue, job_id, uid, is_admin);
    free(uid);
    return lyn_p(j);
}
void queue_progress(int64_t job_id, const char *lease, int percent, const char *message) {
    if (!g_cur_rc || !g_cur_rc->app) return;
    lyn_queue_progress(&g_cur_rc->app->queue, job_id, lease, percent, message);
}
void context_set_val(const char *key, LynVal *val) {
    if (g_cur_rc) lyn_ctx_set(&g_cur_rc->ctx, key, val ? lyn_clone(val) : lyn_null(), LYN_CTX_SAFE);
}
LynVal *context_get_val(const char *key, LynVal *fallback) {
    if (!g_cur_rc) return fallback;
    LynVal *v = lyn_ctx_get(&g_cur_rc->ctx, key);
    return v ? v : fallback;
}

char *lyn_fmt_money_sym(double amount, const char *sym) {
    char num[64];
    lyn_fmt_money_cents((int64_t)llround(amount * 100.0), num, sizeof(num));
    return lyn_fmt("%s%s", sym ? sym : "$", num);
}

char *lyn_fmt_php(double amount) {
    return lyn_fmt_money_sym(amount, "\xE2\x82\xB1"); /* UTF-8 ₱ */
}

char *lyn_empty(void) { return lyn_pstr(lyn_strdup("")); }
