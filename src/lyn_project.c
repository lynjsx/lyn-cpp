#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "lyn_project.h"
#include "lyn_activity.h"
#include "lyn_core.h"
#include "lyn_crypto.h"
#include "lyn_runtime.h"
#include "lyn_runtime_files.h"
#include "lyn_compiler.h"

#include <ctype.h>
#include <dirent.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

/* =========================================================================
 * File Discovery
 * ========================================================================= */

static bool is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static bool exists(const char *p) { return access(p, F_OK) == 0; }

static size_t ends_in(const char *base, const char *ext) {
    size_t n = strlen(base), m = strlen(ext);
    return n > m && strcmp(base + n - m, ext) == 0 ? m : 0;
}

size_t lyn_source_end(const char *path) {
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    size_t n = ends_in(base, LYN_EXT);
    return n ? n : ends_in(base, LYN_EXT_SHORT);
}

bool lyn_source_target(const char *dir, const char *name, const char *ext, char *out, size_t cap) {
    const char *const ENDS[] = {LYN_EXT, LYN_EXT_SHORT, ext};
    struct stat st;
    for (int i = 0; i < 3; i++) {
        if ((size_t)snprintf(out, cap, "%s/%s%s", dir, name, ENDS[i]) >= cap) return false;
        if (i < 2 && lstat(out, &st) == 0) return true;
    }
    return true;
}

/* own: a folder that lyn.json names, or one that only has source in it: everything below it counts. Otherwise dir is the
 * whole project, and the folders for other things are left out. ext NULL: the source files of Lyn. */
static void scan_ext_files(const char *dir, const char *ext, LynVal *out_paths, bool own) {
    static const char *const OTHER[] = {"build", "data", "database", "public", "storage", "tests", NULL};
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (de->d_name[0] == '.' || strcmp(de->d_name, "node_modules") == 0) continue;
        char full[PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, de->d_name) >= (int)sizeof(full)) continue;
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode) && (stat(full, &st) != 0 || S_ISDIR(st.st_mode))) continue;
        if (S_ISDIR(st.st_mode)) {
            bool other = false;
            for (int i = 0; !own && OTHER[i]; i++) other = other || strcmp(de->d_name, OTHER[i]) == 0;
            if (!other) scan_ext_files(full, ext, out_paths, own);
        } else if (S_ISREG(st.st_mode)) {
            if (ext ? ends_in(de->d_name, ext) : lyn_source_end(de->d_name)) lyn_arr_push(out_paths, lyn_str(full));
        }
    }
    closedir(dp);
}

static int cmp_str_ptr(const void *a, const void *b) {
    const LynVal *va = *(const LynVal *const *)a;
    const LynVal *vb = *(const LynVal *const *)b;
    return strcmp(lyn_as_str(va, ""), lyn_as_str(vb, ""));
}

/* In order, each path once (one source folder can be inside another) */
static void sort_once(LynVal *paths) {
    if (!paths || paths->type != LYN_ARR || paths->u.a.len < 2) return;
    qsort(paths->u.a.items, paths->u.a.len, sizeof(LynVal *), cmp_str_ptr);
    size_t w = 1;
    for (size_t i = 1; i < paths->u.a.len; i++) {
        if (strcmp(lyn_as_str(paths->u.a.items[i], ""), lyn_as_str(paths->u.a.items[w - 1], "")) == 0) lyn_free(paths->u.a.items[i]);
        else paths->u.a.items[w++] = paths->u.a.items[i];
    }
    paths->u.a.len = w;
}

void lyn_project_sources(const LynPaths *p, LynVal *out_paths) {
    if (!p->nsources) scan_ext_files(p->root, NULL, out_paths, false);
    for (size_t i = 0; i < p->nsources; i++) scan_ext_files(p->sources[i], NULL, out_paths, true);
    sort_once(out_paths);
}

void lyn_c_helper_files(const LynPaths *p, LynVal *out_paths) {
    /* The start file, and every .cpp file in app/, src/, lib/ and the source folders */
    static const char *const DIRS[] = {"app", "src", "lib", "ui", NULL};
    if (p->bootstrap[0] && access(p->bootstrap, R_OK) == 0) lyn_arr_push(out_paths, lyn_str(p->bootstrap));
    char sub[PATH_MAX + 8];
    snprintf(sub, sizeof(sub), "%s/bootstrap" LYN_SRC_EXT, p->root);
    if (access(sub, R_OK) == 0) lyn_arr_push(out_paths, lyn_str(sub));
    for (int i = 0; DIRS[i]; i++) {
        snprintf(sub, sizeof(sub), "%s/%s", p->root, DIRS[i]);
        scan_ext_files(sub, LYN_SRC_EXT, out_paths, false);
    }
    for (size_t i = 0; i < p->nsources; i++) scan_ext_files(p->sources[i], LYN_SRC_EXT, out_paths, true);
    sort_once(out_paths);
}

/* =========================================================================
 * Where the parts of a project are (lyn.json, docs/project-structure.md)
 * ========================================================================= */

/* A path of lyn.json: relative to the project, or absolute */
static void project_path(const char *root, const char *v, char *out, size_t cap) {
    while (v[0] == '.' && v[1] == '/') v += 2;
    if (*v == '/') snprintf(out, cap, "%s", v);
    else snprintf(out, cap, "%s/%s", root, strcmp(v, ".") == 0 ? "" : v);
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == '/') out[--n] = '\0';
}

static bool g_quiet;
void lyn_paths_quiet(void) { g_quiet = true; }

/* Once per process for each project and message */
static void notice(const char *root, const char *msg) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static LynVal *seen = NULL;
    if (g_quiet) return;
    char key[4600];
    snprintf(key, sizeof(key), "%s|%s", root, msg);
    pthread_mutex_lock(&mu);
    if (!seen) seen = lyn_obj();
    bool first = !lyn_obj_has(seen, key);
    if (first) lyn_obj_set_bool(seen, key, true);
    pthread_mutex_unlock(&mu);
    if (first) fprintf(stderr, "[lyn] %s\n", msg);
}

static void add_error(LynVal *errors, const char *code, const char *file, int64_t line, const char *msg);

/* Some Windows editors put a BOM before the text */
static const char *after_bom(const char *text) { return strncmp(text, "\xEF\xBB\xBF", 3) == 0 ? text + 3 : text; }

/* The line of lyn.json a key is on */
static int64_t key_line(const char *json, const char *key) {
    char quoted[64];
    snprintf(quoted, sizeof(quoted), "\"%s\"", key);
    const char *at = json ? strstr(json, quoted) : NULL;
    int64_t line = 1;
    for (const char *p = json; at && p < at; p++) line += *p == '\n';
    return line;
}

/* "file:app.sqlite" or "sqlite:///x" as "database": SQLite would make a folder of that name */
static bool is_address(const char *db) { return strncmp(db, "file:", 5) == 0 || strncmp(db, "sqlite:", 7) == 0 || strstr(db, "://"); }

/* A key of lyn.json that holds something else than it takes, by its name. lyncpp check takes it for an error; the server says
 * it, uses the default, and the rest counts. Only "sources" and "bootstrap" are errors there too: an app without its
 * bootstrap would run without its sign-in and access rules. */
static void check_types(const char *root, const LynVal *config, const char *json, bool check, LynVal *errors) {
    static const struct { const char *in, *key, *takes, *kinds; } KEYS[] = { /* kinds: s text, b true/false, f false, l a list, o an object, n a port */
        {NULL, "name", "text", "s"}, {NULL, "sources", "a list of folders", "slo"}, {NULL, "pages", "a folder, or false for none", "sf"},
        {NULL, "components", "a folder", "s"}, {NULL, "extension", "\"" LYN_EXT_NAME "\" or \"" LYN_EXT_SHORT_NAME "\"", "s"}, {NULL, "public", "a folder", "s"}, {NULL, "cache", "a folder", "s"},
        {NULL, "navigation", "\"spa\" or \"mpa\"", "s"}, {NULL, "bootstrap", "a file", "s"}, {NULL, "database", "a file, or \":memory:\"", "s"},
        {NULL, "db", "a file, or \":memory:\"", "s"}, {NULL, "migrations", "a folder", "s"}, {NULL, "port", "a whole number from 0 to 65535", "n"},
        {NULL, "lang", "text", "s"}, {NULL, "sessionCookie", "text", "s"}, {NULL, "cc", "a list of compiler arguments", "l"},
        {NULL, "auth", "an object", "o"}, {NULL, "admin", "an object", "o"}, {"auth", "table", "text", "s"}, {"auth", "id", "text", "s"},
        {"admin", "title", "text", "s"}, {"admin", "permission", "text", "s"},
        {"admin", "autoDiscover", "true or false", "b"}, {"admin", "includeAll", "true or false", "b"}, {NULL, NULL, NULL, NULL}};
    char msg[300];
    for (int i = 0; KEYS[i].key; i++) {
        const LynVal *v = lyn_obj_get(KEYS[i].in ? lyn_obj_get(config, KEYS[i].in) : config, KEYS[i].key);
        if (!v || v->type == LYN_NULL) continue;
        const char *k = KEYS[i].kinds;
        bool ok = (v->type == LYN_STR && strchr(k, 's')) || (v->type == LYN_ARR && strchr(k, 'l')) || (v->type == LYN_OBJ && strchr(k, 'o'))
               || (v->type == LYN_BOOL && (strchr(k, 'b') || (!v->u.b && strchr(k, 'f')))) || (v->type == LYN_INT && v->u.i >= 0 && v->u.i <= 65535 && strchr(k, 'n'));
        for (size_t j = 0; ok && v->type == LYN_ARR && j < v->u.a.len; j++) ok = v->u.a.items[j]->type == LYN_STR;
        if (ok && strcmp(KEYS[i].key, "navigation") == 0) ok = !v->u.s.len || strcmp(v->u.s.ptr, "spa") == 0 || strcmp(v->u.s.ptr, "mpa") == 0 || strcmp(v->u.s.ptr, "ssr") == 0; /* "ssr" is "mpa" */
        if (ok && strcmp(KEYS[i].key, "extension") == 0) ok = strcmp(v->u.s.ptr, LYN_EXT_NAME) == 0 || strcmp(v->u.s.ptr, LYN_EXT_SHORT_NAME) == 0;
        if (ok) continue;
        char file[PATH_MAX + 16];
        snprintf(file, sizeof(file), "%s/lyn.json", root);
        bool stops = check || strcmp(KEYS[i].key, "sources") == 0 || strcmp(KEYS[i].key, "bootstrap") == 0;
        snprintf(msg, sizeof(msg), "%s\"%s%s%s\" has to be %s%s", stops ? "" : "lyn.json: ", KEYS[i].in ? KEYS[i].in : "", KEYS[i].in ? "." : "", KEYS[i].key, KEYS[i].takes,
                 stops ? "" : v->type == LYN_ARR && strchr(k, 'l') ? ": what isn't text in it is left out" : ": it is ignored");
        if (stops) add_error(errors, "CONFIG", file, key_line(json, KEYS[i].key), msg);
        else notice(root, msg);
    }
    const LynVal *src = lyn_obj_get(config, "sources");
    if (src && (src->type == LYN_ARR ? src->u.a.len : src->type == LYN_OBJ ? src->u.o.len : 0) > LYN_MAX_SOURCES) {
        snprintf(msg, sizeof(msg), "lyn.json: \"sources\" takes %d folders: the ones after them are ignored", LYN_MAX_SOURCES);
        notice(root, msg);
    }
    const char *db = lyn_obj_get_str(config, "database", lyn_obj_get_str(config, "db", ""));
    if (is_address(db)) {
        char file[PATH_MAX + 16];
        snprintf(file, sizeof(file), "%s/lyn.json", root);
        add_error(errors, "CONFIG", file, key_line(json, *lyn_obj_get_str(config, "database", "") ? "database" : "db"), "\"database\" takes the path of a file, such as \"database/app.sqlite\", not an address");
    }
    if (*lyn_obj_get_str(config, "db", "") && *lyn_obj_get_str(config, "database", "")) notice(root, "lyn.json: \"db\" is ignored, because \"database\" is there too");
}

void lyn_paths_resolve(const char *root, const LynVal *config, LynPaths *p, bool notices) {
    char tmp[PATH_MAX + 64];
    memset(p, 0, sizeof(*p));
    snprintf(p->root, sizeof(p->root), "%s", root);
    size_t rl = strlen(p->root);
    while (rl > 1 && p->root[rl - 1] == '/') p->root[--rl] = '\0';
    root = p->root;
    LynVal *own = NULL;
    if (!config) {
        snprintf(tmp, sizeof(tmp), "%s/lyn.json", root);
        char *raw = lyn_read_file_alloc(tmp, NULL);
        own = raw ? lyn_json_parse(after_bom(raw), NULL, 0) : NULL;
        free(raw);
        config = own;
    }
    if (config && config->type != LYN_OBJ) config = NULL;
#define SOURCE(v) do { if (*(v) && p->nsources < LYN_MAX_SOURCES) project_path(root, v, p->sources[p->nsources++], sizeof(p->sources[0])); } while (0)
#define KEY(k, dflt, out) do { const char *v_ = lyn_obj_get_str(config, k, ""); project_path(root, *v_ ? v_ : dflt, out, sizeof(out)); } while (0)

    /* sources: a list of folders, or {"folder": "namespace"} (a source file says its own namespace) */
    const LynVal *src = lyn_obj_get(config, "sources");
    if (src && src->type == LYN_ARR) for (size_t i = 0; i < src->u.a.len; i++) SOURCE(lyn_as_str(lyn_arr_get(src, i), ""));
    else if (src && src->type == LYN_OBJ) for (size_t i = 0; i < src->u.o.len; i++) SOURCE(src->u.o.entries[i].key);
    else if (src && src->type == LYN_STR) SOURCE(src->u.s.ptr);

    const LynVal *pages = lyn_obj_get(config, "pages");
    if (!(pages && pages->type == LYN_BOOL && !pages->u.b)) {
        KEY("pages", "ui/pages", p->pages);
        static const char *const OTHER[] = {"ui/Pages", "src/pages", NULL};
        for (int i = 0; !exists(p->pages) && OTHER[i]; i++) {
            snprintf(tmp, sizeof(tmp), "%s/%s", root, OTHER[i]);
            if (!exists(tmp)) continue;
            snprintf(p->pages, sizeof(p->pages), "%s", tmp);
            if (notices && i == 1) notice(root, "src/pages is now ui/pages: move the folder, or say \"pages\": \"src/pages\" in lyn.json");
        }
    }
    KEY("components", "ui/components", p->components);
    snprintf(tmp, sizeof(tmp), "%s/ui/Components", root);
    if (!lyn_obj_has(config, "components") && !exists(p->components) && exists(tmp)) snprintf(p->components, sizeof(p->components), "%s", tmp);
    KEY("public", "public", p->public_dir);
    KEY("cache", ".lyn-cache", p->cache);

    KEY("migrations", "database/migrations", p->migrations);
    snprintf(tmp, sizeof(tmp), "%s/migrations", root);
    if (!lyn_obj_has(config, "migrations") && !is_dir(p->migrations) && is_dir(tmp)) {
        snprintf(p->migrations, sizeof(p->migrations), "%s", tmp);
        if (notices) notice(root, "migrations/ is now database/migrations/: move the folder, or say \"migrations\": \"migrations\" in lyn.json");
    }

    /* bootstrap: the file with lyn_app_bootstrap */
    const char *boot = lyn_obj_get_str(config, "bootstrap", "");
    if (*boot) project_path(root, boot, p->bootstrap, sizeof(p->bootstrap));
    else {
        static const char *const FILES[] = {"app/boot" LYN_SRC_EXT, "app/bootstrap" LYN_SRC_EXT, "bootstrap" LYN_SRC_EXT, NULL};
        for (int i = 0; !p->bootstrap[0] && FILES[i]; i++) {
            snprintf(tmp, sizeof(tmp), "%s/%s", root, FILES[i]);
            if (!exists(tmp)) continue;
            snprintf(p->bootstrap, sizeof(p->bootstrap), "%s", tmp);
            if (notices && i == 2) notice(root, "bootstrap" LYN_SRC_EXT " is now app/boot" LYN_SRC_EXT ": move the file, or say \"bootstrap\": \"bootstrap" LYN_SRC_EXT "\" in lyn.json");
        }
    }

    const char *db = lyn_obj_get_str(config, "database", "");
    if (!*db && *lyn_obj_get_str(config, "db", "")) {
        db = lyn_obj_get_str(config, "db", "");
        if (notices) notice(root, "lyn.json: \"db\" is now \"database\"");
    }
    if (*db && strcmp(db, ":memory:") != 0) project_path(root, db, p->database, sizeof(p->database));

    const char *nav = lyn_obj_get_str(config, "navigation", "mpa");
    snprintf(p->navigation, sizeof(p->navigation), "%s", strcmp(nav, "spa") == 0 ? "spa" : "mpa");
    snprintf(p->ext, sizeof(p->ext), "%s", strcmp(lyn_obj_get_str(config, "extension", ""), LYN_EXT_SHORT_NAME) == 0 ? LYN_EXT_SHORT : LYN_EXT);
    int64_t port = lyn_obj_get_int(config, "port", 8080);
    p->port = port >= 0 && port <= 65535 ? (int)port : -1;

    /* What the app writes as it runs: storage/ and the cache folder; data/ of older projects while it is there */
    bool old = false;
#define WRITES(was, out, where, name) do { \
        snprintf(tmp, sizeof(tmp), "%s/data/" was, root); \
        if (exists(tmp)) { snprintf(out, sizeof(out), "%s", tmp); old = true; } \
        else snprintf(out, sizeof(out), "%s/" name, where); } while (0)
    WRITES("storage", p->storage, root, "storage");
    WRITES("cache", p->file_cache, p->cache, "data");
    WRITES("mail.log", p->mail_log, p->cache, "mail.log");
    if (old && notices) notice(root, "data/ is now storage/ (uploaded files) and .lyn-cache/ (cache, mail.log): move what is in it; data/ is used while it is there");
#undef WRITES
#undef KEY
#undef SOURCE
    lyn_free(own);
}

const char *lyn_paths_rel(const LynPaths *p, const char *abs_path) {
    if (!p || !abs_path) return abs_path ? abs_path : "";
    size_t rl = strlen(p->root);
    return strncmp(abs_path, p->root, rl) == 0 && abs_path[rl] == '/' ? abs_path + rl + 1 : abs_path;
}

static LynPaths *paths_of(const char *root, const LynVal *config, bool notices) {
    LynPaths *p = (LynPaths *)malloc(sizeof(LynPaths));
    lyn_paths_resolve(root, config, p, notices);
    return p;
}

/* =========================================================================
 * Route Discovery & Helpers
 * ========================================================================= */

static void file_to_route(const char *pages_dir, const char *filepath, char *out, size_t cap) {
    size_t plen = strlen(pages_dir);
    const char *rel = filepath + plen;
    while (*rel == '/') rel++;
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", rel);
    buf[strlen(buf) - lyn_source_end(buf)] = '\0';

    LynBuf rb; lynbuf_init(&rb);
    char *p = buf;
    while (p && *p) {
        char *sl = strchr(p, '/');
        if (sl) *sl = '\0';
        if (lyn_strcasecmp(p, "index") != 0) {
            lynbuf_putc(&rb, '/');
            if (p[0] == '[' || p[0] == '{') lynbuf_puts(&rb, p);
            else for (char *q = p; *q; q++) lynbuf_putc(&rb, (char)tolower((unsigned char)*q));
        }
        p = sl ? sl + 1 : NULL;
    }
    if (rb.len == 0) lynbuf_putc(&rb, '/');
    snprintf(out, cap, "%s", rb.data);
    lynbuf_free(&rb);
}

static bool route_is_dynamic(const char *path) {
    return strchr(path, ':') != NULL || strchr(path, '[') != NULL || strchr(path, '{') != NULL;
}

static int route_priority_cmp(const void *a, const void *b) {
    const LynVal *ra = *(const LynVal *const *)a;
    const LynVal *rb = *(const LynVal *const *)b;
    const char *pa = lyn_obj_get_str(ra, "path", "");
    const char *pb = lyn_obj_get_str(rb, "path", "");
    bool da = route_is_dynamic(pa), db = route_is_dynamic(pb);
    if (da != db) return da ? 1 : -1;
    return strcmp(pa, pb);
}

static char *mask_message(const void *env, const char *text) { return lyn_mask_message((const LynEnv *)env, text); }

static void db_table_live_hook(const char *table, bool is_write, void *ud) {
    LynApp *app = (LynApp *)ud;
    if (is_write && app) {
        char ch[96];
        snprintf(ch, sizeof(ch), "table:%s", table);
        LynVal *ev = lyn_obj();
        lyn_obj_set_str(ev, "table", table);
        lyn_live_emit(&app->live, ch, ev);
        lyn_free(ev);
    }
}

static void add_error(LynVal *errors, const char *code, const char *file, int64_t line, const char *msg) {
    LynVal *e = lyn_obj();
    lyn_obj_set_str(e, "code", code);
    if (file && *file) { lyn_obj_set_str(e, "file", file); lyn_obj_set_int(e, "line", line); }
    lyn_obj_set_str(e, "message", msg);
    lyn_arr_push(errors, e);
}

#if defined(__APPLE__)
#define LIB_EXT "dylib"
#else
#define LIB_EXT "so"
#endif

/* How many C++ compilers run at once: LYN_CC_JOBS, else 2 */
static int at_once(void) {
    const char *e = getenv("LYN_CC_JOBS");
    int n = e ? atoi(e) : 0;
    return n > 0 && n < 65 ? n : 2;
}

typedef struct { char **v; size_t n; } Args;
static void arg(Args *a, const char *s) {
    if (a->n % 32 == 0) a->v = (char **)realloc(a->v, (a->n + 33) * sizeof(char *));
    a->v[a->n++] = lyn_strdup(s);
    a->v[a->n] = NULL;
}
static void args_free(Args *a) {
    for (size_t i = 0; i < a->n; i++) free(a->v[i]);
    free(a->v);
    a->v = NULL;
    a->n = 0;
}

/* Built with sanitizers (make SAN=1), lyncpp builds the app with them, too */
#if defined(__SANITIZE_ADDRESS__)
#define SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define SANITIZED 1
#endif
#endif
#ifdef SANITIZED
static const char *const SANITIZE[] = {"-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer", "-g", NULL};
#else
static const char *const SANITIZE[] = {NULL};
#endif

/* What every file of the app is compiled with. "cc" in lyn.json adds to it: ["-DX", "-Ithird", "-lcurl"] */
static void compile_flags(LynApp *app, Args *a) {
    char t[PATH_MAX + 32];
    static const char *const FLAGS[] = {"-O1", "-std=c++20", "-fPIC", "-fvisibility=hidden", "-fvisibility-inlines-hidden", "-Wno-unused", "-Werror=return-type", "-g1",
        "-gdwarf-4", /* addr2line up to 2.42 at least names the wrong file for the first function of a file in version 5 */
        NULL};
    arg(a, lyn_cc_bin());
    for (int i = 0; FLAGS[i]; i++) arg(a, FLAGS[i]);
    for (int i = 0; SANITIZE[i]; i++) arg(a, SANITIZE[i]);
    const LynVal *more = lyn_obj_get(app->config, "cc");
    for (size_t i = 0; i < lyn_arr_len(more); i++) {
        const char *m = lyn_as_str(lyn_arr_get(more, i), "");
        if (m[0] == '-' && m[1] && strchr("IDUOWfmgs", m[1]) && strncmp(m, "-Wl,", 4) != 0 && strcmp(m, "-framework") != 0) arg(a, m);
    }
    snprintf(t, sizeof(t), "-I%s", app->sdk);
    arg(a, t);
    snprintf(t, sizeof(t), "-I%s", app->root_dir);
    arg(a, t);
    snprintf(t, sizeof(t), "-I%s/app", app->root_dir);
    arg(a, t);
#if defined(__APPLE__)
    if (access("/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include/sqlite3.h", R_OK) == 0) /* for a compiler that isn't Apple's */
        arg(a, "-idirafter/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include");
#endif
}

static void cc_failed(const char *said, LynVal *errors) {
    if (!lyn_cc_errors(said, errors)) add_error(errors, "C++", NULL, 0, said);
}

/* What is in use stays: clean_cache deletes what is old */
static void touch(const char *path) { utime(path, NULL); }

/* Each file is compiled once for what is in it: a change in one file compiles one file. `same` goes into every hash:
 * headers, flags, the version. Then all are linked into one library. */
static bool build_native_bundle(LynApp *app, const char *const *files, const size_t *lens, char *const *texts, size_t n,
                                const char *same, const char *hash, char *out_path, size_t cap, LynVal *errors) {
    char dir[PATH_MAX], tmp[PATH_MAX + 100], pre[PATH_MAX + 100];
    if (snprintf(dir, sizeof(dir), "%s/bin", app->paths->cache) >= (int)sizeof(dir) - 80) return false;
    lyn_mkdir_p(dir);
    snprintf(out_path, cap, "%s/app_%.16s." LIB_EXT, dir, hash);
    if (access(out_path, R_OK) == 0) { touch(out_path); return true; }

    /* lyn.hpp and the standard headers take longer than most files of an app: they are compiled once */
    Args pch = {0};
    LynBuf said;
    lynbuf_init(&said);
    lynbuf_puts(&said, "");
    snprintf(pre, sizeof(pre), "%s/pre_%.16s.hpp", dir, same);
    snprintf(tmp, sizeof(tmp), "%s.gch", pre);
    bool ok = true;
    if (access(tmp, R_OK) != 0) {
        static const char TEXT[] = "#include \"lyn/rt.hpp\"\n";
        char made[PATH_MAX + 130];
        lyn_write_file_atomic(pre, TEXT, sizeof(TEXT) - 1, 0644);
        snprintf(made, sizeof(made), "%s/new_%d.gch", dir, (int)getpid());
        compile_flags(app, &pch);
        arg(&pch, "-x"); arg(&pch, "c++-header");
        arg(&pch, pre);
        arg(&pch, "-o"); arg(&pch, made);
        ok = lyn_run_cc(pch.v, &said);
        if (ok && rename(made, tmp) != 0) { ok = false; lynbuf_appendf(&said, "\n%s can't be written", tmp); }
        if (!ok) { cc_failed(said.data, errors); unlink(made); }
        args_free(&pch);
    } else touch(tmp); /* not the .hpp: a .gch older than its header is refused */

    Args link = {0}, *todo = (Args *)calloc(n + 1, sizeof(Args));
    char (*made)[2][PATH_MAX + 100] = calloc(n + 1, sizeof(*made));
    size_t nt = 0;
    arg(&link, lyn_cc_bin());
    for (int i = 0; SANITIZE[i]; i++) arg(&link, SANITIZE[i]);
#if defined(__APPLE__)
    /* Names of lyn.hpp come from this program. Without the loader a library of the system that has the name too would
     * win: macOS has a cache_get of its own. */
    char self[PATH_MAX];
    uint32_t room = sizeof(self);
    arg(&link, "-bundle");
    if (_NSGetExecutablePath(self, &room) == 0) { arg(&link, "-bundle_loader"); arg(&link, self); }
    arg(&link, "-undefined");
    arg(&link, "dynamic_lookup");
#else
    arg(&link, "-shared");
    arg(&link, "-Wl,-Bsymbolic"); /* the functions of the app before those of a library with the same name */
#endif
    for (size_t i = 0; ok && i < n; i++) {
        LynBuf in; lynbuf_init(&in);
        char h[65], o[PATH_MAX + 64];
        lynbuf_puts(&in, same);
        lynbuf_puts(&in, files[i]);
        lynbuf_putc(&in, '\0');
        lynbuf_append(&in, texts[i], lens[i]);
        lyn_sha256_hex((const uint8_t *)in.data, in.len, h);
        lynbuf_free(&in);
        snprintf(o, sizeof(o), "%s/obj_%.24s.o", dir, h);
        arg(&link, o);
        if (access(o, R_OK) == 0) { touch(o); continue; }
        bool twice = false;
        for (size_t k = 0; k < nt; k++) twice = twice || strcmp(made[k][1], o) == 0;
        if (twice) continue;
        snprintf(made[nt][0], sizeof(made[nt][0]), "%s/new_%d_%zu.o", dir, (int)getpid(), i);
        snprintf(made[nt][1], sizeof(made[nt][1]), "%s", o);
        Args *a = &todo[nt];
        compile_flags(app, a);
        arg(a, "-include"); arg(a, pre);
        arg(a, "-c"); arg(a, files[i]);
        arg(a, "-o"); arg(a, made[nt][0]);
        nt++;
    }
    if (ok && nt) {
        char ***av = (char ***)calloc(nt, sizeof(char **));
        LynBuf *outs = (LynBuf *)calloc(nt, sizeof(LynBuf));
        bool *oks = (bool *)calloc(nt, sizeof(bool));
        for (size_t i = 0; i < nt; i++) { av[i] = todo[i].v; lynbuf_init(&outs[i]); lynbuf_puts(&outs[i], ""); }
        lyn_run_ccs((char *const *const *)av, nt, at_once(), outs, oks);
        for (size_t i = 0; i < nt; i++) {
            if (oks[i] && rename(made[i][0], made[i][1]) != 0) { oks[i] = false; lynbuf_appendf(&outs[i], "\n%s can't be written", made[i][1]); }
            if (!oks[i]) { ok = false; cc_failed(outs[i].data, errors); unlink(made[i][0]); }
            lynbuf_free(&outs[i]);
        }
        free(av); free(outs); free(oks);
    }
    if (ok) {
        const LynVal *more = lyn_obj_get(app->config, "cc");
        snprintf(tmp, sizeof(tmp), "%s/new_%d_%.16s." LIB_EXT, dir, (int)getpid(), hash);
        arg(&link, "-o"); arg(&link, tmp);
        for (size_t i = 0; i < lyn_arr_len(more); i++) {
            const char *m = lyn_as_str(lyn_arr_get(more, i), "");
            if (*m) arg(&link, m); /* (GCC takes an empty one for a file) */
        }
        said.len = 0;
        lynbuf_puts(&said, "");
        ok = lyn_run_cc(link.v, &said);
        if (ok && rename(tmp, out_path) != 0) { ok = false; lynbuf_appendf(&said, "\n%s can't be written", out_path); }
        if (!ok) { cc_failed(said.data, errors); unlink(tmp); }
    }
    for (size_t i = 0; i < nt; i++) args_free(&todo[i]);
    free(todo);
    free(made);
    args_free(&link);
    lynbuf_free(&said);
    return ok;
}

/* The function that starts the app: 1 with a parameter, 2 without, 0 when the file has none, and
 * -1 when it has one that looks like it: another name, or a lyn::App. Comments, strings and a mere declaration don't count. */
static int bootstrap_in(const char *t) {
    static const char NAME[] = "lyn_app_bootstrap";
    int like = 0;
    for (const char *p = t; p && *p;) {
        if (p[0] == '/' && p[1] == '/') { p += strcspn(p, "\n"); continue; }
        if (p[0] == '/' && p[1] == '*') { p = strstr(p + 2, "*/"); if (!p) return like; p += 2; continue; }
        if (*p == '"' || *p == '\'') { char q = *p++; while (*p && *p != q && *p != '\n') p += *p == '\\' && p[1] ? 2 : 1; if (*p) p++; continue; }
        if (!isalpha((unsigned char)*p) && *p != '_') { p++; continue; }
        const char *word = p;
        while (isalnum((unsigned char)*p) || *p == '_') p++;
        const char *a = p + strspn(p, " \t\r\n");
        if (*a != '(') continue;
        if ((size_t)(p - word) != sizeof(NAME) - 1 || strncmp(word, NAME, sizeof(NAME) - 1) != 0) {
            const char *b = strstr(word, "bootstrap"), *end = strchr(a, ')'), *given = strstr(a, "lyn::App");
            if ((b && b < p) || (end && given && given < end)) like = -1;
            continue;
        }
        a++;
        const char *z = strchr(a, ')');
        if (!z) return like;
        const char *after = z + 1 + strspn(z + 1, " \t\r\n");
        if (strncmp(after, "noexcept", 8) == 0) after += 8 + strspn(after + 8, " \t\r\n");
        if (*after != '{') { p = z; continue; }
        a += strspn(a, " \t\r\n");
        return a == z || (strncmp(a, "void", 4) == 0 && a + 4 + strspn(a + 4, " \t\r\n") == z) ? 2 : 1;
    }
    return like;
}

/* What no start used for a week, and files that a killed process left */
static void clean_cache(const char *cache) {
    char dir[PATH_MAX];
    if (snprintf(dir, sizeof(dir), "%s/bin", cache) >= (int)sizeof(dir)) return;
    DIR *dp = opendir(dir);
    if (!dp) return;
    time_t now = time(NULL);
    struct dirent *de;
    while ((de = readdir(dp))) {
        if (strncmp(de->d_name, "app_", 4) != 0 && strncmp(de->d_name, "new_", 4) != 0 && strncmp(de->d_name, "obj_", 4) != 0 && strncmp(de->d_name, "pre_", 4) != 0) continue;
        char p[PATH_MAX + 300];
        struct stat st;
        snprintf(p, sizeof(p), "%s/%s", dir, de->d_name);
        if (lstat(p, &st) != 0 || !S_ISREG(st.st_mode) || now - st.st_mtime <= 7 * 86400) continue;
        size_t len = strlen(p);
        if (len > 4 && strcmp(p + len - 4, ".hpp") == 0) { /* as long as its .gch is in use */
            char g[PATH_MAX + 310];
            snprintf(g, sizeof(g), "%s.gch", p);
            if (stat(g, &st) == 0 && now - st.st_mtime <= 7 * 86400) continue;
        }
        unlink(p);
    }
    closedir(dp);
}

static void hash_files(LynBuf *b, const LynVal *paths) {
    for (size_t i = 0; i < lyn_arr_len(paths); i++) {
        const char *p = lyn_as_str(lyn_arr_get(paths, i), "");
        size_t n = 0;
        char *t = lyn_read_file_alloc(p, &n);
        lynbuf_puts(b, p);
        lynbuf_putc(b, '\0');
        if (t) lynbuf_append(b, t, n);
        lynbuf_putc(b, '\0');
        free(t);
    }
}

static bool under(const char *dir, const char *path) { size_t n = strlen(dir); return strncmp(path, dir, n) == 0 && path[n] == '/'; }

/* What find_pages finds: the routes, the layout and the "not found" page */
typedef struct { LynVal *routes; char **layout, **notfound; const char *layout_file, *notfound_file; } Pages;

/* Do the two answer at the same addresses? /x/[id] and /x/[slug] do; /x/[id] and /x/[...rest] don't */
static bool same_addresses(const char *a, const char *b) {
    while (*a && *b) {
        if (strchr("[{", *a) && strchr("[{", *b) && strncmp(a + 1, "...", 3) != 0 && strncmp(b + 1, "...", 3) != 0) {
            a += strcspn(a, "]}/");
            b += strcspn(b, "]}/");
            if (strchr("]}", *a) && strchr("]}", *b) && *a && *b) { a++; b++; }
        } else if (*a++ != *b++) return false;
    }
    return *a == *b;
}

static void add_route(Pages *app, const LynVal *comp, const char *path, LynVal *errors) {
    for (size_t i = 0; i < lyn_arr_len(app->routes); i++) {
        const LynVal *r = lyn_arr_get(app->routes, i);
        if (!same_addresses(lyn_obj_get_str(r, "path", ""), path)) continue;
        char msg[PATH_MAX + 1300];
        snprintf(msg, sizeof(msg), "%.600s (%s) already answers at %.600s", lyn_obj_get_str(r, "component", ""), lyn_obj_get_str(r, "file", ""), lyn_obj_get_str(r, "path", ""));
        add_error(errors, "DUPLICATE", lyn_obj_get_str(comp, "file", ""), lyn_obj_get_int(comp, "line", 1), msg);
        return;
    }
    LynVal *r = lyn_obj();
    lyn_obj_set_str(r, "path", path);
    lyn_obj_set_str(r, "component", lyn_obj_get_str(comp, "name", ""));
    lyn_obj_set_str(r, "file", lyn_obj_get_str(comp, "file", ""));
    lyn_arr_push(app->routes, r);
}

static void one_only(char **slot, const char **file, const LynVal *comp, const char *what, LynVal *errors) {
    const char *name = lyn_obj_get_str(comp, "name", "");
    if (*slot && strcmp(*slot, name) != 0) {
        char msg[PATH_MAX + 1300];
        snprintf(msg, sizeof(msg), "%.600s (%s) and %.600s are both the %s of this app. There can be one", *slot, *file, name, what);
        add_error(errors, "DUPLICATE", lyn_obj_get_str(comp, "file", ""), lyn_obj_get_int(comp, "line", 1), msg);
        return;
    }
    free(*slot);
    *slot = lyn_strdup(name);
    *file = lyn_obj_get_str(comp, "file", "");
}

/* Which address, layout and "not found" page the components of one file are */
static void find_pages(Pages *app, const char *pages_dir, const char *file, const LynVal *comps, LynVal *errors) {
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;
    char stem[300];
    snprintf(stem, sizeof(stem), "%.*s", (int)(strlen(base) - lyn_source_end(base)), base);
    bool routed = false;
    for (size_t k = 0; k < lyn_arr_len(comps); k++) routed = routed || lyn_obj_has(lyn_obj_get(lyn_arr_get(comps, k), "annotations"), "Route");
    for (size_t k = 0; k < lyn_arr_len(comps); k++) {
        const LynVal *cm = lyn_arr_get(comps, k), *anns = lyn_obj_get(cm, "annotations");
        const char *name = lyn_obj_get_str(cm, "short", "");
        bool page = *pages_dir && under(pages_dir, file) && k == 0;
        if (lyn_obj_has(anns, "Layout") || lyn_strcasecmp(name, "Layout") == 0 || (page && lyn_strcasecmp(stem, "layout") == 0)) one_only(app->layout, &app->layout_file, cm, "layout", errors);
        else if (lyn_obj_has(anns, "NotFound") || lyn_strcasecmp(name, "NotFound") == 0 || (page && (lyn_strcasecmp(stem, "notfound") == 0 || lyn_strcasecmp(stem, "not_found") == 0)))
            one_only(app->notfound, &app->notfound_file, cm, "page for wrong addresses", errors);
        else if (lyn_obj_has(anns, "Route")) add_route(app, cm, lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_obj_get(anns, "Route"), "_args"), 0), "/"), errors);
        else if (page && !routed) {
            char path[512];
            file_to_route(pages_dir, file, path, sizeof(path));
            add_route(app, cm, path, errors);
        }
    }
}

void lyn_app_pages(const LynPaths *where, LynCompileResult *const *files, const char *const *paths, size_t n, LynVal *routes, char **layout, char **notfound) {
    Pages found = {routes, layout, notfound, "", ""};
    LynVal *errors = lyn_arr();
    for (size_t i = 0; i < n; i++) find_pages(&found, where->pages, paths[i], lyn_obj_get(files[i]->ast, "components"), errors);
    lyn_free(errors);
}

/* Whether it was written: not when the file has this text already */
static bool write_if_new(const char *path, const char *text) {
    size_t n = 0, len = strlen(text);
    char *old = lyn_read_file_alloc(path, &n);
    bool other = !old || n != len || memcmp(old, text, len) != 0;
    if (other) lyn_write_file_atomic(path, text, len, 0644);
    free(old);
    return other;
}

/* The headers of Lyn are in the binary, so it needs nothing beside it. The C++ compiler gets them as files: in a folder
 * of their own for each version, all of one time. Clang refuses a precompiled header whose files were written later, so
 * an app that went back to the version before, or came as a copy, would never start again. */
#define SDK_TIME 1000000000
static bool of_sdk(const LynRuntimeFile *f, bool *api) {
    size_t n = strlen(f->name);
    *api = strncmp(f->name, "include/lyn/", 12) == 0;
    return *api || (strncmp(f->name, "src/", 4) == 0 && strcmp(f->name + n - 2, ".h") == 0);
}

static void write_sdk(LynApp *app, LynBuf *hash) {
    char path[PATH_MAX + 300], made[PATH_MAX + 340], id[65];
    const struct utimbuf when = {SDK_TIME, SDK_TIME};
    size_t from = hash->len;
    bool api;
    for (const LynRuntimeFile *f = lyn_runtime_files; f->name; f++) if (of_sdk(f, &api)) lynbuf_append(hash, (const char *)f->data, f->len);
    lyn_sha256_hex((const uint8_t *)hash->data + from, hash->len - from, id);
    snprintf(app->sdk, sizeof(app->sdk), "%s/sdk/%.16s", app->paths->cache, id);
    for (const LynRuntimeFile *f = lyn_runtime_files; f->name; f++) {
        if (!of_sdk(f, &api)) continue;
        struct stat st;
        size_t len = 0;
        snprintf(path, sizeof(path), "%s/%s%s", app->sdk, api ? "lyn/" : "", strrchr(f->name, '/') + 1);
        char *old = lyn_read_file_alloc(path, &len);
        if (!old || len != f->len || memcmp(old, f->data, len) != 0) { /* its time first: another process may compile now */
            snprintf(made, sizeof(made), "%s.new_%d", path, (int)getpid());
            if (lyn_write_file_atomic(made, f->data, f->len, 0644)) { utime(made, &when); if (rename(made, path) != 0) unlink(made); }
        } else if (stat(path, &st) == 0 && st.st_mtime != SDK_TIME) utime(path, &when);
        free(old);
    }
}

/* The browser code of a component asks for the types of some values ("$t"). Only the C++ compiler knows them (auto),
 * so they come from the compiled app. */
static void patch_kinds(LynApp *app) {
    const char *(*kinds)(const char *) = (const char *(*)(const char *))dlsym(app->native_dl, "lyn_module_kinds");
    for (size_t i = 0; kinds && app->comp_js && i < app->comp_js->u.o.len; i++) {
        LynVal *c = app->comp_js->u.o.entries[i].val;
        const char *js = lyn_obj_get_str(c, "js", ""), *at = strstr(js, "@@K@"), *end = at ? strstr(at + 4, "@@") : NULL;
        const char *is = end ? kinds(lyn_obj_get_str(c, "name", "")) : NULL;
        if (!is) continue;
        LynBuf b;
        lynbuf_init(&b);
        lynbuf_append(&b, js, (size_t)(at - js));
        lynbuf_puts(&b, is);
        lynbuf_puts(&b, end + 2);
        lyn_obj_set(c, "js", lyn_strn(b.data, b.len));
        lynbuf_free(&b);
    }
}

bool (*lyn_app_before_load)(const char *root_dir, char *why, size_t cap);

static bool compile_and_load(LynApp *app, bool load_runtime, LynVal *errors) {
    char gen_dir[PATH_MAX];
    struct timespec t0, t1;
    size_t made = 0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (strlen(app->root_dir) > PATH_MAX - 200 || strlen(app->paths->cache) > PATH_MAX - 200) { add_error(errors, "FILE", NULL, 0, "The path of this folder is too long"); return false; }
    snprintf(gen_dir, sizeof(gen_dir), "%s/gen", app->paths->cache);
    lyn_mkdir_p(gen_dir);

    LynVal *lync = lyn_arr(), *helpers = lyn_arr(), *headers = lyn_arr();
    lyn_project_sources(app->paths, lync);
    lyn_c_helper_files(app->paths, helpers);
    static const char *const HEADERS[] = {".h", ".hpp", NULL};
    for (int h = 0; HEADERS[h]; h++) {
        scan_ext_files(app->root_dir, HEADERS[h], headers, false);
        for (size_t i = 0; i < app->paths->nsources; i++) scan_ext_files(app->paths->sources[i], HEADERS[h], headers, true);
    }
    sort_once(headers);
    size_t n = lyn_arr_len(lync), nh = lyn_arr_len(helpers);

    const char **paths = (const char **)calloc(n + 1, sizeof(char *)), **hp = (const char **)calloc(nh + 1, sizeof(char *));
    for (size_t i = 0; i < n; i++) paths[i] = lyn_as_str(lyn_arr_get(lync, i), "");
    for (size_t i = 0; i < nh; i++) hp[i] = lyn_as_str(lyn_arr_get(helpers, i), "");
    app->files = lyn_compile_files(app->root_dir, paths, NULL, n, hp, nh);
    app->file_count = n;

    Pages found = {app->routes, &app->layout_comp, &app->notfound_comp, "", ""};
    const char *pages_dir = app->paths->pages, *boot_file = app->paths->bootstrap;
    if (*boot_file && access(boot_file, R_OK) != 0) {
        char msg[PATH_MAX + 80];
        snprintf(msg, sizeof(msg), "lyn.json: \"bootstrap\" names %s, which isn't there", lyn_paths_rel(app->paths, boot_file));
        add_error(errors, "BOOTSTRAP", NULL, 0, msg);
    }

    LynBuf man, reg, code, kinds;
    lynbuf_init(&kinds);
    lynbuf_puts(&kinds, "extern \"C\" __attribute__((visibility(\"default\"))) const char *lyn_module_kinds(const char *name) {\n");
    lynbuf_init(&man); lynbuf_init(&reg); lynbuf_init(&code);
    lynbuf_puts(&man, "/* Made by " LYN_TOOL ": what is in this app */\n#include \"lyn/rt.hpp\"\n\n");
    lynbuf_puts(&reg, "extern \"C\" __attribute__((visibility(\"default\"))) void lyn_module_register(LynApp *app) {\n");

    char **all_c = (char **)calloc(n + nh + 2, sizeof(char *));
    size_t nc = 0;
    int boot = 0;
    for (size_t i = 0; i < nh; i++) {
        all_c[nc++] = lyn_strdup(hp[i]);
        char *t = lyn_read_file_alloc(hp[i], NULL);
        int found = bootstrap_in(t);
        if (found > 0) boot = found;
        else if (found < 0 && strcmp(hp[i], boot_file) == 0) add_error(errors, "BOOTSTRAP", hp[i], 1, "This file has no void lyn_app_bootstrap(lyn::App& app) { ... }, so nothing in it runs when the app starts");
        free(t);
    }
    if (boot) {
        lynbuf_puts(&man, boot == 2 ? "void lyn_app_bootstrap();\nstatic void bootstrap(LynApp *app) { lyn::rt::init(app, [](lyn::App &) { lyn_app_bootstrap(); }); }\n"
                                    : "void lyn_app_bootstrap(lyn::App &app);\nstatic void bootstrap(LynApp *app) { lyn::rt::init(app, lyn_app_bootstrap); }\n");
        lynbuf_puts(&reg, "    lyn_app_register_init(app, \"lyn_app_bootstrap\", bootstrap);\n");
    }
#define EACH(list) for (size_t k = 0; k < lyn_arr_len(list); k++)
#define S(o, key) lyn_obj_get_str(o, key, "")
    for (size_t i = 0; i < n; i++) {
        LynCompileResult *cr = app->files[i];
        EACH(cr->errors) lyn_arr_push(errors, lyn_clone(lyn_arr_get(cr->errors, k)));
        char cpath[PATH_MAX + 64];
        snprintf(cpath, sizeof(cpath), "%s/mod_%zu" LYN_SRC_EXT, gen_dir, i);
        if (cr->ok && write_if_new(cpath, cr->c_src)) made++;
        lynbuf_puts(&code, cr->c_src ? cr->c_src : "");
        all_c[nc++] = lyn_strdup(cpath);

        LynVal *comps = lyn_obj_get(cr->ast, "components"), *fns = lyn_obj_get(cr->ast, "functions"), *eps = lyn_obj_get(cr->ast, "endpoints");
        EACH(comps) {
            LynVal *c = lyn_arr_get(comps, k);
            lyn_obj_set(app->components, S(c, "name"), lyn_clone(c));
            if (lyn_obj_get_bool(c, "is_reactive", false)) lyn_obj_set(app->comp_js, S(c, "name"), lyn_clone(c));
            lynbuf_appendf(&man, "extern \"C\" char *__lyn_comp_%s(LynReqCtx *, const LynVal *, const char *);\n", S(c, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_comp(app, \"%s\", __lyn_comp_%s);\n", S(c, "name"), S(c, "sym"));
            if (lyn_obj_get_int(c, "kinds", 0) > 0) {
                lynbuf_appendf(&man, "extern \"C\" const char *__lyn_kinds_%s();\n", S(c, "sym"));
                lynbuf_appendf(&kinds, "    if (!strcmp(name, \"%s\")) return __lyn_kinds_%s();\n", S(c, "name"), S(c, "sym"));
            }
        }
        find_pages(&found, pages_dir, paths[i], comps, errors);
        EACH(fns) {
            LynVal *f = lyn_arr_get(fns, k);
            lyn_obj_set(app->functions, S(f, "name"), lyn_clone(f));
            if (lyn_obj_get_bool(f, "browser", false)) lyn_obj_set_str(app->rpc, S(f, "wire"), S(f, "name"));
            lynbuf_appendf(&man, "extern \"C\" LynVal *__lyn_rpc_%s(LynReqCtx *, const LynVal *);\n", S(f, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_rpc(app, \"%s\", __lyn_rpc_%s);\n", S(f, "name"), S(f, "sym"));
            const LynVal *sv = lyn_obj_get(lyn_obj_get(f, "annotations"), "Service");
            if (sv) {
                LynVal *so = lyn_obj();
                lyn_obj_set_str(so, "service", lyn_as_str(lyn_arr_get(lyn_obj_get(sv, "_args"), 0), "default"));
                lyn_obj_set_str(so, "fn", S(f, "name"));
                lyn_obj_set_str(so, "file", S(f, "file"));
                lyn_arr_push(app->services, so);
            }
        }
        EACH(eps) {
            LynVal *e = lyn_arr_get(eps, k);
            lyn_arr_push(app->endpoints, lyn_clone(e));
            lynbuf_appendf(&man, "extern \"C\" LynVal *__lyn_ep_%s(LynReqCtx *);\n", S(e, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_endpoint(app, \"%s\", __lyn_ep_%s);\n", S(e, "fn"), S(e, "sym"));
        }
        LynVal *l = lyn_obj_get(cr->ast, "inits");
        EACH(l) {
            const LynVal *x = lyn_arr_get(l, k);
            lynbuf_appendf(&man, "extern \"C\" void __lyn_init_%s(LynApp *);\n", S(x, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_init(app, \"%s\", __lyn_init_%s);\n", S(x, "name"), S(x, "sym"));
        }
        l = lyn_obj_get(cr->ast, "jobs");
        EACH(l) {
            const LynVal *x = lyn_arr_get(l, k);
            lyn_obj_set_str(app->jobs, S(x, "type"), S(x, "fn"));
            lynbuf_appendf(&man, "extern \"C\" LynVal *__lyn_job_%s(LynReqCtx *, const LynVal *, int64_t, const char *);\n", S(x, "sym"));
            lynbuf_appendf(&reg, "    lyn_app_register_job(app, \"%s\", __lyn_job_%s);\n", S(x, "fn"), S(x, "sym"));
        }
        l = lyn_obj_get(cr->ast, "scheduled");
        EACH(l) {
            const LynVal *x = lyn_arr_get(l, k);
            lyn_schedule_add(&app->schedule, S(x, "fn"), S(x, "cron"));
            if (lyn_obj_has(x, "problem")) fprintf(stderr, "[lyn] %s:%lld: %s\n", lyn_paths_rel(app->paths, S(x, "file")), (long long)lyn_obj_get_int(x, "line", 1), S(x, "problem"));
        }
        l = lyn_obj_get(cr->ast, "admin");
        EACH(l) lyn_arr_push(app->admin_items, lyn_clone(lyn_arr_get(l, k)));
        l = lyn_obj_get(cr->ast, "permissionUses");
        EACH(l) lyn_arr_push(app->permission_uses, lyn_clone(lyn_arr_get(l, k)));
        l = lyn_obj_get(cr->ast, "permissions");
        EACH(l) {
            const LynVal *x = lyn_arr_get(l, k);
            const char *key = lyn_as_str(lyn_arr_get(lyn_obj_get(x, "_args"), 0), "");
            if (*key && app->perms) lyn_perms_define_perm(app->perms, key, lyn_obj_get_str(x, "group", "General"), lyn_obj_get_str(x, "label", key));
        }
    }
    if (app->routes->u.a.len > 1) qsort(app->routes->u.a.items, app->routes->u.a.len, sizeof(LynVal *), route_priority_cmp);
    lynbuf_puts(&reg, "}\n");
    lynbuf_putc(&man, '\n');
    lynbuf_append(&man, reg.data, reg.len);
    lynbuf_puts(&kinds, "    return 0;\n}\n");
    lynbuf_append(&man, kinds.data, kinds.len);
    lynbuf_free(&kinds);

    /* The name of the library says what went into it: the app, the version of Lyn and its headers */
    LynBuf in; lynbuf_init(&in);
    char hash[65], same[65];
    lynbuf_puts(&in, LYN_VERSION "\n");
    write_sdk(app, &in);
    Args flags = {0};
    compile_flags(app, &flags);
    for (size_t i = 0; i < flags.n; i++) { lynbuf_puts(&in, flags.v[i]); lynbuf_putc(&in, '\0'); }
    args_free(&flags);
    hash_files(&in, headers);
    lyn_sha256_hex((const uint8_t *)in.data, in.len, same);
    char *cfg = lyn_json_stringify(lyn_obj_get(app->config, "cc"));
    lynbuf_puts(&in, cfg ? cfg : "");
    free(cfg);
    hash_files(&in, lync);
    hash_files(&in, helpers);
    lynbuf_append(&in, code.data ? code.data : "", code.len);
    lynbuf_append(&in, man.data, man.len);
    lyn_sha256_hex((const uint8_t *)in.data, in.len, hash);
    lynbuf_free(&in);
    memcpy(app->code_version, hash, 16);
    app->code_version[16] = '\0';

    bool ok = lyn_arr_len(errors) == 0;
    char mpath[PATH_MAX + 64], lib[PATH_MAX + 64];
    snprintf(mpath, sizeof(mpath), "%s/lyn_manifest" LYN_SRC_EXT, gen_dir);
    if (ok) {
        write_if_new(mpath, man.data);
        all_c[nc++] = lyn_strdup(mpath);
        size_t *lens = (size_t *)calloc(nc, sizeof(size_t));
        char **texts = (char **)calloc(nc, sizeof(char *));
        for (size_t i = 0; i < nc; i++) {
            texts[i] = lyn_read_file_alloc(all_c[i], &lens[i]);
            if (!texts[i]) { texts[i] = lyn_strdup(""); lens[i] = 0; }
        }
        ok = build_native_bundle(app, (const char *const *)all_c, lens, texts, nc, same, hash, lib, sizeof(lib), errors);
        if (ok) clean_cache(app->paths->cache); /* after what this app uses was marked as used */
        for (size_t i = 0; i < nc; i++) free(texts[i]);
        free(texts);
        free(lens);
    }
    char not_now[300] = "";
    if (ok && lyn_app_before_load && !lyn_app_before_load(app->root_dir, not_now, sizeof(not_now))) {
        add_error(errors, "LOAD", NULL, 0, not_now);
        ok = false;
    }
    if (ok) {
        app->native_dl = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
        if (!app->native_dl) {
            const char *why = dlerror(), *sym = why ? strstr(why, "not found in flat namespace '_") : NULL, *und = why ? strstr(why, "undefined symbol: ") : NULL;
            char msg[700];
            sym = sym ? sym + 30 : und ? und + 18 : NULL;
            if (sym) {
                char raw[400];
                snprintf(raw, sizeof(raw), "%.*s", (int)strcspn(sym, "' \n,"), sym);
                char *plain = lyn_cc_name(raw);
                snprintf(msg, sizeof(msg), "There is no function %s: it is declared, but no file of the app has it", plain);
                free(plain);
            }
            else snprintf(msg, sizeof(msg), "%s", why ? why : "the compiled app can't be loaded");
            add_error(errors, "LINK", NULL, 0, msg);
            unlink(lib);
            ok = false;
        } else if (load_runtime) {
            LynModuleRegisterFn fn = (LynModuleRegisterFn)dlsym(app->native_dl, "lyn_module_register");
            if (fn) fn(app);
            patch_kinds(app);
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    time_t now = time(NULL);
    struct tm tmv;
    char hms[16];
    localtime_r(&now, &tmv);
    strftime(hms, sizeof(hms), "%H:%M:%S", &tmv);
    double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    app->last_compile = lyn_obj();
    lyn_obj_set_double(app->last_compile, "durationMs", (double)(int64_t)(ms * 100 + 0.5) / 100);
    lyn_obj_set_int(app->last_compile, "compiledFiles", (int64_t)made);
    lyn_obj_set_int(app->last_compile, "totalFiles", (int64_t)n);
    lyn_obj_set_str(app->last_compile, "time", hms);
    lyn_obj_set_int(app->last_compile, "timestamp", (int64_t)now);
    lynbuf_free(&man); lynbuf_free(&reg); lynbuf_free(&code);
    for (size_t i = 0; i < nc; i++) free(all_c[i]);
    free(all_c);
    free(paths);
    free(hp);
    lyn_free(lync); lyn_free(helpers); lyn_free(headers);
    return ok;
}

static void open_mailer(LynApp *app) {
    const char *driver = lyn_env_get(&app->env, "MAIL_DRIVER", lyn_env_is_prod(&app->env) ? "none" : "log");
    if (strcmp(driver, "smtp") == 0)
        lyn_mailer_init_smtp(&app->mailer, lyn_env_get(&app->env, "SMTP_HOST", "127.0.0.1"), atoi(lyn_env_get(&app->env, "SMTP_PORT", "25")));
    else if (strcmp(driver, "log") == 0) {
        lyn_mailer_init_log(&app->mailer, app->paths->mail_log);
    } else if (strcmp(driver, "fake") == 0) {
        lyn_mailer_init_fake(&app->mailer); /* keeps them for a test to look at */
    } else {
        if (strcmp(driver, "none") != 0) fprintf(stderr, "[lyn] MAIL_DRIVER=%s isn't log, smtp, fake or none: no mail is sent\n", driver);
        lyn_mailer_init_none(&app->mailer);
    }
}

static void open_cache(LynApp *app) {
    const char *driver = lyn_env_get(&app->env, "CACHE_DRIVER", "memory");
    if (strcmp(driver, "file") == 0) lyn_cache_init_file(&app->cache, app->paths->file_cache);
    else if (strcmp(driver, "redis") == 0)
        lyn_cache_init_redis(&app->cache, lyn_env_get(&app->env, "REDIS_HOST", "127.0.0.1"), atoi(lyn_env_get(&app->env, "REDIS_PORT", "6379")));
    else {
        if (strcmp(driver, "memory") != 0) fprintf(stderr, "[lyn] CACHE_DRIVER=%s isn't memory, file or redis: memory is used\n", driver);
        lyn_cache_init_mem(&app->cache);
    }
}

/* check: only compile; no database is opened, nothing of the app runs */
static LynApp *new_app(const char *root_dir, bool check, LynVal *errors) {
    LynApp *app = (LynApp *)calloc(1, sizeof(LynApp));
    char path[PATH_MAX + 64];
    app->root_dir = realpath(root_dir, path) ? lyn_strdup(path) : lyn_strdup(root_dir);
    pthread_mutex_init(&app->mu, NULL);
    char why[256] = "";
    snprintf(path, sizeof(path), "%.*s/lyn.json", PATH_MAX - 16, app->root_dir);
    char *raw = lyn_read_file_alloc(path, NULL);
    if (raw) {
        const char *json = after_bom(raw);
        why[0] = '\0';
        app->config = lyn_json_parse(json, why, sizeof(why));
        if (!app->config || app->config->type != LYN_OBJ) add_error(errors, "CONFIG", path, 1, *why ? why : "lyn.json must hold an object {...}");
        else check_types(app->root_dir, app->config, json, check, errors);
        free(raw);
    }
    if (!app->config || app->config->type != LYN_OBJ) { lyn_free(app->config); app->config = lyn_obj(); }
    app->paths = paths_of(app->root_dir, app->config, true);
    if (app->paths->port < 0) app->paths->port = 8080; /* lyncpp serve says so */
    lyn_env_init_in(&app->env, app->root_dir, app->paths->cache);
    if (!check && !lyn_env_validate_app_key(&app->env, why, sizeof(why))) add_error(errors, app->env.unreadable ? "ENV" : "APP_KEY", NULL, 0, why);

    /* "database" in lyn.json, else one in memory: sessions and the queue need one */
    if (!check && !app->paths->database[0]) app->db = lyn_db_open(":memory:");
    else if (!check && !is_address(lyn_obj_get_str(app->config, "database", lyn_obj_get_str(app->config, "db", "")))) {
        snprintf(path, sizeof(path), "%s", app->paths->database);
        char *sl = strrchr(path, '/');
        if (sl && sl != path) { *sl = '\0'; lyn_mkdir_p(path); *sl = '/'; }
        app->db = lyn_db_open(path);
        if (!app->db) {
            char msg[sizeof(path) + 64];
            snprintf(msg, sizeof(msg), "The database %s %s", path, is_dir(path) ? "can't be opened: it is a folder" : "can't be opened");
            add_error(errors, "DB", NULL, 0, msg);
        }
    }
    if (app->db) {
        app->db->log_queries = !lyn_env_is_prod(&app->env);
        app->db->mask = mask_message;
        app->db->mask_with = &app->env;
        lyn_session_ensure_schema(app->db);
        lyn_db_set_hook(app->db, db_table_live_hook, app);
    }
    app->perms = lyn_perms_create(app->db);
    lyn_rl_init(&app->rl);
    open_cache(app);
    if (!check) lyn_disk_init(&app->disk, app->paths->storage, lyn_env_app_key(&app->env));
    open_mailer(app);
    lyn_live_init(&app->live);
    lyn_queue_init(&app->queue, app->db, &app->live);
    lyn_schedule_init(&app->schedule);
    lyn_replay_init(&app->replay);

    app->components    = lyn_obj();
    app->comp_js       = lyn_obj();
    app->functions     = lyn_obj();
    app->rpc           = lyn_obj();
    app->jobs          = lyn_obj();
    app->routes        = lyn_arr();
    app->endpoints     = lyn_arr();
    app->admin_items   = lyn_arr();
    app->admin_groups  = lyn_obj();
    app->admin_own     = lyn_arr();
    app->permission_uses = lyn_arr();
    app->services      = lyn_arr();
    app->profiler_reqs = lyn_arr();
    return app;
}

LynApp *lyn_app_load(const char *root_dir, LynVal **errors_out) {
    LynVal *errors = lyn_arr();
    LynApp *app = new_app(root_dir, false, errors);
    if (!compile_and_load(app, true, errors)) {
        if (errors_out) *errors_out = errors; else lyn_free(errors);
        lyn_app_free(app);
        return NULL;
    }

    /* Run all registered @Init / lyn_app_bootstrap hooks */
    LynReqCtx rc; /* so that db_exec(), lyn_fmt() and the like work there too */
    LynVal *none = lyn_obj();
    lyn_req_init(&rc, app, none);
    LynReqCtx *prev = lyn_cur_rc();
    lyn_set_cur_rc(&rc);
    for (size_t i = 0; i < app->init_sym_count; i++) {
        LynInitFn fn = (LynInitFn)app->init_syms[i].fn;
        if (fn) fn(app);
    }
    lyn_set_cur_rc(prev);
    lyn_req_free(&rc);
    lyn_free(none);

    if (errors_out) *errors_out = errors; else lyn_free(errors);
    return app;
}

bool lyn_app_build(const char *root_dir, LynVal **errors_out) {
    LynVal *errors = lyn_arr();
    LynApp *app = new_app(root_dir, true, errors);
    bool ok = compile_and_load(app, false, errors);
    lyn_app_free(app);
    if (errors_out) *errors_out = errors; else lyn_free(errors);
    return ok;
}

/* Development: an app that doesn't compile. Every page shows the errors, and reloads when a file changes. */
LynApp *lyn_app_broken(const char *root_dir, const LynVal *errors) {
    LynVal *known = lyn_arr();
    LynApp *app = new_app(root_dir, true, known);
    lyn_free(known);
    LynBuf b, text;
    lynbuf_init(&b);
    lynbuf_init(&text);
    lynbuf_puts(&b, "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\" /><title>This app doesn't compile</title>"
                    "<meta name=\"lyn-hmr\" content=\"/_lyn/hmr\" /></head><body style=\"font-family:system-ui;margin:40px\">"
                    "<h1>This app doesn't compile</h1><pre style=\"white-space:pre-wrap\">");
    for (size_t i = 0; i < lyn_arr_len(errors); i++) {
        const LynVal *e = lyn_arr_get(errors, i);
        const char *file = lyn_obj_get_str(e, "file", "");
        if (*file) lynbuf_appendf(&text, "%s:%lld: ", file, (long long)lyn_obj_get_int(e, "line", 1));
        lynbuf_appendf(&text, "%s\n", lyn_obj_get_str(e, "message", ""));
    }
    app->error_text = lyn_mask_secrets(&app->env, text.data ? text.data : ""); /* (a source file can hold a password) */
    lynbuf_free(&text);
    lyn_html_escape_into(app->error_text, strlen(app->error_text), &b);
    lynbuf_puts(&b, "</pre>");
    static const char *const JS[] = {"lyn.js", "nav.js", "hmr.js", NULL};
    for (int i = 0; JS[i]; i++) lynbuf_appendf(&b, "<script src=\"/_lyn/assets/%s?v=%s\" data-lyn-runtime></script>", JS[i], lyn_runtime_version());
    lynbuf_puts(&b, "</body></html>\n");
    char hash[65];
    lyn_sha256_hex((const uint8_t *)b.data, b.len, hash);
    memcpy(app->code_version, hash, 16);
    app->error_page = lynbuf_steal(&b);
    return app;
}

static void free_syms(LynNativeSym *arr, size_t n) {
    for (size_t i = 0; i < n; i++) free(arr[i].name);
    free(arr);
}

void lyn_app_free(LynApp *app) {
    if (!app) return;
    if (app->files) {
        for (size_t i = 0; i < app->file_count; i++) lyn_compile_free(app->files[i]);
        free(app->files);
    }
    for (size_t i = 0; i < lyn_arr_len(app->admin_own); i++) if (app->admin_runs[i].drop) app->admin_runs[i].drop(app->admin_runs[i].with); /* its code is in the app */
    if (app->native_dl) dlclose(app->native_dl);
    free_syms(app->comp_syms, app->comp_sym_count);
    free_syms(app->rpc_syms, app->rpc_sym_count);
    free_syms(app->ep_syms, app->ep_sym_count);
    free_syms(app->job_syms, app->job_sym_count);
    free_syms(app->init_syms, app->init_sym_count);
    lyn_queue_free(&app->queue);
    lyn_perms_free(app->perms);
    lyn_db_close(app->db);
    lyn_env_free(&app->env);
    lyn_rl_free(&app->rl);
    lyn_cache_free(&app->cache);
    lyn_disk_free(&app->disk);
    lyn_mailer_free(&app->mailer);
    lyn_live_free(&app->live);
    lyn_schedule_free(&app->schedule);
    lyn_replay_free(&app->replay);
    lyn_free(app->config);
    free(app->paths);
    lyn_free(app->last_compile);
    pthread_mutex_destroy(&app->mu);
    lyn_free(app->components);
    lyn_free(app->comp_js);
    lyn_free(app->functions);
    lyn_free(app->rpc);
    lyn_free(app->jobs);
    lyn_free(app->routes);
    lyn_free(app->endpoints);
    lyn_free(app->admin_items);
    lyn_free(app->admin_groups);
    lyn_free(app->admin_own);
    free(app->admin_runs);
    lyn_free(app->permission_uses);
    lyn_free(app->services);
    lyn_free(app->profiler_reqs);
    free(app->layout_comp);
    free(app->notfound_comp);
    free(app->error_page);
    free(app->error_text);
    free(app->root_dir);
    free(app);
}

static bool delete_tree(const char *path, int depth) {
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    DIR *dp = depth < 20 ? opendir(path) : NULL;
    if (!dp) return false;
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(dp))) {
        char p[PATH_MAX];
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        ok = snprintf(p, sizeof(p), "%s/%s", path, de->d_name) < (int)sizeof(p) && delete_tree(p, depth + 1) && ok;
    }
    closedir(dp);
    return rmdir(path) == 0 && ok;
}

bool lyn_delete_tree(const char *path) { return delete_tree(path, 0); }

bool lyn_app_clear(const char *root_dir) {
    char root[PATH_MAX], p[PATH_MAX + 300];
    if (!realpath(root_dir, root)) return false;
    LynPaths *pp = paths_of(root, NULL, false);
    bool ok = true;
    const char *base = strrchr(pp->cache, '/');
    if (base && strcmp(base, "/.lyn-cache") == 0 && under(root, pp->cache)) ok = delete_tree(pp->cache, 0);
    else { /* a folder that lyn.json names may have other things in it: only what Lyn made goes */
        static const char *const OURS[] = {"bin", "gen", "sdk", "data", "studio-demos", NULL};
        for (int i = 0; OURS[i]; i++) {
            snprintf(p, sizeof(p), "%s/%s", pp->cache, OURS[i]);
            ok = delete_tree(p, 0) && ok;
        }
    }
    free(pp);
    return ok;
}

static int most_errors_first(const void *a, const void *b) {
    const LynVal *x = *(LynVal *const *)a, *y = *(LynVal *const *)b;
    int64_t n = lyn_obj_get_int(y, "errors", 0) - lyn_obj_get_int(x, "errors", 0);
    return n ? (n > 0 ? 1 : -1) : strcmp(lyn_obj_get_str(x, "file", ""), lyn_obj_get_str(y, "file", ""));
}

LynVal *lyn_project_check(const char *root_dir) {
    LynPaths *pp = paths_of(root_dir, NULL, false);
    LynVal *lync = lyn_arr(), *helpers = lyn_arr(), *problems = lyn_arr();
    lyn_project_sources(pp, lync);
    lyn_c_helper_files(pp, helpers);
    size_t n = lyn_arr_len(lync), nh = lyn_arr_len(helpers);
    const char **paths = (const char **)calloc(n + 1, sizeof(char *)), **hp = (const char **)calloc(nh + 1, sizeof(char *));
    for (size_t i = 0; i < n; i++) paths[i] = lyn_as_str(lyn_arr_get(lync, i), "");
    for (size_t i = 0; i < nh; i++) hp[i] = lyn_as_str(lyn_arr_get(helpers, i), "");
    LynCompileResult **res = lyn_compile_files(root_dir, paths, NULL, n, hp, nh);
    for (size_t i = 0; res && i < n; i++) {
        for (size_t k = 0; k < lyn_arr_len(res[i]->errors); k++) {
            const LynVal *e = lyn_arr_get(res[i]->errors, k);
            LynVal *o = lyn_obj();
            lyn_obj_set_str(o, "message", lyn_obj_get_str(e, "message", ""));
            lyn_obj_set_str(o, "file", lyn_paths_rel(pp, lyn_obj_get_str(e, "file", paths[i])));
            lyn_obj_set_int(o, "line", lyn_obj_get_int(e, "line", 0));
            lyn_obj_set_int(o, "column", lyn_obj_get_int(e, "col", 0));
            lyn_arr_push(problems, o);
        }
        lyn_compile_free(res[i]);
    }
    free(res);
    LynVal *out = lyn_obj(), *checked = lyn_arr();
    for (size_t i = 0; i < n + lyn_arr_len(problems); i++) { /* and the others that a problem names */
        const char *file = i < n ? lyn_paths_rel(pp, paths[i]) : lyn_obj_get_str(lyn_arr_get(problems, i - n), "file", "");
        int64_t errs = 0;
        bool seen = !*file;
        for (size_t k = 0; k < lyn_arr_len(checked); k++) seen = seen || strcmp(lyn_obj_get_str(lyn_arr_get(checked, k), "file", ""), file) == 0;
        if (seen) continue;
        for (size_t k = 0; k < lyn_arr_len(problems); k++) errs += strcmp(lyn_obj_get_str(lyn_arr_get(problems, k), "file", ""), file) == 0;
        LynVal *o = lyn_obj();
        lyn_obj_set_str(o, "file", file);
        lyn_obj_set_int(o, "errors", errs);
        lyn_obj_set_int(o, "warnings", 0); /* it has none */
        lyn_arr_push(checked, o);
    }
    if (lyn_arr_len(checked) > 1) qsort(checked->u.a.items, checked->u.a.len, sizeof(LynVal *), most_errors_first);
    lyn_obj_set_int(out, "files", (int64_t)n);
    lyn_obj_set(out, "problems", problems);
    lyn_obj_set(out, "checked", checked);
    free(paths); free(hp); free(pp);
    lyn_free(lync); lyn_free(helpers);
    return out;
}

/* "my-shop" -> "My Shop" */
static void app_name_of(const char *dir, char *out, size_t cap) {
    char tmp[PATH_MAX];
    if (!realpath(dir, tmp)) snprintf(tmp, sizeof(tmp), "%s", dir); /* "." has a name too */
    size_t n = strlen(tmp), w = 0;
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = '\0';
    const char *base = strrchr(tmp, '/') ? strrchr(tmp, '/') + 1 : tmp;
    bool up = true;
    for (const char *c = base; *c && w + 1 < cap; c++) {
        if (strchr("-_ .", *c)) { if (w && out[w - 1] != ' ') out[w++] = ' '; up = true; continue; }
        if ((unsigned char)*c < 0x20 || strchr("\"\\$`", *c)) continue; /* it also goes into .env */
        out[w++] = up ? (char)toupper((unsigned char)*c) : *c;
        up = false;
    }
    while (w && out[w - 1] == ' ') w--;
    out[w] = '\0';
    if (!w) snprintf(out, cap, "My app");
}

static bool write_file(const char *path, const char *data, size_t len, int mode, char *err, size_t cap) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl && sl != dir) { *sl = '\0'; lyn_mkdir_p(dir); }
    if (lyn_write_file_atomic(path, data, len, mode)) return true;
    snprintf(err, cap, "%s can't be written", path);
    return false;
}

/* The standard layout (docs/project-structure.md): lyn.json with every key, .env with a random APP_KEY, and the files
 * of runtime/new/ */
/* A file of a new project; its texts name the files as they end in this one */
static bool write_starter(const char *path, const LynRuntimeFile *f, const char *ext, char *err, size_t cap) {
    LynBuf b;
    lynbuf_init(&b);
    const char *at = (const char *)f->data, *end = at + f->len, *next;
    for (; (next = strstr(at, LYN_EXT)) && next < end; at = next + sizeof(LYN_EXT) - 1) {
        lynbuf_append(&b, at, (size_t)(next - at) + 1);
        lynbuf_puts(&b, ext);
    }
    lynbuf_append(&b, at, (size_t)(end - at));
    bool ok = write_file(path, b.data, b.len, 0644, err, cap);
    lynbuf_free(&b);
    return ok;
}

static const struct { const char *name, *parts[5]; } PRESETS[] = { /* folders of runtime/new/ */
    {"default", {"common", "pages", "account", "default", NULL}}, {"minimal", {"common", "pages", "minimal", NULL}},
    {"api", {"common", "api", NULL}}, {"saas", {"common", "pages", "account", "saas", NULL}}, {NULL, {NULL}}};

/* The file of runtime/new/ that a new project of this preset has, as the project calls it, or NULL */
static const char *starter_file(const LynRuntimeFile *f, const char *const *parts) {
    for (int i = 0; parts[i] && strncmp(f->name, "new/", 4) == 0; i++) {
        size_t n = strlen(parts[i]);
        if (strncmp(f->name + 4, parts[i], n) != 0 || f->name[4 + n] != '/') continue;
        const char *file = f->name + 5 + n;
        return strcmp(file, "gitignore") == 0 ? ".gitignore" : file;
    }
    return NULL;
}

/* The first file in the folder that a new repository doesn't have; false when there is none */
static bool holds_files(const char *dir, char *out, size_t cap) {
    DIR *d = opendir(dir);
    bool found = false;
    for (struct dirent *e; d && !found && (e = readdir(d)) != NULL;) {
        static const char *const FINE[] = {".", "..", ".git", ".gitignore", "README.md", "LICENSE", ".DS_Store", NULL};
        found = true;
        for (int i = 0; FINE[i]; i++) found = found && strcmp(e->d_name, FINE[i]) != 0;
        if (found) snprintf(out, cap, "%s", e->d_name);
    }
    if (d) closedir(d);
    return found;
}

/* A repository's own .gitignore stays, with what Lyn needs below it when it doesn't have that yet */
static bool add_ignored(const char *path, const LynRuntimeFile *f) {
    char *old = lyn_read_file_alloc(path, NULL);
    bool env = false, cache = false;
    for (const char *p = old ? old : ""; *p; p += strcspn(p, "\n"), p += *p == '\n') {
        size_t n = strcspn(p, "\r\n");
        env = env || (n == 4 && strncmp(p, ".env", 4) == 0);
        cache = cache || strncmp(p, ".lyn-cache", 10) == 0;
    }
    bool ok = old != NULL;
    if (ok && !(env && cache)) {
        LynBuf b;
        lynbuf_init(&b);
        lynbuf_appendf(&b, "%s%s%.*s", old, *old && old[strlen(old) - 1] != '\n' ? "\n" : "", (int)f->len, (const char *)f->data);
        ok = lyn_write_file_atomic(path, b.data, b.len, 0644);
        lynbuf_free(&b);
    }
    free(old);
    return ok;
}

bool lyn_app_scaffold_new(const char *target_dir, const char *preset, const char *ext, char *err, size_t cap) {
    char p[PATH_MAX], name[256], held[300];
    if (!target_dir || !*target_dir) { snprintf(err, cap, "Where to? " LYN_TOOL " new <dir>"); return false; }
    if (!ext) ext = LYN_EXT_NAME;
    if (strcmp(ext, LYN_EXT_NAME) != 0 && strcmp(ext, LYN_EXT_SHORT_NAME) != 0) { snprintf(err, cap, "Unknown extension '%.100s': Lyn's source files end in " LYN_EXT " or " LYN_EXT_SHORT, ext); return false; }
    int which = 0;
    while (preset && PRESETS[which].name && strcmp(PRESETS[which].name, preset) != 0) which++;
    if (!PRESETS[which].name) { snprintf(err, cap, "There is no preset '%.100s': default, minimal, api and saas", preset); return false; }
    const char *const *parts = PRESETS[which].parts;
    if (strlen(target_dir) > PATH_MAX - 200) { snprintf(err, cap, "The path is too long"); return false; } /* before anything is written */
    if (holds_files(target_dir, held, sizeof(held))) { snprintf(err, cap, "%.600s has files in it already (%.200s): choose another folder, or an empty one", target_dir, held); return false; }
    bool accounts = false;
    for (int i = 0; parts[i]; i++) accounts = accounts || strcmp(parts[i], "account") == 0;
    app_name_of(target_dir, name, sizeof(name));
    LynVal *nm = lyn_str(name);
    char *json_name = lyn_json_stringify(nm), *key = lyn_random_hex(32);
    lyn_free(nm);
    LynBuf cfg, env;
    lynbuf_init(&cfg);
    lynbuf_init(&env);
    lynbuf_appendf(&cfg,
        "{\n"
        "    \"name\": %s,\n"
        "    \"sources\": [\"ui\"],\n"
        "    \"pages\": \"ui/pages\",\n"
        "    \"components\": \"ui/components\",\n"
        "    \"extension\": \"%s\",\n"
        "    \"public\": \"public\",\n"
        "    \"cache\": \".lyn-cache\",\n"
        "    \"navigation\": \"spa\",\n"
        "    \"bootstrap\": \"app/boot" LYN_SRC_EXT "\",\n"
        "    \"database\": \"database/app.sqlite\",\n"
        "    \"migrations\": \"database/migrations\",\n"
        "%s"
        "    \"port\": 8080\n"
        "}\n", json_name, ext, accounts ? "    \"auth\": { \"table\": \"users\" },\n" : "");
    lynbuf_appendf(&env, "APP_ENV=development\nAPP_KEY=%s\nAPP_NAME=\"%s\"\n", key, name);
    free(json_name);
    free(key);
    bool ok = true;
    for (int i = -2; ok; i++) {
        const LynRuntimeFile *f = i < 0 ? NULL : &lyn_runtime_files[i];
        if (f && !f->name) break;
        const char *file = i == -2 ? "lyn.json" : i == -1 ? ".env" : starter_file(f, parts);
        if (!file) continue;
        const size_t end = lyn_source_end(file);
        snprintf(p, sizeof(p), "%s/%.*s%s%s", target_dir, (int)(strlen(file) - end), file, end ? "." : "", end ? ext : "");
        if (i >= 0 && strcmp(file, ".gitignore") == 0 && access(p, F_OK) == 0) { ok = add_ignored(p, f); if (!ok) snprintf(err, cap, "%s can't be written", p); continue; }
        ok = i == -2 ? write_file(p, cfg.data, cfg.len, 0644, err, cap) : i == -1 ? write_file(p, env.data, env.len, 0600, err, cap)
           : write_starter(p, f, ext, err, cap);
    }
    lynbuf_free(&cfg);
    lynbuf_free(&env);
    return ok;
}
