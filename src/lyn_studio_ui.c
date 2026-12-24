/* Studio's UI & Generator tab: the kit (catalog, add), the CRUD generator, bundles (export, install) and the Online
 * Explorer of components on GitHub (remote, preview, demo, install). Studio's guards have run before any of this
 * (lyn_studio.c). Files are only written below the project's components and pages folders. */
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE /* realpath, in glibc */
#define _POSIX_C_SOURCE 200809L
#include "lyn_http.h"
#include "lyn_activity.h"
#include "lyn_core.h"
#include "lyn_compiler.h"
#include "lyn_crypto.h"
#include "lyn_devtools.h"
#include "lyn_lang.h"
#include "lyn_make.h"
#include "lyn_project.h"
#include "lyn_runtime_files.h"
#include "lyn_sandbox.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <libproc.h>
#include <mach-o/dyld.h>
#endif

#define REMOTE_MAX_BYTES (5 * 1024 * 1024)
#define REMOTE_CACHE_TTL 300
#define REMOTE_COMMIT_TTL 60
#define LOCK_FILE "lyn-ui.lock.json"

static int cmp_str_vals(const void *a, const void *b) {
    return strcmp(lyn_as_str(*(LynVal *const *)a, ""), lyn_as_str(*(LynVal *const *)b, ""));
}

static void reply(LynHttpResponse *resp, int status, LynVal *v) { lyn_dev_reply(resp, status, v); }

static void fail(const LynApp *app, LynHttpResponse *resp, int status, const char *msg) { lyn_studio_fail(app, resp, status, msg); }

/* The fields of a call that have to be text (bit i of flags: the i-th is a true/false). False: one of them is something
 * else, and the call is answered. */
static bool typed(const LynApp *app, const LynVal *b, LynHttpResponse *resp, const char *const *texts, const char *const *flags) {
    char err[160] = "";
    for (int i = 0; texts[i]; i++) free(lyn_body_text(b, texts[i], err, sizeof(err)));
    for (int i = 0; flags[i]; i++) lyn_body_flag(b, flags[i], err, sizeof(err));
    if (*err) fail(app, resp, 422, err);
    return !*err;
}
#define TYPED(b, resp, texts, flags) typed(app, b, resp, (const char *const[]){texts, NULL}, (const char *const[]){flags, NULL})
#define EACH(...) __VA_ARGS__

static bool flag_of(const LynVal *b, const char *key) { char ignored[160] = ""; return lyn_body_flag(b, key, ignored, sizeof(ignored)); }

/* A trimmed copy of a text field of o */
static char *field(const LynVal *o, const char *k) { char ignored[160] = ""; return lyn_body_text(o, k, ignored, sizeof(ignored)); }

static bool ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

static bool is_file(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }

static const char *components_dir(LynApp *app) { return app->paths->components; }

/* =========================================================================
 * Component sources
 * ========================================================================= */

/* A component or file name: a letter, then letters, digits, _ and -, at most 64 */
static bool safe_name(const char *n) {
    if (!n || !isalpha((unsigned char)n[0]) || strlen(n) > 64) return false;
    for (const char *p = n; *p; p++) if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') return false;
    return true;
}

/* Reads a source alone (the C++ compiler doesn't run): the short names of its components, or NULL with why */
static LynVal *components_of(const char *src, const char *file, char *err, size_t cap) {
    LynCompileResult *res = lyn_compile_source(src, file);
    if (!res) { snprintf(err, cap, "%s can't be read", file); return NULL; }
    if (!res->ok) {
        const LynVal *e = lyn_arr_get(res->errors, 0);
        snprintf(err, cap, "%s doesn't compile: line %lld: %s", file, (long long)lyn_obj_get_int(e, "line", 0), lyn_obj_get_str(e, "message", ""));
        lyn_compile_free(res);
        return NULL;
    }
    const LynVal *comps = lyn_obj_get(res->ast, "components");
    LynVal *names = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(comps); i++) lyn_arr_push(names, lyn_str(lyn_obj_get_str(lyn_arr_get(comps, i), "short", "")));
    lyn_compile_free(res);
    if (!lyn_arr_len(names)) { lyn_free(names); snprintf(err, cap, "There is no component in %s", file); return NULL; }
    return names;
}

/* Whether the project still compiles with src as path; why not in err. A component that uses one the project doesn't have
 * would stop the whole app. */
static bool fits_project(LynApp *app, const char *path, const char *src, char *err, size_t cap) {
    LynVal *files = lyn_arr(), *helpers = lyn_arr();
    lyn_project_sources(app->paths, files);
    lyn_c_helper_files(app->paths, helpers);
    size_t n = lyn_arr_len(files), nh = lyn_arr_len(helpers), at = n;
    const char **paths = (const char **)calloc(n + 2, sizeof(char *)), **sources = (const char **)calloc(n + 2, sizeof(char *)), **hs = (const char **)calloc(nh + 1, sizeof(char *));
    for (size_t i = 0; i < n; i++) if (strcmp(paths[i] = lyn_as_str(lyn_arr_get(files, i), ""), path) == 0) at = i;
    for (size_t i = 0; i < nh; i++) hs[i] = lyn_as_str(lyn_arr_get(helpers, i), "");
    paths[at] = path;
    sources[at] = src;
    if (at == n) n++;
    LynCompileResult **res = lyn_compile_files(app->root_dir, paths, sources, n, hs, nh);
    const LynVal *e = lyn_arr_get(res[at]->errors, 0);
    if (e) snprintf(err, cap, "It doesn't fit this project: line %lld: %s", (long long)lyn_obj_get_int(e, "line", 0), lyn_obj_get_str(e, "message", ""));
    bool ok = !e;
    for (size_t i = 0; i < n; i++) lyn_compile_free(res[i]);
    free(res);
    free(paths);
    free(sources);
    free(hs);
    lyn_free(files);
    lyn_free(helpers);
    return ok;
}

/* The components of the project a file uses, by their whole names, sorted; those of the file itself aren't among them */
static LynVal *required_by(LynApp *app, const char *rel) {
    LynVal *g = lyn_app_graph(app->root_dir, app->config), *home = lyn_obj(), *names = lyn_obj(), *out = lyn_arr();
    const LynVal *comps = lyn_obj_get(g, "components");
    for (size_t i = 0; i < lyn_arr_len(comps); i++) lyn_obj_set_str(home, lyn_obj_get_str(lyn_arr_get(comps, i), "id", ""), lyn_obj_get_str(lyn_arr_get(comps, i), "file", ""));
    for (size_t i = 0; i < lyn_arr_len(comps); i++) {
        const LynVal *c = lyn_arr_get(comps, i), *renders = lyn_obj_get(c, "renders");
        if (strcmp(lyn_obj_get_str(c, "file", ""), rel) != 0) continue;
        for (size_t j = 0; j < lyn_arr_len(renders); j++) {
            const char *id = lyn_obj_get_str(lyn_arr_get(renders, j), "component", ""), *at = lyn_obj_get_str(home, id, "");
            if (*at && strcmp(at, rel) != 0) lyn_obj_set_bool(names, id, true);
        }
    }
    for (size_t i = 0; i < names->u.o.len; i++) lyn_arr_push(out, lyn_str(names->u.o.entries[i].key));
    if (lyn_arr_len(out) > 1) qsort(out->u.a.items, lyn_arr_len(out), sizeof(LynVal *), cmp_str_vals);
    lyn_free(names);
    lyn_free(home);
    lyn_free(g);
    return out;
}

/* What a bundle says it needs (its "requires") and the project doesn't have, with commas; "" for nothing. To free */
static char *missing_from(LynApp *app, const LynVal *requires) {
    LynBuf b;
    lynbuf_init(&b);
    lynbuf_puts(&b, "");
    if (!requires || requires->type != LYN_ARR) return lynbuf_steal(&b);
    LynVal *g = lyn_app_graph(app->root_dir, app->config);
    const LynVal *comps = lyn_obj_get(g, "components");
    for (size_t i = 0; i < lyn_arr_len(requires); i++) {
        const char *need = lyn_as_str(lyn_arr_get(requires, i), "");
        bool there = !*need;
        for (size_t j = 0; j < lyn_arr_len(comps) && !there; j++) there = strcmp(lyn_obj_get_str(lyn_arr_get(comps, j), "id", ""), need) == 0;
        if (!there) lynbuf_appendf(&b, "%s%s", b.len ? ", " : "", need);
    }
    lyn_free(g);
    return lynbuf_steal(&b);
}

/* Writes dir/<name> with the end it has there, or ext; status 409 when it is there and force isn't set */
static bool write_new(const char *dir, const char *name, const char *ext, const char *src, bool force, char *path, size_t pcap, int *status, char *err, size_t cap) {
    if (!safe_name(name)) { *status = 422; snprintf(err, cap, "\"%s\" isn't a component name: letters, digits, _ and -", name); return false; }
    if (!lyn_source_target(dir, name, ext, path, pcap)) { *status = 422; snprintf(err, cap, "The path is too long"); return false; }
    if (!force && access(path, F_OK) == 0) { *status = 409; snprintf(err, cap, "%s is already there: tick Overwrite to replace it", name); return false; }
    if (!lyn_mkdir_p(dir) || !lyn_write_file_atomic(path, src, strlen(src), 0644)) { *status = 500; snprintf(err, cap, "%s can't be written", path); return false; }
    return true;
}

/* Validates, puts in the components namespace and writes a component; the path, or NULL. requires: what its bundle says it
 * needs, or NULL */
static char *install_source(LynApp *app, const char *name, const char *src, const LynVal *requires, bool force, int *status, char *err, size_t cap) {
    char file[96], path[PATH_MAX];
    snprintf(file, sizeof(file), "%.64s%s", name, app->paths->ext);
    LynVal *comps = components_of(src, file, err, cap); /* first as it is: then an error has the line of its author */
    char *final = comps ? lyn_move_to_namespace(src, file, LYN_COMPONENTS_NAMESPACE, err, cap) : NULL;
    if (!final) { lyn_free(comps); *status = 422; return NULL; }
    lyn_free(comps);
    lyn_source_target(components_dir(app), name, app->paths->ext, path, sizeof(path));
    char why[400] = "";
    if (safe_name(name) && (force || access(path, F_OK) != 0) && !fits_project(app, path, final, why, sizeof(why))) {
        char *missing = missing_from(app, requires);
        if (*missing) snprintf(err, cap, "%s needs %.300s, which this project doesn't have: install that first (%s)", name, missing, why);
        else snprintf(err, cap, "%s: %s", name, why);
        free(missing);
        free(final);
        *status = 422;
        return NULL;
    }
    bool ok = write_new(components_dir(app), name, app->paths->ext, final, force, path, sizeof(path), status, err, cap);
    free(final);
    return ok ? lyn_strdup(path) : NULL;
}

static void installed_answer(LynApp *app, LynHttpResponse *resp, const char *path) {
    LynVal *o = lyn_obj();
    lyn_obj_set_bool(o, "ok", true);
    lyn_obj_set_str(o, "path", lyn_paths_rel(app->paths, path));
    lyn_obj_set_str(o, "namespace", LYN_COMPONENTS_NAMESPACE);
    reply(resp, 200, o);
}

/* =========================================================================
 * The kit: catalog, add
 * ========================================================================= */

static void api_catalog(LynApp *app, LynHttpResponse *resp) {
    LynVal *kit = lyn_uikit_catalog(), *catalog = lyn_arr(), *fw = lyn_port_framework(app->paths->ext);
    for (size_t i = 0; i < lyn_arr_len(kit); i++) {
        const LynVal *k = lyn_arr_get(kit, i);
        const char *name = lyn_obj_get_str(k, "name", "");
        char path[PATH_MAX];
        lyn_source_target(components_dir(app), name, app->paths->ext, path, sizeof(path));
        LynVal *o = lyn_obj(), *tags = lyn_arr();
        lyn_arr_push(tags, lyn_str(lyn_obj_get_str(k, "category", "")));
        lyn_obj_set_str(o, "name", name);
        lyn_obj_set_str(o, "version", lyn_obj_get_str(fw, "version", "1.0.0")); /* the kit comes with this version of Lyn C++ */
        lyn_obj_set_str(o, "category", lyn_obj_get_str(k, "category", ""));
        lyn_obj_set_str(o, "description", lyn_obj_get_str(k, "description", ""));
        lyn_obj_set(o, "tags", tags);
        lyn_obj_set_bool(o, "installed", is_file(path));
        lyn_arr_push(catalog, o);
    }
    lyn_free(kit);
    lyn_free(fw);
    LynVal *tables = lyn_arr(), *files = lyn_arr();
    LynVal *names = app->db ? lyn_db_tables(app->db) : lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(names); i++) {
        const char *t = lyn_as_str(lyn_arr_get(names, i), "");
        if (strncmp(t, "lyn_", 4) != 0 && strncmp(t, "_lyn_", 5) != 0) lyn_arr_push(tables, lyn_str(t));
    }
    lyn_free(names);
    LynVal *all = lyn_arr();
    lyn_project_sources(app->paths, all);
    for (size_t i = 0; i < lyn_arr_len(all); i++) lyn_arr_push(files, lyn_str(lyn_paths_rel(app->paths, lyn_as_str(lyn_arr_get(all, i), ""))));
    lyn_free(all);
    LynVal *o = lyn_obj();
    lyn_obj_set(o, "catalog", catalog);
    lyn_obj_set_str(o, "componentsDir", lyn_paths_rel(app->paths, components_dir(app)));
    lyn_obj_set_str(o, "componentsNamespace", LYN_COMPONENTS_NAMESPACE);
    lyn_obj_set(o, "tables", tables);
    lyn_obj_set(o, "files", files);
    reply(resp, 200, o);
}

static void api_add(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    if (!TYPED(lyn_body(rc->req), resp, EACH("name"), EACH("force"))) return;
    char *name = field(lyn_body(rc->req), "name"), err[512] = "";
    if (!*name) { free(name); fail(app, resp, 400, "Component name is required"); return; }
    /* the kit's own spelling, whatever case was asked for */
    LynVal *kit = lyn_uikit_catalog();
    const char *found = NULL;
    for (size_t i = 0; i < lyn_arr_len(kit) && !found; i++)
        if (lyn_strcasecmp(lyn_obj_get_str(lyn_arr_get(kit, i), "name", ""), name) == 0) found = lyn_obj_get_str(lyn_arr_get(kit, i), "name", "");
    char *src = found ? lyn_uikit_scaffold(found) : NULL;
    if (!src) {
        LynBuf b;
        lynbuf_init(&b);
        lynbuf_appendf(&b, "Unknown UI component '%s'. Available:", name);
        for (size_t i = 0; i < lyn_arr_len(kit); i++) lynbuf_appendf(&b, "%s %s", i ? "," : "", lyn_obj_get_str(lyn_arr_get(kit, i), "name", ""));
        fail(app, resp, 404, b.data);
        lynbuf_free(&b);
    } else {
        int status = 500;
        char *path = install_source(app, found, src, NULL, flag_of(lyn_body(rc->req), "force"), &status, err, sizeof(err));
        if (path) installed_answer(app, resp, path);
        else fail(app, resp, status, err);
        free(path);
    }
    free(src);
    lyn_free(kit);
    free(name);
}

/* =========================================================================
 * Bundles: export, install (schema lyn-ui/v1, the same as every Lyn port's)
 * ========================================================================= */

/* The project's own source file at rel, as an absolute real path; NULL when it isn't one */
static char *project_file(LynApp *app, const char *rel) {
    if (!*rel || strstr(rel, "..") || rel[0] == '/' || !lyn_source_end(rel)) return NULL;
    char abs[PATH_MAX], real[PATH_MAX];
    snprintf(abs, sizeof(abs), "%s/%s", app->root_dir, rel);
    if (!realpath(abs, real)) return NULL;
    LynVal *files = lyn_arr();
    lyn_project_sources(app->paths, files);
    bool known = false;
    for (size_t i = 0; i < lyn_arr_len(files) && !known; i++) {
        char r2[PATH_MAX];
        known = realpath(lyn_as_str(lyn_arr_get(files, i), ""), r2) && strcmp(r2, real) == 0;
    }
    lyn_free(files);
    return known ? lyn_strdup(real) : NULL;
}

static void api_export(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    const LynVal *b = lyn_body(rc->req);
    if (!TYPED(b, resp, EACH("file", "name", "version", "author", "description"), NULL)) return;
    char *rel = field(b, "file"), err[512] = "";
    while (*rel == '/') memmove(rel, rel + 1, strlen(rel));
    if (!*rel || strstr(rel, "..")) { fail(app, resp, 400, !*rel ? "Component path is required" : "A path inside the project is needed, without .."); free(rel); return; }
    char *real = project_file(app, rel);
    LynVal *requires = real ? required_by(app, lyn_paths_rel(app->paths, real)) : lyn_arr();
    free(rel);
    if (!real) { lyn_free(requires); fail(app, resp, 404, "Only " LYN_EXT " and " LYN_EXT_SHORT " files inside the project's source folders can be exported"); return; }
    char *src = lyn_read_file_alloc(real, NULL);
    const char *base = strrchr(real, '/') ? strrchr(real, '/') + 1 : real;
    LynVal *comps = src ? components_of(src, base, err, sizeof(err)) : NULL;
    if (!comps) { lyn_free(requires); free(real); free(src); fail(app, resp, 422, *err ? err : "The file can't be read"); return; }
    char stem[96];
    snprintf(stem, sizeof(stem), "%.*s", (int)(strlen(base) - lyn_source_end(base)), base);
    char *name = field(b, "name"), *version = field(b, "version"), *author = field(b, "author"), *desc = field(b, "description");
    LynVal *bundle = lyn_obj(), *tags = lyn_arr();
    lyn_obj_set_str(bundle, "schema", "lyn-ui/v1");
    lyn_obj_set_str(bundle, "name", *name ? name : stem);
    lyn_obj_set_str(bundle, "version", *version ? version : "1.0.0");
    if (*desc) lyn_obj_set_str(bundle, "description", desc);
    else {
        char d[160];
        snprintf(d, sizeof(d), "Shareable Lyn UI component (%s)", *name ? name : stem);
        lyn_obj_set_str(bundle, "description", d);
    }
    lyn_obj_set_str(bundle, "author", author);
    lyn_obj_set_str(bundle, "license", "MIT");
    lyn_arr_push(tags, lyn_str("lyn-ui"));
    lyn_obj_set(bundle, "tags", tags);
    lyn_obj_set(bundle, "components", comps);
    lyn_obj_set_str(bundle, "source", src);
    if (lyn_arr_len(requires)) lyn_obj_set(bundle, "requires", requires);
    else lyn_free(requires);
    LynVal *o = lyn_obj();
    lyn_obj_set_bool(o, "ok", true);
    lyn_obj_set(o, "bundle", bundle);
    reply(resp, 200, o);
    free(name); free(version); free(author); free(desc); free(real); free(src);
}

/* Installs a bundle (JSON text); the path, or NULL with status and err */
static char *install_bundle(LynApp *app, const char *json, size_t len, bool force, int *status, char *err, size_t cap) {
    LynVal *bundle = lyn_json_parse_ex(json, len, REMOTE_MAX_BYTES, 32, NULL, 0);
    char *path = NULL;
    if (!bundle || bundle->type != LYN_OBJ) { *status = 422; snprintf(err, cap, "Invalid .lyn-ui.json bundle: it isn't a JSON object"); }
    else if (strcmp(lyn_obj_get_str(bundle, "schema", ""), "lyn-ui/v1") != 0) { *status = 422; snprintf(err, cap, "Unsupported UI bundle schema (expected lyn-ui/v1)"); }
    else if (!*lyn_obj_get_str(bundle, "source", "")) { *status = 422; snprintf(err, cap, "UI bundle is missing component source"); }
    else path = install_source(app, lyn_obj_get_str(bundle, "name", ""), lyn_obj_get_str(bundle, "source", ""), lyn_obj_get(bundle, "requires"), force, status, err, cap);
    lyn_free(bundle);
    return path;
}

static void api_install(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    if (!TYPED(lyn_body(rc->req), resp, EACH("bundle"), EACH("force"))) return;
    char *json = field(lyn_body(rc->req), "bundle"), err[512] = "";
    if (!*json) { free(json); fail(app, resp, 400, "Paste a .lyn-ui.json bundle to install"); return; }
    int status = 500;
    char *path = install_bundle(app, json, strlen(json), flag_of(lyn_body(rc->req), "force"), &status, err, sizeof(err));
    if (path) installed_answer(app, resp, path);
    else fail(app, resp, status, err);
    free(path);
    free(json);
}

/* =========================================================================
 * The CRUD generator: a page with a table's rows, a form that adds one and Delete on each, and its server
 * functions. Without the table, a migration that makes it.
 * ========================================================================= */

typedef struct { char name[64]; char type[16]; bool nullable; } CrudField; /* nullable: left empty it is NULL */

static bool ident(const char *s) {
    if (!s || !(isalpha((unsigned char)*s) || *s == '_') || strlen(s) > 60) return false;
    for (const char *p = s; *p; p++) if (!isalnum((unsigned char)*p) && *p != '_') return false;
    return true;
}

/* A field becomes a variable in C++ and in the browser: not one of their words, nor a name the page has itself */
static bool field_name(const char *s, const char *fn, const char *comp) {
    static const char *const TAKEN[] = {"alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break", "case", "catch",
        "char", "char8_t", "char16_t", "char32_t", "class", "co_await", "co_return", "co_yield", "compl", "concept", "const", "consteval",
        "constexpr", "constinit", "const_cast", "continue", "decltype", "default", "delete", "do", "double", "dynamic_cast", "else", "enum",
        "explicit", "export", "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new",
        "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private", "protected", "public", "register", "reinterpret_cast",
        "requires", "return", "short", "signed", "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "template", "this",
        "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile",
        "wchar_t", "while", "xor", "xor_eq", "arguments", "async", "await", "debugger", "eval", "finally", "function", "import", "in",
        "instanceof", "let", "null", "of", "super", "typeof", "undefined", "var", "with", "yield", "EOF", "NAN", "NULL", "INFINITY", "assert",
        "errno", "linux", "major", "minor", "stderr", "stdin", "stdout", "unix", "std", "lyn", "app", "list", "error", "problem", "top", "add", "added",
        "remove", "id", "page", "e", "r", NULL};
    static const char *const OWN[] = {"_page", "_all", "_number", "_create", "_delete", NULL}, *const TYPES[] = {"", "Row", "Page", "List", NULL};
    if (!ident(s)) return false;
    char own[120];
    for (int i = 0; TAKEN[i]; i++) if (strcmp(TAKEN[i], s) == 0) return false;
    for (int i = 0; OWN[i]; i++) { snprintf(own, sizeof(own), "%s%s", fn, OWN[i]); if (strcmp(own, s) == 0) return false; }
    for (int i = 0; TYPES[i]; i++) { snprintf(own, sizeof(own), "%s%s", comp, TYPES[i]); if (strcmp(own, s) == 0) return false; }
    return !strstr(s, "__") && !(s[0] == '_' && isupper((unsigned char)s[1])); /* those belong to the compiler */
}

/* "name:string, price:float" (or "name, price") */
static int parse_fields(const char *spec, CrudField *out, int max, char *err, size_t cap) {
    int n = 0;
    char *copy = lyn_strdup(spec), *save = NULL;
    for (char *tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        char *t = lyn_trim_alloc(tok), *colon = strchr(t, ':');
        if (colon) *colon = '\0';
        char *name = lyn_trim_alloc(t), *type = lyn_trim_alloc(colon ? colon + 1 : "string");
        for (char *p = type; *p; p++) *p = (char)tolower((unsigned char)*p);
        bool again = false;
        for (int i = 0; i < n; i++) again = again || lyn_strcasecmp(out[i].name, name) == 0;
        if (*name && lyn_strcasecmp(name, "id") != 0) {
            if (!ident(name)) snprintf(err, cap, "\"%.80s\" isn't a column name: letters, digits and _", name);
            else if (again) snprintf(err, cap, "The field \"%s\" is here twice", name);
            else if (n >= max) snprintf(err, cap, "At most %d fields", max);
            else {
                snprintf(out[n].name, sizeof(out[n].name), "%s", name);
                static const char *const TYPES[][2] = {{"string", "string"}, {"text", "string"}, {"date", "string"}, {"datetime", "string"}, {"email", "string"}, {"url", "string"},
                    {"int", "int"}, {"integer", "int"}, {"float", "float"}, {"real", "float"}, {"decimal", "float"}, {"number", "float"}, {"bool", "bool"}, {"boolean", "bool"}, {NULL, NULL}};
                int t = 0;
                while (TYPES[t][0] && strcmp(TYPES[t][0], type) != 0) t++;
                if (!TYPES[t][0]) snprintf(err, cap, "The field %s has the type \"%.40s\", which isn't one of string, text, int, float, bool, date, datetime", name, type);
                else snprintf(out[n++].type, sizeof(out[0].type), "%s", TYPES[t][1]);
            }
        }
        free(t); free(name); free(type);
        if (*err) break;
    }
    free(copy);
    return *err ? -1 : n;
}

/* "order_items" -> "OrderItems" */
static void studly(const char *s, char *out, size_t cap) {
    size_t w = 0;
    bool up = true;
    for (const char *p = s; *p && w + 1 < cap; p++) {
        if (*p == '_' || *p == '-' || *p == ' ') { up = true; continue; }
        out[w++] = up ? (char)toupper((unsigned char)*p) : *p;
        up = false;
    }
    out[w] = '\0';
}

/* "first_name" -> "First name" */
static void label_of(const char *s, char *out, size_t cap) {
    size_t w = 0;
    for (const char *p = s; *p && w + 1 < cap; p++) out[w++] = *p == '_' ? ' ' : *p;
    out[w] = '\0';
    out[0] = (char)toupper((unsigned char)out[0]);
}

/* "OrderItems", "order_items" -> "order_items"; "ORDERS" -> "orders", "HTTPLog" -> "http_log" */
static void snake(const char *s, char *out, size_t cap) {
    size_t w = 0;
    for (const char *p = s; *p && w + 2 < cap; p++) {
        bool starts = isupper((unsigned char)*p) && p != s && (!isupper((unsigned char)p[-1]) || islower((unsigned char)p[1]));
        if (starts && w && out[w - 1] != '_') out[w++] = '_';
        out[w++] = (char)tolower((unsigned char)*p);
    }
    out[w] = '\0';
}

/* "Product" -> "products", "Category" -> "categories", "Box" -> "boxes", "order_items" stays */
static void table_of(const char *model, char *out, size_t cap) {
    snake(model, out, cap - 3);
    size_t n = strlen(out);
    char last = n ? out[n - 1] : 's', before = n > 1 ? out[n - 2] : 'a';
    if (last == 's') return;
    if (last == 'y' && !strchr("aeiou", before)) strcpy(out + n - 1, "ies");
    else strcpy(out + n, last == 'x' || last == 'z' || (last == 'h' && (before == 'c' || before == 's')) ? "es" : "s");
}

/* The file, component and title of a table that may have any name: "order-items" -> "order_items". Only this gets into the
 * generated source outside of its SQL. */
static void slug_of(const char *table, char *out, size_t cap) {
    size_t w = 0;
    for (const char *p = table; *p && w + 1 < cap; p++) {
        if (isalnum((unsigned char)*p)) out[w++] = *p;
        else if (w && out[w - 1] != '_') out[w++] = '_';
    }
    while (w && out[w - 1] == '_') w--;
    out[w] = '\0';
    if (isalpha((unsigned char)out[0])) return;
    char rest[80];
    snprintf(rest, sizeof(rest), "%s", out);
    snprintf(out, cap, *rest ? "table_%s" : "table%s", rest);
}

/* A name as the SQL in a C++ string has it: order-items -> \"order-items\" */
static char *sql_in_cpp(const char *name) {
    char *sql = lyn_db_name(name);
    LynBuf b;
    lynbuf_init(&b);
    for (const char *p = sql; *p; p++) { if (*p == '"' || *p == '\\') lynbuf_putc(&b, '\\'); lynbuf_putc(&b, *p); }
    free(sql);
    return lynbuf_steal(&b);
}

/* How a row is found again */
typedef struct {
    char column[64]; /* in SQL */
    char as[16];     /* what the page calls it: id, or row_id when the table has another column of that name */
    bool text;
} CrudKey;

#define P(...) lynbuf_appendf(&b, __VA_ARGS__)

static void crud_cells(LynBuf *out, const CrudKey *key, const CrudField *f, int nf, char var[][72]) {
    lynbuf_appendf(out, "<td>{r.%s}</td>", key->as);
    for (int i = 0; i < nf; i++) lynbuf_appendf(out, strcmp(f[i].type, "bool") == 0 ? "<td>{r.%s ? \"yes\" : \"no\"}</td>" : "<td>{r.%s}</td>", var[i]);
}

/* var: what the page calls a field (the field's own name, or f_<name> when that means something else there) */
static char *crud_source(const char *comp, const char *fn, const char *name, const char *slug, const char *route, const CrudKey *key, const CrudField *f, int nf, const char *left, const char *needed, bool virt, const char *auth) { /* auth: the line that says who may use the page and its functions, NULL for everybody */
    const char *guard = auth ? auth : "// @Public\n", *part = virt ? "List" : "Page", *make = virt ? "all" : "page";
    char title[96], var[32][72], *table = sql_in_cpp(name), *idcol = sql_in_cpp(key->column), order[160];
    label_of(slug, title, sizeof(title));
    snprintf(order, sizeof(order), key->text ? "%s" : "%s DESC", idcol);
    for (int i = 0; i < nf; i++) snprintf(var[i], sizeof(var[i]), "%s%s", field_name(f[i].name, fn, comp) ? "" : "f_", f[i].name);
    LynBuf b, cells, cols;
    lynbuf_init(&b); lynbuf_init(&cells); lynbuf_init(&cols);
    crud_cells(&cells, key, f, nf, var);
    lynbuf_puts(&cols, idcol);
    if (strcmp(idcol, key->as) != 0) lynbuf_appendf(&cols, " AS %s", key->as);
    for (int i = 0; i < nf; i++) {
        char *c = sql_in_cpp(f[i].name);
        lynbuf_appendf(&cols, ", %s", c);
        if (strcmp(f[i].name, var[i]) != 0) lynbuf_appendf(&cols, " AS %s", var[i]); /* (f_group, never a word of SQL) */
        free(c);
    }

    bool numbers = false;
    for (int i = 0; i < nf; i++) numbers = numbers || strcmp(f[i].type, "int") == 0 || strcmp(f[i].type, "float") == 0;
    P("%s#include <lyn/lyn.hpp>\n\n", numbers ? "#include <cerrno>\n#include <cmath>\n" : "");
    P(      "// The rows of the table %s, a form that adds one and Delete on each row.\n"
      "// Made by Lyn Studio's CRUD generator: it is the app's own file now, change it as you like.\n", slug);
    if (*left) P("// Left out, as they hold secrets or rights: %s.\n", left);
    if (*needed) P("// A row can't be added without these, which have no default: %s. Set them in %s_create.\n", needed, fn);
    P("namespace app::pages {\n\n");
    P("// A row as the page shows it. Numbers are text here: NULL stays empty, and the browser rounds none\n"
      "struct %sRow {\n    std::string %s", comp, key->as);
    for (int i = 0; i < nf; i++) if (strcmp(f[i].type, "bool") != 0) P(", %s", var[i]);
    P(";\n");
    for (int i = 0; i < nf; i++) if (strcmp(f[i].type, "bool") == 0) P("    bool %s = false;\n", var[i]);
    P("};\nLYN_JSON(%sRow, %s", comp, key->as);
    for (int i = 0; i < nf; i++) P(", %s", var[i]);
    P(");\n\nstruct %s%s {\n    std::vector<%sRow> rows;\n    int64_t total = 0%s;\n};\nLYN_JSON(%s%s, rows, total%s);\n\n",
      comp, part, comp, virt ? "" : ", page = 1, last = 1", comp, part, virt ? "" : ", page, last");
    if (virt) {
        P("static %s%s %s_%s() {\n"
          "    const int64_t total = lyn::Db::scalarInt(\"SELECT COUNT(*) FROM %s\");\n"
          "    return {lyn::Db::query<%sRow>(\"SELECT %s FROM %s ORDER BY %s LIMIT 5000\"), total};\n}\n\n",
          comp, part, fn, make, table, comp, cols.data, table, order);
    } else {
        P("static %s%s %s_%s(int64_t page) {\n"
          "    const int64_t total = lyn::Db::scalarInt(\"SELECT COUNT(*) FROM %s\");\n"
          "    const int64_t last = std::max<int64_t>((total + 24) / 25, 1);\n"
          "    page = std::clamp<int64_t>(page, 1, last);\n"
          "    return {lyn::Db::query<%sRow>(\"SELECT %s FROM %s ORDER BY %s LIMIT 25 OFFSET ?\", {(page - 1) * 25}), total, page, last};\n}\n\n",
          comp, part, fn, make, table, comp, cols.data, table, order);
    }

    /* create (a number comes as the text that was typed: the browser would round a large one, and an empty field is none) */
    if (numbers) P("// What was typed for a number. An empty field is NULL where the column may be, else 0\n"
                   "static lyn::Json %s_number(const std::string& typed, const char* label, bool whole, bool optional) {\n"
                   "    if (typed.empty()) return optional ? lyn::Json() : lyn::Json(0);\n"
                   "    char* end = nullptr;\n    errno = 0;\n"
                   "    const int64_t n = whole ? std::strtoll(typed.c_str(), &end, 10) : 0;\n"
                   "    const double d = whole ? 0 : std::strtod(typed.c_str(), &end);\n"
                   "    if (end == typed.c_str() || *end || errno || !std::isfinite(d)) throw lyn::RpcError(std::string(label) + \" has to be a \" + (whole ? \"whole \" : \"\") + \"number\", 422);\n"
                   "    return whole ? lyn::Json(n) : lyn::Json(d);\n}\n\n", fn);
    P("%s// @RateLimit(60, 60)\n%s%s %s_create(", guard, comp, part, fn);
    for (int i = 0; i < nf; i++) P("%s%s%s", i ? ", " : "", strcmp(f[i].type, "bool") == 0 ? "bool " : "const std::string& ", var[i]);
    P(") {\n");
    if (strcmp(f[0].type, "string") == 0) { char label[96]; label_of(f[0].name, label, sizeof(label)); P("    if (%s.empty()) throw lyn::RpcError(\"%s is required\", 422);\n", var[0], label); }
    P("    int64_t added = 0;\n    try {\n        added = lyn::Db::exec(\"INSERT INTO %s (", table);
    for (int i = 0; i < nf; i++) { char *c = sql_in_cpp(f[i].name); P("%s%s", i ? ", " : "", c); free(c); }
    P(") VALUES (");
    for (int i = 0; i < nf; i++) P("%s", i ? ", ?" : "?");
    P(")\", {");
    for (int i = 0; i < nf; i++) {
        const bool whole = strcmp(f[i].type, "int") == 0;
        char label[96];
        label_of(f[i].name, label, sizeof(label));
        P("%s", i ? ", " : "");
        if (whole || strcmp(f[i].type, "float") == 0) P("%s_number(%s, \"%s\", %s, %s)", fn, var[i], label, whole ? "true" : "false", f[i].nullable ? "true" : "false");
        else if (i && f[i].nullable && strcmp(f[i].type, "string") == 0) P("%s.empty() ? lyn::Json() : lyn::Json(%s)", var[i], var[i]);
        else P("%s", var[i]);
    }
    P("});\n    } catch (const lyn::RpcError&) {\n        throw;\n    } catch (const std::exception&) {\n        // (the table refused it: nothing was added)\n    }\n    if (added == 0) throw lyn::RpcError(\"The row wasn't added\", 422);\n    return %s_%s(%s);\n}\n\n", fn, make, virt ? "" : "1");

    /* delete */
    P("%s// @RateLimit(60, 60)\n%s%s %s_delete(const std::string& id%s) {\n"
      "    if (lyn::Db::exec(\"DELETE FROM %s WHERE %s = ?\", {id}) == 0) throw lyn::RpcError(\"The row wasn't deleted: it isn't there any more, or the table keeps it\", 404);\n    return %s_%s(%s);\n}\n\n",
      guard, comp, part, fn, virt ? "" : ", int64_t page", table, idcol, fn, make, virt ? "" : "page");

    /* the page */
    P("%s// @Route(\"%s\")\nlyn::Node %s() {\n    lyn::Page::title(\"%s\");\n", auth ? auth : "", route, comp, title);
    P(virt ? "    auto list = lyn::state(%s_%s());\n    auto top = lyn::state(0);\n" : "    auto list = lyn::state(%s_%s(lyn::toInt(lyn::request().query(\"page\"), 1)));\n", fn, make);
    for (int i = 0; i < nf; i++) P("    auto %s = lyn::state(%s);\n", var[i], strcmp(f[i].type, "bool") == 0 ? "false" : "\"\"");
    P("    auto error = lyn::state(\"\");\n    auto add = [&](const lyn::Event& e) {\n        e.preventDefault();\n        try {\n            list = %s_create(", fn);
    for (int i = 0; i < nf; i++) P("%s%s", i ? ", " : "", var[i]);
    P(");\n");
    for (int i = 0; i < nf; i++) P("            %s = %s;\n", var[i], strcmp(f[i].type, "bool") == 0 ? "false" : "\"\"");
    P("            error = \"\";\n        } catch (const std::exception& problem) {\n            error = problem.what();\n        }\n    };\n"
      "    auto remove = [&](const std::string& id) {\n        try {\n            list = %s_delete(id%s);\n            error = \"\";\n"
      "        } catch (const std::exception& problem) {\n            error = problem.what();\n        }\n    };\n", fn, virt ? "" : ", list.page");
    P("    return (\n        <section class=\"crud\">\n            <h1>%s <small>({list.total})</small></h1>\n            <form class=\"crud-form\" onSubmit={add}>\n", title);
    for (int i = 0; i < nf; i++) {
        char label[96];
        label_of(f[i].name, label, sizeof(label));
        if (strcmp(f[i].type, "bool") == 0) P("                <label><input type=\"checkbox\" name=\"%s\" checked={%s} onChange={[&](const lyn::Event& e) { %s = e.target.checked; }} /> %s</label>\n", f[i].name, var[i], var[i], label);
        else P("                <label>%s <input type=\"%s\"%s name=\"%s\"%s value={%s} onInput={[&](const lyn::Event& e) { %s = e.target.value; }} /></label>\n", label,
               strcmp(f[i].type, "string") == 0 ? "text" : "number", strcmp(f[i].type, "float") == 0 ? " step=\"any\"" : "", f[i].name, i == 0 ? " required" : "", var[i], var[i]);
    }
    P("                <button type=\"submit\">Add</button>\n            </form>\n            {!error.empty() && <p class=\"error\" role=\"alert\">{error}</p>}\n");
    LynBuf head;
    lynbuf_init(&head);
    lynbuf_puts(&head, strcmp(key->as, "id") == 0 ? "<th>Id</th>" : "<th>Row</th>");
    for (int i = 0; i < nf; i++) { char label[96]; label_of(f[i].name, label, sizeof(label)); lynbuf_appendf(&head, "<th>%s</th>", label); }
    if (virt) {
        /* every row is 36px high, so the page knows which ones are in view and draws only those */
        P("            <div class=\"crud-rows\" style=\"height:70vh;overflow:auto\" onScroll={[&](const lyn::Event& e) { top = static_cast<int>(e.target.scrollTop / 36); }}>\n"
          "                <table>\n                    <thead><tr>%s<th></th></tr></thead>\n                    <tbody>\n"
          "                        <tr style={\"height:\" + std::to_string(std::max(top - 10, 0) * 36) + \"px\"}></tr>\n"
          "                        {lyn::slice(list.rows, std::max(top - 10, 0), top + 50).map([&](const %sRow& r) {\n"
          "                            return <tr key={r.%s} style=\"height:36px\">%s<td><button type=\"button\" onClick={[&]{ remove(r.%s); }}>Delete</button></td></tr>;\n"
          "                        })}\n"
          "                        <tr style={\"height:\" + std::to_string(std::max(static_cast<int>(list.rows.size()) - top - 50, 0) * 36) + \"px\"}></tr>\n"
          "                    </tbody>\n                </table>\n            </div>\n", head.data, comp, key->as, cells.data, key->as);
    } else {
        P("            <table>\n                <thead><tr>%s<th></th></tr></thead>\n                <tbody>\n"
          "                    {list.rows.map([&](const %sRow& r) {\n"
          "                        return <tr key={r.%s}>%s<td><button type=\"button\" onClick={[&]{ remove(r.%s); }}>Delete</button></td></tr>;\n"
          "                    })}\n                </tbody>\n            </table>\n"
          "            <nav class=\"pager\">\n"
          "                {list.page > 1 && <a href={\"?page=\" + std::to_string(list.page - 1)}>Previous</a>}\n"
          "                <span> Page {list.page} of {list.last} </span>\n"
          "                {list.page < list.last && <a href={\"?page=\" + std::to_string(list.page + 1)}>Next</a>}\n"
          "            </nav>\n", head.data, comp, key->as, cells.data, key->as);
    }
    P("        </section>\n    );\n}\n\n}  // namespace app::pages\n");
    free(table);
    free(idcol);
    lynbuf_free(&cells); lynbuf_free(&cols); lynbuf_free(&head);
    return lynbuf_steal(&b);
}
#undef P

/* A name for the row's key that no column has */
static const char *free_name(const LynVal *cols, const char *const *names) {
    for (int i = 0; names[i]; i++) {
        bool taken = false;
        for (size_t c = 0; c < lyn_arr_len(cols) && !taken; c++) taken = lyn_strcasecmp(lyn_obj_get_str(lyn_arr_get(cols, c), "name", ""), names[i]) == 0;
        if (!taken) return names[i];
    }
    return NULL;
}

/* The field called name, or -1 */
static int field_at(const CrudField *f, int n, const char *name) {
    for (int i = 0; i < n; i++) if (lyn_strcasecmp(f[i].name, name) == 0) return i;
    return -1;
}

/* The columns of a table that is there, as fields, and how a row is found again: by a whole number that is its primary
 * key id, else by the number SQLite gives each row, else (WITHOUT ROWID) by its primary key. -1 with err: by none.
 * given: the columns that the developer named, or none; those are taken as they are. Else secrets and what says who may do
 * what stay out of the page: *left names them for its author. */
static int table_fields(LynApp *app, const char *table, const CrudField *given, int ng, CrudField *out, int max, CrudKey *key, LynBuf *left, char *err, size_t cap) {
    LynVal *cols = lyn_db_table_info(app->db, table);
    const LynVal *pk = NULL;
    int n = 0, npk = 0;
    for (size_t i = 0; i < lyn_arr_len(cols); i++) if (lyn_obj_get_int(lyn_arr_get(cols, i), "pk", 0) > 0) { pk = lyn_arr_get(cols, i); npk++; }
    const char *pk_name = npk == 1 ? lyn_obj_get_str(pk, "name", "") : "", *pk_type = npk == 1 ? lyn_obj_get_str(pk, "type", "") : "";
    bool pk_whole = lyn_strncasecmp(pk_type, "INT", 3) == 0 || lyn_strncasecmp(pk_type, "BIGINT", 6) == 0;
    memset(key, 0, sizeof(*key));
    snprintf(key->as, sizeof(key->as), "id");
    if (pk_whole && lyn_strcasecmp(pk_name, "id") == 0) snprintf(key->column, sizeof(key->column), "%s", pk_name);
    else {
        static const char *const ROWID[] = {"rowid", "_rowid_", "oid", NULL}, *const AS[] = {"id", "row_id", "lyn_row_id", NULL};
        const char *rowid = free_name(cols, ROWID), *as = free_name(cols, AS);
        char *q = lyn_db_name(table), why[300] = "";
        LynBuf sql;
        lynbuf_init(&sql);
        lynbuf_appendf(&sql, "SELECT %s FROM %s LIMIT 1", rowid ? rowid : "NULL", q);
        int64_t count = 0;
        bool refused = false;
        LynVal *row = rowid ? lyn_db_query_readonly(app->db, sql.data, 1, &count, why, sizeof(why), &refused) : NULL;
        if (row) snprintf(key->column, sizeof(key->column), "%s", rowid);
        else if (npk == 1 && ident(pk_name) && lyn_db_is_kept_off_pages(pk_name) && field_at(given, ng, pk_name) < 0) { /* it would be in every row, and in the address of Delete */
            n = -1;
            snprintf(err, cap, "The rows of %.200s are found by %.80s only, which holds a secret or a right by its name: name the columns of the page in Fields, with this one if it may be seen", table, pk_name);
        }
        else if (npk == 1 && ident(pk_name)) { snprintf(key->column, sizeof(key->column), "%s", pk_name); key->text = !pk_whole; }
        else { n = -1; snprintf(err, cap, "The rows of %.200s have no key of one column, so a page can't say which one to delete", table); }
        if (as) snprintf(key->as, sizeof(key->as), "%s", as);
        lyn_free(row);
        lynbuf_free(&sql);
        free(q);
    }
    for (size_t i = 0; n >= 0 && i < lyn_arr_len(cols); i++) {
        const LynVal *c = lyn_arr_get(cols, i);
        const char *name = lyn_obj_get_str(c, "name", ""), *t = lyn_obj_get_str(c, "type", "");
        bool whole = lyn_strncasecmp(t, "INT", 3) == 0 || lyn_strncasecmp(t, "BIGINT", 6) == 0;
        if (lyn_strcasecmp(name, key->column) == 0 && !key->text) continue;
        const bool named = field_at(given, ng, name) >= 0;
        if (ng && !named) continue;
        if (!ng && ident(name) && lyn_db_is_kept_off_pages(name)) {
            const LynVal *d = lyn_obj_get(c, "dflt_value");
            const bool needed = lyn_obj_get_int(c, "notnull", 0) && (!d || d->type == LYN_NULL);
            lynbuf_appendf(left, "%s%s%s", left->len ? ", " : "", name, needed ? " (can't be empty)" : "");
            continue;
        }
        if (!ident(name) || n >= max || (!ng && (strcmp(name, "created_at") == 0 || strcmp(name, "updated_at") == 0))) continue;
        snprintf(out[n].name, sizeof(out[n].name), "%s", name);
        snprintf(out[n].type, sizeof(out[n].type), "%s", lyn_strncasecmp(t, "BOOL", 4) == 0 ? "bool" : whole ? "int"
                 : lyn_strncasecmp(t, "REAL", 4) == 0 || lyn_strncasecmp(t, "FLO", 3) == 0 || lyn_strncasecmp(t, "DOU", 3) == 0
                   || lyn_strncasecmp(t, "NUM", 3) == 0 || lyn_strncasecmp(t, "DEC", 3) == 0 ? "float" : "string");
        out[n].nullable = !lyn_obj_get_int(c, "notnull", 0) && !lyn_obj_get_int(c, "pk", 0);
        n++;
    }
    lyn_free(cols);
    return n;
}

/* The columns that each row must have and that the page doesn't ask for: "password, created_at" */
static void still_needed(LynApp *app, const char *table, const CrudField *f, int nf, LynBuf *out) {
    LynVal *cols = lyn_db_table_info(app->db, table);
    for (size_t i = 0; i < lyn_arr_len(cols); i++) {
        const LynVal *c = lyn_arr_get(cols, i), *d = lyn_obj_get(c, "dflt_value");
        const char *name = lyn_obj_get_str(c, "name", "");
        if (field_at(f, nf, name) >= 0 || !lyn_obj_get_int(c, "notnull", 0) || lyn_obj_get_int(c, "pk", 0) || (d && d->type != LYN_NULL)) continue;
        if (out->len) lynbuf_puts(out, ", ");
        for (const char *p = name; *p; p++) lynbuf_putc(out, (unsigned char)*p < ' ' || *p == '\\' ? '?' : *p); /* (a name may have a line break) */
    }
    lyn_free(cols);
}

/* The table that a model or table name means: the name itself, else what the model's table would be called, whether it was
 * named in the singular or the plural. Its own spelling in out, or false. */
static bool find_table(LynApp *app, const char *model, char *out, size_t cap) {
    char plural[80] = "", one[80] = "", s[84] = "";
    if (ident(model)) { snake(model, one, sizeof(one)); table_of(model, plural, sizeof(plural)); snprintf(s, sizeof(s), "%ss", one); }
    const char *const NAMES[] = {model, one, plural, s, NULL};
    LynVal *tables = app->db ? lyn_db_tables(app->db) : lyn_arr();
    bool found = false;
    for (int k = 0; NAMES[k] && !found; k++) {
        for (size_t i = 0; *NAMES[k] && i < lyn_arr_len(tables) && !found; i++) { /* (SQLite's table names have no case) */
            const char *t = lyn_as_str(lyn_arr_get(tables, i), "");
            found = lyn_strcasecmp(t, NAMES[k]) == 0 && (size_t)snprintf(out, cap, "%s", t) < cap;
        }
    }
    lyn_free(tables);
    return found;
}

/* The migration that makes the table and hasn't run yet; its name in out */
static bool waiting_migration(LynApp *app, const char *table, char *out, size_t cap) {
    if (!app->db) return false;
    char tail[120];
    snprintf(tail, sizeof(tail), "_create_%s", table);
    LynVal *all = lyn_migrate_dir_status(app->db, app->paths->migrations);
    bool found = false;
    for (size_t i = 0; i < lyn_arr_len(all) && !found; i++) {
        char name[256];
        snprintf(name, sizeof(name), "%s", lyn_obj_get_str(lyn_arr_get(all, i), "migration", ""));
        if (ends_with(name, ".sql")) name[strlen(name) - 4] = '\0';
        found = ends_with(name, tail) && strcmp(lyn_obj_get_str(lyn_arr_get(all, i), "status", ""), "ran") != 0;
        if (found) snprintf(out, cap, "%s", name);
    }
    lyn_free(all);
    return found;
}

/* A migration that makes the table (Studio's Migrations tab and `lyncpp migrate` run it); its name below the project */
static bool crud_migration(LynApp *app, const char *table, const CrudField *f, int nf, char *path, size_t cap) {
    char what[120];
    const char *dir = app->paths->migrations;
    snprintf(what, sizeof(what), "create_%s", table);
    if (!lyn_migration_path(dir, what, path, cap)) return false;
    LynBuf m;
    lynbuf_init(&m);
    char *q = lyn_db_name(table);
    bool dated = false;
    lynbuf_appendf(&m, "CREATE TABLE %s (\n    id INTEGER PRIMARY KEY AUTOINCREMENT", q);
    for (int i = 0; i < nf; i++) {
        char *c = lyn_db_name(f[i].name);
        lynbuf_appendf(&m, ",\n    %s %s", c, strcmp(f[i].type, "int") == 0 || strcmp(f[i].type, "bool") == 0 ? "INTEGER NOT NULL DEFAULT 0"
                                              : strcmp(f[i].type, "float") == 0 ? "REAL NOT NULL DEFAULT 0" : "TEXT NOT NULL DEFAULT ''");
        dated = dated || lyn_strcasecmp(f[i].name, "created_at") == 0;
        free(c);
    }
    if (!dated) lynbuf_puts(&m, ",\n    created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP");
    lynbuf_appendf(&m, "\n);\n-- down\nDROP TABLE %s;\n", q);
    free(q);
    bool ok = lyn_mkdir_p(dir) && lyn_write_file_atomic(path, m.data, m.len, 0644);
    lynbuf_free(&m);
    return ok;
}

static void crud(LynApp *app, const LynVal *b, const char *model, const char *spec, LynHttpResponse *resp) {
    char err[600] = "";
    bool virt = flag_of(b, "virtual"), open = flag_of(b, "public"), auth = flag_of(b, "auth") && !open, force = flag_of(b, "force"), cli = flag_of(b, "cli");
    if (!*model) { fail(app, resp, 400, "Model or table name is required"); return; }
    if (!app->paths->pages[0]) { fail(app, resp, 422, "This project has no pages folder (lyn.json \"pages\": false)"); return; }
    /* The table: one that is there under this name or as this model's, else made from the model's name */
    char table[200], slug[80], file[80], comp[96];
    if (app->db && lyn_db_unreadable(app->db)) { fail(app, resp, 500, app->db->last_err); return; } /* not: "there is no such table" */
    bool exists = find_table(app, model, table, sizeof(table));
    if (!exists) {
        if (!ident(model)) { fail(app, resp, 422, "There is no table of this name, and the name of a new model or table takes letters, digits and _"); return; }
        table_of(model, table, 80);
    }
    if (lyn_strncasecmp(table, "lyn_", 4) == 0 || lyn_strncasecmp(table, "_lyn_", 5) == 0) { fail(app, resp, 422, "The tables whose names start with lyn_ belong to Lyn"); return; }
    for (const char *p = table; *p; p++) if ((unsigned char)*p < 0x20) { fail(app, resp, 422, "The table has a line break or another control character in its name: rename it first"); return; }
    CrudField fields[32], given[32];
    CrudKey key = {"id", "id", false};
    int ng = *spec ? parse_fields(spec, given, 32, err, sizeof(err)) : 0;
    if (ng < 0) { fail(app, resp, 422, err); return; }
    LynBuf left;
    lynbuf_init(&left);
    lynbuf_puts(&left, "");
    int nf = exists ? table_fields(app, table, given, ng, fields, 32, &key, &left, err, sizeof(err)) : 0;
    if (nf == 0 && left.len && !ng) snprintf(err, sizeof(err), "The columns of %.100s hold secrets or rights by their names (%.300s): name the ones the page shows in Fields", table, left.data);
    char left_out[2400];
    snprintf(left_out, sizeof(left_out), "%s", ng ? "" : left.data);
    lynbuf_free(&left);
    if (nf < 0 || *err) { fail(app, resp, 422, err); return; }
    if (*spec) {
        for (int i = 0; exists && i < ng; i++) {
            int k = field_at(fields, nf, given[i].name);
            if (k >= 0) { snprintf(given[i].name, sizeof(given[i].name), "%s", fields[k].name); given[i].nullable = fields[k].nullable; }
            else { snprintf(err, sizeof(err), "The table %.200s has no column %s to edit", table, given[i].name); fail(app, resp, 422, err); return; }
        }
        memcpy(fields, given, sizeof(fields));
        nf = ng;
    }
    if (nf == 0) { fail(app, resp, 422, exists ? "The table has no columns to edit" : "There is no such table: give its fields, e.g. name:string, price:float"); return; }
    char mig[PATH_MAX] = "", path[PATH_MAX], route[100], full[140];
    if (!exists && waiting_migration(app, table, mig, sizeof(mig))) {
        snprintf(err, sizeof(err), "The migration %.300s makes the table %s and hasn't run yet: run it %s first, or delete the file", mig, table, cli ? "with " LYN_TOOL " migrate" : "in Database & Migrations");
        fail(app, resp, 409, err);
        return;
    }

    slug_of(table, slug, sizeof(slug));
    snake(slug, file, sizeof(file));
    studly(slug, comp, sizeof(comp));
    comp[0] = (char)toupper((unsigned char)comp[0]);
    lyn_source_target(app->paths->pages, comp, app->paths->ext, path, sizeof(path));
    snprintf(route, sizeof(route), "/%s", file);
    for (char *p = route; *p; p++) if (*p == '_') *p = '-'; /* /order-items */
    for (size_t i = 0; i < lyn_arr_len(app->routes); i++) {
        const LynVal *at = lyn_arr_get(app->routes, i);
        if (strcmp(lyn_obj_get_str(at, "path", ""), route) != 0 || strcmp(lyn_obj_get_str(at, "file", ""), path) == 0) continue;
        snprintf(err, sizeof(err), "%.300s already answers at %s, the address of this page", lyn_paths_rel(app->paths, lyn_obj_get_str(at, "file", "")), route);
        fail(app, resp, 409, err);
        return;
    }
    snprintf(full, sizeof(full), "app.pages.%s", comp);
    const LynVal *same = lyn_obj_get(app->components, full);
    if (same && strcmp(lyn_obj_get_str(same, "file", ""), path) != 0) {
        snprintf(err, sizeof(err), "%.300s already has a component %s, which this page would have too", lyn_paths_rel(app->paths, lyn_obj_get_str(same, "file", "")), comp);
        fail(app, resp, 409, err);
        return;
    }
    static const char *const MADE[] = {"create", "delete", NULL};
    for (int i = 0; MADE[i]; i++) { /* two functions of one name would stop the app from being built */
        char fn[120];
        snprintf(fn, sizeof(fn), "app.pages.%s_%s", file, MADE[i]);
        const LynVal *have = lyn_obj_get(app->functions, fn);
        if (!have || strcmp(lyn_obj_get_str(have, "file", ""), path) == 0) continue;
        snprintf(err, sizeof(err), "%.300s already has a function %s, which this page would have too", lyn_paths_rel(app->paths, lyn_obj_get_str(have, "file", "")), fn);
        fail(app, resp, 409, err);
        return;
    }
    /* The accounts themselves are for administrators, unless somebody says "public" */
    char accounts[97];
    bool admin = !open && ((lyn_app_accounts_table(app, accounts) && lyn_strcasecmp(accounts, table) == 0) || lyn_strcasecmp(table, "users") == 0);
    const char *guard = admin ? "// @Auth(\"admin\")\n" : auth ? "// @Auth\n" : NULL;
    LynBuf needed;
    lynbuf_init(&needed);
    lynbuf_puts(&needed, "");
    if (exists) still_needed(app, table, fields, nf, &needed);
    char *src = crud_source(comp, file, table, slug, route, &key, fields, nf, left_out, needed.data, virt, guard);
    lynbuf_free(&needed);
    LynVal *names = components_of(src, "crud" LYN_EXT, err, sizeof(err));
    int status = 500;
    bool ok = names != NULL && write_new(app->paths->pages, comp, app->paths->ext, src, force, path, sizeof(path), &status, err, sizeof(err));
    if (!ok && status == 409 && cli) snprintf(err, sizeof(err), "%.400s is already there: --force replaces it", lyn_paths_rel(app->paths, path));
    lyn_free(names);
    free(src);
    if (!ok) { fail(app, resp, status, err); return; }
    mig[0] = '\0';
    if (!exists && !crud_migration(app, table, fields, nf, mig, sizeof(mig))) { fail(app, resp, 500, "The page is written, but its migration can't be"); return; }
    LynVal *o = lyn_obj();
    lyn_obj_set_bool(o, "ok", true);
    lyn_obj_set_str(o, "path", lyn_paths_rel(app->paths, path));
    lyn_obj_set_str(o, "component", comp);
    lyn_obj_set_str(o, "table", table);
    lyn_obj_set_str(o, "route", route);
    if (cli) lyn_obj_set_str(o, "access", admin ? "admin" : auth ? "auth" : "public");
    lyn_obj_set_str(o, "mode", virt ? "Virtual list (up to 5000 rows, only those in view are drawn)" : "Paginated table (25 rows a page)");
    if (*mig) lyn_obj_set_str(o, "migration", lyn_paths_rel(app->paths, mig));
    reply(resp, 200, o);
}

static void api_crud(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    const LynVal *b = lyn_body(rc->req);
    if (!TYPED(b, resp, EACH("model", "fields"), EACH("virtual", "auth", "public", "force"))) return;
    char *model = field(b, "model"), *spec = field(b, "fields");
    crud(app, b, model, spec, resp);
    free(model);
    free(spec);
}

LynVal *lyn_make_crud(LynApp *app, const LynVal *b) {
    LynHttpResponse resp;
    lyn_http_resp_init(&resp);
    char *model = field(b, "model"), *spec = field(b, "fields");
    crud(app, b, model, spec, &resp);
    free(model);
    free(spec);
    LynVal *out = lyn_json_parse(resp.body, NULL, 0);
    lyn_http_resp_free(&resp);
    return out;
}

/* =========================================================================
 * The Online Explorer: components in a GitHub repository (registry.json, or the folders of its tree)
 * ========================================================================= */

/* One demo is made at a time (a C++ compiler takes a gigabyte), and the app answers others meanwhile. When the server
 * stops, so does the demo. */
static pthread_mutex_t g_demo_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_demo_free = PTHREAD_COND_INITIALIZER;
static bool g_demo_busy, g_stopping;
static pid_t g_demo_pid;

static bool stopping(void) {
    pthread_mutex_lock(&g_demo_mu);
    bool yes = g_stopping;
    pthread_mutex_unlock(&g_demo_mu);
    return yes;
}

/* The demo that runs, or 0 before it is waited for: after that its number may be another program's. false: it has to end */
static bool demo_runs(pid_t pid) {
    pthread_mutex_lock(&g_demo_mu);
    g_demo_pid = pid;
    bool ok = !g_stopping;
    pthread_mutex_unlock(&g_demo_mu);
    return ok;
}

void lyn_studio_stop(void) {
    pthread_mutex_lock(&g_demo_mu);
    g_stopping = true;
    if (g_demo_pid > 0) kill(-g_demo_pid, SIGKILL);
    pthread_mutex_unlock(&g_demo_mu);
}

/* GET url with curl (https only, without what ~/.curlrc says, no redirects: a file and its commit come from GitHub itself or
 * not at all); the HTTP status, 0 when there was no answer */
static int curl_fetch(const char *url, LynBuf *out) {
    int fd[2];
    if (pipe(fd) != 0) return 0;
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return 0; }
    if (pid == 0) {
        dup2(fd[1], 1);
        for (int i = 3; i < 1024; i++) close(i); /* also what others wait at the end of */
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) dup2(null, 2);
        char maxsize[32];
        snprintf(maxsize, sizeof(maxsize), "%d", REMOTE_MAX_BYTES);
        char *const argv[] = {"curl", "-q", "-sS", "--proto", "=https", "--max-time", "8", "--max-filesize", maxsize,
                              "-H", "User-Agent: lyn-studio", "-H", "Accept: application/vnd.github+json",
                              "-w", "\n%{http_code}", (char *)url, NULL};
        execvp("curl", argv);
        _exit(127);
    }
    close(fd[1]);
    char buf[16384];
    bool too_big = false;
    for (;;) {
        ssize_t n = read(fd[0], buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (out->len + (size_t)n > REMOTE_MAX_BYTES + 16) { too_big = true; break; }
        lynbuf_append(out, buf, (size_t)n);
    }
    close(fd[0]);
    if (too_big) kill(pid, SIGKILL);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (too_big || !out->data) return 0;
    char *nl = NULL;
    for (size_t i = out->len; i > 0; i--) if (out->data[i - 1] == '\n') { nl = out->data + i - 1; break; }
    if (!nl) return 0;
    int code = atoi(nl + 1);
    out->len = (size_t)(nl - out->data);
    out->data[out->len] = '\0';
    return code;
}

/* GitHub may take its time (3 times 8 seconds): the app answers others until it is there */
static int fetch(const char *url, LynBuf *out) {
    int code = 0;
    lyn_rt_unlock();
    for (int attempt = 1; attempt <= 3; attempt++) {
        lynbuf_clear(out);
        code = curl_fetch(url, out);
        if ((code != 0 && code != 502 && code != 503 && code != 504) || stopping()) break;
        if (attempt < 3) { struct timespec t = {0, 150000000L * attempt}; nanosleep(&t, NULL); }
    }
    lyn_rt_lock();
    return code;
}

static bool valid_repo(const char *r) {
    const char *slash = strchr(r, '/');
    if (!slash || slash == r || !slash[1] || strchr(slash + 1, '/') || strlen(r) > 200) return false;
    if (strncmp(r, "./", 2) == 0 || strncmp(r, "../", 3) == 0 || strcmp(slash, "/.") == 0 || strcmp(slash, "/..") == 0) return false;
    for (const char *p = r; *p; p++) if (!isalnum((unsigned char)*p) && !strchr("_.-/", *p)) return false;
    return true;
}

static bool valid_branch(const char *b) {
    if (!*b || strstr(b, "..") || strlen(b) > 200) return false;
    for (const char *p = b; *p; p++) if (!isalnum((unsigned char)*p) && !strchr("_./-", *p)) return false;
    return true;
}

static bool is_sha(const char *s) {
    size_t n = strlen(s);
    if (n != 40 && n != 64) return false;
    for (const char *p = s; *p; p++) if (!isxdigit((unsigned char)*p)) return false;
    return true;
}

static bool plain_path(const char *f) { return *f && f[0] != '/' && !strstr(f, "..") && !strchr(f, '\\') && strlen(f) < 400; }
static bool component_file(const char *f) { return plain_path(f) && (lyn_source_end(f) || ends_with(f, ".lyn-ui.json")); }
static bool asset_file(const char *f) { return component_file(f) || (plain_path(f) && ends_with(f, ".md")); }
static bool image_file(const char *f) {
    if (!plain_path(f)) return false;
    static const char *const E[] = {".svg", ".png", ".jpg", ".jpeg", ".webp", NULL};
    for (int i = 0; E[i]; i++) {
        size_t n = strlen(f), m = strlen(E[i]);
        if (n >= m && lyn_strcasecmp(f + n - m, E[i]) == 0) return true;
    }
    return false;
}

/* https://raw.githubusercontent.com/<repo>/<ref>/<file>, every part of the file's path encoded */
static char *raw_url(const char *repo, const char *ref, const char *file) {
    LynBuf b;
    lynbuf_init(&b);
    lynbuf_appendf(&b, "https://raw.githubusercontent.com/%s/%s/", repo, ref);
    for (const unsigned char *p = (const unsigned char *)file; *p; p++) {
        if (isalnum(*p) || strchr("-_.~/", *p)) lynbuf_putc(&b, (char)*p);
        else lynbuf_appendf(&b, "%%%02X", *p);
    }
    return lynbuf_steal(&b);
}

/* The commit a branch points at (a SHA as it is); NULL with err empty when there is none, or with err. again: ask GitHub,
 * also when it is known since a moment ago */
static char *resolve_commit(const char *repo, const char *branch, bool again, char *err, size_t cap) {
    static LynVal *known = NULL;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    if (is_sha(branch)) {
        char *s = lyn_strdup(branch);
        for (char *p = s; *p; p++) *p = (char)tolower((unsigned char)*p);
        return s;
    }
    char key[420];
    snprintf(key, sizeof(key), "%s@%s", repo, branch);
    int64_t now = (int64_t)time(NULL);
    pthread_mutex_lock(&mu);
    if (!known) known = lyn_obj();
    const LynVal *k = lyn_obj_get(known, key);
    char *hit = k && !again && now - lyn_obj_get_int(k, "at", 0) < REMOTE_COMMIT_TTL ? lyn_strdup(lyn_obj_get_str(k, "sha", "")) : NULL;
    pthread_mutex_unlock(&mu);
    if (hit) return hit;
    char url[600];
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/commits/%s", repo, branch);
    LynBuf b;
    lynbuf_init(&b);
    int code = fetch(url, &b);
    char *sha = NULL;
    if (code == 404 || code == 409 || code == 422) { /* no such repository or branch, or no commits yet */ }
    else if (code == 301 || code == 302 || code == 307 || code == 308) snprintf(err, cap, "%s has moved on GitHub: use its current owner/name", repo);
    else {
        LynVal *j = code == 200 ? lyn_json_parse_ex(b.data ? b.data : "", b.len, REMOTE_MAX_BYTES, 64, NULL, 0) : NULL;
        const char *s = lyn_obj_get_str(j, "sha", "");
        if (is_sha(s)) {
            sha = lyn_strdup(s);
            for (char *p = sha; *p; p++) *p = (char)tolower((unsigned char)*p);
            pthread_mutex_lock(&mu);
            LynVal *e = lyn_obj();
            lyn_obj_set_str(e, "sha", sha);
            lyn_obj_set_int(e, "at", now);
            lyn_obj_set(known, key, e);
            pthread_mutex_unlock(&mu);
        } else snprintf(err, cap, "Could not resolve %s@%s to a commit (HTTP %d)", repo, branch, code);
        lyn_free(j);
    }
    lynbuf_free(&b);
    return sha;
}

static LynVal *item(const char *name, const char *version, const char *desc, const char *category, const char *author,
                    const char *website, const char *date, LynVal *tags, const char *file, const char *demo, const char *docs,
                    const char *faq, const char *image, const char *repo, const char *commit) {
    LynVal *o = lyn_obj();
    lyn_obj_set_str(o, "name", name);
    lyn_obj_set_str(o, "version", version);
    lyn_obj_set_str(o, "description", desc);
    lyn_obj_set_str(o, "category", category);
    lyn_obj_set_str(o, "author", author);
    lyn_obj_set(o, "website", website && *website ? lyn_str(website) : lyn_null());
    lyn_obj_set_str(o, "contributedAt", date ? date : "");
    lyn_obj_set(o, "tags", tags);
    lyn_obj_set_str(o, "file", file);
    lyn_obj_set(o, "demo", demo ? lyn_str(demo) : lyn_null());
    lyn_obj_set(o, "docs", docs ? lyn_str(docs) : lyn_null());
    lyn_obj_set(o, "faq", faq ? lyn_str(faq) : lyn_null());
    lyn_obj_set(o, "image", image ? lyn_str(image) : lyn_null());
    if (image) { char *u = raw_url(repo, commit, image); lyn_obj_set_str(o, "imageUrl", u); free(u); }
    else lyn_obj_set(o, "imageUrl", lyn_null());
    lyn_obj_set_str(o, "kind", ends_with(file, ".lyn-ui.json") ? "bundle" : "lyn");
    return o;
}

/* An entry of a library's list with the values this reads: anyone may have written it, so a number is text and anything
 * else than text is as if it weren't there. To free */
static LynVal *texts_in(const LynVal *e) {
    LynVal *o = lyn_obj();
    for (size_t i = 0; e && e->type == LYN_OBJ && i < e->u.o.len; i++) {
        const LynVal *v = e->u.o.entries[i].val;
        if (v->type != LYN_STR && v->type != LYN_INT && v->type != LYN_DOUBLE) continue;
        char *s = lyn_to_cstr_alloc(v);
        if (*s) lyn_obj_set_str(o, e->u.o.entries[i].key, s);
        free(s);
    }
    return o;
}

static const char *str_or_null(const LynVal *o, const char *k, bool (*ok)(const char *)) {
    const char *v = lyn_obj_get_str(o, k, "");
    while (*v == '/') v++;
    return *v && ok(v) ? v : NULL;
}

static bool http_url(const char *u) { return u && (strncmp(u, "https://", 8) == 0 || strncmp(u, "http://", 7) == 0) && !strpbrk(u, " \"'<>"); }

static void stem_of(const char *file, char *out, size_t cap) {
    const char *base = strrchr(file, '/') ? strrchr(file, '/') + 1 : file;
    size_t n = strlen(base);
    if (ends_with(base, ".lyn-ui.json")) n -= 12;
    else n -= lyn_source_end(base);
    snprintf(out, cap, "%.*s", (int)n, base);
}

/* A path segment of [A-Za-z0-9_-] */
static bool segment(const char *s, size_t n) {
    if (!n) return false;
    for (size_t i = 0; i < n; i++) if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '-') return false;
    return true;
}

static void title_case(const char *s, size_t n, char *out, size_t cap) {
    size_t w = 0;
    bool up = true;
    for (size_t i = 0; i < n && w + 1 < cap; i++) {
        char c = s[i] == '-' || s[i] == '_' ? ' ' : s[i];
        out[w++] = up ? (char)toupper((unsigned char)c) : c;
        up = c == ' ';
    }
    out[w] = '\0';
}

static LynVal *finalize(const char *repo, const char *branch, const char *source, LynVal *items, const char *commit) {
    LynVal *cats = lyn_obj(), *tags = lyn_obj();
    for (size_t i = 0; i < lyn_arr_len(items); i++) {
        const LynVal *it = lyn_arr_get(items, i), *ts = lyn_obj_get(it, "tags");
        const char *c = lyn_obj_get_str(it, "category", "General");
        if (*c) lyn_obj_set_bool(cats, c, true);
        for (size_t j = 0; j < lyn_arr_len(ts); j++) {
            char *t = lyn_trim_alloc(lyn_as_str(lyn_arr_get(ts, j), ""));
            for (char *p = t; *p; p++) *p = (char)tolower((unsigned char)*p);
            if (*t) lyn_obj_set_bool(tags, t, true);
            free(t);
        }
    }
    LynVal *catl = lyn_arr(), *tagl = lyn_arr();
    for (size_t i = 0; i < cats->u.o.len; i++) lyn_arr_push(catl, lyn_str(cats->u.o.entries[i].key));
    for (size_t i = 0; i < tags->u.o.len; i++) lyn_arr_push(tagl, lyn_str(tags->u.o.entries[i].key));
    if (lyn_arr_len(catl) > 1) qsort(catl->u.a.items, lyn_arr_len(catl), sizeof(LynVal *), cmp_str_vals);
    if (lyn_arr_len(tagl) > 1) qsort(tagl->u.a.items, lyn_arr_len(tagl), sizeof(LynVal *), cmp_str_vals);
    lyn_free(cats);
    lyn_free(tags);
    LynVal *o = lyn_obj();
    lyn_obj_set_str(o, "repo", repo);
    lyn_obj_set_str(o, "branch", branch);
    lyn_obj_set(o, "commit", commit ? lyn_str(commit) : lyn_null());
    lyn_obj_set_str(o, "source", source);
    lyn_obj_set_bool(o, "empty", lyn_arr_len(items) == 0);
    lyn_obj_set_bool(o, "cached", false);
    lyn_obj_set(o, "categories", catl);
    lyn_obj_set(o, "tags", tagl);
    lyn_obj_set(o, "items", items);
    return o;
}

static LynVal *from_registry(const LynVal *data, const char *repo, const char *commit) {
    const LynVal *raw = lyn_obj_get(data, "components");
    if (!raw && data->type == LYN_ARR) raw = data;
    LynVal *items = lyn_arr();
    char owner[200];
    snprintf(owner, sizeof(owner), "%.*s", (int)(strchr(repo, '/') - repo), repo);
    for (size_t i = 0; raw && i < lyn_arr_len(raw); i++) {
        LynVal *e = texts_in(lyn_arr_get(raw, i)), *contrib = texts_in(lyn_obj_get(lyn_arr_get(raw, i), "contributor"));
        const char *file = lyn_obj_get_str(e, "file", "");
        while (*file == '/') file++;
        if (!component_file(file)) { lyn_free(e); lyn_free(contrib); continue; }
        char stem[128];
        stem_of(file, stem, sizeof(stem));
        const char *website = lyn_obj_get_str(contrib, "website", lyn_obj_get_str(e, "website", ""));
        LynVal *tags = lyn_arr();
        const LynVal *ts = lyn_obj_get(lyn_arr_get(raw, i), "tags");
        for (size_t j = 0; ts && ts->type == LYN_ARR && j < lyn_arr_len(ts); j++) {
            const LynVal *t = lyn_arr_get(ts, j);
            if (t->type != LYN_STR && t->type != LYN_INT && t->type != LYN_DOUBLE) continue;
            char *s = lyn_to_cstr_alloc(t);
            if (*s) lyn_arr_push(tags, lyn_str(s));
            free(s);
        }
        lyn_arr_push(items, item(lyn_obj_get_str(e, "name", stem), lyn_obj_get_str(e, "version", "1.0.0"), lyn_obj_get_str(e, "description", ""),
                                 lyn_obj_get_str(e, "category", "General"), lyn_obj_get_str(contrib, "name", lyn_obj_get_str(e, "author", owner)),
                                 http_url(website) ? website : NULL,
                                 lyn_obj_get_str(contrib, "date", lyn_obj_get_str(e, "contributedAt", lyn_obj_get_str(e, "date", ""))), tags, file,
                                 str_or_null(e, "demo", asset_file), str_or_null(e, "docs", asset_file), str_or_null(e, "faq", asset_file),
                                 str_or_null(e, "image", image_file), repo, commit));
        lyn_free(e);
        lyn_free(contrib);
    }
    return items;
}

/* components/<Category>/<Name>/<part>/..., or [components/]<Name>/<part>/...; part: component demo docs faq preview */
static LynVal *from_tree(const LynVal *tree, const char *repo, const char *commit) {
    LynVal *groups = lyn_obj(), *standalone = lyn_arr();
    static const char *const PARTS[] = {"component", "demo", "docs", "faq", "preview", NULL};
    for (size_t i = 0; i < lyn_arr_len(tree); i++) {
        const LynVal *node = lyn_arr_get(tree, i);
        if (strcmp(lyn_obj_get_str(node, "type", ""), "blob") != 0) continue;
        const char *path = lyn_obj_get_str(node, "path", "");
        const char *segs[5];
        size_t lens[5], n = 0;
        for (const char *p = path; n < 5;) {
            const char *s = strchr(p, '/');
            segs[n] = p;
            lens[n] = s ? (size_t)(s - p) : strlen(p);
            n++;
            if (!s) break;
            p = s + 1;
        }
        int part = -1;
        char key[300] = "", name[128] = "", cat[128] = "Components";
        for (int form = 0; form < 2 && part < 0; form++) {
            /* form 0: components/<Category>/<Name>/<part>/...; form 1: [components/]<Name>/<part>/... */
            size_t base = form == 0 ? 1 : (n >= 3 && lens[0] == 10 && strncmp(segs[0], "components", 10) == 0 ? 1 : 0);
            if (form == 0 && !(n >= 5 && lens[0] == 10 && strncmp(segs[0], "components", 10) == 0)) continue;
            size_t name_at = form == 0 ? 2 : base, part_at = name_at + 1;
            if (part_at + 1 >= n + 0 && !(part_at < n - 1)) continue;
            if (form == 0 && !segment(segs[1], lens[1])) continue;
            if (!segment(segs[name_at], lens[name_at])) continue;
            for (int k = 0; PARTS[k]; k++)
                if (lens[part_at] == strlen(PARTS[k]) && strncmp(segs[part_at], PARTS[k], lens[part_at]) == 0) part = k;
            if (part < 0) continue;
            snprintf(name, sizeof(name), "%.*s", (int)lens[name_at], segs[name_at]);
            if (form == 0) title_case(segs[1], lens[1], cat, sizeof(cat));
            snprintf(key, sizeof(key), "%s/%s", cat, name);
            if (form == 1) snprintf(key, sizeof(key), "%s", name);
        }
        if (part < 0) {
            if (component_file(path)) lyn_arr_push(standalone, lyn_str(path));
            continue;
        }
        LynVal *g = lyn_obj_get(groups, key);
        if (!g) {
            g = lyn_obj();
            lyn_obj_set_str(g, "name", name);
            lyn_obj_set_str(g, "category", cat);
            lyn_obj_set(groups, key, g);
        }
        static const char *const SLOT[] = {"file", "demo", "docs", "faq", "image"};
        bool ok = part == 0 ? component_file(path) : part == 4 ? image_file(path) : asset_file(path);
        if (ok && !lyn_obj_has(g, SLOT[part])) lyn_obj_set_str(g, SLOT[part], path);
    }
    LynVal *items = lyn_arr();
    char owner[200], site[260];
    snprintf(owner, sizeof(owner), "%.*s", (int)(strchr(repo, '/') - repo), repo);
    snprintf(site, sizeof(site), "https://github.com/%s", owner);
    for (size_t i = 0; i < groups->u.o.len; i++) {
        const LynVal *g = groups->u.o.entries[i].val;
        const char *file = lyn_obj_get_str(g, "file", NULL);
        if (!file) continue;
        char cat_low[128], desc[300];
        snprintf(cat_low, sizeof(cat_low), "%s", lyn_obj_get_str(g, "category", ""));
        for (char *p = cat_low; *p; p++) *p = (char)tolower((unsigned char)*p);
        LynVal *tags = lyn_arr();
        lyn_arr_push(tags, lyn_str(cat_low));
        lyn_arr_push(tags, lyn_str(ends_with(file, ".lyn-ui.json") ? "bundle" : "lyn"));
        if (lyn_obj_has(g, "demo")) lyn_arr_push(tags, lyn_str("demo"));
        if (lyn_obj_has(g, "docs")) lyn_arr_push(tags, lyn_str("docs"));
        if (lyn_obj_has(g, "faq")) lyn_arr_push(tags, lyn_str("faq"));
        snprintf(desc, sizeof(desc), "Component package from %s", repo);
        lyn_arr_push(items, item(lyn_obj_get_str(g, "name", ""), "1.0.0", desc, lyn_obj_get_str(g, "category", ""), owner, site, "", tags, file,
                                 lyn_obj_get_str(g, "demo", NULL), lyn_obj_get_str(g, "docs", NULL), lyn_obj_get_str(g, "faq", NULL),
                                 lyn_obj_get_str(g, "image", NULL), repo, commit));
    }
    for (size_t i = 0; i < lyn_arr_len(standalone); i++) {
        const char *file = lyn_as_str(lyn_arr_get(standalone, i), "");
        char stem[128], cat[128] = "General", desc[600], cat_low[128];
        stem_of(file, stem, sizeof(stem));
        const char *slash = strrchr(file, '/');
        if (slash) {
            const char *dir = slash;
            while (dir > file && dir[-1] != '/') dir--;
            snprintf(cat, sizeof(cat), "%.*s", (int)(slash - dir), dir);
            cat[0] = (char)toupper((unsigned char)cat[0]);
        }
        snprintf(cat_low, sizeof(cat_low), "%s", cat);
        for (char *p = cat_low; *p; p++) *p = (char)tolower((unsigned char)*p);
        snprintf(desc, sizeof(desc), "Component from %s (%s)", repo, file);
        LynVal *tags = lyn_arr();
        lyn_arr_push(tags, lyn_str(cat_low));
        lyn_arr_push(tags, lyn_str(ends_with(file, ".lyn-ui.json") ? "bundle" : "lyn"));
        lyn_arr_push(items, item(stem, "1.0.0", desc, cat, owner, NULL, "", tags, file, NULL, NULL, NULL, NULL, repo, commit));
    }
    lyn_free(groups);
    lyn_free(standalone);
    return items;
}

static LynVal *remote_list(LynApp *app, const char *repo, const char *branch, bool refresh, char *err, size_t cap) {
    char hex[65], key[420], cache_file[PATH_MAX];
    snprintf(key, sizeof(key), "%s@%s", repo, branch);
    lyn_sha256_hex((const uint8_t *)key, strlen(key), hex);
    snprintf(cache_file, sizeof(cache_file), "%s/remote-ui-%s.json", app->paths->cache, hex);
    struct stat st;
    if (!refresh && stat(cache_file, &st) == 0 && time(NULL) - st.st_mtime >= 0 && time(NULL) - st.st_mtime < REMOTE_CACHE_TTL) {
        size_t n = 0;
        char *raw = lyn_read_file_alloc(cache_file, &n);
        LynVal *v = raw ? lyn_json_parse_ex(raw, n, 16 * REMOTE_MAX_BYTES, 64, NULL, 0) : NULL;
        free(raw);
        if (v && lyn_obj_get(v, "items")) { lyn_obj_set_bool(v, "cached", true); return v; }
        lyn_free(v);
    }
    char *commit = resolve_commit(repo, branch, refresh, err, cap);
    LynVal *result = NULL;
    if (!commit) {
        if (*err) return NULL;
        result = finalize(repo, branch, "github", lyn_arr(), NULL);
    } else {
        char *url = raw_url(repo, commit, "registry.json");
        LynBuf b;
        lynbuf_init(&b);
        int code = fetch(url, &b);
        free(url);
        LynVal *reg = code == 200 ? lyn_json_parse_ex(b.data ? b.data : "", b.len, REMOTE_MAX_BYTES, 64, NULL, 0) : NULL;
        if (reg && (reg->type == LYN_OBJ || reg->type == LYN_ARR)) result = finalize(repo, branch, "registry.json", from_registry(reg, repo, commit), commit);
        lyn_free(reg);
        if (!result) {
            char tree_url[600];
            snprintf(tree_url, sizeof(tree_url), "https://api.github.com/repos/%s/git/trees/%s?recursive=1", repo, commit);
            lynbuf_clear(&b);
            code = fetch(tree_url, &b);
            if (code == 404 || code == 409) result = finalize(repo, branch, "github", lyn_arr(), commit);
            else if (code != 200) snprintf(err, cap, "Could not query GitHub repository %s (HTTP %d)", repo, code);
            else {
                LynVal *tree = lyn_json_parse_ex(b.data ? b.data : "", b.len, REMOTE_MAX_BYTES, 64, NULL, 0);
                result = finalize(repo, branch, "github-tree", from_tree(lyn_obj_get(tree, "tree"), repo, commit), commit);
                lyn_free(tree);
            }
        }
        lynbuf_free(&b);
        free(commit);
    }
    if (result) {
        char *js = lyn_json_stringify(result);
        lyn_mkdir_p(app->paths->cache);
        lyn_write_file_atomic(cache_file, js, strlen(js), 0644);
        free(js);
    }
    return result;
}

/* {file, kind, source, bundle, repo, branch, commit, url, sha256}, or NULL with err */
static LynVal *remote_preview(const char *file, const char *repo, const char *branch, char *err, size_t cap) {
    while (*file == '/') file++;
    if (!asset_file(file)) { snprintf(err, cap, "Invalid remote component file path: '%s'", file); return NULL; }
    char *commit = resolve_commit(repo, branch, false, err, cap);
    if (!commit) { if (!*err) snprintf(err, cap, "%s has no branch or commit '%s'", repo, branch); return NULL; }
    char *url = raw_url(repo, commit, file);
    LynBuf b;
    lynbuf_init(&b);
    int code = fetch(url, &b);
    if (code >= 500) { /* the CDN had a bad moment: the contents API has the same file */
        LynBuf api;
        lynbuf_init(&api);
        char *enc = raw_url("x/x", "x", file); /* the file's path, encoded */
        LynBuf u;
        lynbuf_init(&u);
        lynbuf_appendf(&u, "https://api.github.com/repos/%s/contents/%s?ref=%s", repo, enc + strlen("https://raw.githubusercontent.com/x/x/x/"), commit);
        free(enc);
        if (fetch(u.data, &api) == 200) {
            LynVal *j = lyn_json_parse_ex(api.data ? api.data : "", api.len, 2 * REMOTE_MAX_BYTES, 16, NULL, 0);
            const char *c = lyn_obj_get_str(j, "content", NULL);
            if (c) {
                LynBuf clean;
                lynbuf_init(&clean);
                for (const char *p = c; *p; p++) if (*p != '\n' && *p != '\r') lynbuf_putc(&clean, *p);
                size_t n = 0;
                uint8_t *raw = lyn_b64_decode(clean.data ? clean.data : "", &n);
                if (raw) { lynbuf_clear(&b); lynbuf_append(&b, (const char *)raw, n); code = 200; free(raw); }
                lynbuf_free(&clean);
            }
            lyn_free(j);
        }
        lynbuf_free(&u);
        lynbuf_free(&api);
    }
    if (code != 200) {
        snprintf(err, cap, "Could not fetch %s from %s (HTTP %d)", file, repo, code);
        free(url); free(commit); lynbuf_free(&b);
        return NULL;
    }
    char hex[65];
    lyn_sha256_hex((const uint8_t *)(b.data ? b.data : ""), b.len, hex);
    LynVal *o = lyn_obj();
    lyn_obj_set_str(o, "file", file);
    if (ends_with(file, ".lyn-ui.json")) {
        LynVal *bundle = lyn_json_parse_ex(b.data ? b.data : "", b.len, REMOTE_MAX_BYTES, 32, NULL, 0);
        const char *src = bundle && bundle->type == LYN_OBJ ? lyn_obj_get_str(bundle, "source", NULL) : NULL;
        lyn_obj_set_str(o, "kind", "bundle");
        lyn_obj_set(o, "source", src ? lyn_str(src) : lyn_strn(b.data ? b.data : "", b.len));
        lyn_obj_set(o, "bundle", bundle && bundle->type == LYN_OBJ ? bundle : (lyn_free(bundle), lyn_null()));
    } else {
        lyn_obj_set_str(o, "kind", ends_with(file, ".md") ? "markdown" : "lyn");
        lyn_obj_set(o, "source", lyn_strn(b.data ? b.data : "", b.len));
        lyn_obj_set(o, "bundle", lyn_null());
    }
    lyn_obj_set_str(o, "repo", repo);
    lyn_obj_set_str(o, "branch", branch);
    lyn_obj_set_str(o, "commit", commit);
    lyn_obj_set_str(o, "url", url);
    lyn_obj_set_str(o, "sha256", hex);
    free(url);
    free(commit);
    lynbuf_free(&b);
    return o;
}

static void repo_branch(const LynVal *from, char *repo, size_t rcap, char *branch, size_t bcap) {
    char *r = field(from, "repo"), *b = field(from, "branch");
    snprintf(repo, rcap, "%s", *r ? r : LYN_COMPONENTS_REPO);
    snprintf(branch, bcap, "%s", *b ? b : "main");
    free(r);
    free(b);
}

static bool check_repo_branch(const LynApp *app, const char *repo, const char *branch, LynHttpResponse *resp) {
    char msg[600];
    if (!valid_repo(repo)) { snprintf(msg, sizeof(msg), "Invalid GitHub repository format '%.300s' (expected owner/repo)", repo); fail(app, resp, 422, msg); return false; }
    if (!valid_branch(branch)) { snprintf(msg, sizeof(msg), "Invalid branch name: '%.300s'", branch); fail(app, resp, 422, msg); return false; }
    return true;
}

static void api_remote(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    const LynVal *q = lyn_obj_get(rc->req, "query");
    char repo[256], branch[256], err[600] = "";
    repo_branch(q, repo, sizeof(repo), branch, sizeof(branch));
    if (!check_repo_branch(app, repo, branch, resp)) return;
    LynVal *data = remote_list(app, repo, branch, strcmp(lyn_obj_get_str(q, "refresh", "0"), "1") == 0, err, sizeof(err));
    if (!data) { fail(app, resp, 502, err); return; }
    LynVal *items = lyn_obj_get(data, "items");
    for (size_t i = 0; i < lyn_arr_len(items); i++) {
        LynVal *it = lyn_arr_get(items, i);
        char path[PATH_MAX];
        lyn_source_target(components_dir(app), lyn_obj_get_str(it, "name", ""), app->paths->ext, path, sizeof(path));
        lyn_obj_set_bool(it, "installed", safe_name(lyn_obj_get_str(it, "name", "")) && is_file(path));
    }
    lyn_obj_set_str(data, "componentsDir", lyn_paths_rel(app->paths, components_dir(app)));
    lyn_obj_set_str(data, "componentsNamespace", LYN_COMPONENTS_NAMESPACE);
    reply(resp, 200, data);
}

static void api_preview(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    const LynVal *q = lyn_obj_get(rc->req, "query");
    char repo[256], branch[256], err[600] = "";
    repo_branch(q, repo, sizeof(repo), branch, sizeof(branch));
    char *file = field(q, "file");
    if (!*file) { free(file); fail(app, resp, 400, "File parameter is required"); return; }
    if (!check_repo_branch(app, repo, branch, resp)) { free(file); return; }
    LynVal *p = remote_preview(file, repo, branch, err, sizeof(err));
    free(file);
    if (!p) fail(app, resp, 502, err);
    else reply(resp, 200, p);
}

/* The lock file in the project's folder: {"components": {"<path>": {repo, branch, commit, file, url, sourceSha256, sha256, installedAt}}} */
static void api_remote_install(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    const LynVal *b = lyn_body(rc->req);
    if (!TYPED(b, resp, EACH("file", "repo", "branch", "commit"), EACH("force"))) return;
    char repo[256], branch[256], err[600] = "";
    repo_branch(b, repo, sizeof(repo), branch, sizeof(branch));
    char *file = field(b, "file"), *commit = field(b, "commit");
    bool force = flag_of(b, "force");
    if (!*file) { free(file); free(commit); fail(app, resp, 400, "Component file is required"); return; }
    if (*commit && !is_sha(commit)) { /* not: then install what the branch points at, which nobody has looked at */
        free(file); free(commit); fail(app, resp, 422, "\"commit\" has to be a whole commit SHA (40 or 64 hex digits)"); return;
    }
    if (!check_repo_branch(app, repo, branch, resp)) { free(file); free(commit); return; }
    while (*file == '/') memmove(file, file + 1, strlen(file));
    if (!component_file(file)) {
        snprintf(err, sizeof(err), "Only " LYN_EXT ", " LYN_EXT_SHORT " or .lyn-ui.json component files can be installed: '%.300s'", file);
        free(file); free(commit); fail(app, resp, 422, err); return;
    }
    /* the commit the user looked at, not whatever the branch points at by now */
    LynVal *p = remote_preview(file, repo, *commit ? commit : branch, err, sizeof(err));
    free(commit);
    if (!p) { free(file); fail(app, resp, 502, err); return; }
    char lock_path[PATH_MAX];
    snprintf(lock_path, sizeof(lock_path), "%s/%s", app->root_dir, LOCK_FILE);
    size_t ln = 0;
    char *raw = lyn_read_file_alloc(lock_path, &ln);
    LynVal *lock = raw ? lyn_json_parse_ex(raw, ln, 16 * REMOTE_MAX_BYTES, 32, NULL, 0) : NULL;
    free(raw);
    if (!lock || lock->type != LYN_OBJ) { lyn_free(lock); lock = lyn_obj(); }
    if (!lyn_obj_get(lock, "components") || lyn_obj_get(lock, "components")->type != LYN_OBJ) lyn_obj_set(lock, "components", lyn_obj());
    LynVal *entries = lyn_obj_get(lock, "components");
    for (size_t i = 0; i < entries->u.o.len; i++) {
        const LynVal *e = entries->u.o.entries[i].val;
        if (strcmp(lyn_obj_get_str(e, "repo", ""), repo) == 0 && strcmp(lyn_obj_get_str(e, "file", ""), file) == 0 &&
            strcmp(lyn_obj_get_str(e, "commit", ""), lyn_obj_get_str(p, "commit", "")) == 0 &&
            strcmp(lyn_obj_get_str(e, "sourceSha256", ""), lyn_obj_get_str(p, "sha256", "")) != 0) {
            snprintf(err, sizeof(err), "%s from %s@%s doesn't match the sha256 in %s: the download was changed on the way, nothing was installed",
                     file, repo, lyn_obj_get_str(p, "commit", ""), LOCK_FILE);
            lyn_free(lock); lyn_free(p); free(file);
            fail(app, resp, 409, err);
            return;
        }
    }
    int status = 500;
    char *path;
    if (strcmp(lyn_obj_get_str(p, "kind", ""), "bundle") == 0) {
        char *json = lyn_obj_get(p, "bundle") && lyn_obj_get(p, "bundle")->type == LYN_OBJ ? lyn_json_stringify(lyn_obj_get(p, "bundle")) : lyn_strdup(lyn_obj_get_str(p, "source", ""));
        path = install_bundle(app, json, strlen(json), force, &status, err, sizeof(err));
        free(json);
    } else {
        char stem[128];
        stem_of(file, stem, sizeof(stem));
        path = install_source(app, stem, lyn_obj_get_str(p, "source", ""), NULL, force, &status, err, sizeof(err));
    }
    if (!path) { lyn_free(lock); lyn_free(p); free(file); fail(app, resp, status, err); return; }
    size_t fl = 0;
    char *written = lyn_read_file_alloc(path, &fl), hex[65], when[32];
    lyn_sha256_hex((const uint8_t *)(written ? written : ""), fl, hex);
    free(written);
    time_t now = time(NULL);
    struct tm tmv;
    gmtime_r(&now, &tmv);
    strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    LynVal *e = lyn_obj();
    lyn_obj_set_str(e, "repo", repo);
    lyn_obj_set_str(e, "branch", branch);
    lyn_obj_set_str(e, "commit", lyn_obj_get_str(p, "commit", ""));
    lyn_obj_set_str(e, "file", file);
    lyn_obj_set_str(e, "url", lyn_obj_get_str(p, "url", ""));
    lyn_obj_set_str(e, "sourceSha256", lyn_obj_get_str(p, "sha256", ""));
    lyn_obj_set_str(e, "sha256", hex);
    lyn_obj_set_str(e, "installedAt", when);
    lyn_obj_set(entries, lyn_paths_rel(app->paths, path), e);
    char *js = lyn_json_stringify(lock);
    LynBuf out;
    lynbuf_init(&out);
    lynbuf_puts(&out, js);
    lynbuf_putc(&out, '\n');
    bool locked = lyn_write_file_atomic(lock_path, out.data, out.len, 0644);
    lynbuf_free(&out);
    free(js);
    if (!locked) {
        snprintf(err, sizeof(err), "Installed %s, but could not write %s", lyn_paths_rel(app->paths, path), LOCK_FILE);
        fail(app, resp, 500, err);
    } else {
        LynVal *o = lyn_obj();
        lyn_obj_set_bool(o, "ok", true);
        lyn_obj_set_str(o, "path", lyn_paths_rel(app->paths, path));
        lyn_obj_set_str(o, "namespace", LYN_COMPONENTS_NAMESPACE);
        lyn_obj_set_str(o, "commit", lyn_obj_get_str(p, "commit", ""));
        lyn_obj_set_str(o, "sha256", hex);
        reply(resp, 200, o);
    }
    lyn_free(lock);
    lyn_free(p);
    free(path);
    free(file);
}

/* ---- A demo runs in a process of its own: when it crashes or never ends, the app goes on, and it gets neither the
 * app's memory nor what is set in its environment. When it is compiled, it can only draw its page (lyn_sandbox). ---- */

enum { DEMO_BROKEN = 3, DEMO_OPEN = 4, DEMO_THREW = 5, DEMO_SLOW = 200, DEMO_ENDED = 201, DEMO_LARGE = 202, DEMO_HEAVY = 203, DEMO_STOPPED = 204 };
enum { DEMO_SECONDS = 40, DEMO_RUNS = 10, DEMO_WAITS = 30, DEMO_MAX = 4 * 1024 * 1024, DEMO_MAX_FILE = 64 * 1024 * 1024, DEMO_MAX_BUILD = 1024 * 1024 * 1024, DEMO_KEPT = 24 * 3600 };
#define DEMO_MEMORY (512LL * 1024 * 1024)

static bool g_open; /* it is compiled and can't be confined */
static bool demo_is_compiled(const char *dir, char *why, size_t cap) {
    alarm(DEMO_RUNS); /* the C++ compiler may have been slow, the demo itself has no reason to be */
    g_open = !lyn_sandbox(dir, why, cap);
    return !g_open;
}

/* lyncpp studio:demo <dir>: prints the page /. Only Studio starts it. */
int lyn_studio_print_demo(const char *dir) {
    LynVal *errors = NULL;
    struct rlimit none = {0, 0}, file = {DEMO_MAX_FILE, DEMO_MAX_BUILD};
    setrlimit(RLIMIT_CORE, &none);
    setrlimit(RLIMIT_FSIZE, &file); /* it doesn't fill the disk with one file */
    lyn_cc_file_limit(DEMO_MAX_BUILD); /* (what GCC makes of lyn.hpp alone has more than 64 MB) */
    fflush(stdout);
    int page = dup(STDOUT_FILENO); /* what the demo prints doesn't get into its page */
    dup2(STDERR_FILENO, STDOUT_FILENO);
    char why[300] = "";
    if (!lyn_sandbox_works(why, sizeof(why))) { fprintf(stderr, "%s\n", why); return DEMO_OPEN; }
    lyn_cc_reads_only(dir);
    lyn_app_before_load = demo_is_compiled;
    LynApp *d = lyn_app_load(dir, &errors);
    if (!d) {
        for (size_t i = 0; i < lyn_arr_len(errors); i++) fprintf(stderr, "%s\n", lyn_obj_get_str(lyn_arr_get(errors, i), "message", ""));
        lyn_free(errors);
        return g_open ? DEMO_OPEN : DEMO_BROKEN;
    }
    lyn_free(errors);
    const char *index = NULL;
    for (size_t i = 0; i < lyn_arr_len(d->routes) && !index; i++)
        if (strcmp(lyn_obj_get_str(lyn_arr_get(d->routes, i), "path", ""), "/") == 0) index = lyn_obj_get_str(lyn_arr_get(d->routes, i), "component", NULL);
    LynVal *req = lyn_obj();
    lyn_obj_set_str(req, "method", "GET");
    lyn_obj_set_str(req, "path", "/");
    lyn_obj_set(req, "query", lyn_obj());
    lyn_obj_set(req, "headers", lyn_obj());
    LynReqCtx rc;
    lyn_req_init(&rc, d, req);
    rc.dev = false;      /* no reloading: Studio draws it again */
    rc.inline_js = true; /* its frame has an origin of its own, which gets no files from this server */
    char *body = index ? lyn_render_page(&rc, index, NULL, "") : lyn_strdup("<p>The demo has no page.</p>");
    bool threw = rc.page.is_raw && rc.page.status >= 400; /* what visitors of an app would get instead of the page */
    if (threw) fprintf(stderr, "%s\n", rc.err_what);
    char *doc = threw ? lyn_strdup("") : lyn_render_document(&rc, body);
    bool ok = true;
    for (size_t at = 0, n = strlen(doc); ok && at < n;) {
        ssize_t w = write(page, doc + at, n - at);
        if (w > 0) at += (size_t)w; else ok = w < 0 && errno == EINTR;
    }
    free(body);
    free(doc);
    lyn_req_free(&rc);
    lyn_free(req);
    lyn_app_free(d);
    return threw ? DEMO_THREW : ok ? 0 : 1;
}

/* The memory a process uses, in bytes; 0: not known */
static int64_t memory_of(pid_t pid) {
#if defined(__APPLE__)
    struct rusage_info_v0 u;
    return proc_pid_rusage(pid, RUSAGE_INFO_V0, (rusage_info_t *)&u) == 0 ? (int64_t)u.ri_phys_footprint : 0;
#else
    char p[64];
    snprintf(p, sizeof(p), "/proc/%ld/statm", (long)pid);
    FILE *f = fopen(p, "r");
    long all = 0, resident = 0;
    int got = f ? fscanf(f, "%ld %ld", &all, &resident) : 0;
    if (f) fclose(f);
    return got == 2 ? (int64_t)resident * sysconf(_SC_PAGESIZE) : 0;
#endif
}

/* What the compiler made of lyn.hpp for this demo alone: 25 MB with Clang, over 100 with GCC. The demo is built, it needs it no more. */
static void drop_precompiled(const char *dir) {
    char bin[PATH_MAX], p[PATH_MAX];
    if ((size_t)snprintf(bin, sizeof(bin), "%s/.lyn-cache/bin", dir) >= sizeof(bin)) return;
    DIR *d = opendir(bin);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) if (ends_with(de->d_name, ".gch") && (size_t)snprintf(p, sizeof(p), "%s/%s", bin, de->d_name) < sizeof(p)) unlink(p);
    closedir(d);
}

static bool has_ended(pid_t pid) {
    siginfo_t info;
    memset(&info, 0, sizeof(info));
    return waitid(P_PID, (id_t)pid, &info, WEXITED | WNOHANG | WNOWAIT) != 0 || info.si_pid == pid;
}

/* 0 and the page in out, or why not: DEMO_*, or how the program ended; what it said is in says */
static int run_apart(const char *dir, LynBuf *out, LynBuf *says) {
    static const char *const GIVE[] = {"PATH", "LANG", "LYN_CXX", "SDKROOT", "DEVELOPER_DIR", NULL}; /* what a C++ compiler may need */
    char self[PATH_MAX], tmp[PATH_MAX], *envp[8];
    int o[2], e[2], n = 0;
    if (!lyn_own_path(self, sizeof(self))) { lynbuf_puts(says, LYN_TOOL " doesn't find itself\n"); return DEMO_ENDED; }
    /* a home and a temporary folder of its own: ~/.ssh, ~/.netrc and what others keep there aren't where it looks */
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s/tmp", dir) >= sizeof(tmp) || !lyn_delete_tree(tmp) || !lyn_mkdir_p(tmp)) return DEMO_ENDED;
    if (pipe(o) != 0) return DEMO_ENDED;
    if (pipe(e) != 0) { close(o[0]); close(o[1]); return DEMO_ENDED; }
    for (int i = 0; GIVE[i]; i++) {
        const char *v = getenv(GIVE[i]);
        if (!v) continue;
        size_t room = strlen(GIVE[i]) + strlen(v) + 2;
        envp[n] = (char *)malloc(room);
        snprintf(envp[n++], room, "%s=%s", GIVE[i], v);
    }
    for (int i = 0; i < 2; i++) {
        size_t room = strlen(tmp) + 8;
        envp[n] = (char *)malloc(room);
        snprintf(envp[n++], room, "%s=%s", i ? "TMPDIR" : "HOME", tmp);
    }
    envp[n] = NULL;
    char *const argv[] = {LYN_TOOL, "studio:demo", (char *)dir, NULL};
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0); /* it and what it starts are stopped together */
        dup2(o[1], STDOUT_FILENO);
        dup2(e[1], STDERR_FILENO);
        for (int fd = 3; fd < 1024; fd++) close(fd); /* the app's connections and its database */
        if (chdir(tmp) == 0) execve(self, argv, envp);
        _exit(127);
    }
    if (pid > 0) setpgid(pid, pid); /* (whoever of the two is first) */
    close(o[1]);
    close(e[1]);
    while (n) free(envp[--n]);
    struct pollfd fds[2] = {{.fd = o[0], .events = POLLIN}, {.fd = e[0], .events = POLLIN}};
    LynBuf *into[2] = {out, says};
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    time_t until = now.tv_sec + DEMO_SECONDS;
    bool large = false, heavy = false, stop = pid < 0 || !demo_runs(pid);
    while (!stop && (fds[0].fd >= 0 || fds[1].fd >= 0)) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec >= until) { stop = true; break; }
        if (memory_of(pid) > DEMO_MEMORY) { stop = heavy = true; break; }
        bool ended = has_ended(pid);
        int more = poll(fds, 2, ended ? 0 : 100);
        if ((more < 0 && errno != EINTR) || (ended && more == 0)) break; /* (a program it left behind may still have the pipes) */
        for (int i = 0; i < 2; i++) {
            if (fds[i].fd < 0 || !fds[i].revents) continue;
            char buf[8192];
            ssize_t got = read(fds[i].fd, buf, sizeof(buf));
            if (got > 0) { if (into[i]->len + (size_t)got <= DEMO_MAX) lynbuf_append(into[i], buf, (size_t)got); else stop = large = true; }
            else if (got == 0 || errno != EINTR) fds[i].fd = -1;
        }
    }
    close(o[0]);
    close(e[0]);
    if (pid < 0) return DEMO_ENDED;
    int st = 0;
    for (int i = 0; !stop && i < 20 && !has_ended(pid); i++) { /* its page is out: it ends in a moment */
        struct timespec t = {0, 50000000L};
        nanosleep(&t, NULL);
    }
    kill(-pid, SIGKILL); /* also what it left behind */
    bool over = !demo_runs(0);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    lyn_delete_tree(tmp);
    drop_precompiled(dir);
    if (over) return DEMO_STOPPED;
    if (stop) return heavy ? DEMO_HEAVY : large ? DEMO_LARGE : DEMO_SLOW;
    return WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) && WTERMSIG(st) == SIGALRM ? DEMO_SLOW : DEMO_ENDED;
}

/* Deletes the demos nobody has looked at for a day: one is made again when it is opened */
static void clean_demos(const char *all, const char *but) {
    DIR *d = opendir(all);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        char p[PATH_MAX];
        struct stat st;
        if (strncmp(de->d_name, "studio_demo_", 12) != 0 || strcmp(de->d_name, but) == 0) continue;
        if ((size_t)snprintf(p, sizeof(p), "%s/%s", all, de->d_name) < sizeof(p) && lstat(p, &st) == 0 && time(NULL) - st.st_mtime > DEMO_KEPT) lyn_delete_tree(p);
    }
    closedir(d);
}

/* What the browser is told about everything ui/remote/demo answers: another's code runs in an origin of its own, where it
 * reaches neither Studio nor the app, also when its address is opened outside of Studio's frame. And the frame may show it. */
static void demo_headers(LynHttpResponse *resp) {
    lyn_obj_set_str(resp->headers, "Content-Security-Policy", "sandbox allow-scripts; frame-ancestors 'self'; form-action 'none'; base-uri 'none'");
    lyn_obj_set_str(resp->headers, "X-Frame-Options", "SAMEORIGIN");
    lyn_obj_set_str(resp->headers, "Referrer-Policy", "no-referrer");
    lyn_obj_set_str(resp->headers, "X-Content-Type-Options", "nosniff");
    lyn_obj_set_str(resp->headers, "Cache-Control", "no-store");
}

/* Whoever waits for a turn or has it doesn't hold the app's lock. false: no turn within half a minute. */
static bool demo_turn(void) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += DEMO_WAITS;
    lyn_rt_unlock();
    pthread_mutex_lock(&g_demo_mu);
    while (g_demo_busy && pthread_cond_timedwait(&g_demo_free, &g_demo_mu, &until) == 0) { }
    bool mine = !g_demo_busy;
    if (mine) g_demo_busy = true;
    pthread_mutex_unlock(&g_demo_mu);
    if (!mine) lyn_rt_lock();
    return mine;
}

static void demo_done(void) {
    pthread_mutex_lock(&g_demo_mu);
    g_demo_busy = false;
    pthread_cond_signal(&g_demo_free);
    pthread_mutex_unlock(&g_demo_mu);
    lyn_rt_lock();
}

/* The component and its demo page, compiled as an app of their own (in .lyn-cache/studio-demos/) and drawn; the
 * page runs in Studio's frame. */
static void run_demo(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    const LynVal *q = lyn_obj_get(rc->req, "query");
    char repo[256], branch[256], err[600] = "";
    repo_branch(q, repo, sizeof(repo), branch, sizeof(branch));
    char *file = field(q, "file"), *demo = field(q, "demo");
    const char *text_err = NULL;
    if (!*file || !*demo) text_err = "Both file and demo parameters are required";
    else if (!valid_repo(repo) || !valid_branch(branch)) text_err = "Invalid repository or branch";
    if (text_err) {
        lyn_http_resp_set_body(resp, 400, "text/plain; charset=utf-8", text_err, strlen(text_err));
        free(file); free(demo);
        return;
    }
    LynVal *cp = remote_preview(file, repo, branch, err, sizeof(err));
    LynVal *dp = cp ? remote_preview(demo, repo, branch, err, sizeof(err)) : NULL;
    if (!cp || !dp) {
        lyn_http_resp_set_body(resp, 500, "text/plain; charset=utf-8", err, strlen(err));
        lyn_free(cp); lyn_free(dp); free(file); free(demo);
        return;
    }
    char key[1200], hex[65], ns[64], dir[PATH_MAX], p[PATH_MAX];
    snprintf(key, sizeof(key), "%s@%s:%s:%s:%s:%s", repo, branch, file, demo, lyn_obj_get_str(cp, "sha256", ""), lyn_obj_get_str(dp, "sha256", ""));
    lyn_sha256_hex((const uint8_t *)key, strlen(key), hex);
    snprintf(ns, sizeof(ns), "studio_demo_%.12s", hex);
    if (!demo_turn()) {
        const char *m = "Other demos are still being made: open this one again in a moment.";
        lyn_http_resp_set_body(resp, 503, "text/plain; charset=utf-8", m, strlen(m));
        lyn_free(cp); lyn_free(dp); free(file); free(demo);
        return;
    }
    snprintf(dir, sizeof(dir), "%s/studio-demos", app->paths->cache);
    clean_demos(dir, ns);
    snprintf(dir, sizeof(dir), "%s/studio-demos/%s", app->paths->cache, ns);
    const char *comp_src = lyn_obj_get_str(cp, "source", ""), *page_src = lyn_obj_get_str(dp, "source", "");
    char stem[128];
    stem_of(file, stem, sizeof(stem));
    bool ok = safe_name(stem);
    snprintf(p, sizeof(p), "%s/ui/components", dir);
    ok = ok && lyn_mkdir_p(p);
    snprintf(p, sizeof(p), "%s/ui/components/%s" LYN_EXT, dir, stem);
    ok = ok && lyn_write_file_atomic(p, comp_src, strlen(comp_src), 0644);
    snprintf(p, sizeof(p), "%s/ui/pages", dir);
    ok = ok && lyn_mkdir_p(p);
    snprintf(p, sizeof(p), "%s/ui/pages/Index" LYN_EXT, dir);
    ok = ok && lyn_write_file_atomic(p, page_src, strlen(page_src), 0644);
    snprintf(p, sizeof(p), "%s/lyn.json", dir);
    ok = ok && lyn_write_file_atomic(p, "{\"name\": \"Demo\", \"sources\": [\"ui\"]}\n", 37, 0644);
    snprintf(p, sizeof(p), "%s/.env", dir);
    if (ok && access(p, F_OK) != 0) {
        char *k = lyn_random_hex(32), env[128];
        snprintf(env, sizeof(env), "APP_ENV=development\nAPP_KEY=%s\n", k);
        ok = lyn_write_file_atomic(p, env, strlen(env), 0600);
        free(k);
    }
    lyn_free(cp);
    lyn_free(dp);
    free(file);
    free(demo);
    LynBuf doc, says;
    lynbuf_init(&doc);
    lynbuf_init(&says);
    int code = ok ? run_apart(dir, &doc, &says) : 0;
    demo_done();
    if (!ok) { const char *m = "The demo can't be written to the cache folder"; lyn_http_resp_set_body(resp, 500, "text/plain; charset=utf-8", m, strlen(m)); return; }
    if (code != 0) {
        const char *why = code == DEMO_BROKEN ? "The demo doesn't compile:\n" : code == DEMO_THREW ? "The demo threw an exception:\n" : code == DEMO_OPEN ? "The demo wasn't run: it can't be kept from the network, files and other programs here.\n" : code == DEMO_SLOW ? "The demo took too long: it was stopped.\n" : code == DEMO_LARGE ? "The demo printed more than 4 MB: it was stopped.\n"
                        : code == DEMO_HEAVY ? "The demo used more than 512 MB of memory: it was stopped.\n"
                        : code == DEMO_STOPPED ? "The server stopped or started again meanwhile: open the demo again.\n" : "The demo ended before its page was done.\n";
        LynBuf m;
        lynbuf_init(&m);
        lynbuf_puts(&m, why);
        lynbuf_append(&m, says.data ? says.data : "", says.len < 8000 ? says.len : 8000);
        lyn_http_resp_set_body(resp, 500, "text/plain; charset=utf-8", m.data, m.len);
        lynbuf_free(&m); lynbuf_free(&doc); lynbuf_free(&says);
        return;
    }
    /* some room inside the frame */
    const char *page = doc.data ? doc.data : "", *at = strstr(page, "<body>");
    LynBuf out;
    lynbuf_init(&out);
    if (at) {
        lynbuf_append(&out, page, (size_t)(at - page));
        lynbuf_puts(&out, "<body style=\"margin:0;padding:16px;background:#f8fafc;font-family:ui-sans-serif,system-ui,sans-serif\">");
        lynbuf_puts(&out, at + 6);
    } else lynbuf_puts(&out, page);
    lynbuf_free(&doc);
    lynbuf_free(&says);
    lyn_http_resp_set_body(resp, 200, "text/html; charset=utf-8", out.data, out.len);
    lynbuf_free(&out);
}

static void api_demo(LynApp *app, LynReqCtx *rc, LynHttpResponse *resp) {
    demo_headers(resp);
    run_demo(app, rc, resp);
}

void lyn_studio_ui(LynApp *app, LynReqCtx *rc, const char *a, LynHttpResponse *resp) {
    if (!app->paths) { fail(app, resp, 500, "The project's folders aren't known"); return; }
    if (strcmp(a, "ui/catalog") == 0) api_catalog(app, resp);
    else if (strcmp(a, "ui/add") == 0) api_add(app, rc, resp);
    else if (strcmp(a, "ui/export") == 0) api_export(app, rc, resp);
    else if (strcmp(a, "ui/install") == 0) api_install(app, rc, resp);
    else if (strcmp(a, "ui/crud") == 0) api_crud(app, rc, resp);
    else if (strcmp(a, "ui/remote") == 0) api_remote(app, rc, resp);
    else if (strcmp(a, "ui/remote/preview") == 0) api_preview(app, rc, resp);
    else if (strcmp(a, "ui/remote/install") == 0) api_remote_install(app, rc, resp);
    else if (strcmp(a, "ui/remote/demo") == 0) api_demo(app, rc, resp);
    else fail(app, resp, 404, "Unknown studio endpoint");
}
