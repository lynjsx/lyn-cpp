/* What differs between Lyn ports, and what Studio and the Admin Console share. The pages are runtime/ui/. */
#define _POSIX_C_SOURCE 200809L
#include "lyn_devtools.h"
#include "lyn_core.h"
#include "lyn_lang.h"
#include "lyn_runtime_files.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * What differs in this port: docs/studio-api.md of lyn-php, "overview" and "schema"
 * ========================================================================= */

static LynVal *str_list(const char *const *items) {
    LynVal *a = lyn_arr();
    for (int i = 0; items[i]; i++) lyn_arr_push(a, lyn_str(items[i]));
    return a;
}

/* "C++20 (clang 21.0.0)": the language of an app and the compiler that lyncpp itself was made with */
static const char *cpp_version(void) {
    static char v[96];
#if defined(__clang__)
    snprintf(v, sizeof(v), "C++20 (clang %d.%d.%d)", __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(__GNUC__)
    snprintf(v, sizeof(v), "C++20 (gcc %d.%d.%d)", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
    snprintf(v, sizeof(v), "C++20");
#endif
    return v;
}

LynVal *lyn_port_framework(void) {
    static const char *const K[] = {"auto", "bool", "break", "case", "catch", "char", "class", "concept", "const", "constexpr", "continue",
                                    "default", "define", "delete", "do", "double", "else", "enum", "explicit", "false", "float", "for", "if",
                                    "include", "inline", "int", "int64_t", "long", "mutable", "namespace", "new", "noexcept", "nullptr",
                                    "operator", "private", "public", "requires", "return", "short", "size_t", "sizeof", "static",
                                    "static_cast", "std", "struct", "switch", "template", "this", "throw", "true", "try", "typename",
                                    "unsigned", "using", "virtual", "void", "while", "lyn", "lyncpp", NULL};
    const char *ver = strrchr(LYN_VERSION, ' '); /* "lyncpp 0.2.0" */
    LynVal *f = lyn_obj();
    lyn_obj_set_str(f, "name", "Lyn C++");
    lyn_obj_set_str(f, "id", "lyn-cpp");
    lyn_obj_set_str(f, "lang", "cpp");
    lyn_obj_set_str(f, "version", ver ? ver + 1 : LYN_VERSION);
    lyn_obj_set_str(f, "fileExt", LYN_EXT);
    lyn_obj_set_str(f, "runtime", "C++");
    lyn_obj_set_str(f, "runtimeVersion", cpp_version());
    lyn_obj_set_str(f, "componentsRepo", LYN_COMPONENTS_REPO);
    lyn_obj_set(f, "keywords", str_list(K));
    return f;
}

LynVal *lyn_port_studio_features(void) {
    static const char *const F[] = {
        "overview.summary", "overview.env", "overview.cache",
        "routes.pages", "routes.endpoints", "routes.rpc", "routes.services", "routes.playground",
        "graph",
        "auth.impersonation", "auth.matrix", "auth.global", "auth.builtin",
        "db.tables", "db.sql", "db.migrations", "db.queue",
        "ui.catalog", "ui.remote", "ui.crud", "ui.export", "ui.install",
        "profiler",
        "diagnostics", NULL};
    return str_list(F);
}

LynVal *lyn_port_admin_features(void) {
    static const char *const F[] = {"groups", "login", "devLogin", "rbac", "rbac.inspect", "docs", "csv.import", "csv.export", NULL};
    return str_list(F);
}

static LynVal *text_obj(const char *const T[][2]) {
    LynVal *o = lyn_obj();
    for (int i = 0; T[i][0]; i++) lyn_obj_set_str(o, T[i][0], T[i][1]);
    return o;
}

/* Trusted HTML written here, never user data: the pages put it in as it is (rpcPlaceholder and bundlePlaceholder
 * are escaped by the page) */
LynVal *lyn_port_studio_text(void) {
    static const char *const T[][2] = {
        {"envEmpty", "No .env variables loaded: put them in the app's <code>.env</code> file"},
        {"cacheEmpty", "Nothing is cached. Keep a slow result with <code>lyn::Cache::set(\"key\", value, 600)</code> and read it with "
                       "<code>lyn::Cache::get(\"key\")</code>."},
        {"servicesEmpty", "No remote microservices registered: a lyn-cpp app calls no other services by itself. "
                          "<code>// @Service(\"name\")</code> marks the functions that <code>lyncpp split:plan</code> would move to a "
                          "service of their own."},
        {"rpcPlaceholder", "Server function name (e.g. app.components.order_tickets)"},
        {"middlewareEmpty", "No global middlewares: every request gets the built-in security headers and the cross-site check."},
        {"accountsEmpty", "No accounts discovered. Name the accounts table in lyn.json: <code>\"auth\": {\"table\": \"users\"}</code>, "
                          "or create a <code>users</code> table."},
        {"dbNotConnected", "No database connected. Set <code>\"database\": \"database/app.sqlite\"</code> in lyn.json."},
        {"queueEmpty", "No active or delayed jobs in queue. Push a job with <code>lyn::Queue::push(\"job_name\", payload)</code> and "
                       "handle it in a function with <code>// @Job(\"job_name\")</code>."},
        {"queueProgressEmpty", "No tracked progress yet. Call <code>job.progress(50, \"Writing\")</code> inside a "
                               "<code>// @Job</code> function that takes <code>const lyn::Job&amp; job</code>."},
        {"crudAuthLabel", "Protect with <code>// @Auth</code>"},
        {"bundlePlaceholder", "{\"schema\":\"lyn-ui/v1\",\"name\":\"MyCard\",\"source\":\"#include <lyn/lyn.hpp>\\n\\nnamespace app::components { ... }\"}"},
        {NULL, NULL}};
    return text_obj(T);
}

LynVal *lyn_port_admin_text(void) {
    static const char *const T[][2] = {
        {"emptyTitle", "Quickstart — Annotate Functions &amp; Endpoints with // @Admin"},
        {"emptyIntro", "No admin functions or endpoints were discovered yet. Write <code>// @Admin(...)</code> above any server function or "
                       "<code>// @Endpoint</code> function in a <code>.lyncpp</code> file (or give an endpoint a path under "
                       "<code>/api/admin/</code>):"},
        {"emptyCode",
         "#include <lyn/lyn.hpp>\n"
         "\n"
         "namespace app::admin {\n"
         "\n"
         "// @Admin(group=\"Users\", type=\"table\", title=\"All Users\")\n"
         "lyn::Json admin_users(const std::string& search = \"\") {\n"
         "    return lyn::Db::query(\"SELECT id, name, email FROM users WHERE name LIKE '%' || ? || '%'\", {search});\n"
         "}\n"
         "\n"
         "// @Admin(group=\"Users\", type=\"import\", title=\"Import Users CSV\", columns=\"name,email,role\")\n"
         "std::string admin_import_users(const lyn::Json& rows) {\n"
         "    for (const auto& row : rows) { ... }\n"
         "    return std::to_string(rows.size()) + \" rows\";\n"
         "}\n"
         "\n"
         "}  // namespace app::admin"},
        {"discoveryAttribute", "// @Admin"},
        {"discoveryRegistered", "lyn::Admin::add()"},
        {"groupSnippet",
         "// app/boot.cpp: how the tab \"{name}\" looks\n"
         "lyn::Admin::group({nameJson}, {iconJson}, {order}, {descriptionJson});\n"
         "\n"
         "// Another function on this tab, in any .lyncpp file:\n"
         "// @Admin(group={nameJson}, type=\"table\", title=\"New Panel\", order={nextOrder})\n"
         "lyn::Json example_{slugIdent}() { return lyn::Db::query(\"SELECT 1 AS id\"); }"},
        {"permissionAttr", "// @Permission"},
        {"rbacDbWarn", "<strong>Database not connected:</strong> Discovered Permission Objects from <code>.lyncpp</code> files are shown "
                       "read-only. Set <code>\"database\"</code> in lyn.json to create Roles and User Groups."},
        {"rbacNoPermissions", "No permission objects match. Add <code>&lt;div permission=\"key\"&gt;</code> or <code>lyn::can(\"key\")</code> "
                              "in a <code>.lyncpp</code> component, <code>// @Permission(\"key\")</code> above a function, or define a custom "
                              "permission object in the Permission Objects tab."},
        {NULL, NULL}};
    return text_obj(T);
}

LynVal *lyn_port_admin_docs(void) {
    const LynRuntimeFile *f = lyn_runtime_file("port/admin-docs.json");
    LynVal *d = f ? lyn_json_parse_ex((const char *)f->data, f->len, 4 * 1024 * 1024, 64, NULL, 0) : NULL;
    if (!d || d->type != LYN_OBJ) {
        lyn_free(d);
        d = lyn_obj();
        lyn_obj_set(d, "sections", lyn_arr());
    }
    return d;
}

/* Annotations as the source writes them: // @Auth("admin"), // @RateLimit(10, 60) */
LynVal *lyn_describe_annotations(const LynVal *anns) {
    LynVal *out = lyn_arr();
    for (size_t i = 0; anns && anns->type == LYN_OBJ && i < anns->u.o.len; i++) {
        const char *name = anns->u.o.entries[i].key;
        const LynVal *a = anns->u.o.entries[i].val, *args = lyn_obj_get(a, "_args");
        LynBuf b;
        lynbuf_init(&b);
        lynbuf_appendf(&b, "// @%s", name);
        bool open = false;
        for (size_t j = 0; j < lyn_arr_len(args); j++) {
            const LynVal *v = lyn_arr_get(args, j);
            lynbuf_puts(&b, open ? ", " : "(");
            open = true;
            char *js = lyn_json_stringify(v);
            lynbuf_puts(&b, js);
            free(js);
        }
        for (size_t j = 0; a && a->type == LYN_OBJ && j < a->u.o.len; j++) {
            const char *k = a->u.o.entries[j].key;
            const LynVal *v = a->u.o.entries[j].val;
            if (k[0] == '_') continue;
            lynbuf_puts(&b, open ? ", " : "(");
            open = true;
            char *js = lyn_json_stringify(v);
            lynbuf_appendf(&b, "%s=%s", k, js);
            free(js);
        }
        if (open) lynbuf_putc(&b, ')');
        lyn_arr_push(out, lyn_str(b.data));
        lynbuf_free(&b);
    }
    return out;
}

/* =========================================================================
 * The shared pages
 * ========================================================================= */

char *lyn_ui_page(const char *file, const char *const *keys, const char *const *vals, size_t n, size_t *len_out) {
    char name[128];
    snprintf(name, sizeof(name), "ui/%s", file);
    const LynRuntimeFile *f = lyn_runtime_file(name);
    if (!f) return NULL;
    const char *s = (const char *)f->data, *end = s + f->len;
    LynBuf b;
    lynbuf_init_cap(&b, f->len + 4096);
    /* one pass: a value that contains a placeholder's name stays as it is */
    while (s < end) {
        const char *hit = NULL;
        size_t which = 0;
        for (const char *p = s; p < end && !hit; p++) {
            if (*p != '_' || p + 1 >= end || p[1] != '_') continue;
            for (size_t i = 0; i < n; i++) {
                size_t kl = strlen(keys[i]);
                if ((size_t)(end - p) >= kl && memcmp(p, keys[i], kl) == 0) { hit = p; which = i; break; }
            }
        }
        if (!hit) { lynbuf_append(&b, s, (size_t)(end - s)); break; }
        lynbuf_append(&b, s, (size_t)(hit - s));
        lynbuf_puts(&b, vals[which]);
        s = hit + strlen(keys[which]);
    }
    if (len_out) *len_out = b.len;
    return b.data ? lynbuf_steal(&b) : lyn_strdup("");
}

/* The length of the UTF-8 character at s, or 0 when these bytes are none */
static size_t utf8_at(const unsigned char *s, size_t left) {
    if (s[0] < 0x80) return 1;
    size_t n = s[0] >= 0xF0 && s[0] <= 0xF4 ? 4 : s[0] >= 0xE0 && s[0] < 0xF0 ? 3 : s[0] >= 0xC2 && s[0] < 0xE0 ? 2 : 0;
    if (!n || n > left) return 0;
    for (size_t i = 1; i < n; i++) if ((s[i] & 0xC0) != 0x80) return 0;
    if ((s[0] == 0xE0 && s[1] < 0xA0) || (s[0] == 0xED && s[1] > 0x9F) || (s[0] == 0xF0 && s[1] < 0x90) || (s[0] == 0xF4 && s[1] > 0x8F)) return 0;
    return n;
}

/* v as JSON that is UTF-8 whatever its texts hold: what isn't becomes U+FFFD */
static char *clean_json(const LynVal *v) {
    char *js = lyn_json_stringify(v);
    size_t len = strlen(js), i = 0;
    while (i < len) { size_t n = utf8_at((const unsigned char *)js + i, len - i); if (!n) break; i += n; }
    if (i == len) return js;
    LynBuf b;
    lynbuf_init_cap(&b, len + 64);
    lynbuf_append(&b, js, i);
    while (i < len) {
        size_t n = utf8_at((const unsigned char *)js + i, len - i);
        if (n) lynbuf_append(&b, js + i, n); else lynbuf_puts(&b, "\xEF\xBF\xBD");
        i += n ? n : 1;
    }
    free(js);
    return lynbuf_steal(&b);
}

/* JavaScript has whole numbers up to 2^53 - 1: a larger one, such as an id, goes as text, which nothing rounds */
static void large_ints_as_text(LynVal *v) {
    if (!v) return;
    if (v->type == LYN_ARR) for (size_t i = 0; i < v->u.a.len; i++) large_ints_as_text(v->u.a.items[i]);
    else if (v->type == LYN_OBJ) for (size_t i = 0; i < v->u.o.len; i++) large_ints_as_text(v->u.o.entries[i].val);
    else if (v->type == LYN_INT && (v->u.i > 9007199254740991 || v->u.i < -9007199254740991)) {
        char t[24];
        snprintf(t, sizeof(t), "%lld", (long long)v->u.i);
        v->type = LYN_STR; /* (a number holds nothing that has to be freed) */
        v->u.s.ptr = lyn_strdup(t);
        v->u.s.len = strlen(t);
    }
}

void lyn_dev_reply(LynHttpResponse *resp, int status, LynVal *v) {
    large_ints_as_text(v);
    char *js = clean_json(v);
    lyn_http_resp_set_body(resp, status, "application/json; charset=utf-8", js, strlen(js));
    free(js);
    lyn_free(v);
}

static LynVal *shown_cell(const char *column, const LynVal *v) {
    if (v->type == LYN_NULL) return NULL;
    if (lyn_db_is_secret_column(column)) return lyn_str("[hidden]");
    if (v->type != LYN_STR) return NULL;
    const unsigned char *s = (const unsigned char *)v->u.s.ptr;
    size_t len = v->u.s.len, i = 0;
    while (i < len) { size_t n = utf8_at(s + i, len - i); if (!n) break; i += n; }
    if (i == len) return NULL;
    char digits[24], out[160];
    int nd = snprintf(digits, sizeof(digits), "%zu", len), w = snprintf(out, sizeof(out), "binary, ");
    for (int k = 0; k < nd; k++) { if (k && (nd - k) % 3 == 0) out[w++] = ','; out[w++] = digits[k]; }
    w += snprintf(out + w, sizeof(out) - (size_t)w, " bytes: 0x");
    for (size_t k = 0; k < len && k < 32; k++) w += snprintf(out + w, sizeof(out) - (size_t)w, "%02x", s[k]);
    if (len > 32) snprintf(out + w, sizeof(out) - (size_t)w, "...");
    return lyn_str(out);
}

void lyn_dev_cells(LynVal *rows) {
    for (size_t i = 0; rows && rows->type == LYN_ARR && i < rows->u.a.len; i++) {
        LynVal *row = rows->u.a.items[i];
        for (size_t c = 0; row->type == LYN_OBJ && c < row->u.o.len; c++) {
            LynVal *other = shown_cell(row->u.o.entries[c].key, row->u.o.entries[c].val);
            if (other) lyn_obj_set(row, row->u.o.entries[c].key, other);
        }
    }
}

char *lyn_script_json(const LynVal *v) {
    char *js = clean_json(v);
    LynBuf b;
    lynbuf_init(&b);
    bool in_str = false;
    for (const char *p = js; p && *p; p++) {
        char c = *p;
        if (in_str && c == '\\') {
            if (p[1] == '"') { lynbuf_puts(&b, "\\u0022"); p++; continue; }
            lynbuf_putc(&b, c);
            if (p[1]) lynbuf_putc(&b, *++p);
            continue;
        }
        if (c == '"') { in_str = !in_str; lynbuf_putc(&b, c); continue; }
        if (c == '<') lynbuf_puts(&b, "\\u003C");
        else if (c == '>') lynbuf_puts(&b, "\\u003E");
        else if (c == '&') lynbuf_puts(&b, "\\u0026");
        else if (c == '\'') lynbuf_puts(&b, "\\u0027");
        else lynbuf_putc(&b, c);
    }
    free(js);
    return b.data ? lynbuf_steal(&b) : lyn_strdup("null");
}

/* =========================================================================
 * Host, Origin and peer
 * ========================================================================= */

void lyn_host_name(const char *host, char *out, size_t cap) {
    size_t w = 0;
    out[0] = '\0';
    if (!host || strlen(host) >= cap) return; /* no name is that long, and a piece of it is another name */
    while (*host == ' ') host++;
    if (*host == '[') {
        const char *close = strchr(host, ']');
        if (!close) { snprintf(out, cap, "%s", host); return; }
        for (const char *p = host + 1; p < close && w + 1 < cap; p++) out[w++] = (char)tolower((unsigned char)*p);
    } else {
        const char *colon = strchr(host, ':');
        /* more than one ':' without brackets: an IPv6 address as it is */
        const char *stop = colon && !strchr(colon + 1, ':') ? colon : host + strlen(host);
        for (const char *p = host; p < stop && w + 1 < cap; p++) out[w++] = (char)tolower((unsigned char)*p);
    }
    while (w && (out[w - 1] == '.' || out[w - 1] == ' ')) w--;
    out[w] = '\0';
}

bool lyn_host_is_local_name(const char *name) {
    if (!*name) return false;
    size_t n = strlen(name);
    if (strcmp(name, "localhost") == 0 || (n > 10 && strcmp(name + n - 10, ".localhost") == 0)) return true;
    unsigned char buf[16];
    return inet_pton(AF_INET, name, buf) == 1 || inet_pton(AF_INET6, name, buf) == 1;
}

/* 127.0.0.0/8, ::1 or ::ffff:127.0.0.1, however they are written */
static bool is_loopback_address(const char *a) {
    static const unsigned char LOOP[16] = {[15] = 1}, MAPPED[12] = {[10] = 0xFF, [11] = 0xFF};
    unsigned char b4[4], b6[16];
    if (inet_pton(AF_INET, a, b4) == 1) return b4[0] == 127;
    if (strchr(a, '%') || inet_pton(AF_INET6, a, b6) != 1) return false; /* (macOS also reads "::1%en0") */
    return memcmp(b6, LOOP, 16) == 0 || (memcmp(b6, MAPPED, 12) == 0 && b6[12] == 127);
}

bool lyn_host_is_this_computer(const char *name) {
    size_t n = strlen(name);
    return strcmp(name, "localhost") == 0 || (n > 10 && strcmp(name + n - 10, ".localhost") == 0) || is_loopback_address(name);
}

bool lyn_host_in_env_list(const LynApp *app, const char *env_key, const char *name) {
    const char *list = app ? lyn_env_get(&app->env, env_key, "") : getenv(env_key);
    if (!list || !*name) return false;
    char item[256];
    for (const char *p = list; *p;) {
        while (*p == ',' || *p == ' ') p++;
        size_t n = 0;
        while (p[n] && p[n] != ',') n++;
        size_t w = 0;
        for (size_t i = 0; i < n && w + 1 < sizeof(item); i++) if (p[i] != ' ') item[w++] = (char)tolower((unsigned char)p[i]);
        item[w] = '\0';
        char clean[256];
        lyn_host_name(item, clean, sizeof(clean));
        if (*clean && strcmp(clean, name) == 0) return true;
        p += n;
    }
    return false;
}

bool lyn_host_asked_is_this_computer(const LynVal *req) {
    const char *host = lyn_http_header(lyn_obj_get(req, "headers"), "Host");
    char name[256];
    if (!host || !host[strspn(host, " \t")]) return true;
    lyn_host_name(host, name, sizeof(name));
    return lyn_host_is_this_computer(name);
}

/* p..e without the characters of cut around it */
static void trim_to(const char **p, const char **e, const char *cut) {
    while (*p < *e && strchr(cut, **p)) (*p)++;
    while (*e > *p && strchr(cut, (*e)[-1])) (*e)--;
}

static bool is_loopback(const char *p, const char *e) {
    char a[64];
    trim_to(&p, &e, " \t");
    size_t n = (size_t)(e - p);
    if (n >= sizeof(a)) return false;
    for (size_t i = 0; i < n; i++) a[i] = (char)tolower((unsigned char)p[i]);
    a[n] = '\0';
    return strcmp(a, "localhost") == 0 || is_loopback_address(a);
}

/* ":4711", or nothing */
static bool is_port_or_nothing(const char *p, const char *e) {
    if (p == e) return true;
    if (*p++ != ':' || p == e) return false;
    while (p < e && isdigit((unsigned char)*p)) p++;
    return p == e;
}

/* One place the request came through: an address, 192.0.2.1:4711 or [2001:db8::1]:4711. Whatever else it says
 * ("unknown", "_hidden", an address and more) is another computer: a quote that the visitor left open can swallow what
 * the proxy added after it. */
static bool hop_is_remote(const char *p, const char *e) {
    trim_to(&p, &e, " \t\"");
    if (p == e) return false;
    const char *from = p, *to = e, *rest = NULL;
    if (*p == '[') {
        to = memchr(p, ']', (size_t)(e - p));
        from = p + 1;
        rest = to ? to + 1 : NULL;
    } else rest = to = memchr(p, ':', (size_t)(e - p));
    if (!rest || !is_port_or_nothing(rest, e)) { from = p; to = e; } /* ::1 as it is, or no address at all */
    return !is_loopback(from, to);
}

static bool any_hop_is_remote(const char *v) {
    for (;; v++) {
        size_t n = strcspn(v, ",");
        if (hop_is_remote(v, v + n)) return true;
        v += n;
        if (!*v) return false;
    }
}

static const char *skip_space(const char *p) {
    while (isspace((unsigned char)*p)) p++;
    return p;
}

/* The for= of a Forwarded header (RFC 7239), wherever one may begin: also in what an open quote would take in */
static bool forwarded_is_remote(const char *v) {
    for (const char *p = v; *p;) {
        const char *q = skip_space(p == v && *p != ',' && *p != ';' ? p : p + 1);
        bool begins = p == v || *p == ',' || *p == ';';
        if (!begins || lyn_strncasecmp(q, "for", 3) != 0 || *(q = skip_space(q + 3)) != '=') { p++; continue; }
        q = skip_space(q + 1);
        const char *end = *q == '"' ? strchr(q + 1, '"') : NULL;
        if (end) end++;
        else for (end = q; *end && *end != ';' && *end != ',' && !isspace((unsigned char)*end);) end++;
        if (hop_is_remote(q, end)) return true;
        p = end;
    }
    return false;
}

/* X-Forwarded-Host: a tunnel that asks for localhost names here what the visitor asked for */
static bool names_another_host(const char *v, const char *host) {
    char own[256], item[256], name[256];
    lyn_host_name(host, own, sizeof(own));
    for (;; v++) {
        size_t n = strcspn(v, ",");
        const char *p = v, *e = v + n;
        trim_to(&p, &e, " \t\"");
        if (p < e) {
            if ((size_t)(e - p) >= sizeof(item)) return true;
            memcpy(item, p, (size_t)(e - p));
            item[e - p] = '\0';
            lyn_host_name(item, name, sizeof(name));
            if (!lyn_host_is_this_computer(name) && (!*name || strcmp(name, own) != 0)) return true;
        }
        v += n;
        if (!*v) return false;
    }
}

/* The header says that the request was made for someone elsewhere. low is its name in lower case, with '-' for whatever
 * isn't a letter or digit: some servers in between read X_Forwarded.For as X-Forwarded-For. */
static bool header_is_remote(const char *name, const char *low, const char *value, const char *host) {
    static const char *const ADDRESS[] = {"x-forwarded-for", "x-real-ip", "cf-connecting-ip", "true-client-ip", "x-client-ip",
                                          "x-cluster-client-ip", "fly-client-ip"};
    if (name[strcspn(name, " \t\r\n\v\f")]) return true; /* no header has such a name: two lines that became one */
    size_t n = strlen(low);
    for (size_t i = 0; i < sizeof(ADDRESS) / sizeof(*ADDRESS); i++) {
        size_t k = strlen(ADDRESS[i]); /* (also at the end of a longer name: some servers join a line without a ':' to the next one) */
        if (n >= k && strcmp(low + n - k, ADDRESS[i]) == 0) return any_hop_is_remote(value);
    }
    if (strcmp(low, "forwarded") == 0) return forwarded_is_remote(value);
    return strcmp(low, "x-forwarded-host") == 0 && names_another_host(value, host);
}

bool lyn_visitor_is_local(const LynVal *req, char *why, size_t cap) {
    const LynVal *hdrs = lyn_obj_get(req, "headers");
    const char *peer = lyn_obj_get_str(req, "peer", lyn_obj_get_str(req, "ip", "")), *host = lyn_http_header(hdrs, "Host");
    if (why && cap) *why = '\0';
    for (size_t i = 0; hdrs && hdrs->type == LYN_OBJ && i < hdrs->u.o.len; i++) {
        const char *name = hdrs->u.o.entries[i].key, *value = lyn_as_str(hdrs->u.o.entries[i].val, "");
        value += strspn(value, " \t");
        if (!*value) continue;
        char *low = lyn_strdup(name);
        for (char *p = low; *p; p++) *p = isalnum((unsigned char)*p) ? (char)tolower((unsigned char)*p) : '-';
        bool remote = header_is_remote(name, low, value, host);
        if (remote && why) {
            for (char *p = low; *p; p++) if (p == low || p[-1] == '-') *p = (char)toupper((unsigned char)*p);
            snprintf(why, cap, ". This request is from another computer, or came through a proxy or tunnel (%.60s: %.100s): open it at "
                               "localhost, on the port `lyncpp serve` shows", low, value);
        }
        free(low);
        if (remote) return false;
    }
    return is_loopback(peer, peer + strlen(peer));
}

/* "http://Host:8080" -> host "host", port 8080 */
static bool split_origin(const char *origin, char *host, size_t cap, int *port) {
    const char *sep = strstr(origin, "://");
    if (!sep) return false;
    bool https = (size_t)(sep - origin) == 5 && lyn_strncasecmp(origin, "https", 5) == 0;
    bool http = (size_t)(sep - origin) == 4 && lyn_strncasecmp(origin, "http", 4) == 0;
    if (!https && !http) return false;
    const char *h = sep + 3;
    char raw[300];
    size_t n = strcspn(h, "/?#");
    if (n >= sizeof(raw)) return false;
    memcpy(raw, h, n);
    raw[n] = '\0';
    lyn_host_name(raw, host, cap);
    const char *pc = raw[0] == '[' ? strstr(raw, "]:") : strrchr(raw, ':');
    if (raw[0] == '[' && pc) pc++;
    if (pc && raw[0] != '[' && strchr(raw, ':') != pc) pc = NULL;
    *port = pc ? atoi(pc + 1) : (https ? 443 : 80);
    return *host != '\0';
}

bool lyn_origin_mismatch(const LynVal *req) {
    LynVal *hdrs = lyn_obj_get(req, "headers");
    const char *origin = lyn_http_header(hdrs, "Origin");
    if (!origin || !*origin || strcmp(origin, "null") == 0) return false;
    char oh[256], hh[256];
    int op = 0;
    if (!split_origin(origin, oh, sizeof(oh), &op)) return true;
    const char *host = lyn_http_header(hdrs, "Host");
    if (!host || !*host) return true;
    lyn_host_name(host, hh, sizeof(hh));
    const char *pc = host[0] == '[' ? strstr(host, "]:") : strrchr(host, ':');
    if (host[0] == '[' && pc) pc++;
    if (pc && host[0] != '[' && strchr(host, ':') != pc) pc = NULL;
    bool https = lyn_strncasecmp(origin, "https:", 6) == 0;
    int hp = pc ? atoi(pc + 1) : (https ? 443 : 80);
    return strcmp(oh, hh) != 0 || op != hp;
}

/* The developer, and nothing else decides who may come in */
static bool is_developer(const LynApp *app, const LynVal *req) {
    return app && !lyn_env_is_prod(&app->env) && !*lyn_env_get(&app->env, "LYN_ADMIN_PASSWORD_HASH", "") &&
           !*lyn_env_get(&app->env, "LYN_ADMIN_PASSWORD", "") && lyn_visitor_is_local(req, NULL, 0);
}

bool lyn_quick_sign_in(const LynApp *app, const LynVal *req) { return is_developer(app, req) && lyn_host_asked_is_this_computer(req); }

bool lyn_quick_sign_in_elsewhere(const LynApp *app, const LynVal *req) { return is_developer(app, req) && !lyn_host_asked_is_this_computer(req); }

/* =========================================================================
 * What a call sends
 * ========================================================================= */

bool lyn_body_is_object(LynVal *req) {
    const LynVal *raw = lyn_obj_get(req, "raw_body");
    if (!raw || raw->type != LYN_STR) return true; /* (made by a test, not read from a connection) */
    size_t at = 0;
    while (at < raw->u.s.len && isspace((unsigned char)raw->u.s.ptr[at])) at++;
    LynVal *b = at == raw->u.s.len ? lyn_obj() : lyn_json_parse_ex(raw->u.s.ptr, raw->u.s.len, LYN_JSON_MAX_SIZE, LYN_JSON_MAX_DEPTH, NULL, 0);
    bool ok = b && b->type == LYN_OBJ;
    if (ok) lyn_obj_set(req, "body", b); else lyn_free(b);
    return ok;
}

const LynVal *lyn_body(const LynVal *req) {
    static LynVal EMPTY = {.type = LYN_OBJ};
    const LynVal *b = lyn_obj_get(req, "body");
    return b && b->type == LYN_OBJ ? b : &EMPTY;
}

char *lyn_body_text(const LynVal *body, const char *key, char *err, size_t cap) {
    const LynVal *v = lyn_obj_get(body, key);
    if (!v || v->type == LYN_NULL) return lyn_strdup("");
    if (v->type == LYN_STR && strlen(v->u.s.ptr) == v->u.s.len) return lyn_trim_alloc(v->u.s.ptr);
    if (v->type == LYN_INT || v->type == LYN_DOUBLE) return lyn_to_cstr_alloc(v);
    if (!*err) snprintf(err, cap, v->type == LYN_STR ? "\"%s\" can't hold a NUL character" : "\"%s\" has to be text", key);
    return lyn_strdup("");
}

bool lyn_body_flag(const LynVal *body, const char *key, char *err, size_t cap) {
    const LynVal *v = lyn_obj_get(body, key);
    if (!v || v->type == LYN_NULL) return false;
    if (v->type == LYN_BOOL) return v->u.b;
    if (v->type == LYN_INT && (v->u.i == 0 || v->u.i == 1)) return v->u.i == 1;
    if (v->type == LYN_STR && (!v->u.s.len || strcmp(v->u.s.ptr, "0") == 0 || strcmp(v->u.s.ptr, "1") == 0)) return v->u.s.len && *v->u.s.ptr == '1';
    if (!*err) snprintf(err, cap, "\"%s\" has to be true or false", key);
    return false;
}

int64_t lyn_body_int(const LynVal *body, const char *key, int64_t fallback, int64_t min, char *err, size_t cap) {
    const LynVal *v = lyn_obj_get(body, key);
    if (!v || v->type == LYN_NULL || (v->type == LYN_STR && !v->u.s.len)) return fallback;
    if (v->type == LYN_INT && v->u.i >= min) return v->u.i;
    if (v->type == LYN_STR && strlen(v->u.s.ptr) == v->u.s.len && (isdigit((unsigned char)*v->u.s.ptr) || *v->u.s.ptr == '-')) {
        char *end = NULL;
        errno = 0;
        long long n = strtoll(v->u.s.ptr, &end, 10);
        if (!errno && !*end && n >= min) return (int64_t)n;
    }
    if (!*err) snprintf(err, cap, "\"%s\" has to be a whole number, %lld or more", key, (long long)min);
    return fallback;
}

/* =========================================================================
 * The app's accounts
 * ========================================================================= */

LynVal *lyn_accounts_list(const LynApp *app, int limit) {
    char tbl[97];
    if (!lyn_app_accounts_table(app, tbl)) return lyn_arr();
    const char *idc = lyn_obj_get_str(lyn_obj_get(app->config, "auth"), "id", "id");
    for (const char *p = idc; *p; p++) if (!isalnum((unsigned char)*p) && *p != '_') idc = "id";
    char sql[320];
    snprintf(sql, sizeof(sql), "SELECT * FROM \"%s\" ORDER BY \"%s\" ASC LIMIT %d", tbl, idc, limit > 0 ? limit : 50);
    LynVal *rows = lyn_db_query(app->db, sql, NULL);
    lyn_db_drop_secrets(rows);
    for (size_t i = 0; i < lyn_arr_len(rows); i++) {
        LynVal *r = lyn_arr_get(rows, i);
        if (strcmp(idc, "id") != 0 && !lyn_obj_has(r, "id")) lyn_obj_set(r, "id", lyn_clone(lyn_obj_get(r, idc)));
        if (!lyn_obj_has(r, "name")) {
            if (lyn_obj_has(r, "full_name")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "full_name")));
            else if (lyn_obj_has(r, "username")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "username")));
            else if (lyn_obj_has(r, "email")) lyn_obj_set(r, "name", lyn_clone(lyn_obj_get(r, "email")));
        }
    }
    return rows;
}
