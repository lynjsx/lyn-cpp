#define _POSIX_C_SOURCE 200809L
#include "lyn_http.h"
#include "lyn_core.h"
#include "lyn_runtime_files.h"
#include "lyn_project.h"

#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* =========================================================================
 * Helpers: Security, Annotations, Accounts, SQL Guard
 * ========================================================================= */

static void studio_sec_headers(LynHttpResponse *resp) {
    lyn_obj_set_str(resp->headers, "Cache-Control", "no-store");
    lyn_obj_set_str(resp->headers, "X-Content-Type-Options", "nosniff");
    lyn_obj_set_str(resp->headers, "X-Frame-Options", "DENY");
    lyn_obj_set_str(resp->headers, "Referrer-Policy", "no-referrer");
}

static bool studio_require_mutation(LynReqCtx *rc, LynHttpResponse *resp) {
    const char *method = lyn_obj_get_str(rc->req, "method", "GET");
    if (strcmp(method, "POST") != 0) {
        lyn_obj_set_str(resp->headers, "Allow", "POST");
        LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Method Not Allowed");
        lyn_http_resp_set_json(resp, 405, e); lyn_free(e);
        return false;
    }
    const char *xh = lyn_http_header(lyn_obj_get(rc->req, "headers"), "X-Lyn-Studio");
    if (!xh || strcmp(xh, "1") != 0) {
        LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Missing X-Lyn-Studio header");
        lyn_http_resp_set_json(resp, 403, e); lyn_free(e);
        return false;
    }
    if (lyn_http_is_cross_site(rc->req)) {
        LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Cross-site requests to Lyn Studio are not allowed");
        lyn_http_resp_set_json(resp, 403, e); lyn_free(e);
        return false;
    }
    return true;
}

static bool is_valid_ident(const char *s) {
    if (!s || !*s || strlen(s) > 96) return false;
    for (const char *p = s; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '_') return false;
    return true;
}

static bool env_key_is_secret(const char *k) {
    if (!k) return false;
    char low[128]; size_t i = 0;
    for (; k[i] && i + 1 < sizeof(low); i++) low[i] = (char)tolower((unsigned char)k[i]);
    low[i] = '\0';
    return strstr(low, "secret") || strstr(low, "password") || strstr(low, "pass") ||
           strstr(low, "token") || strstr(low, "key") || strstr(low, "private") ||
           strstr(low, "credential") || strstr(low, "auth");
}

/* Hides the middle of a secret, by character (UTF-8), keeping a few characters at each end so two values can be
 * told apart: shorter than 8 characters is hidden whole, 8-15 keeps 2 at each end, 16 or more keeps 4. */
static char *mask_middle(const char *v) {
    size_t n = 0, len = strlen(v);
    for (size_t i = 0; i < len; i++) if (((unsigned char)v[i] & 0xC0) != 0x80) n++;
    if (n < 8) return lyn_strdup("••••••••");
    size_t keep = n >= 16 ? 4 : 2, head, tail = len, seen = 0;
    for (head = 0; head < len; head++) if (((unsigned char)v[head] & 0xC0) != 0x80 && seen++ == keep) break;
    for (seen = 0; tail > 0 && seen < keep; ) { tail--; if (((unsigned char)v[tail] & 0xC0) != 0x80) seen++; }
    LynBuf b; lynbuf_init(&b);
    lynbuf_appendf(&b, "%.*s••••••••%s", (int)head, v, v + tail);
    return b.data ? b.data : lyn_strdup("••••••••");
}

/* The .env variables for Studio: [{key, value, masked}], a secret with its middle hidden. Its full value is only
 * sent by env/reveal. */
static LynVal *partly_masked_env(const LynEnv *env) {
    LynVal *out = lyn_arr();
    if (!env || !env->vars || env->vars->type != LYN_OBJ) return out;
    for (size_t i = 0; i < env->vars->u.o.len; i++) {
        const char *k = env->vars->u.o.entries[i].key;
        const char *v = lyn_as_str(env->vars->u.o.entries[i].val, "");
        bool secret = env_key_is_secret(k) && *v;
        LynVal *o = lyn_obj();
        lyn_obj_set_str(o, "key", k);
        if (secret) { char *m = mask_middle(v); lyn_obj_set_str(o, "value", m); free(m); }
        else lyn_obj_set_str(o, "value", v);
        lyn_obj_set_bool(o, "masked", secret);
        lyn_arr_push(out, o);
    }
    return out;
}

static LynVal *describe_annotations(const LynVal *anns) {
    LynVal *arr = lyn_arr();
    if (!anns || anns->type != LYN_OBJ) return arr;
    for (size_t i = 0; i < anns->u.o.len; i++) {
        const char *k = anns->u.o.entries[i].key;
        const LynVal *v = anns->u.o.entries[i].val;
        LynBuf b; lynbuf_init(&b);
        lynbuf_appendf(&b, "@%s", k);
        LynVal *pa = v ? lyn_obj_get(v, "_args") : NULL;
        if (pa && lyn_arr_len(pa) > 0) {
            lynbuf_putc(&b, '(');
            for (size_t j = 0; j < lyn_arr_len(pa); j++) {
                if (j) lynbuf_puts(&b, ", ");
                char *s = lyn_to_cstr_alloc(lyn_arr_get(pa, j));
                lynbuf_appendf(&b, "\"%s\"", s);
                free(s);
            }
            lynbuf_putc(&b, ')');
        }
        lyn_arr_push(arr, lyn_str(b.data ? b.data : ""));
        lynbuf_free(&b);
    }
    return arr;
}

static bool anns_has_auth(const LynVal *anns) {
    if (!anns || anns->type != LYN_OBJ) return false;
    return lyn_obj_has(anns, "Auth") || lyn_obj_has(anns, "Permission") || lyn_obj_has(anns, "Admin");
}

static LynVal *list_accounts(LynApp *app, int limit) {
    LynDb *db = app ? app->db : NULL;
    char tbl[97];
    if (!lyn_app_accounts_table(app, tbl)) return lyn_arr();
    char sql[192];
    snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\" ORDER BY id ASC LIMIT %d", tbl, limit > 0 ? limit : 50);
    LynVal *rows = lyn_db_query(db, sql, NULL);
    if (!rows) return lyn_arr();
    lyn_db_drop_secrets(rows);
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        LynVal *r = lyn_arr_get(rows, i);
        if (!lyn_obj_has(r, "name")) {
            if (lyn_obj_has(r, "full_name")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "full_name")));
            else if (lyn_obj_has(r, "email")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "email")));
        }
    }
    return rows;
}

static const char *sql_write_problem(const char *sql) {
    if (!sql) return "empty query";
    const char *p = sql;
    while (*p && isspace((unsigned char)*p)) p++;
    /* Reject multiple statements */
    bool in_sq = false, in_dq = false;
    for (const char *c = p; *c; c++) {
        if (*c == '\'' && !in_dq) in_sq = !in_sq;
        else if (*c == '"' && !in_sq) in_dq = !in_dq;
        else if (*c == ';' && !in_sq && !in_dq) {
            const char *after = c + 1;
            while (*after && isspace((unsigned char)*after)) after++;
            if (*after) return "multiple SQL statements are not allowed in read-only mode";
        }
    }
    char kw[24]; size_t k = 0;
    while (p[k] && isalpha((unsigned char)p[k]) && k + 1 < sizeof(kw)) {
        kw[k] = (char)toupper((unsigned char)p[k]);
        k++;
    }
    kw[k] = '\0';
    if (strcmp(kw, "SELECT") == 0 || strcmp(kw, "EXPLAIN") == 0 || strcmp(kw, "WITH") == 0) {
        /* Make sure WITH CTE does not perform INSERT/UPDATE/DELETE */
        char *up = lyn_strdup(p);
        for (char *c = up; *c; c++) *c = (char)toupper((unsigned char)*c);
        bool bad = strstr(up, "INSERT ") || strstr(up, "UPDATE ") || strstr(up, "DELETE ") ||
                   strstr(up, "DROP ") || strstr(up, "ALTER ") || strstr(up, "ATTACH ") ||
                   strstr(up, "DETACH ") || strstr(up, "REPLACE ");
        free(up);
        return bad ? "it modifies the database" : NULL;
    }
    if (strcmp(kw, "PRAGMA") == 0) {
        return strchr(p, '=') ? "PRAGMA assignment writes database state" : NULL;
    }
    return "only read-only SELECT / EXPLAIN queries run by default";
}

static void collect_source_files_rec(const char *dir, const char *base, LynVal *out) {
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (strcmp(de->d_name, "data") == 0 || strcmp(de->d_name, "public") == 0 ||
            strcmp(de->d_name, "build") == 0 || strcmp(de->d_name, "node_modules") == 0) continue;
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            collect_source_files_rec(full, base, out);
        } else {
            size_t nl = strlen(de->d_name);
            if (nl > LYN_EXT_LEN && strcmp(de->d_name + nl - LYN_EXT_LEN, LYN_EXT) == 0) {
                const char *rel = full;
                size_t bl = strlen(base);
                if (strncmp(full, base, bl) == 0 && full[bl] == '/') rel = full + bl + 1;
                lyn_arr_push(out, lyn_str(rel));
            }
        }
    }
    closedir(dp);
}

static const char *studio_migrations_dir(LynApp *app, char *buf, size_t cap) {
    snprintf(buf, cap, "%s/database/migrations", app->root_dir ? app->root_dir : ".");
    if (access(buf, F_OK) == 0) return buf;
    snprintf(buf, cap, "%s/migrations", app->root_dir ? app->root_dir : ".");
    return buf;
}

static LynVal *studio_migrations_list(LynApp *app, const char *dir) {
    LynVal *list = lyn_arr();
    LynVal *ran_map = lyn_obj();
    if (app && app->db) {
        LynVal *tables = lyn_db_tables(app->db);
        bool has_mig = false;
        for (size_t i = 0; i < lyn_arr_len(tables); i++) {
            const char *t = lyn_as_str(lyn_arr_get(tables, i), "");
            if (strcmp(t, "lyn_migrations") == 0 || strcmp(t, "_lyn_migrations") == 0) {
                has_mig = true;
                char sql[128];
                snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\"", t);
                LynVal *rows = lyn_db_query(app->db, sql, NULL);
                for (size_t r = 0; r < lyn_arr_len(rows); r++) {
                    LynVal *row = lyn_arr_get(rows, r);
                    const char *id = lyn_obj_get_str(row, "id", lyn_obj_get_str(row, "migration", ""));
                    if (*id) lyn_obj_set(ran_map, id, lyn_clone(row));
                }
                lyn_free(rows);
                break;
            }
        }
        lyn_free(tables);
        (void)has_mig;
    }
    DIR *dp = opendir(dir);
    if (dp) {
        struct dirent *de;
        while ((de = readdir(dp)) != NULL) {
            if (de->d_name[0] == '.') continue;
            size_t nl = strlen(de->d_name);
            if (nl > 4 && strcmp(de->d_name + nl - 4, ".sql") == 0) {
                LynVal *m = lyn_obj();
                lyn_obj_set_str(m, "migration", de->d_name);
                LynVal *ran = lyn_obj_get(ran_map, de->d_name);
                lyn_obj_set_str(m, "status", ran ? "ran" : "pending");
                if (ran) {
                    lyn_obj_set(m, "batch", lyn_clone(lyn_obj_get(ran, "batch")));
                    lyn_obj_set(m, "ran_at", lyn_str(lyn_obj_get_str(ran, "applied_at", "")));
                } else {
                    lyn_obj_set(m, "batch", lyn_null());
                    lyn_obj_set(m, "ran_at", lyn_null());
                }
                lyn_arr_push(list, m);
            }
        }
        closedir(dp);
    }
    lyn_free(ran_map);
    return list;
}

/* =========================================================================
 * Main Studio Router (/_lyn/studio)
 * ========================================================================= */

bool lyn_studio_handle(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    const char *reason = "";
    if (!lyn_http_dev_allowed(app, rc->req, &reason)) {
        LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", reason);
        studio_sec_headers(resp);
        lyn_http_resp_set_json(resp, 403, e); lyn_free(e);
        return true;
    }

    studio_sec_headers(resp);
    const char *path = lyn_obj_get_str(rc->req, "path", "");
    char cver[80]; lyn_version_str(cver, sizeof(cver));

    /* 1. The page */
    if (strcmp(path, "/_lyn/studio") == 0 || strcmp(path, "/_lyn/studio/") == 0) {
        const LynRuntimeFile *f = lyn_runtime_file("studio/index.html"), *graph = lyn_runtime_file("studio/studio-graph.js");
        const char *end = f ? strstr((const char *)f->data, "</body>") : NULL;
        if (f && graph && end) {
            /* The component graph view is one file shared by every Lyn port */
            LynBuf b; lynbuf_init(&b);
            lynbuf_append(&b, (const char *)f->data, (size_t)(end - (const char *)f->data));
            lynbuf_puts(&b, "<script>\n");
            lynbuf_append(&b, (const char *)graph->data, graph->len);
            lynbuf_puts(&b, "</script>\n");
            lynbuf_puts(&b, end);
            lyn_http_resp_set_body(resp, 200, "text/html; charset=utf-8", b.data, b.len);
            lynbuf_free(&b);
        } else if (f) {
            lyn_http_resp_set_body(resp, 200, "text/html; charset=utf-8", f->data, f->len);
        } else {
            const char *fb = "<!doctype html><html><head><title>Lyn Studio</title></head><body><h1>Lyn Studio</h1></body></html>";
            lyn_http_resp_set_body(resp, 200, "text/html; charset=utf-8", fb, strlen(fb));
        }
        return true;
    }

    if (strncmp(path, "/_lyn/studio/api/", 17) != 0) {
        lyn_http_resp_set_body(resp, 404, "text/plain; charset=utf-8", "Not Found", 9);
        return true;
    }
    const char *act = path + 17;

    /* 2. Overview */
    if (strcmp(act, "overview") == 0) {
        size_t total_comps = app && app->components ? app->components->u.o.len : 0;
        size_t inter_comps = app && app->comp_js ? app->comp_js->u.o.len : 0;
        size_t static_comps = total_comps >= inter_comps ? total_comps - inter_comps : 0;
        LynVal *tables = app && app->db ? lyn_db_tables(app->db) : lyn_arr();
        size_t recent_reqs = app && app->profiler_reqs ? lyn_arr_len(app->profiler_reqs) : 0;
        size_t recent_errs = 0;
        for (size_t i = 0; i < recent_reqs; i++) {
            if (lyn_obj_get_int(lyn_arr_get(app->profiler_reqs, i), "status", 200) >= 500) recent_errs++;
        }

        LynVal *o = lyn_obj();
        lyn_obj_set_bool(o, "ok", true);
        lyn_obj_set_str(o, "engine", cver);
        lyn_obj_set_str(o, "cVersion", cver);
        lyn_obj_set_str(o, "extension", LYN_EXT);
        lyn_obj_set_str(o, "root", app && app->root_dir ? app->root_dir : "");
        lyn_obj_set_str(o, "navigation", app && app->config ? lyn_obj_get_str(app->config, "navigation", "mpa") : "mpa");
        lyn_obj_set_int(o, "filesCount", (int64_t)(app ? app->file_count : 0));
        lyn_obj_set_int(o, "componentsCount", (int64_t)total_comps);
        lyn_obj_set_int(o, "interactiveComponentsCount", (int64_t)inter_comps);
        lyn_obj_set_int(o, "staticComponentsCount", (int64_t)static_comps);
        lyn_obj_set_int(o, "pagesCount", (int64_t)(app && app->routes ? lyn_arr_len(app->routes) : 0));
        lyn_obj_set_int(o, "endpointsCount", (int64_t)(app && app->endpoints ? lyn_arr_len(app->endpoints) : 0));
        lyn_obj_set_int(o, "serverFunctionsCount", (int64_t)(app && app->functions ? app->functions->u.o.len : 0));
        lyn_obj_set_bool(o, "dbConnected", app && app->db != NULL);
        if (app && app->db) lyn_obj_set_str(o, "dbDriver", "sqlite");
        else lyn_obj_set(o, "dbDriver", lyn_null());
        lyn_obj_set_int(o, "tablesCount", (int64_t)lyn_arr_len(tables));
        lyn_obj_set_int(o, "recentRequests", (int64_t)recent_reqs);
        lyn_obj_set_int(o, "recentErrors", (int64_t)recent_errs);
        lyn_obj_set(o, "env", partly_masked_env(app ? &app->env : NULL));

        /* Backward-compatible fields */
        lyn_obj_set(o, "routes", app && app->routes ? lyn_clone(app->routes) : lyn_arr());
        lyn_obj_set(o, "endpoints", app && app->endpoints ? lyn_clone(app->endpoints) : lyn_arr());
        lyn_obj_set(o, "tables", tables);
        lyn_obj_set(o, "queue", app ? lyn_queue_stats(&app->queue) : lyn_obj());
        lyn_obj_set(o, "schedule", app ? lyn_schedule_list(&app->schedule) : lyn_arr());
        lyn_obj_set(o, "uikit", lyn_uikit_catalog());
        lyn_http_resp_set_json(resp, 200, o); lyn_free(o);
        return true;
    }

    /* Components: props, what renders what, and the contexts each component reads or writes */
    if (strcmp(act, "graph") == 0) {
        LynVal *g = lyn_app_graph(app && app->root_dir ? app->root_dir : ".", app ? app->config : NULL);
        lyn_http_resp_set_json(resp, 200, g); lyn_free(g);
        return true;
    }

        /* 3. Routes & RPC */
    if (strcmp(act, "routes") == 0) {
        LynVal *pages = lyn_arr();
        for (size_t i = 0; app && app->routes && i < lyn_arr_len(app->routes); i++) {
            LynVal *r = lyn_arr_get(app->routes, i);
            const char *cname = lyn_obj_get_str(r, "component", "");
            LynVal *cm = app->components ? lyn_obj_get(app->components, cname) : NULL;
            LynVal *p = lyn_obj();
            lyn_obj_set_str(p, "method", "GET");
            lyn_obj_set_str(p, "path", lyn_obj_get_str(r, "path", "/"));
            lyn_obj_set_str(p, "component", cname);
            LynVal *lays = lyn_arr();
            if (app->layout_comp) lyn_arr_push(lays, lyn_str(app->layout_comp));
            lyn_obj_set(p, "layouts", lays);
            lyn_obj_set(p, "attributes", describe_annotations(cm ? lyn_obj_get(cm, "annotations") : NULL));
            lyn_arr_push(pages, p);
        }

        LynVal *eps = lyn_arr();
        for (size_t i = 0; app && app->endpoints && i < lyn_arr_len(app->endpoints); i++) {
            LynVal *e = lyn_arr_get(app->endpoints, i);
            LynVal *eo = lyn_obj();
            lyn_obj_set_str(eo, "method", lyn_obj_get_str(e, "method", "GET"));
            lyn_obj_set_str(eo, "path", lyn_obj_get_str(e, "path", "/"));
            lyn_obj_set_str(eo, "function", lyn_obj_get_str(e, "fn", ""));
            lyn_obj_set(eo, "params", lyn_obj_get(e, "params") ? lyn_clone(lyn_obj_get(e, "params")) : lyn_arr());
            lyn_obj_set(eo, "attributes", describe_annotations(lyn_obj_get(e, "annotations")));
            lyn_arr_push(eps, eo);
        }

        LynVal *sfns = lyn_arr();
        if (app && app->functions && app->functions->type == LYN_OBJ) {
            for (size_t i = 0; i < app->functions->u.o.len; i++) {
                LynVal *f = app->functions->u.o.entries[i].val;
                LynVal *fo = lyn_obj();
                lyn_obj_set_str(fo, "function", lyn_obj_get_str(f, "wire", lyn_obj_get_str(f, "name", "")));
                lyn_obj_set_str(fo, "path", lyn_obj_get_str(f, "file", ""));
                lyn_obj_set_int(fo, "line", 0);
                lyn_obj_set(fo, "callers", lyn_arr());
                lyn_obj_set(fo, "params", lyn_obj_get(f, "params") ? lyn_clone(lyn_obj_get(f, "params")) : lyn_arr());
                lyn_obj_set(fo, "attributes", describe_annotations(lyn_obj_get(f, "annotations")));
                lyn_arr_push(sfns, fo);
            }
        }

        LynVal *out = lyn_obj();
        lyn_obj_set(out, "pages", pages);
        lyn_obj_set(out, "endpoints", eps);
        lyn_obj_set(out, "serverFunctions", sfns);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 4. Microservices Mesh */
    if (strcmp(act, "services") == 0) {
        LynVal *out = lyn_obj();
        lyn_obj_set_str(out, "self", app && app->config ? lyn_obj_get_str(app->config, "name", "app") : "app");
        LynVal *svcs = lyn_arr();
        for (size_t i = 0; app && app->services && i < lyn_arr_len(app->services); i++) {
            LynVal *s = lyn_arr_get(app->services, i);
            LynVal *so = lyn_obj();
            lyn_obj_set_str(so, "name", lyn_obj_get_str(s, "service", "default"));
            LynVal *pref = lyn_arr();
            lyn_arr_push(pref, lyn_str(lyn_obj_get_str(s, "fn", "")));
            lyn_obj_set(so, "prefixes", pref);
            lyn_arr_push(svcs, so);
        }
        lyn_obj_set(out, "services", svcs);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 5. Middlewares Matrix */
    if (strcmp(act, "middlewares") == 0) {
        LynVal *global = lyn_arr();
        lyn_arr_push(global, lyn_str("Security headers (X-Frame-Options, nosniff, Referrer-Policy, COOP, HSTS)"));
        lyn_arr_push(global, lyn_str("Requests of another site are refused (Origin, Sec-Fetch-Site)"));
        lyn_arr_push(global, lyn_str("Signed session cookie (HMAC-SHA256, HttpOnly, SameSite=Lax)"));

        LynVal *builtin = lyn_arr();
        static const char *const B[][3] = {
            {"SecurityHeaders", "Enabled globally", "Adds X-Content-Type-Options, X-Frame-Options, Referrer-Policy, COOP, Permissions-Policy, and HSTS in production"},
            {"// @Auth", "// @Auth or // @Auth(\"admin\")", "Requires signed-in session user & optional role/ability check (302 on pages, 401/403 on API/RPC)"},
            {"// @Permission", "// @Permission(\"tasks.edit\")", "Granular RBAC permission object gate with wildcards; a refusal wins"},
            {"// @RateLimit", "// @RateLimit(60, 60)", "Per-IP sliding window rate limiter with HTTP 429 & Retry-After"},
            {"// @Admin", "// @Admin(group=\"...\", type=\"table\")", "Auto-discovers endpoints & functions into /_lyn/admin Console with typed UI renderers"},
        };
        for (size_t i = 0; i < sizeof(B)/sizeof(B[0]); i++) {
            LynVal *bo = lyn_obj();
            lyn_obj_set_str(bo, "name", B[i][0]);
            lyn_obj_set_str(bo, "usage", B[i][1]);
            lyn_obj_set_str(bo, "description", B[i][2]);
            lyn_arr_push(builtin, bo);
        }

        LynVal *matrix = lyn_arr();
        for (size_t i = 0; app && app->routes && i < lyn_arr_len(app->routes); i++) {
            LynVal *r = lyn_arr_get(app->routes, i);
            const char *cname = lyn_obj_get_str(r, "component", "");
            LynVal *cm = app->components ? lyn_obj_get(app->components, cname) : NULL;
            LynVal *anns = cm ? lyn_obj_get(cm, "annotations") : NULL;
            LynVal *m = lyn_obj();
            lyn_obj_set_str(m, "kind", "page");
            lyn_obj_set_str(m, "method", "GET");
            lyn_obj_set_str(m, "target", lyn_obj_get_str(r, "path", "/"));
            lyn_obj_set_str(m, "symbol", cname);
            lyn_obj_set(m, "middlewares", describe_annotations(anns));
            lyn_obj_set_bool(m, "protected", anns_has_auth(anns));
            lyn_arr_push(matrix, m);
        }
        for (size_t i = 0; app && app->endpoints && i < lyn_arr_len(app->endpoints); i++) {
            LynVal *e = lyn_arr_get(app->endpoints, i);
            LynVal *anns = lyn_obj_get(e, "annotations");
            LynVal *m = lyn_obj();
            lyn_obj_set_str(m, "kind", "endpoint");
            lyn_obj_set_str(m, "method", lyn_obj_get_str(e, "method", "GET"));
            lyn_obj_set_str(m, "target", lyn_obj_get_str(e, "path", "/"));
            lyn_obj_set_str(m, "symbol", lyn_obj_get_str(e, "fn", ""));
            lyn_obj_set(m, "middlewares", describe_annotations(anns));
            lyn_obj_set_bool(m, "protected", anns_has_auth(anns));
            lyn_arr_push(matrix, m);
        }
        if (app && app->functions && app->functions->type == LYN_OBJ) {
            for (size_t i = 0; i < app->functions->u.o.len; i++) {
                LynVal *f = app->functions->u.o.entries[i].val;
                LynVal *anns = lyn_obj_get(f, "annotations");
                const char *fn = lyn_obj_get_str(f, "wire", lyn_obj_get_str(f, "name", ""));
                char target[192]; snprintf(target, sizeof(target), "%s()", fn);
                LynVal *m = lyn_obj();
                lyn_obj_set_str(m, "kind", "rpc");
                lyn_obj_set_str(m, "method", "RPC");
                lyn_obj_set_str(m, "target", target);
                lyn_obj_set_str(m, "symbol", fn);
                lyn_obj_set(m, "middlewares", describe_annotations(anns));
                lyn_obj_set_bool(m, "protected", anns_has_auth(anns));
                lyn_arr_push(matrix, m);
            }
        }

        LynVal *out = lyn_obj();
        lyn_obj_set(out, "global", global);
        lyn_obj_set(out, "builtin", builtin);
        lyn_obj_set(out, "routes", matrix);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 6. Impersonation */
    if (strcmp(act, "impersonation") == 0) {
        LynVal *imp_id = lyn_session_get(&rc->session, "_lyn_impersonator_id");
        LynVal *out = lyn_obj();
        lyn_obj_set(out, "currentUser", rc->user ? lyn_clone(rc->user) : lyn_null());
        lyn_obj_set_bool(out, "isImpersonating", imp_id != NULL && imp_id->type != LYN_NULL);
        lyn_obj_set(out, "impersonatorId", imp_id ? lyn_clone(imp_id) : lyn_null());
        lyn_obj_set(out, "accounts", list_accounts(app, 50));
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "impersonation/start") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        char *want_id = lyn_obj_has(body, "id") ? lyn_to_cstr_alloc(lyn_obj_get(body, "id")) : lyn_strdup("");
        const char *want_email = lyn_obj_get_str(body, "email", "");
        LynVal *accs = list_accounts(app, 100);
        LynVal *target = NULL;
        for (size_t i = 0; i < lyn_arr_len(accs); i++) {
            LynVal *a = lyn_arr_get(accs, i);
            char *aid = lyn_to_cstr_alloc(lyn_obj_get(a, "id"));
            const char *ae = lyn_obj_get_str(a, "email", "");
            if ((*want_id && strcmp(aid, want_id) == 0) || (*want_email && lyn_strcasecmp(ae, want_email) == 0)) {
                target = lyn_clone(a);
                free(aid);
                break;
            }
            free(aid);
        }
        lyn_free(accs);
        bool asked = *want_id || *want_email;
        free(want_id);
        if (!target) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", asked ? "There is no such account" : "Specify an account id or email to impersonate");
            lyn_http_resp_set_json(resp, asked ? 404 : 400, e); lyn_free(e);
            return true;
        }
        /* who it was before, to go back to */
        LynVal *was = rc->user ? lyn_clone(rc->user) : NULL;
        bool first = !lyn_session_get(&rc->session, "_lyn_impersonator_id");
        LynVal *by = lyn_clone(lyn_session_get(&rc->session, "_by"));
        if (lyn_req_login(rc, target) && was) lyn_session_set(&rc->session, "_by", by); /* a quick sign-in stays one */
        else lyn_free(by);
        lyn_free(target);
        if (first) {
            lyn_session_set(&rc->session, "_lyn_impersonator_id", was && lyn_obj_has(was, "id") ? lyn_clone(lyn_obj_get(was, "id")) : lyn_str("studio"));
            if (was) lyn_session_set(&rc->session, "_lyn_impersonator", lyn_clone(was));
        }
        lyn_free(was);

        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set(out, "currentUser", lyn_clone(rc->user));
        lyn_obj_set_bool(out, "isImpersonating", true);
        lyn_obj_set(out, "impersonatorId", lyn_clone(lyn_session_get(&rc->session, "_lyn_impersonator_id")));
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "impersonation/stop") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *was = lyn_session_get(&rc->session, "_lyn_impersonator");
        was = was ? lyn_clone(was) : NULL;
        lyn_session_del(&rc->session, "_lyn_impersonator_id");
        lyn_session_del(&rc->session, "_lyn_impersonator");
        LynVal *by = lyn_clone(lyn_session_get(&rc->session, "_by"));
        lyn_req_logout(rc);
        if (was && lyn_req_login(rc, was)) lyn_session_set(&rc->session, "_by", by);
        else lyn_free(by);
        lyn_free(was);
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set(out, "currentUser", rc->user ? lyn_clone(rc->user) : lyn_null());
        lyn_obj_set_bool(out, "isImpersonating", false);
        lyn_obj_set(out, "impersonatorId", lyn_null());
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 7. Database Tables, Rows, SQL Runner (+ backward-compat `db`) */
    if (strcmp(act, "db/tables") == 0) {
        LynVal *out = lyn_obj();
        if (!app || !app->db) {
            lyn_obj_set_bool(out, "connected", false);
            lyn_obj_set(out, "tables", lyn_arr());
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
            return true;
        }
        lyn_obj_set_bool(out, "connected", true);
        lyn_obj_set_str(out, "driver", "sqlite");
        LynVal *tnames = lyn_db_tables(app->db);
        LynVal *tlist = lyn_arr();
        for (size_t i = 0; i < lyn_arr_len(tnames); i++) {
            const char *t = lyn_as_str(lyn_arr_get(tnames, i), "");
            if (!is_valid_ident(t)) continue;
            char sql[160]; snprintf(sql, sizeof(sql), "SELECT COUNT(*) AS n FROM \"%s\"", t);
            LynVal *c = lyn_db_query_one(app->db, sql, NULL);
            int64_t cnt = c ? lyn_obj_get_int(c, "n", 0) : 0;
            lyn_free(c);
            LynVal *to = lyn_obj();
            lyn_obj_set_str(to, "name", t);
            lyn_obj_set_int(to, "rows", cnt);
            lyn_obj_set(to, "columns", lyn_db_table_info(app->db, t));
            lyn_arr_push(tlist, to);
        }
        lyn_free(tnames);
        lyn_obj_set(out, "tables", tlist);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "db/rows") == 0) {
        if (!app || !app->db) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Database is not connected");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        LynVal *q = lyn_obj_get(rc->req, "query");
        const char *tbl = lyn_obj_get_str(q, "table", "");
        if (!is_valid_ident(tbl) || strcmp(tbl, "lyn_sessions") == 0) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Unknown or protected table");
            lyn_http_resp_set_json(resp, 404, e); lyn_free(e); return true;
        }
        int page = (int)strtol(lyn_obj_get_str(q, "page", "1"), NULL, 10);
        int per_page = (int)strtol(lyn_obj_get_str(q, "perPage", "25"), NULL, 10);
        if (page < 1) page = 1;
        if (per_page < 1) per_page = 25;
        if (per_page > 100) per_page = 100;
        int offset = (page - 1) * per_page;

        char csql[160]; snprintf(csql, sizeof(csql), "SELECT COUNT(*) AS n FROM \"%s\"", tbl);
        LynVal *c = lyn_db_query_one(app->db, csql, NULL);
        int64_t total = c ? lyn_obj_get_int(c, "n", 0) : 0;
        lyn_free(c);

        char sql[220]; snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\" LIMIT %d OFFSET %d", tbl, per_page, offset);
        LynVal *items = lyn_db_query(app->db, sql, NULL);
        if (!items) items = lyn_arr();
        lyn_db_drop_secrets(items);

        LynVal *out = lyn_obj();
        lyn_obj_set(out, "items", items);
        lyn_obj_set_int(out, "total", total);
        lyn_obj_set_int(out, "page", page);
        lyn_obj_set_int(out, "perPage", per_page);
        lyn_obj_set(out, "columns", lyn_db_table_info(app->db, tbl));
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    /* A secret's full value: a POST from Studio's own page only, so no other site can read it. Only values loaded
     * from the .env file, never the process environment. */
    if (strcmp(act, "env/reveal") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        const char *key = lyn_as_str(lyn_obj_get(lyn_obj_get(rc->req, "body"), "key"), "");
        const LynVal *vars = app ? app->env.vars : NULL;
        if (!*key || !vars || !lyn_obj_has(vars, key)) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Unknown .env variable");
            lyn_http_resp_set_json(resp, 404, e); lyn_free(e); return true;
        }
        LynVal *out = lyn_obj();
        lyn_obj_set_str(out, "key", key);
        lyn_obj_set_str(out, "value", lyn_obj_get_str(vars, key, ""));
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "db/query") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        if (!app || !app->db) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Database is not connected");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        LynVal *body = lyn_obj_get(rc->req, "body");
        const char *sql = lyn_obj_get_str(body, "sql", "");
        bool allow_write = lyn_obj_get_bool(body, "allowWrite", false);
        while (*sql && isspace((unsigned char)*sql)) sql++;
        if (!*sql) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "SQL query is required");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        bool sessions = false;
        for (const char *c = sql; *c && !sessions; c++) sessions = lyn_strncasecmp(c, "lyn_sessions", 12) == 0;
        if (sessions) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Querying lyn_sessions is blocked for session security");
            lyn_http_resp_set_json(resp, 403, e); lyn_free(e); return true;
        }
        const char *problem = sql_write_problem(sql);
        if (problem && !allow_write) {
            char msg[256];
            snprintf(msg, sizeof(msg), "Not run, because %s. To run it anyway, enable \"Allow write queries\"", problem);
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", msg);
            lyn_http_resp_set_json(resp, 403, e); lyn_free(e); return true;
        }
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        if (!problem) {
            LynVal *rows = lyn_db_query(app->db, sql, NULL);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
            if (!rows) {
                LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", app->db->last_err[0] ? app->db->last_err : "SQL query failed");
                lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
            }
            lyn_db_drop_secrets(rows);
            size_t total = lyn_arr_len(rows);
            LynVal *capped = lyn_arr();
            for (size_t i = 0; i < total && i < 200; i++) lyn_arr_push(capped, lyn_clone(lyn_arr_get(rows, i)));
            lyn_free(rows);
            LynVal *out = lyn_obj();
            lyn_obj_set_str(out, "type", "select");
            lyn_obj_set(out, "rows", capped);
            lyn_obj_set_int(out, "count", (int64_t)total);
            lyn_obj_set_double(out, "durationMs", (double)((int64_t)(ms * 100.0 + 0.5)) / 100.0);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
            return true;
        } else {
            int64_t aff = lyn_db_exec(app->db, sql, NULL);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
            if (aff < 0) {
                LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", app->db->last_err[0] ? app->db->last_err : "SQL statement failed");
                lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
            }
            LynVal *out = lyn_obj();
            lyn_obj_set_str(out, "type", "statement");
            lyn_obj_set_int(out, "affected", aff);
            lyn_obj_set_double(out, "durationMs", (double)((int64_t)(ms * 100.0 + 0.5)) / 100.0);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
            return true;
        }
    }
    if (strcmp(act, "db") == 0 && app && app->db) {
        LynVal *q = lyn_obj_get(rc->req, "query");
        const char *tbl = lyn_obj_get_str(q, "table", "");
        LynVal *o = lyn_obj();
        lyn_obj_set_bool(o, "ok", true);
        lyn_obj_set(o, "tables", lyn_db_tables(app->db));
        if (is_valid_ident(tbl) && strcmp(tbl, "lyn_sessions") != 0) {
            lyn_obj_set(o, "columns", lyn_db_table_info(app->db, tbl));
            char sql[192]; snprintf(sql, sizeof(sql), "SELECT * FROM \"%.100s\" LIMIT 100", tbl);
            LynVal *rows = lyn_db_query(app->db, sql, NULL);
            lyn_db_drop_secrets(rows);
            lyn_obj_set(o, "rows", rows);
        }
        lyn_http_resp_set_json(resp, 200, o); lyn_free(o);
        return true;
    }

    /* 8. Migrations */
    if (strcmp(act, "migrations") == 0) {
        LynVal *out = lyn_obj();
        if (!app || !app->db) {
            lyn_obj_set_bool(out, "connected", false);
            lyn_obj_set(out, "migrations", lyn_arr());
        } else {
            char mdir[PATH_MAX];
            studio_migrations_dir(app, mdir, sizeof(mdir));
            lyn_obj_set_bool(out, "connected", true);
            lyn_obj_set_str(out, "directory", mdir);
            lyn_obj_set(out, "migrations", studio_migrations_list(app, mdir));
        }
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "migrations/run") == 0 || strcmp(act, "migrations/rollback") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        bool back = strcmp(act, "migrations/rollback") == 0;
        char mdir[PATH_MAX];
        studio_migrations_dir(app, mdir, sizeof(mdir));
        LynVal *done = app && app->db ? lyn_migrate_dir(app->db, mdir, back) : NULL;
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", done != NULL);
        if (!done) lyn_obj_set_str(out, "error", app && app->db ? app->db->last_err : "Database is not connected");
        lyn_obj_set(out, "applied", back || !done ? lyn_arr() : lyn_clone(done));
        lyn_obj_set(out, "rolledBack", back && done ? lyn_clone(done) : lyn_arr());
        lyn_free(done);
        lyn_obj_set(out, "migrations", studio_migrations_list(app, mdir));
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 9. Queue & Jobs */
    if (strcmp(act, "queue") == 0) {
        LynVal *raw_stats = app ? lyn_queue_stats(&app->queue) : lyn_obj();
        LynVal *raw_jobs  = app ? lyn_queue_list(&app->queue, 50) : lyn_arr();
        LynVal *stats = lyn_obj();
        lyn_obj_set_int(stats, "pending",  lyn_obj_get_int(raw_stats, "pending", 0));
        lyn_obj_set_int(stats, "delayed",  lyn_obj_get_int(raw_stats, "delayed", 0));
        lyn_obj_set_int(stats, "reserved", lyn_obj_get_int(raw_stats, "running", lyn_obj_get_int(raw_stats, "reserved", 0)));
        lyn_obj_set_int(stats, "failed",   lyn_obj_get_int(raw_stats, "failed", 0));
        lyn_obj_set(stats, "queues", lyn_obj());
        lyn_free(raw_stats);

        LynVal *jobs = lyn_arr();
        LynVal *failed = lyn_arr();
        LynVal *progress = lyn_arr();
        for (size_t i = 0; i < lyn_arr_len(raw_jobs); i++) {
            LynVal *j = lyn_arr_get(raw_jobs, i);
            const char *st = lyn_obj_get_str(j, "status", "pending");
            int64_t jid = lyn_obj_get_int(j, "id", 0);
            const char *jtype = lyn_obj_get_str(j, "job_type", lyn_obj_get_str(j, "name", "job"));

            LynVal *pr = lyn_obj();
            lyn_obj_set_int(pr, "jobId", jid);
            lyn_obj_set_str(pr, "queue", "default");
            lyn_obj_set_str(pr, "name", jtype);
            lyn_obj_set_str(pr, "status", st);
            lyn_obj_set_int(pr, "progress", lyn_obj_get_int(j, "progress", strcmp(st, "completed") == 0 ? 100 : 0));
            lyn_obj_set_str(pr, "message", lyn_obj_get_str(j, "message", lyn_obj_get_str(j, "progress_msg", "")));
            lyn_obj_set_str(pr, "error", lyn_obj_get_str(j, "error", lyn_obj_get_str(j, "last_error", "")));
            lyn_obj_set_int(pr, "updatedAt", lyn_obj_get_int(j, "updated_at", lyn_obj_get_int(j, "created_at", (int64_t)time(NULL))));
            lyn_arr_push(progress, pr);

            if (strcmp(st, "failed") == 0) {
                LynVal *fo = lyn_obj();
                lyn_obj_set_int(fo, "id", jid);
                lyn_obj_set_str(fo, "queue", "default");
                lyn_obj_set_str(fo, "name", jtype);
                lyn_obj_set_str(fo, "exception_class", "JobError");
                lyn_obj_set_str(fo, "error_message", lyn_obj_get_str(j, "error", lyn_obj_get_str(j, "last_error", "")));
                char *ps = lyn_json_stringify(lyn_obj_get(j, "payload"));
                lyn_obj_set_str(fo, "payload", ps ? ps : "{}");
                free(ps);
                lyn_arr_push(failed, fo);
            } else if (strcmp(st, "completed") != 0) {
                LynVal *jo = lyn_obj();
                lyn_obj_set_int(jo, "id", jid);
                lyn_obj_set_str(jo, "queue", "default");
                lyn_obj_set_str(jo, "name", jtype);
                lyn_obj_set(jo, "payload", lyn_obj_get(j, "payload") ? lyn_clone(lyn_obj_get(j, "payload")) : lyn_obj());
                lyn_obj_set_int(jo, "attempts", lyn_obj_get_int(j, "attempts", 0));
                lyn_obj_set_int(jo, "maxAttempts", lyn_obj_get_int(j, "max_attempts", 3));
                lyn_obj_set_int(jo, "priority", lyn_obj_get_int(j, "priority", 0));
                lyn_obj_set_int(jo, "availableAt", lyn_obj_get_int(j, "available_at", 0));
                if (strcmp(st, "running") == 0) lyn_obj_set_int(jo, "reservedAt", lyn_obj_get_int(j, "lease_until", 1));
                else lyn_obj_set(jo, "reservedAt", lyn_null());
                lyn_obj_set_str(jo, "lastError", lyn_obj_get_str(j, "error", ""));
                lyn_arr_push(jobs, jo);
            }
        }
        lyn_free(raw_jobs);

        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_bool(out, "connected", app && app->db != NULL);
        lyn_obj_set_bool(out, "initialized", true);
        lyn_obj_set(out, "stats", stats);
        lyn_obj_set(out, "jobs", jobs);
        lyn_obj_set(out, "failed", failed);
        lyn_obj_set(out, "progress", progress);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "queue/work") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        int processed = 0;
        for (int i = 0; i < 25; i++) {
            LynVal *job = lyn_queue_pop(&app->queue, LYN_QUEUE_LEASE);
            if (!job) break;
            char eb[256] = "";
            LynVal *res = lyn_run_job(rc, job, eb, sizeof(eb));
            int64_t jid = lyn_obj_get_int(job, "id", 0);
            const char *lease = lyn_obj_get_str(job, "lease", "");
            if (res) {
                lyn_queue_complete(&app->queue, jid, lease, res);
                lyn_free(res);
            } else {
                lyn_queue_fail(&app->queue, jid, lease, eb[0] ? eb : "Job handler failed");
            }
            lyn_free(job);
            processed++;
        }
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_int(out, "processed", processed);
        lyn_obj_set(out, "stats", lyn_queue_stats(&app->queue));
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "queue/retry") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        int64_t retried = 0;
        if (app && app->db) {
            if (lyn_obj_get_bool(body, "all", false)) {
                retried = lyn_db_exec(app->db, "UPDATE lyn_jobs SET status='pending', attempts=0, last_error='', available_at=0 WHERE status='failed'", NULL);
            } else {
                int64_t id = lyn_obj_get_int(body, "id", 0);
                if (id > 0) {
                    LynVal *a = lyn_arr(); lyn_arr_push(a, lyn_int(id));
                    retried = lyn_db_exec(app->db, "UPDATE lyn_jobs SET status='pending', attempts=0, last_error='', available_at=0 WHERE id=? AND status='failed'", a);
                    lyn_free(a);
                }
            }
        }
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_int(out, "retried", retried > 0 ? retried : 0);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "queue/forget") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        int64_t removed = 0;
        if (app && app->db) {
            if (lyn_obj_get_bool(body, "all", false)) {
                removed = lyn_db_exec(app->db, "DELETE FROM lyn_jobs WHERE status='failed'", NULL);
            } else {
                int64_t id = lyn_obj_get_int(body, "id", 0);
                if (id > 0) {
                    LynVal *a = lyn_arr(); lyn_arr_push(a, lyn_int(id));
                    removed = lyn_db_exec(app->db, "DELETE FROM lyn_jobs WHERE id=? AND status='failed'", a);
                    lyn_free(a);
                }
            }
        }
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_int(out, "removed", removed > 0 ? removed : 0);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 10. Profiler */
    if (strcmp(act, "profiler") == 0) {
        LynVal *entries = lyn_arr();
        if (app && app->profiler_reqs) {
            /* Newest first */
            size_t n = lyn_arr_len(app->profiler_reqs);
            for (size_t i = n; i > 0; i--) {
                lyn_arr_push(entries, lyn_clone(lyn_arr_get(app->profiler_reqs, i - 1)));
            }
        }
        LynVal *o = lyn_obj();
        lyn_obj_set_bool(o, "ok", true);
        lyn_obj_set(o, "entries", entries);
        lyn_obj_set(o, "requests", app && app->profiler_reqs ? lyn_clone(app->profiler_reqs) : lyn_arr());
        lyn_obj_set(o, "queries", (app && app->db && app->db->query_log) ? lyn_clone(app->db->query_log) : lyn_arr());
        lyn_http_resp_set_json(resp, 200, o); lyn_free(o);
        return true;
    }
    if (strcmp(act, "profiler/clear") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        lyn_free(app->profiler_reqs);
        app->profiler_reqs = lyn_arr();
        if (app->db && app->db->query_log) {
            lyn_free(app->db->query_log);
            app->db->query_log = lyn_arr();
        }
        LynVal *o = lyn_obj(); lyn_obj_set_bool(o, "ok", true);
        lyn_http_resp_set_json(resp, 200, o); lyn_free(o);
        return true;
    }

    /* 11. UI Kit, CRUD Generator & Bundle Export/Install */
    if (strcmp(act, "ui/catalog") == 0) {
        LynVal *raw = lyn_uikit_catalog();
        LynVal *catalog = lyn_arr();
        char cdir[PATH_MAX];
        snprintf(cdir, sizeof(cdir), "%s/ui/components", app && app->root_dir ? app->root_dir : ".");
        for (size_t i = 0; i < lyn_arr_len(raw); i++) {
            LynVal *it = lyn_arr_get(raw, i);
            const char *name = lyn_obj_get_str(it, "name", "");
            char fpath[PATH_MAX];
            snprintf(fpath, sizeof(fpath), "%s/%s" LYN_EXT, cdir, name);
            LynVal *c = lyn_obj();
            lyn_obj_set_str(c, "name", name);
            lyn_obj_set_str(c, "version", lyn_obj_get_str(it, "version", "1.0.0"));
            lyn_obj_set_str(c, "category", lyn_obj_get_str(it, "category", "General"));
            lyn_obj_set_str(c, "description", lyn_obj_get_str(it, "description", ""));
            LynVal *tags = lyn_obj_get(it, "tags") ? lyn_clone(lyn_obj_get(it, "tags")) : lyn_arr();
            lyn_obj_set(c, "tags", tags);
            lyn_obj_set_bool(c, "installed", access(fpath, F_OK) == 0);
            lyn_arr_push(catalog, c);
        }
        lyn_free(raw);

        LynVal *tables = lyn_arr();
        if (app && app->db) {
            LynVal *all_t = lyn_db_tables(app->db);
            for (size_t i = 0; i < lyn_arr_len(all_t); i++) {
                const char *t = lyn_as_str(lyn_arr_get(all_t, i), "");
                if (strncmp(t, "lyn_", 4) != 0 && strncmp(t, "_lyn_", 5) != 0)
                    lyn_arr_push(tables, lyn_str(t));
            }
            lyn_free(all_t);
        }
        LynVal *files = lyn_arr();
        if (app && app->root_dir) collect_source_files_rec(app->root_dir, app->root_dir, files);

        LynVal *out = lyn_obj();
        lyn_obj_set(out, "catalog", catalog);
        lyn_obj_set_str(out, "componentsDir", "ui/components");
        lyn_obj_set_str(out, "componentsNamespace", "ui/components");
        lyn_obj_set(out, "tables", tables);
        lyn_obj_set(out, "files", files);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "ui/add") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        const char *name = lyn_obj_get_str(body, "name", "");
        bool force = lyn_obj_get_bool(body, "force", false);
        if (!is_valid_ident(name)) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Valid component name is required");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        char *src = lyn_uikit_scaffold(name);
        if (!src) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Unknown UI Kit component");
            lyn_http_resp_set_json(resp, 404, e); lyn_free(e); return true;
        }
        char dir[PATH_MAX], dst[PATH_MAX], rel[256];
        snprintf(dir, sizeof(dir), "%s/ui/components", app->root_dir);
        lyn_mkdir_p(dir);
        snprintf(dst, sizeof(dst), "%s/%s" LYN_EXT, dir, name);
        snprintf(rel, sizeof(rel), "ui/components/%s" LYN_EXT, name);
        if (!force && access(dst, F_OK) == 0) {
            free(src);
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Component already exists (use Reinstall to overwrite)");
            lyn_http_resp_set_json(resp, 409, e); lyn_free(e); return true;
        }
        lyn_write_file_atomic(dst, src, strlen(src), 0644);
        free(src);
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_str(out, "path", rel);
        lyn_obj_set_str(out, "namespace", "ui/components");
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "ui/export") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        const char *rel = lyn_obj_get_str(body, "file", "");
        size_t rl = strlen(rel);
        if (rl <= LYN_EXT_LEN || strcmp(rel + rl - LYN_EXT_LEN, LYN_EXT) != 0 || strstr(rel, "..") || rel[0] == '/') {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Valid project " LYN_EXT " file is required");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        char full[PATH_MAX]; snprintf(full, sizeof(full), "%s/%s", app->root_dir, rel);
        size_t fl = 0; char *src = lyn_read_file_alloc(full, &fl);
        if (!src) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "File not found");
            lyn_http_resp_set_json(resp, 404, e); lyn_free(e); return true;
        }
        LynVal *bundle = lyn_obj();
        lyn_obj_set_str(bundle, "schema", "lyn-ui/v1");
        lyn_obj_set_str(bundle, "language", LYN_LANG);
        lyn_obj_set_str(bundle, "extension", LYN_EXT);
        lyn_obj_set_str(bundle, "name", lyn_obj_get_str(body, "name", rel));
        lyn_obj_set_str(bundle, "version", lyn_obj_get_str(body, "version", "1.0.0"));
        lyn_obj_set_str(bundle, "author", lyn_obj_get_str(body, "author", ""));
        lyn_obj_set_str(bundle, "description", lyn_obj_get_str(body, "description", ""));
        lyn_obj_set_str(bundle, "source", src);
        free(src);
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set(out, "bundle", bundle);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "ui/install") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        const char *bjson = lyn_obj_get_str(body, "bundle", "");
        bool force = lyn_obj_get_bool(body, "force", false);
        char perr[128] = "";
        LynVal *b = lyn_json_parse(bjson, perr, sizeof(perr));
        if (!b || b->type != LYN_OBJ) {
            lyn_free(b);
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Invalid lyn-ui/v1 JSON bundle");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        const char *name = lyn_obj_get_str(b, "name", "");
        const char *src  = lyn_obj_get_str(b, "source", "");
        if (!is_valid_ident(name) || !*src) {
            lyn_free(b);
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Bundle requires valid identifier 'name' and 'source'");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        char dir[PATH_MAX], dst[PATH_MAX], rel[256];
        snprintf(dir, sizeof(dir), "%s/ui/components", app->root_dir);
        lyn_mkdir_p(dir);
        snprintf(dst, sizeof(dst), "%s/%s" LYN_EXT, dir, name);
        snprintf(rel, sizeof(rel), "ui/components/%s" LYN_EXT, name);
        if (!force && access(dst, F_OK) == 0) {
            lyn_free(b);
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Component already exists");
            lyn_http_resp_set_json(resp, 409, e); lyn_free(e); return true;
        }
        lyn_write_file_atomic(dst, src, strlen(src), 0644);
        lyn_free(b);
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_str(out, "path", rel);
        lyn_obj_set_str(out, "namespace", "ui/components");
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }
    if (strcmp(act, "ui/crud") == 0) {
        if (!studio_require_mutation(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        const char *model = lyn_obj_get_str(body, "model", "");
        bool force = lyn_obj_get_bool(body, "force", false);
        bool auth  = lyn_obj_get_bool(body, "auth", false);
        if (!is_valid_ident(model)) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Valid model or table identifier is required");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        char comp[128]; snprintf(comp, sizeof(comp), "%sPage", model);
        comp[0] = (char)toupper((unsigned char)comp[0]);
        char low[128]; size_t i = 0;
        for (; model[i] && i + 1 < sizeof(low); i++) low[i] = (char)tolower((unsigned char)model[i]);
        low[i] = '\0';
        char dst[PATH_MAX], rel[256], route[160];
        snprintf(dst, sizeof(dst), "%s/ui/pages/%s_table" LYN_EXT, app->root_dir, low);
        snprintf(rel, sizeof(rel), "ui/pages/%s_table" LYN_EXT, low);
        snprintf(route, sizeof(route), "/%s-table", low);
        if (!force && access(dst, F_OK) == 0) {
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "The page is already there (tick \"Overwrite if exists\")");
            lyn_http_resp_set_json(resp, 409, e); lyn_free(e); return true;
        }
        LynVal *info = app->db ? lyn_db_table_info(app->db, model) : NULL;
        if (!lyn_arr_len(info)) {
            lyn_free(info);
            LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "The database has no such table");
            lyn_http_resp_set_json(resp, 404, e); lyn_free(e); return true;
        }
        LynBuf code, head, cells, cols;
        lynbuf_init(&code); lynbuf_init(&head); lynbuf_init(&cells); lynbuf_init(&cols);
        for (size_t k = 0; k < lyn_arr_len(info); k++) {
            const char *col = lyn_obj_get_str(lyn_arr_get(info, k), "name", "");
            if (lyn_db_is_secret_column(col) || !is_valid_ident(col)) continue;
            lynbuf_appendf(&head, "<th>%s</th>", col);
            lynbuf_appendf(&cells, "<td>{row.str(\"%s\")}</td>", col);
            lynbuf_appendf(&cols, "%s%s", cols.len ? ", " : "", col);
        }
        lyn_free(info);
        lynbuf_appendf(&code,
            "#include <lyn/lyn.hpp>\n\n"
            "%s"
            "// @Route(\"%s\")\n"
            "lyn::Node %s() {\n"
            "    lyn::Page::title(\"%s\");\n"
            "    const lyn::Json rows = lyn::Db::query(\"SELECT %s FROM %s ORDER BY 1 LIMIT 100\");\n"
            "    return (\n"
            "        <main class=\"wrap\">\n"
            "            <h1>%s</h1>\n"
            "            <table>\n"
            "                <thead><tr>%s</tr></thead>\n"
            "                <tbody>{rows.map([&](const lyn::Json& row) { return <tr>%s</tr>; })}</tbody>\n"
            "            </table>\n"
            "        </main>\n"
            "    );\n"
            "}\n",
            auth ? "// @Auth\n" : "", route, comp, model, cols.data ? cols.data : "", model, model, head.data ? head.data : "", cells.data ? cells.data : "");
        lynbuf_free(&head); lynbuf_free(&cells); lynbuf_free(&cols);
        lyn_write_file_atomic(dst, code.data, code.len, 0644);
        lynbuf_free(&code);
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_str(out, "path", rel);
        lyn_obj_set_str(out, "component", comp);
        lyn_obj_set_str(out, "table", model);
        lyn_obj_set_str(out, "route", route);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 12. Diagnostics (`check`) */
    if (strcmp(act, "diagnostics") == 0) {
        LynVal *files = lyn_arr();
        if (app && app->root_dir) collect_source_files_rec(app->root_dir, app->root_dir, files);
        LynVal *problems = lyn_arr();
        for (size_t i = 0; i < lyn_arr_len(files); i++) {
            const char *rel = lyn_as_str(lyn_arr_get(files, i), "");
            char full[PATH_MAX]; snprintf(full, sizeof(full), "%s/%s", app->root_dir, rel);
            LynCompileResult *cr = lyn_compile_file(full);
            if (cr && cr->errors) {
                for (size_t k = 0; k < lyn_arr_len(cr->errors); k++) {
                    LynVal *er = lyn_arr_get(cr->errors, k);
                    LynVal *p = lyn_obj();
                    lyn_obj_set_str(p, "file", rel);
                    lyn_obj_set_int(p, "line", lyn_obj_get_int(er, "line", 0));
                    lyn_obj_set_int(p, "column", lyn_obj_get_int(er, "col", 0));
                    lyn_obj_set_str(p, "message", lyn_obj_get_str(er, "message", "Compile error"));
                    lyn_arr_push(problems, p);
                }
            }
            lyn_compile_free(cr);
        }
        LynVal *out = lyn_obj();
        lyn_obj_set_int(out, "files", (int64_t)lyn_arr_len(files));
        lyn_obj_set(out, "problems", problems);
        lyn_free(files);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    LynVal *e = lyn_obj(); lyn_obj_set_str(e, "error", "Unknown studio endpoint");
    lyn_http_resp_set_json(resp, 404, e); lyn_free(e);
    return true;
}
