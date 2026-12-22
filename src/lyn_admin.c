#define _POSIX_C_SOURCE 200809L
#include "lyn_http.h"
#include "lyn_core.h"
#include "lyn_crypto.h"
#include "lyn_runtime_files.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* =========================================================================
 * Security, Headers & Template Replacement Helpers
 * ========================================================================= */

static void admin_sec_headers(LynHttpResponse *resp) {
    lyn_obj_set_str(resp->headers, "Cache-Control", "no-store");
    lyn_obj_set_str(resp->headers, "X-Content-Type-Options", "nosniff");
    lyn_obj_set_str(resp->headers, "X-Frame-Options", "DENY");
    lyn_obj_set_str(resp->headers, "Content-Security-Policy", "frame-ancestors 'none'");
    lyn_obj_set_str(resp->headers, "Cross-Origin-Resource-Policy", "same-origin");
    lyn_obj_set_str(resp->headers, "Referrer-Policy", "no-referrer");
}

static bool is_admin_role(const char *role) {
    return role && (strcmp(role, "admin") == 0 || strcmp(role, "superadmin") == 0);
}

static bool is_admin_user(LynApp *app, const LynVal *user) {
    if (!user) return false;
    if (is_admin_role(lyn_obj_get_str(user, "role", ""))) return true;
    char *id = lyn_to_cstr_alloc(lyn_obj_get(user, "id"));
    bool ok = *id && app->perms && lyn_perms_can(app->perms, id, "admin.access");
    free(id);
    return ok;
}

/* Signed in with LYN_ADMIN_PASSWORD. The session remembers which password it was: another one ends it. */
static void env_password_mark(LynApp *app, char out[65]) {
    const char *pw = lyn_env_get(&app->env, "LYN_ADMIN_PASSWORD", "");
    out[0] = '\0';
    if (*pw) lyn_sha256_hex((const uint8_t *)pw, strlen(pw), out);
}
static bool is_env_admin(LynApp *app, LynReqCtx *rc) {
    char now[65];
    env_password_mark(app, now);
    return *now && strcmp(lyn_as_str(lyn_session_get(&rc->session, "_lyn_admin_env"), ""), now) == 0;
}

/* The console is for administrators: the role admin or superadmin or the permission admin.access, the account of
 * LYN_ADMIN_PASSWORD, or a caller that knows LYN_ADMIN_TOKEN. While developing it is open to a browser on this
 * computer (lyn_http_dev_allowed: local address, local Host, not from another site, not for a visitor of a proxy or tunnel). */
static bool admin_authorized(LynApp *app, LynReqCtx *rc) {
    if (!app) return false;
    if (is_admin_user(app, rc->user) || is_env_admin(app, rc)) return true;
    const char *tok = lyn_env_get(&app->env, "LYN_ADMIN_TOKEN", "");
    const char *got = lyn_http_header(lyn_obj_get(rc->req, "headers"), "X-Lyn-Admin-Token");
    if (got && strlen(tok) >= 32 && lyn_ct_equal(got, strlen(got), tok, strlen(tok))) return true;
    return lyn_http_dev_allowed(app, rc->req, NULL);
}

static bool require_admin_hdr(LynReqCtx *rc, LynHttpResponse *resp) {
    const char *xh = lyn_http_header(lyn_obj_get(rc->req, "headers"), "X-Lyn-Admin");
    if (!xh || strcmp(xh, "1") != 0) {
        LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
        lyn_obj_set_str(e, "error", "Missing X-Lyn-Admin: 1 header");
        lyn_http_resp_set_json(resp, 403, e); lyn_free(e);
        return false;
    }
    if (lyn_http_is_cross_site(rc->req)) {
        LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
        lyn_obj_set_str(e, "error", "Cross-site requests to Lyn Admin are not allowed");
        lyn_http_resp_set_json(resp, 403, e); lyn_free(e);
        return false;
    }
    return true;
}

static char *str_replace_all(const char *src, const char *needle, const char *repl) {
    if (!src) return lyn_strdup("");
    size_t nlen = strlen(needle);
    if (nlen == 0) return lyn_strdup(src);
    size_t rlen = strlen(repl);
    LynBuf b; lynbuf_init(&b);
    const char *p = src;
    while (*p) {
        const char *hit = strstr(p, needle);
        if (!hit) { lynbuf_puts(&b, p); break; }
        lynbuf_append(&b, p, (size_t)(hit - p));
        lynbuf_append(&b, repl, rlen);
        p = hit + nlen;
    }
    return lynbuf_steal(&b);
}

static void slugify_into(const char *in, char *out, size_t cap) {
    size_t w = 0;
    bool prev_dash = true;
    for (const char *p = in ? in : ""; *p && w + 1 < cap; p++) {
        if (isalnum((unsigned char)*p)) {
            out[w++] = (char)tolower((unsigned char)*p);
            prev_dash = false;
        } else if (!prev_dash) {
            out[w++] = '-';
            prev_dash = true;
        }
    }
    while (w > 0 && out[w - 1] == '-') w--;
    if (w == 0) { snprintf(out, cap, "general"); return; }
    out[w] = '\0';
}

static void humanize_into(const char *in, char *out, size_t cap) {
    size_t w = 0;
    bool next_up = true;
    for (const char *p = in ? in : ""; *p && w + 1 < cap; p++) {
        if (*p == '_' || *p == '-' || *p == '.') {
            if (w > 0 && out[w - 1] != ' ') out[w++] = ' ';
            next_up = true;
        } else {
            out[w++] = next_up ? (char)toupper((unsigned char)*p) : *p;
            next_up = false;
        }
    }
    out[w] = '\0';
}

static LynVal *list_db_users(LynApp *app) {
    LynVal *out = lyn_arr();
    LynDb *db = app ? app->db : NULL;
    char tbl[97];
    if (!lyn_app_accounts_table(app, tbl)) return out;
    char sql[192]; snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\" ORDER BY id ASC LIMIT 200", tbl);
    LynVal *rows = lyn_db_query(db, sql, NULL);
    if (!rows) return out;
    lyn_db_drop_secrets(rows);
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        LynVal *r = lyn_arr_get(rows, i);
        char *id_s = lyn_to_cstr_alloc(lyn_obj_get(r, "id"));
        const char *email = lyn_obj_get_str(r, "email", "");
        const char *name  = lyn_obj_get_str(r, "name", lyn_obj_get_str(r, "full_name", *email ? email : id_s));
        const char *role  = lyn_obj_get_str(r, "role", "");
        LynVal *u = lyn_obj();
        lyn_obj_set_str(u, "id", id_s);
        lyn_obj_set_str(u, "name", name);
        lyn_obj_set_str(u, "email", email);
        lyn_obj_set_str(u, "role", role);
        lyn_arr_push(out, u);
        free(id_s);
    }
    lyn_free(rows);
    return out;
}

/* =========================================================================
 * User groups: roles for several accounts at once
 * ========================================================================= */

static LynVal *rbac_list_roles(LynApp *app) {
    LynVal *out = lyn_arr();
    if (!app || !app->db) return out;
    LynVal *rows = lyn_db_query(app->db, "SELECT rowid AS id, name, description FROM lyn_roles ORDER BY rowid ASC", NULL);
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        LynVal *r = lyn_arr_get(rows, i);
        int64_t rid = lyn_obj_get_int(r, "id", (int64_t)(i + 1));
        const char *rname = lyn_obj_get_str(r, "name", "");
        const char *rdesc = lyn_obj_get_str(r, "description", "");

        LynVal *pa = lyn_arr(); lyn_arr_push(pa, lyn_str(rname));
        LynVal *prows = lyn_db_query(app->db, "SELECT permission_name FROM lyn_role_permissions WHERE role_name=? AND effect='allow' ORDER BY permission_name", pa);
        LynVal *perms = lyn_arr();
        for (size_t j = 0; j < lyn_arr_len(prows); j++)
            lyn_arr_push(perms, lyn_str(lyn_obj_get_str(lyn_arr_get(prows, j), "permission_name", "")));
        lyn_free(prows);

        LynVal *gcnt_row = lyn_db_query_one(app->db, "SELECT COUNT(*) AS n FROM lyn_rbac_group_roles WHERE role_name=?", pa);
        int64_t gcnt = gcnt_row ? lyn_obj_get_int(gcnt_row, "n", 0) : 0;
        lyn_free(gcnt_row);
        lyn_free(pa);

        char label[128]; humanize_into(rname, label, sizeof(label));
        LynVal *ro = lyn_obj();
        lyn_obj_set_int(ro, "id", rid);
        lyn_obj_set_str(ro, "name", label[0] ? label : rname);
        lyn_obj_set_str(ro, "slug", rname);
        lyn_obj_set_str(ro, "description", rdesc);
        lyn_obj_set_int(ro, "permissionCount", (int64_t)lyn_arr_len(perms));
        lyn_obj_set_int(ro, "groupCount", gcnt);
        lyn_obj_set(ro, "permissions", perms);
        lyn_arr_push(out, ro);
    }
    lyn_free(rows);
    return out;
}

static bool rbac_role_exists(LynApp *app, const char *name) {
    LynVal *a = lyn_arr(); lyn_arr_push(a, lyn_str(name));
    LynVal *row = lyn_db_query_one(app->db, "SELECT name FROM lyn_roles WHERE name=?", a);
    bool there = row != NULL;
    lyn_free(row); lyn_free(a);
    return there;
}

static LynVal *rbac_list_groups(LynApp *app, const LynVal *roles_list) {
    LynVal *out = lyn_arr();
    if (!app || !app->db) return out;
    LynVal *grows = lyn_db_query(app->db, "SELECT id, name, slug, description FROM lyn_rbac_groups ORDER BY id ASC", NULL);
    for (size_t i = 0; i < lyn_arr_len(grows); i++) {
        LynVal *g = lyn_arr_get(grows, i);
        int64_t gid = lyn_obj_get_int(g, "id", 0);
        LynVal *ga = lyn_arr(); lyn_arr_push(ga, lyn_int(gid));

        LynVal *gr = lyn_db_query(app->db, "SELECT role_name FROM lyn_rbac_group_roles WHERE group_id=?", ga);
        LynVal *role_ids = lyn_arr();
        LynVal *role_objs = lyn_arr();
        LynVal *eff_perms = lyn_arr();
        for (size_t j = 0; j < lyn_arr_len(gr); j++) {
            const char *rn = lyn_obj_get_str(lyn_arr_get(gr, j), "role_name", "");
            for (size_t ri = 0; ri < lyn_arr_len(roles_list); ri++) {
                LynVal *r = lyn_arr_get(roles_list, ri);
                if (strcmp(lyn_obj_get_str(r, "slug", ""), rn) == 0) {
                    lyn_arr_push(role_ids, lyn_int(lyn_obj_get_int(r, "id", 0)));
                    LynVal *rs = lyn_obj();
                    lyn_obj_set_int(rs, "id", lyn_obj_get_int(r, "id", 0));
                    lyn_obj_set_str(rs, "name", lyn_obj_get_str(r, "name", rn));
                    lyn_obj_set_str(rs, "slug", rn);
                    lyn_arr_push(role_objs, rs);
                    LynVal *rp = lyn_obj_get(r, "permissions");
                    for (size_t pi = 0; pi < lyn_arr_len(rp); pi++) {
                        const char *pk = lyn_as_str(lyn_arr_get(rp, pi), "");
                        bool dup = false;
                        for (size_t e = 0; e < lyn_arr_len(eff_perms); e++)
                            if (strcmp(lyn_as_str(lyn_arr_get(eff_perms, e), ""), pk) == 0) { dup = true; break; }
                        if (!dup) lyn_arr_push(eff_perms, lyn_str(pk));
                    }
                    break;
                }
            }
        }
        lyn_free(gr);

        LynVal *gm = lyn_db_query(app->db, "SELECT user_id FROM lyn_rbac_group_members WHERE group_id=?", ga);
        LynVal *member_ids = lyn_arr();
        for (size_t j = 0; j < lyn_arr_len(gm); j++)
            lyn_arr_push(member_ids, lyn_str(lyn_obj_get_str(lyn_arr_get(gm, j), "user_id", "")));
        lyn_free(gm);
        lyn_free(ga);

        LynVal *go = lyn_obj();
        lyn_obj_set_int(go, "id", gid);
        lyn_obj_set_str(go, "name", lyn_obj_get_str(g, "name", ""));
        lyn_obj_set_str(go, "slug", lyn_obj_get_str(g, "slug", ""));
        lyn_obj_set_str(go, "description", lyn_obj_get_str(g, "description", ""));
        lyn_obj_set(go, "roleIds", role_ids);
        lyn_obj_set(go, "roles", role_objs);
        lyn_obj_set(go, "memberIds", member_ids);
        lyn_obj_set_int(go, "memberCount", (int64_t)lyn_arr_len(member_ids));
        lyn_obj_set(go, "effectivePermissions", eff_perms);
        lyn_arr_push(out, go);
    }
    lyn_free(grows);
    return out;
}

static LynVal *rbac_list_permissions(LynApp *app) {
    LynVal *out = lyn_arr();
    if (!app || !app->db) return out;
    LynVal *rows = lyn_db_query(app->db, "SELECT name, group_name, description FROM lyn_permissions ORDER BY group_name, name", NULL);
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        LynVal *r = lyn_arr_get(rows, i);
        const char *key = lyn_obj_get_str(r, "name", "");
        if (!*key || strcmp(key, "*") == 0) continue;
        const char *cat = lyn_obj_get_str(r, "group_name", "General");
        const char *desc = lyn_obj_get_str(r, "description", "");
        char lbl[128]; humanize_into(key, lbl, sizeof(lbl));
        LynVal *po = lyn_obj();
        lyn_obj_set_str(po, "key", key);
        lyn_obj_set_str(po, "label", *desc ? desc : lbl);
        lyn_obj_set_str(po, "category", *cat ? cat : "General");
        lyn_obj_set_str(po, "description", desc);
        lyn_obj_set_bool(po, "isCustom", true);
        LynVal *srcs = lyn_arr();
        LynVal *so = lyn_obj();
        lyn_obj_set_str(so, "kind", "component_attr");
        lyn_obj_set_str(so, "tag", "RBAC");
        lyn_arr_push(srcs, so);
        lyn_obj_set(po, "sources", srcs);
        lyn_arr_push(out, po);
    }
    lyn_free(rows);
    return out;
}

/* =========================================================================
 * Admin Discovery
 * ========================================================================= */

static const char *default_submit_label(const char *type) {
    if (!type) return "Execute";
    if (strcmp(type, "table") == 0 || strcmp(type, "log") == 0) return "Load";
    if (strcmp(type, "stats") == 0 || strcmp(type, "chart") == 0 || strcmp(type, "detail") == 0) return "Fetch";
    if (strcmp(type, "form") == 0) return "Submit";
    if (strcmp(type, "action") == 0) return "Run Action";
    if (strcmp(type, "import") == 0) return "Import CSV";
    return "Execute";
}

static bool default_auto_load(const char *type) {
    if (!type) return false;
    return strcmp(type, "table") == 0 || strcmp(type, "stats") == 0 ||
           strcmp(type, "log") == 0 || strcmp(type, "detail") == 0 ||
           strcmp(type, "chart") == 0;
}

static LynVal *extract_placeholders(const char *path) {
    LynVal *arr = lyn_arr();
    if (!path) return arr;
    const char *p = path;
    while ((p = strchr(p, '{')) != NULL) {
        const char *end = strchr(p + 1, '}');
        if (!end) break;
        lyn_arr_push(arr, lyn_strn(p + 1, (size_t)(end - p - 1)));
        p = end + 1;
    }
    return arr;
}

static LynVal *build_admin_params(const LynVal *raw_params, const char *method, const LynVal *placeholders) {
    LynVal *out = lyn_arr();
    for (size_t i = 0; raw_params && i < lyn_arr_len(raw_params); i++) {
        LynVal *p = lyn_arr_get(raw_params, i);
        const char *name = lyn_obj_get_str(p, "name", "");
        const char *ct   = lyn_obj_get_str(p, "type", "string");
        if (!*name) continue;
        const char *input = "text";
        if (strstr(ct, "int") || strstr(ct, "double") || strstr(ct, "float")) input = "number";
        else if (strstr(ct, "bool")) input = "checkbox";
        else if (strcmp(ct, "any") == 0) { input = "json"; ct = "array"; } /* a LynVal: the page reads JSON, or the rows of a CSV file */
        const char *src = "arg";
        if (method) {
            bool in_ph = false;
            for (size_t k = 0; k < lyn_arr_len(placeholders); k++)
                if (strcmp(lyn_as_str(lyn_arr_get(placeholders, k), ""), name) == 0) in_ph = true;
            if (in_ph) src = "path";
            else if (strcmp(method, "GET") == 0 || strcmp(method, "DELETE") == 0) src = "query";
            else src = "body";
        }
        char lbl[128]; humanize_into(name, lbl, sizeof(lbl));
        LynVal *po = lyn_obj();
        lyn_obj_set_str(po, "name", name);
        lyn_obj_set_str(po, "label", lbl);
        lyn_obj_set_str(po, "phpType", ct);
        lyn_obj_set_str(po, "input", input);
        lyn_obj_set_str(po, "source", src);
        lyn_obj_set_bool(po, "required", !lyn_obj_get_bool(p, "optional", false));
        lyn_obj_set_bool(po, "nullable", false);
        lyn_obj_set(po, "default", lyn_null());
        lyn_obj_set_str(po, "placeholder", "");
        lyn_obj_set_str(po, "help", "");
        lyn_obj_set(po, "options", lyn_arr());
        lyn_obj_set(po, "min", lyn_null());
        lyn_obj_set(po, "max", lyn_null());
        lyn_obj_set(po, "step", lyn_null());
        lyn_obj_set_int(po, "rows", 3);
        lyn_arr_push(out, po);
    }
    return out;
}

static LynVal *build_admin_schema(LynApp *app, LynReqCtx *rc) {
    char cver[80]; lyn_version_str(cver, sizeof(cver));
    const char *app_name = (app && app->config) ? lyn_obj_get_str(app->config, "name", "") : "";
    char title_buf[160];
    if (*app_name) snprintf(title_buf, sizeof(title_buf), "%s — Lyn Admin Console", app_name);
    else snprintf(title_buf, sizeof(title_buf), "Lyn Admin Console");

    LynVal *items = lyn_arr();
    LynVal *seen_fns = lyn_obj();
    LynVal *by_type = lyn_obj();
    int64_t ep_cnt = 0, rpc_cnt = 0, admin_rpc_cnt = 0;

    /* 1. Explicit @Admin items */
    for (size_t i = 0; app && app->admin_items && i < lyn_arr_len(app->admin_items); i++) {
        LynVal *src = lyn_arr_get(app->admin_items, i);
        const char *fn    = lyn_obj_get_str(src, "fn", lyn_obj_get_str(src, "name", ""));
        const char *group = lyn_obj_get_str(src, "group", "General");
        const char *type  = lyn_obj_get_str(src, "type", lyn_obj_get_str(src, "renderer", "table"));
        const char *title = lyn_obj_get_str(src, "title", lyn_obj_get_str(src, "label", fn));
        const char *desc  = lyn_obj_get_str(src, "description", "");
        const char *kind  = lyn_obj_get_str(src, "kind", lyn_obj_has(src, "path") ? "endpoint" : "admin_rpc");
        const char *meth  = lyn_obj_get_str(src, "method", "POST");
        const char *epath = lyn_obj_has(src, "path") ? lyn_obj_get_str(src, "path", NULL) : NULL;
        int64_t order     = lyn_obj_get_int(src, "order", 100);

        lyn_obj_set_bool(seen_fns, fn, true);
        char gslug[128], item_id[256];
        slugify_into(group, gslug, sizeof(gslug));
        if (strcmp(kind, "endpoint") == 0 && epath)
            snprintf(item_id, sizeof(item_id), "endpoint:%s:%s", meth, epath);
        else
            snprintf(item_id, sizeof(item_id), "%s:%s", kind, fn);

        LynVal *ph = extract_placeholders(epath);
        LynVal *params = build_admin_params(lyn_obj_get(src, "params"), epath ? meth : NULL, ph);
        bool has_req = false;
        for (size_t k = 0; k < lyn_arr_len(params); k++)
            if (lyn_obj_get_bool(lyn_arr_get(params, k), "required", false)) has_req = true;

        LynVal *it = lyn_obj();
        lyn_obj_set_str(it, "id", item_id);
        lyn_obj_set_str(it, "kind", kind);
        lyn_obj_set_str(it, "group", group);
        lyn_obj_set_str(it, "groupSlug", gslug);
        lyn_obj_set_int(it, "groupOrder", lyn_obj_get_int(src, "groupOrder", order));
        lyn_obj_set_str(it, "type", type);
        lyn_obj_set_str(it, "title", title);
        lyn_obj_set_str(it, "label", title);
        lyn_obj_set_str(it, "description", desc);
        lyn_obj_set_str(it, "icon", lyn_obj_get_str(src, "icon", ""));
        lyn_obj_set_int(it, "order", order);
        const LynVal *perm = lyn_obj_get(lyn_obj_get(lyn_obj_get(src, "annotations"), "Permission"), "_args");
        lyn_obj_set(it, "ability", lyn_arr_len(perm) ? lyn_clone(lyn_arr_get(perm, 0)) : lyn_null());
        lyn_obj_set_str(it, "method", meth);
        if (epath) lyn_obj_set_str(it, "path", epath);
        else lyn_obj_set(it, "path", lyn_null());
        lyn_obj_set_str(it, "fn", fn);
        lyn_obj_set_str(it, "name", fn);
        lyn_obj_set(it, "placeholders", ph);
        lyn_obj_set_bool(it, "hasUpload", false);
        lyn_obj_set(it, "params", params);
        lyn_obj_set(it, "columns", lyn_arr());
        lyn_obj_set(it, "attributes", lyn_arr());
        lyn_obj_set_str(it, "source", lyn_obj_get_str(src, "file", ""));
        if (lyn_obj_has(src, "confirm")) lyn_obj_set_str(it, "confirm", lyn_obj_get_str(src, "confirm", ""));
        else lyn_obj_set(it, "confirm", lyn_null());
        lyn_obj_set_bool(it, "danger", lyn_obj_get_bool(src, "danger", false));
        lyn_obj_set_bool(it, "autoLoad", default_auto_load(type) && !has_req);
        const char *sl = lyn_obj_get_str(src, "submitLabel", "");
        lyn_obj_set_str(it, "submitLabel", *sl ? sl : default_submit_label(type));
        lyn_obj_set_str(it, "discovery", "attribute");
        lyn_arr_push(items, it);

        if (strcmp(kind, "endpoint") == 0) ep_cnt++;
        else if (strcmp(kind, "rpc") == 0) rpc_cnt++;
        else admin_rpc_cnt++;
        lyn_obj_set_int(by_type, type, lyn_obj_get_int(by_type, type, 0) + 1);
    }

    /* 2. Auto-discover convention endpoints under /api/admin/ not already annotated @Admin */
    for (size_t i = 0; app && app->endpoints && i < lyn_arr_len(app->endpoints); i++) {
        LynVal *ep = lyn_arr_get(app->endpoints, i);
        const char *fn = lyn_obj_get_str(ep, "fn", "");
        const char *epath = lyn_obj_get_str(ep, "path", "");
        if (lyn_obj_has(seen_fns, fn)) continue;
        if (strncmp(epath, "/api/admin/", 11) != 0 && strncmp(epath, "/admin/", 7) != 0) continue;
        lyn_obj_set_bool(seen_fns, fn, true);
        const char *meth = lyn_obj_get_str(ep, "method", "GET");
        const char *type = strcmp(meth, "GET") == 0 ? "table" : "action";
        char title[128], item_id[256];
        humanize_into(fn, title, sizeof(title));
        snprintf(item_id, sizeof(item_id), "endpoint:%s:%s", meth, epath);

        LynVal *ph = extract_placeholders(epath);
        LynVal *params = build_admin_params(lyn_obj_get(ep, "params"), meth, ph);
        LynVal *it = lyn_obj();
        lyn_obj_set_str(it, "id", item_id);
        lyn_obj_set_str(it, "kind", "endpoint");
        lyn_obj_set_str(it, "group", "Admin");
        lyn_obj_set_str(it, "groupSlug", "admin");
        lyn_obj_set_int(it, "groupOrder", 90);
        lyn_obj_set_str(it, "type", type);
        lyn_obj_set_str(it, "title", title);
        lyn_obj_set_str(it, "label", title);
        lyn_obj_set_str(it, "description", "");
        lyn_obj_set_str(it, "icon", "");
        lyn_obj_set_int(it, "order", 100);
        lyn_obj_set(it, "ability", lyn_null());
        lyn_obj_set_str(it, "method", meth);
        lyn_obj_set_str(it, "path", epath);
        lyn_obj_set_str(it, "fn", fn);
        lyn_obj_set_str(it, "name", fn);
        lyn_obj_set(it, "placeholders", ph);
        lyn_obj_set_bool(it, "hasUpload", false);
        lyn_obj_set(it, "params", params);
        lyn_obj_set(it, "columns", lyn_arr());
        lyn_obj_set(it, "attributes", lyn_arr());
        lyn_obj_set_str(it, "source", lyn_obj_get_str(ep, "file", ""));
        lyn_obj_set(it, "confirm", lyn_null());
        lyn_obj_set_bool(it, "danger", strcmp(meth, "DELETE") == 0);
        lyn_obj_set_bool(it, "autoLoad", strcmp(type, "table") == 0 && lyn_arr_len(params) == 0);
        lyn_obj_set_str(it, "submitLabel", default_submit_label(type));
        lyn_obj_set_str(it, "discovery", "convention");
        lyn_arr_push(items, it);
        ep_cnt++;
        lyn_obj_set_int(by_type, type, lyn_obj_get_int(by_type, type, 0) + 1);
    }
    lyn_free(seen_fns);

    /* 3. Aggregate groups */
    LynVal *groups = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(items); i++) {
        LynVal *it = lyn_arr_get(items, i);
        const char *gname = lyn_obj_get_str(it, "group", "General");
        const char *gslug = lyn_obj_get_str(it, "groupSlug", "general");
        const char *type  = lyn_obj_get_str(it, "type", "table");
        LynVal *found = NULL;
        for (size_t k = 0; k < lyn_arr_len(groups); k++) {
            LynVal *g = lyn_arr_get(groups, k);
            if (strcmp(lyn_obj_get_str(g, "slug", ""), gslug) == 0) { found = g; break; }
        }
        if (!found) {
            found = lyn_obj();
            lyn_obj_set_str(found, "name", gname);
            lyn_obj_set_str(found, "slug", gslug);
            lyn_obj_set_str(found, "icon", "");
            lyn_obj_set_int(found, "order", lyn_obj_get_int(it, "groupOrder", 100));
            lyn_obj_set_str(found, "description", "");
            lyn_obj_set_int(found, "count", 0);
            lyn_obj_set(found, "types", lyn_obj());
            lyn_arr_push(groups, found);
        }
        lyn_obj_set_int(found, "count", lyn_obj_get_int(found, "count", 0) + 1);
        LynVal *gt = lyn_obj_get(found, "types");
        lyn_obj_set_int(gt, type, lyn_obj_get_int(gt, type, 0) + 1);
    }

    /* 4. RBAC summary counts */
    int64_t perm_cnt = 0, role_cnt = 0, grp_cnt = 0;
    if (app && app->db) {
        LynVal *r1 = lyn_db_query_one(app->db, "SELECT COUNT(*) AS n FROM lyn_permissions WHERE name != '*'", NULL);
        LynVal *r2 = lyn_db_query_one(app->db, "SELECT COUNT(*) AS n FROM lyn_roles", NULL);
        LynVal *r3 = lyn_db_query_one(app->db, "SELECT COUNT(*) AS n FROM lyn_rbac_groups", NULL);
        if (r1) perm_cnt = lyn_obj_get_int(r1, "n", 0);
        if (r2) role_cnt = lyn_obj_get_int(r2, "n", 0);
        if (r3) grp_cnt  = lyn_obj_get_int(r3, "n", 0);
        lyn_free(r1); lyn_free(r2); lyn_free(r3);
    }
    LynVal *rbac_sum = lyn_obj();
    lyn_obj_set_int(rbac_sum, "permissions", perm_cnt);
    lyn_obj_set_int(rbac_sum, "roles", role_cnt);
    lyn_obj_set_int(rbac_sum, "groups", grp_cnt);

    LynVal *counts = lyn_obj();
    lyn_obj_set_int(counts, "total", (int64_t)lyn_arr_len(items));
    lyn_obj_set_int(counts, "groups", (int64_t)lyn_arr_len(groups));
    lyn_obj_set_int(counts, "endpoints", ep_cnt);
    lyn_obj_set_int(counts, "rpcs", rpc_cnt);
    lyn_obj_set_int(counts, "adminRpcs", admin_rpc_cnt);
    lyn_obj_set(counts, "byType", by_type);

    LynVal *active_u = rc->user;
    LynVal *env_u = NULL;
    if (!active_u && is_env_admin(app, rc)) {
        active_u = env_u = lyn_obj();
        lyn_obj_set_str(env_u, "id", "env-admin");
        lyn_obj_set_str(env_u, "name", lyn_env_get(&app->env, "LYN_ADMIN_EMAIL", lyn_env_get(&app->env, "LYN_ADMIN_USER", "admin")));
    }
    LynVal *user_sum = lyn_null();
    if (active_u && active_u->type == LYN_OBJ) {
        user_sum = lyn_obj();
        if (lyn_obj_has(active_u, "id")) lyn_obj_set(user_sum, "id", lyn_clone(lyn_obj_get(active_u, "id")));
        lyn_obj_set_str(user_sum, "name", lyn_obj_get_str(active_u, "name", lyn_obj_get_str(active_u, "full_name", lyn_obj_get_str(active_u, "email", "Admin"))));
        lyn_obj_set_str(user_sum, "email", lyn_obj_get_str(active_u, "email", ""));
        lyn_obj_set_str(user_sum, "role", lyn_obj_get_str(active_u, "role", "admin"));
    }
    lyn_free(env_u);

    bool dev_ok = lyn_http_dev_allowed(app, rc->req, NULL);
    LynVal *out = lyn_obj();
    lyn_obj_set_bool(out, "ok", true);
    lyn_obj_set_str(out, "title", title_buf);
    lyn_obj_set_str(out, "prefix", "/_lyn/admin");
    lyn_obj_set_str(out, "framework", "lyn-c");
    lyn_obj_set_str(out, "cVersion", cver);
    lyn_obj_set_str(out, "rpcPath", "/_lyn/rpc");
    if (dev_ok) lyn_obj_set_str(out, "studioUrl", "/_lyn/studio");
    else lyn_obj_set(out, "studioUrl", lyn_null());
    lyn_obj_set_str(out, "mode", dev_ok ? "dev-loopback" : "guarded");
    lyn_obj_set_bool(out, "loggedIn", user_sum->type != LYN_NULL);
    char accounts[97];
    lyn_obj_set_bool(out, "loginAvailable", lyn_app_accounts_table(app, accounts) ||
                                            *lyn_env_get(&app->env, "LYN_ADMIN_PASSWORD", "") != '\0');
    lyn_obj_set(out, "user", user_sum);
    lyn_obj_set(out, "rbacSummary", rbac_sum);
    lyn_obj_set(out, "counts", counts);
    lyn_obj_set(out, "groups", groups);
    lyn_obj_set(out, "items", items);
    /* Backward-compatible field */
    lyn_obj_set(out, "views", app && app->admin_items ? lyn_clone(app->admin_items) : lyn_arr());
    return out;
}

/* =========================================================================
 * HTML Renderers
 * ========================================================================= */

static char *render_admin_html(LynApp *app) {
    const LynRuntimeFile *f = lyn_runtime_file("admin/index.html");
    const char *app_name = (app && app->config) ? lyn_obj_get_str(app->config, "name", "") : "";
    char title_buf[160];
    if (*app_name) snprintf(title_buf, sizeof(title_buf), "%s — Lyn Admin Console", app_name);
    else snprintf(title_buf, sizeof(title_buf), "Lyn Admin Console");
    char *title_esc = lyn_html_escape(title_buf);

    if (!f) {
        LynBuf fb; lynbuf_init(&fb);
        lynbuf_appendf(&fb, "<!doctype html><html><head><title>%s</title></head><body><h1>%s</h1></body></html>", title_esc, title_esc);
        free(title_esc);
        return lynbuf_steal(&fb);
    }

    char *raw = lyn_strndup((const char *)f->data, f->len);
    char *s1 = str_replace_all(raw, "__BASE_JSON__", "\"/_lyn/admin\""); free(raw);
    char *s2 = str_replace_all(s1, "__ADMIN_TITLE__", title_esc); free(s1);
    char *s3 = str_replace_all(s2, "__ADMIN_PREFIX__", "/_lyn/admin"); free(s2);
    free(title_esc);
    return s3;
}

static char *render_admin_login_html(LynApp *app, LynReqCtx *rc) {
    const LynRuntimeFile *f = lyn_runtime_file("admin/login.html");
    const char *app_name = (app && app->config) ? lyn_obj_get_str(app->config, "name", "") : "";
    char title_buf[160];
    if (*app_name) snprintf(title_buf, sizeof(title_buf), "%s — Lyn Admin Console", app_name);
    else snprintf(title_buf, sizeof(title_buf), "Lyn Admin Console");
    char *title_esc = lyn_html_escape(title_buf);

    bool dev_ok = lyn_http_dev_allowed(app, rc->req, NULL);
    const char *studio_link = dev_ok
        ? "<a class=\"pill\" href=\"/_lyn/studio\"><span>Studio</span>"
          "<svg class=\"ico\" width=\"12\" height=\"12\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\" aria-hidden=\"true\"><path d=\"M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6\"/><polyline points=\"15 3 21 3 21 9\"/><line x1=\"10\" y1=\"14\" x2=\"21\" y2=\"3\"/></svg></a>"
        : "";

    LynBuf picker; lynbuf_init(&picker);
    if (dev_ok && app && app->db && lyn_http_quick_sign_in(app, rc->req)) {
        LynVal *users = list_db_users(app);
        LynBuf rows; lynbuf_init(&rows);
        int n_admins = 0;
        for (size_t i = 0; i < lyn_arr_len(users); i++) {
            LynVal *u = lyn_arr_get(users, i);
            const char *role = lyn_obj_get_str(u, "role", "");
            if (!is_admin_user(app, u)) continue;
            n_admins++;
            char *aid = lyn_html_escape(lyn_obj_get_str(u, "id", ""));
            char *aname = lyn_html_escape(lyn_obj_get_str(u, "name", ""));
            char *amail = lyn_html_escape(lyn_obj_get_str(u, "email", ""));
            char *arole = lyn_html_escape(role);
            lynbuf_appendf(&rows,
                "<button type=\"button\" class=\"dev-acc\" data-dev-id=\"%s\">"
                "<span class=\"dev-acc-info\"><strong>%s</strong>%s%s%s</span>"
                "<span class=\"dev-acc-right\"><span class=\"badge-admin\">%s</span><span class=\"dev-go\">Sign In</span></span>"
                "</button>",
                aid, aname, *amail ? "<span class=\"dev-acc-mail\">" : "", amail, *amail ? "</span>" : "", arole);
            free(aid); free(aname); free(amail); free(arole);
        }
        lyn_free(users);
        if (n_admins > 0) {
            lynbuf_puts(&picker,
                "<div class=\"dev-box\"><div class=\"dev-head\">"
                "<svg class=\"ico\" width=\"13\" height=\"13\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\" aria-hidden=\"true\"><path d=\"M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z\"/></svg>"
                "<span>Localhost Dev — Quick Admin Sign-In</span></div><div class=\"dev-list\">");
            lynbuf_append(&picker, rows.data, rows.len);
            lynbuf_puts(&picker, "</div></div>");
        }
        lynbuf_free(&rows);
    }

    if (!f) {
        free(title_esc); lynbuf_free(&picker);
        return lyn_strdup("<!doctype html><html><body><h1>Admin Sign In</h1></body></html>");
    }
    char *raw = lyn_strndup((const char *)f->data, f->len);
    char *s1 = str_replace_all(raw, "__BASE_JSON__", "\"/_lyn/admin\""); free(raw);
    char *s2 = str_replace_all(s1, "__ADMIN_TITLE__", title_esc); free(s1);
    char *s3 = str_replace_all(s2, "__ADMIN_PREFIX__", "/_lyn/admin"); free(s2);
    char *s4 = str_replace_all(s3, "__STUDIO_LINK__", studio_link); free(s3);
    char *s5 = str_replace_all(s4, "__DEV_PICKER__", picker.data ? picker.data : ""); free(s4);
    free(title_esc); lynbuf_free(&picker);
    return s5;
}

static char *render_admin_forbidden_html(LynApp *app, const char *reason) {
    const LynRuntimeFile *f = lyn_runtime_file("admin/forbidden.html");
    const char *app_name = (app && app->config) ? lyn_obj_get_str(app->config, "name", "") : "";
    char title_buf[160];
    if (*app_name) snprintf(title_buf, sizeof(title_buf), "%s — Lyn Admin Console", app_name);
    else snprintf(title_buf, sizeof(title_buf), "Lyn Admin Console");
    char *title_esc = lyn_html_escape(title_buf);
    char *reason_esc = lyn_html_escape(reason ? reason : "Access denied");
    if (!f) {
        free(title_esc); free(reason_esc);
        return lyn_strdup("<!doctype html><html><body><h1>403 Forbidden</h1></body></html>");
    }
    char *raw = lyn_strndup((const char *)f->data, f->len);
    char *s1 = str_replace_all(raw, "__BASE_JSON__", "\"/_lyn/admin\""); free(raw);
    char *s2 = str_replace_all(s1, "__ADMIN_TITLE__", title_esc); free(s1);
    char *s3 = str_replace_all(s2, "__REASON__", reason_esc); free(s2);
    free(title_esc); free(reason_esc);
    return s3;
}

/* =========================================================================
 * Main Admin Router (/_lyn/admin)
 * ========================================================================= */

bool lyn_admin_handle(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    admin_sec_headers(resp);
    const char *path   = lyn_obj_get_str(rc->req, "path", "");
    const char *method = lyn_obj_get_str(rc->req, "method", "GET");

    /* 1. Built-in Login page (accessible before admin session exists) */
    if (strcmp(path, "/_lyn/admin/login") == 0) {
        char *html = render_admin_login_html(app, rc);
        lyn_http_resp_set_body(resp, 200, "text/html; charset=utf-8", html, strlen(html));
        free(html);
        return true;
    }

    /* 2. Auth APIs: /api/login, /api/logout, /api/dev-login */
    if (strcmp(path, "/_lyn/admin/api/login") == 0 && strcmp(method, "POST") == 0) {
        if (!require_admin_hdr(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        const char *ident = lyn_obj_get_str(body, "email", lyn_obj_get_str(body, "username", ""));
        const char *pw    = lyn_obj_get_str(body, "password", "");
        if (!*ident || !*pw) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
            lyn_obj_set_str(e, "error", "Email/username and password are required.");
            lyn_http_resp_set_json(resp, 422, e); lyn_free(e); return true;
        }
        char who[160];
        int retry = 0;
        snprintf(who, sizeof(who), "admin-login|%s", lyn_obj_get_str(rc->req, "ip", "?"));
        if (!lyn_rl_allow(&app->rl, who, 10, 60, &retry)) {
            char wait[24]; snprintf(wait, sizeof(wait), "%d", retry > 0 ? retry : 1);
            lyn_obj_set_str(resp->headers, "Retry-After", wait);
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
            lyn_obj_set_str(e, "error", "Too many attempts. Try again in a minute.");
            lyn_http_resp_set_json(resp, 429, e); lyn_free(e); return true;
        }
        LynVal *user = NULL;
        const char *env_pw = lyn_env_get(&app->env, "LYN_ADMIN_PASSWORD", "");
        const char *env_u = lyn_env_get(&app->env, "LYN_ADMIN_EMAIL", lyn_env_get(&app->env, "LYN_ADMIN_USER", "admin"));
        char tbl[97];
        if (*env_pw && lyn_strcasecmp(env_u, ident) == 0 && lyn_ct_equal(env_pw, strlen(env_pw), pw, strlen(pw))) {
            char mark[65];
            env_password_mark(app, mark);
            lyn_req_logout(rc);
            lyn_session_set(&rc->session, "_lyn_admin_env", lyn_str(mark));
            user = lyn_obj();
            lyn_obj_set_str(user, "id", "env-admin");
            lyn_obj_set_str(user, "name", env_u);
            lyn_obj_set_str(user, "role", "admin");
        } else if (lyn_app_accounts_table(app, tbl)) {
            char sql[192]; snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\" WHERE lower(email)=lower(?) LIMIT 1", tbl);
            LynVal *a = lyn_arr(); lyn_arr_push(a, lyn_str(ident));
            LynVal *row = lyn_db_query_one(app->db, sql, a);
            lyn_free(a);
            const char *hash = lyn_obj_get_str(row, "password_hash", lyn_obj_get_str(row, "password", ""));
            if (!*hash) lyn_password_dummy_verify(pw);
            else if (lyn_password_verify(pw, hash)) {
                if (!is_admin_user(app, row)) {
                    lyn_free(row);
                    LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
                    lyn_obj_set_str(e, "error", "This account is not an administrator.");
                    lyn_http_resp_set_json(resp, 403, e); lyn_free(e); return true;
                }
                if (lyn_req_login(rc, row)) user = lyn_clone(rc->user);
            }
            lyn_free(row);
        } else lyn_password_dummy_verify(pw);
        if (!user) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
            lyn_obj_set_str(e, "error", "Invalid email/username or password.");
            lyn_http_resp_set_json(resp, 401, e); lyn_free(e); return true;
        }
        LynVal *ok = lyn_obj(); lyn_obj_set_bool(ok, "ok", true); lyn_obj_set(ok, "user", user);
        lyn_http_resp_set_json(resp, 200, ok); lyn_free(ok);
        return true;
    }

    if (strcmp(path, "/_lyn/admin/api/logout") == 0 && strcmp(method, "POST") == 0) {
        if (!require_admin_hdr(rc, resp)) return true;
        lyn_session_del(&rc->session, "_lyn_admin_env");
        lyn_req_logout(rc);
        LynVal *ok = lyn_obj(); lyn_obj_set_bool(ok, "ok", true);
        lyn_http_resp_set_json(resp, 200, ok); lyn_free(ok);
        return true;
    }

    if (strcmp(path, "/_lyn/admin/api/dev-login") == 0 && strcmp(method, "POST") == 0) {
        if (!lyn_http_quick_sign_in(app, rc->req)) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
            lyn_obj_set_str(e, "error", "Quick sign-in is for development, at localhost on this computer, while there is no LYN_ADMIN_PASSWORD");
            lyn_http_resp_set_json(resp, 403, e); lyn_free(e); return true;
        }
        if (!require_admin_hdr(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        char *want_id = (body && lyn_obj_has(body, "id")) ? lyn_to_cstr_alloc(lyn_obj_get(body, "id")) : lyn_strdup("");
        LynVal *u = NULL;
        if (*want_id && app && app->db) {
            LynVal *users = list_db_users(app);
            for (size_t i = 0; i < lyn_arr_len(users); i++) {
                LynVal *cand = lyn_arr_get(users, i);
                if (strcmp(lyn_obj_get_str(cand, "id", ""), want_id) == 0 && is_admin_user(app, cand)) {
                    u = lyn_clone(cand);
                    break;
                }
            }
            lyn_free(users);
            if (!u) {
                free(want_id);
                LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
                lyn_obj_set_str(e, "error", "Admin account not found or does not have an admin role");
                lyn_http_resp_set_json(resp, 403, e); lyn_free(e); return true;
            }
        }
        free(want_id);
        if (!u) {
            u = lyn_obj();
            lyn_obj_set_str(u, "id", "admin");
            lyn_obj_set_str(u, "name", "Dev Admin");
            lyn_obj_set_str(u, "role", "admin");
        }
        if (!lyn_req_login(rc, u)) {
            lyn_free(u);
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
            lyn_obj_set_str(e, "error", "This app has its own accounts: sign in with one of them");
            lyn_http_resp_set_json(resp, 409, e); lyn_free(e); return true;
        }
        lyn_session_set(&rc->session, "_by", lyn_str("quick")); /* (lyn_req_init) */
        LynVal *ok = lyn_obj(); lyn_obj_set_bool(ok, "ok", true); lyn_obj_set(ok, "user", u);
        lyn_http_resp_set_json(resp, 200, ok); lyn_free(ok);
        return true;
    }

    /* 3. Authorization Gate */
    bool is_api = strncmp(path, "/_lyn/admin/api/", 16) == 0;
    if (!admin_authorized(app, rc)) {
        if (is_api) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
            lyn_obj_set_str(e, "error", "Admin Console access denied");
            lyn_http_resp_set_json(resp, 403, e); lyn_free(e);
        } else {
            /* Nobody is signed in: the sign-in page. Somebody is, but no administrator: why not, and a way to switch */
            char *html = rc->user ? render_admin_forbidden_html(app, "Admin Console access requires an administrator account or localhost dev mode.")
                                  : render_admin_login_html(app, rc);
            lyn_http_resp_set_body(resp, 403, "text/html; charset=utf-8", html, strlen(html));
            free(html);
        }
        return true;
    }

    /* 4. Main Admin Console HTML */
    if (strcmp(path, "/_lyn/admin") == 0 || strcmp(path, "/_lyn/admin/") == 0) {
        char *html = render_admin_html(app);
        lyn_http_resp_set_body(resp, 200, "text/html; charset=utf-8", html, strlen(html));
        free(html);
        return true;
    }

    /* 5. Schema Discovery */
    if (strcmp(path, "/_lyn/admin/api/schema") == 0) {
        LynVal *out = build_admin_schema(app, rc);
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* 6. Action Invocation (/api/invoke & backward-compat /api/call) */
    if ((strcmp(path, "/_lyn/admin/api/invoke") == 0 || strcmp(path, "/_lyn/admin/api/call") == 0) && strcmp(method, "POST") == 0) {
        if (!require_admin_hdr(rc, resp)) return true;
        LynVal *body = lyn_obj_get(rc->req, "body");
        const char *fn = lyn_obj_get_str(body, "fn", "");
        const char *id = lyn_obj_get_str(body, "id", "");
        LynVal *args = lyn_obj_get(body, "args");
        if (!*fn && *id) {
            if (strncmp(id, "admin_rpc:", 10) == 0) fn = id + 10;
            else if (strncmp(id, "rpc:", 4) == 0) fn = id + 4;
            else if (strncmp(id, "endpoint:", 9) == 0) {
                /* Match endpoint id -> fn */
                for (size_t i = 0; app && app->endpoints && i < lyn_arr_len(app->endpoints); i++) {
                    LynVal *ep = lyn_arr_get(app->endpoints, i);
                    char eid[256];
                    snprintf(eid, sizeof(eid), "endpoint:%s:%s", lyn_obj_get_str(ep, "method", "GET"), lyn_obj_get_str(ep, "path", ""));
                    if (strcmp(eid, id) == 0) { fn = lyn_obj_get_str(ep, "fn", ""); break; }
                }
            } else {
                fn = id;
            }
        }
        struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
        int st = 200; char eb[256] = "";
        LynVal *res = lyn_call_function(rc, fn, args, LYN_CALL_ADMIN, &st, eb, sizeof(eb));
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
        LynVal *out = lyn_obj();
        lyn_obj_set_int(out, "status", res ? 200 : st);
        lyn_obj_set_double(out, "durationMs", (double)((int64_t)(ms * 100.0 + 0.5)) / 100.0);
        if (res) { lyn_obj_set_bool(out, "ok", true); lyn_obj_set(out, "result", res); }
        else { lyn_obj_set_bool(out, "ok", false); lyn_obj_set_str(out, "error", eb[0] ? eb : "Action failed"); }
        lyn_http_resp_set_json(resp, res ? 200 : st, out); lyn_free(out);
        return true;
    }

    /* 7. CSV Export */
    if (strcmp(path, "/_lyn/admin/api/export.csv") == 0 && app && app->db) {
        const char *tbl = lyn_obj_get_str(lyn_obj_get(rc->req, "query"), "table", "");
        bool valid = tbl[0] != '\0';
        for (const char *p = tbl; *p; p++) if (!isalnum((unsigned char)*p) && *p != '_') valid = false;
        if (strcmp(tbl, "lyn_sessions") == 0 || strlen(tbl) > 64) valid = false;
        if (!valid) { lyn_http_resp_set_body(resp, 400, "text/plain", "Invalid table", 13); return true; }
        char sql[128]; snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\" LIMIT 5000", tbl);
        LynVal *rows = lyn_db_query(app->db, sql, NULL);
        lyn_db_drop_secrets(rows);
        char *csv = lyn_csv_from_rows(rows);
        lyn_free(rows);
        lyn_obj_set_str(resp->headers, "Content-Disposition", "attachment; filename=\"export.csv\"");
        lyn_http_resp_set_body(resp, 200, "text/csv; charset=utf-8", csv, strlen(csv));
        free(csv);
        return true;
    }

    /* 8. Access Control (RBAC) */
    if (strcmp(path, "/_lyn/admin/api/rbac") == 0) {
        LynVal *roles  = rbac_list_roles(app);
        LynVal *groups = rbac_list_groups(app, roles);
        LynVal *perms  = rbac_list_permissions(app);
        LynVal *users  = list_db_users(app);
        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set_bool(out, "dbAvailable", app && app->db != NULL);
        lyn_obj_set(out, "permissions", perms);
        lyn_obj_set(out, "roles", roles);
        lyn_obj_set(out, "groups", groups);
        lyn_obj_set(out, "users", users);
        if (app && app->perms) lyn_obj_set(out, "rbac", lyn_perms_snapshot(app->perms));
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    if (strcmp(path, "/_lyn/admin/api/rbac/permissions") == 0) {
        if (!require_admin_hdr(rc, resp)) return true;
        if (!app || !app->perms) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "RBAC unavailable");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        LynVal *b = lyn_obj_get(rc->req, "body");
        if (strcmp(method, "POST") == 0) {
            const char *key = lyn_obj_get_str(b, "key", "");
            const char *lbl = lyn_obj_get_str(b, "label", "");
            const char *cat = lyn_obj_get_str(b, "category", "General");
            const char *desc = lyn_obj_get_str(b, "description", lbl);
            if (!*key) {
                LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Permission key is required");
                lyn_http_resp_set_json(resp, 422, e); lyn_free(e); return true;
            }
            lyn_perms_define_perm(app->perms, key, *cat ? cat : "General", *desc ? desc : key);
            LynVal *po = lyn_obj();
            lyn_obj_set_str(po, "key", key);
            lyn_obj_set_str(po, "label", *lbl ? lbl : key);
            lyn_obj_set_str(po, "category", *cat ? cat : "General");
            lyn_obj_set_str(po, "description", desc);
            LynVal *out = lyn_obj(); lyn_obj_set_bool(out, "ok", true); lyn_obj_set(out, "permission", po);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out); return true;
        }
        if (strcmp(method, "DELETE") == 0) {
            const char *key = lyn_obj_get_str(b, "key", lyn_obj_get_str(lyn_obj_get(rc->req, "query"), "key", ""));
            if (!*key) {
                LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Permission key is required");
                lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
            }
            if (app->db) {
                LynVal *a = lyn_arr(); lyn_arr_push(a, lyn_str(key));
                lyn_db_exec(app->db, "DELETE FROM lyn_role_permissions WHERE permission_name=?", a);
                lyn_db_exec(app->db, "DELETE FROM lyn_user_permissions WHERE permission_name=?", a);
                lyn_db_exec(app->db, "DELETE FROM lyn_permissions WHERE name=?", a);
                lyn_free(a);
            }
            LynVal *out = lyn_obj(); lyn_obj_set_bool(out, "ok", true); lyn_obj_set_bool(out, "deleted", true);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out); return true;
        }
    }

    if (strcmp(path, "/_lyn/admin/api/rbac/roles") == 0) {
        if (!require_admin_hdr(rc, resp)) return true;
        if (!app || !app->db || !app->perms) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Database required for RBAC roles");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        LynVal *b = lyn_obj_get(rc->req, "body");
        if (strcmp(method, "POST") == 0) {
            int64_t id = lyn_obj_get_int(b, "id", 0);
            const char *name = lyn_obj_get_str(b, "name", "");
            const char *slug_in = lyn_obj_get_str(b, "slug", "");
            const char *desc = lyn_obj_get_str(b, "description", "");
            LynVal *perms = lyn_obj_get(b, "permissions");
            if (!*name && !*slug_in) {
                LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Role name is required");
                lyn_http_resp_set_json(resp, 422, e); lyn_free(e); return true;
            }
            char slug[128];
            if (*slug_in) snprintf(slug, sizeof(slug), "%s", slug_in);
            else slugify_into(name, slug, sizeof(slug));
            /* Replace dashes with underscores in slugs */
            for (char *c = slug; *c; c++) if (*c == '-') *c = '_';

            if (id > 0) {
                LynVal *qa = lyn_arr(); lyn_arr_push(qa, lyn_int(id));
                LynVal *old = lyn_db_query_one(app->db, "SELECT name FROM lyn_roles WHERE rowid=?", qa);
                lyn_free(qa);
                const char *old_name = old ? lyn_obj_get_str(old, "name", slug) : slug;
                if (strcmp(old_name, slug) != 0 && rbac_role_exists(app, slug)) {
                    lyn_free(old);
                    LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Another role has this name");
                    lyn_http_resp_set_json(resp, 409, e); lyn_free(e); return true;
                }
                LynVal *ua = lyn_arr();
                lyn_arr_push(ua, lyn_str(slug)); lyn_arr_push(ua, lyn_str(desc)); lyn_arr_push(ua, lyn_int(id));
                lyn_db_exec(app->db, "UPDATE lyn_roles SET name=?, description=? WHERE rowid=?", ua);
                lyn_free(ua);
                if (strcmp(old_name, slug) != 0) {
                    LynVal *ra = lyn_arr(); lyn_arr_push(ra, lyn_str(slug)); lyn_arr_push(ra, lyn_str(old_name));
                    lyn_db_exec(app->db, "UPDATE lyn_user_roles SET role_name=? WHERE role_name=?", ra);
                    lyn_db_exec(app->db, "UPDATE lyn_rbac_group_roles SET role_name=? WHERE role_name=?", ra);
                    lyn_free(ra);
                }
                LynVal *da = lyn_arr(); lyn_arr_push(da, lyn_str(old_name));
                lyn_db_exec(app->db, "DELETE FROM lyn_role_permissions WHERE role_name=?", da);
                lyn_free(da);
                LynVal *da2 = lyn_arr(); lyn_arr_push(da2, lyn_str(slug));
                lyn_db_exec(app->db, "DELETE FROM lyn_role_permissions WHERE role_name=?", da2);
                lyn_free(da2);
                lyn_free(old);
            } else {
                lyn_perms_define_role(app->perms, slug, desc);
                LynVal *qa = lyn_arr(); lyn_arr_push(qa, lyn_str(slug));
                LynVal *row = lyn_db_query_one(app->db, "SELECT rowid AS id FROM lyn_roles WHERE name=?", qa);
                id = row ? lyn_obj_get_int(row, "id", 1) : 1;
                lyn_free(row); lyn_free(qa);
            }
            for (size_t i = 0; perms && i < lyn_arr_len(perms); i++) {
                const char *pk = lyn_as_str(lyn_arr_get(perms, i), "");
                if (*pk) lyn_perms_grant_role(app->perms, slug, pk);
            }
            LynVal *ro = lyn_obj();
            lyn_obj_set_int(ro, "id", id);
            lyn_obj_set_str(ro, "name", *name ? name : slug);
            lyn_obj_set_str(ro, "slug", slug);
            lyn_obj_set_str(ro, "description", desc);
            lyn_obj_set(ro, "permissions", perms ? lyn_clone(perms) : lyn_arr());
            lyn_obj_set_int(ro, "permissionCount", (int64_t)lyn_arr_len(perms));
            LynVal *out = lyn_obj(); lyn_obj_set_bool(out, "ok", true); lyn_obj_set(out, "role", ro);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out); return true;
        }
        if (strcmp(method, "DELETE") == 0) {
            int64_t id = lyn_obj_get_int(b, "id", 0);
            if (id <= 0) {
                LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Role id is required");
                lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
            }
            LynVal *qa = lyn_arr(); lyn_arr_push(qa, lyn_int(id));
            LynVal *row = lyn_db_query_one(app->db, "SELECT name FROM lyn_roles WHERE rowid=?", qa);
            lyn_free(qa);
            if (row) {
                const char *rn = lyn_obj_get_str(row, "name", "");
                LynVal *da = lyn_arr(); lyn_arr_push(da, lyn_str(rn));
                lyn_db_exec(app->db, "DELETE FROM lyn_role_permissions WHERE role_name=?", da);
                lyn_db_exec(app->db, "DELETE FROM lyn_user_roles WHERE role_name=?", da);
                lyn_db_exec(app->db, "DELETE FROM lyn_rbac_group_roles WHERE role_name=?", da);
                lyn_db_exec(app->db, "DELETE FROM lyn_roles WHERE name=?", da);
                lyn_free(da);
                lyn_free(row);
            }
            LynVal *out = lyn_obj(); lyn_obj_set_bool(out, "ok", true); lyn_obj_set_bool(out, "deleted", true);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out); return true;
        }
    }

    if (strcmp(path, "/_lyn/admin/api/rbac/groups") == 0) {
        if (!require_admin_hdr(rc, resp)) return true;
        if (!app || !app->db) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Database required for user groups");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        LynVal *b = lyn_obj_get(rc->req, "body");
        if (strcmp(method, "POST") == 0) {
            int64_t id = lyn_obj_get_int(b, "id", 0);
            const char *name = lyn_obj_get_str(b, "name", "");
            const char *slug_in = lyn_obj_get_str(b, "slug", "");
            const char *desc = lyn_obj_get_str(b, "description", "");
            LynVal *role_ids = lyn_obj_get(b, "roleIds");
            LynVal *member_ids = lyn_obj_get(b, "memberIds");
            if (!*name) {
                LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Group name is required");
                lyn_http_resp_set_json(resp, 422, e); lyn_free(e); return true;
            }
            char slug[128];
            if (*slug_in) snprintf(slug, sizeof(slug), "%s", slug_in);
            else slugify_into(name, slug, sizeof(slug));
            if (id > 0) {
                LynVal *ua = lyn_arr();
                lyn_arr_push(ua, lyn_str(name)); lyn_arr_push(ua, lyn_str(desc)); lyn_arr_push(ua, lyn_int(id));
                lyn_db_exec(app->db, "UPDATE lyn_rbac_groups SET name=?, description=? WHERE id=?", ua);
                lyn_free(ua);
            } else {
                LynVal *ia = lyn_arr();
                lyn_arr_push(ia, lyn_str(name)); lyn_arr_push(ia, lyn_str(slug)); lyn_arr_push(ia, lyn_str(desc));
                lyn_db_exec(app->db, "INSERT INTO lyn_rbac_groups (name, slug, description) VALUES (?, ?, ?)", ia);
                lyn_free(ia);
                id = lyn_db_last_insert_id(app->db);
            }
            LynVal *da = lyn_arr(); lyn_arr_push(da, lyn_int(id));
            lyn_db_exec(app->db, "DELETE FROM lyn_rbac_group_roles WHERE group_id=?", da);
            lyn_db_exec(app->db, "DELETE FROM lyn_rbac_group_members WHERE group_id=?", da);
            lyn_free(da);

            LynVal *all_roles = rbac_list_roles(app);
            for (size_t i = 0; role_ids && i < lyn_arr_len(role_ids); i++) {
                int64_t rid = lyn_as_int(lyn_arr_get(role_ids, i), 0);
                for (size_t ri = 0; ri < lyn_arr_len(all_roles); ri++) {
                    LynVal *r = lyn_arr_get(all_roles, ri);
                    if (lyn_obj_get_int(r, "id", 0) == rid) {
                        const char *rslug = lyn_obj_get_str(r, "slug", "");
                        LynVal *ra = lyn_arr(); lyn_arr_push(ra, lyn_int(id)); lyn_arr_push(ra, lyn_str(rslug));
                        lyn_db_exec(app->db, "INSERT OR IGNORE INTO lyn_rbac_group_roles (group_id, role_name) VALUES (?, ?)", ra);
                        lyn_free(ra);
                        break;
                    }
                }
            }
            for (size_t i = 0; member_ids && i < lyn_arr_len(member_ids); i++) {
                char *uid = lyn_to_cstr_alloc(lyn_arr_get(member_ids, i));
                LynVal *ma = lyn_arr(); lyn_arr_push(ma, lyn_int(id)); lyn_arr_push(ma, lyn_str(uid));
                lyn_db_exec(app->db, "INSERT OR IGNORE INTO lyn_rbac_group_members (group_id, user_id) VALUES (?, ?)", ma);
                lyn_free(ma);
                free(uid);
            }
            lyn_free(all_roles);

            LynVal *go = lyn_obj();
            lyn_obj_set_int(go, "id", id);
            lyn_obj_set_str(go, "name", name);
            lyn_obj_set_str(go, "slug", slug);
            lyn_obj_set_str(go, "description", desc);
            LynVal *out = lyn_obj(); lyn_obj_set_bool(out, "ok", true); lyn_obj_set(out, "group", go);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out); return true;
        }
        if (strcmp(method, "DELETE") == 0) {
            int64_t id = lyn_obj_get_int(b, "id", 0);
            if (id <= 0) {
                LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Group id is required");
                lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
            }
            {
                LynVal *da = lyn_arr(); lyn_arr_push(da, lyn_int(id));
                lyn_db_exec(app->db, "DELETE FROM lyn_rbac_group_roles WHERE group_id=?", da);
                lyn_db_exec(app->db, "DELETE FROM lyn_rbac_group_members WHERE group_id=?", da);
                lyn_db_exec(app->db, "DELETE FROM lyn_rbac_groups WHERE id=?", da);
                lyn_free(da);
            }
            LynVal *out = lyn_obj(); lyn_obj_set_bool(out, "ok", true); lyn_obj_set_bool(out, "deleted", true);
            lyn_http_resp_set_json(resp, 200, out); lyn_free(out); return true;
        }
    }

    if (strcmp(path, "/_lyn/admin/api/rbac/inspect") == 0 && app && app->perms) {
        LynVal *q = lyn_obj_get(rc->req, "query");
        const char *uid = lyn_obj_get_str(q, "userId", lyn_obj_get_str(q, "user", ""));
        const char *chk = lyn_obj_get_str(q, "check", lyn_obj_get_str(q, "perm", ""));
        if (!*uid) {
            LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false); lyn_obj_set_str(e, "error", "Specify userId");
            lyn_http_resp_set_json(resp, 400, e); lyn_free(e); return true;
        }
        LynVal *all_roles = rbac_list_roles(app);
        LynVal *all_groups = rbac_list_groups(app, all_roles);
        LynVal *all_users = list_db_users(app);
        LynVal *uobj = lyn_obj();
        lyn_obj_set_str(uobj, "id", uid);
        for (size_t i = 0; i < lyn_arr_len(all_users); i++) {
            LynVal *u = lyn_arr_get(all_users, i);
            if (strcmp(lyn_obj_get_str(u, "id", ""), uid) == 0) { lyn_free(uobj); uobj = lyn_clone(u); break; }
        }
        LynVal *ugroups = lyn_arr();
        for (size_t i = 0; i < lyn_arr_len(all_groups); i++) {
            LynVal *g = lyn_arr_get(all_groups, i);
            LynVal *mids = lyn_obj_get(g, "memberIds");
            for (size_t m = 0; m < lyn_arr_len(mids); m++) {
                if (strcmp(lyn_as_str(lyn_arr_get(mids, m), ""), uid) == 0) {
                    LynVal *gs = lyn_obj();
                    lyn_obj_set_int(gs, "id", lyn_obj_get_int(g, "id", 0));
                    lyn_obj_set_str(gs, "name", lyn_obj_get_str(g, "name", ""));
                    lyn_arr_push(ugroups, gs);
                    break;
                }
            }
        }
        LynVal *urole_names = lyn_perms_user_roles(app->perms, uid);
        LynVal *uroles = lyn_arr();
        for (size_t i = 0; i < lyn_arr_len(urole_names); i++) {
            const char *rn = lyn_as_str(lyn_arr_get(urole_names, i), "");
            for (size_t ri = 0; ri < lyn_arr_len(all_roles); ri++) {
                LynVal *r = lyn_arr_get(all_roles, ri);
                if (strcmp(lyn_obj_get_str(r, "slug", ""), rn) == 0) {
                    LynVal *ro = lyn_obj();
                    lyn_obj_set_str(ro, "name", lyn_obj_get_str(r, "name", rn));
                    lyn_obj_set_str(ro, "slug", rn);
                    LynVal *srcs = lyn_arr(); lyn_arr_push(srcs, lyn_str("assigned"));
                    lyn_obj_set(ro, "sources", srcs);
                    lyn_obj_set(ro, "permissions", lyn_clone(lyn_obj_get(r, "permissions")));
                    lyn_arr_push(uroles, ro);
                    break;
                }
            }
        }
        LynVal *eff_set = lyn_perms_effective_set(app->perms, uid);
        LynVal *eff_arr = lyn_arr();
        if (eff_set && eff_set->type == LYN_OBJ) {
            for (size_t i = 0; i < eff_set->u.o.len; i++) {
                if (lyn_as_bool(eff_set->u.o.entries[i].val, false))
                    lyn_arr_push(eff_arr, lyn_str(eff_set->u.o.entries[i].key));
            }
        }
        lyn_free(eff_set);
        lyn_free(urole_names);
        lyn_free(all_roles);
        lyn_free(all_groups);
        lyn_free(all_users);

        LynVal *out = lyn_obj();
        lyn_obj_set_bool(out, "ok", true);
        lyn_obj_set(out, "user", uobj);
        lyn_obj_set(out, "groups", ugroups);
        lyn_obj_set(out, "roles", uroles);
        lyn_obj_set(out, "permissions", eff_arr);
        if (*chk) {
            LynVal *insp = lyn_perms_inspect(app->perms, uid, chk);
            bool allowed = lyn_obj_get_bool(insp, "allowed", false);
            LynVal *co = lyn_obj();
            lyn_obj_set_str(co, "key", chk);
            lyn_obj_set_bool(co, "allowed", allowed);
            lyn_obj_set(out, "check", co);
            lyn_obj_set_bool(out, "allowed", allowed);
            lyn_obj_set_str(out, "reason", lyn_obj_get_str(insp, "reason", ""));
            lyn_obj_set(out, "trace", lyn_clone(lyn_obj_get(insp, "trace")));
            lyn_free(insp);
        }
        lyn_http_resp_set_json(resp, 200, out); lyn_free(out);
        return true;
    }

    /* Backward-compatible RBAC mutate endpoint */
    if (strcmp(path, "/_lyn/admin/api/rbac/mutate") == 0 && strcmp(method, "POST") == 0 && app && app->perms) {
        if (!require_admin_hdr(rc, resp)) return true;
        LynVal *b = lyn_obj_get(rc->req, "body");
        const char *op = lyn_obj_get_str(b, "op", "");
        bool ok = false;
        if (strcmp(op, "define_role") == 0)
            ok = lyn_perms_define_role(app->perms, lyn_obj_get_str(b, "role", ""), lyn_obj_get_str(b, "description", ""));
        else if (strcmp(op, "grant_role") == 0)
            ok = lyn_perms_grant_role(app->perms, lyn_obj_get_str(b, "role", ""), lyn_obj_get_str(b, "perm", ""));
        else if (strcmp(op, "deny_role") == 0)
            ok = lyn_perms_deny_role(app->perms, lyn_obj_get_str(b, "role", ""), lyn_obj_get_str(b, "perm", ""));
        else if (strcmp(op, "assign_role") == 0)
            ok = lyn_perms_assign_user_role(app->perms, lyn_obj_get_str(b, "user", ""), lyn_obj_get_str(b, "role", ""));
        else if (strcmp(op, "grant_user") == 0)
            ok = lyn_perms_grant_user(app->perms, lyn_obj_get_str(b, "user", ""), lyn_obj_get_str(b, "perm", ""));
        else if (strcmp(op, "deny_user") == 0)
            ok = lyn_perms_deny_user(app->perms, lyn_obj_get_str(b, "user", ""), lyn_obj_get_str(b, "perm", ""));
        LynVal *out = lyn_obj(); lyn_obj_set_bool(out, "ok", ok);
        lyn_http_resp_set_json(resp, ok ? 200 : 400, out); lyn_free(out);
        return true;
    }

    LynVal *e = lyn_obj(); lyn_obj_set_bool(e, "ok", false);
    lyn_obj_set_str(e, "error", "Unknown admin endpoint");
    lyn_http_resp_set_json(resp, 404, e); lyn_free(e);
    return true;
}
