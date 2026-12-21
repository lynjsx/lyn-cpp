#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "lyn_project.h"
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

static void scan_ext_files(const char *dir, const char *ext, LynVal *out_paths) {
    DIR *dp = opendir(dir);
    if (!dp) return;
    size_t el = strlen(ext);
    struct dirent *de;
    while ((de = readdir(dp)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char full[PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, de->d_name) >= (int)sizeof(full)) continue;
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode) && (stat(full, &st) != 0 || S_ISDIR(st.st_mode))) continue;
        if (S_ISDIR(st.st_mode)) {
            if (strcmp(de->d_name, "node_modules") == 0 || strcmp(de->d_name, ".lyn-cache") == 0 ||
                strcmp(de->d_name, "build") == 0 || strcmp(de->d_name, "data") == 0 ||
                strcmp(de->d_name, "public") == 0 || strcmp(de->d_name, "tests") == 0) continue;
            scan_ext_files(full, ext, out_paths);
        } else if (S_ISREG(st.st_mode)) {
            size_t nl = strlen(de->d_name);
            if (nl > el && strcmp(de->d_name + nl - el, ext) == 0) {
                lyn_arr_push(out_paths, lyn_str(full));
            }
        }
    }
    closedir(dp);
}

static int cmp_str_ptr(const void *a, const void *b) {
    const LynVal *va = *(const LynVal *const *)a;
    const LynVal *vb = *(const LynVal *const *)b;
    return strcmp(lyn_as_str(va, ""), lyn_as_str(vb, ""));
}

void lyn_source_files(const char *dir, LynVal *out_paths) {
    scan_ext_files(dir, LYN_EXT, out_paths);
    if (out_paths && out_paths->type == LYN_ARR && out_paths->u.a.len > 1) {
        qsort(out_paths->u.a.items, out_paths->u.a.len, sizeof(LynVal *), cmp_str_ptr);
    }
}

void lyn_c_helper_files(const char *dir, LynVal *out_paths) {
    /* bootstrap.cpp beside lyn.json, and what is in src, ui and lib */
    char boot[PATH_MAX];
    snprintf(boot, sizeof(boot), "%s/bootstrap" LYN_SRC_EXT, dir);
    if (access(boot, R_OK) == 0) lyn_arr_push(out_paths, lyn_str(boot));
    const char *subs[] = {"src", "ui", "lib", NULL};
    for (int i = 0; subs[i]; i++) {
        char sub[PATH_MAX];
        snprintf(sub, sizeof(sub), "%s/%s", dir, subs[i]);
        scan_ext_files(sub, LYN_SRC_EXT, out_paths);
    }
    if (out_paths && out_paths->type == LYN_ARR && out_paths->u.a.len > 1) {
        qsort(out_paths->u.a.items, out_paths->u.a.len, sizeof(LynVal *), cmp_str_ptr);
    }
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
    size_t bl = strlen(buf);
    if (bl > LYN_EXT_LEN && strcmp(buf + bl - LYN_EXT_LEN, LYN_EXT) == 0) buf[bl - LYN_EXT_LEN] = '\0';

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
    static const char *const FLAGS[] = {"-O1", "-std=c++20", "-fPIC", "-fvisibility=hidden", "-fvisibility-inlines-hidden", "-Wno-unused", "-Werror=return-type", NULL};
    arg(a, lyn_cc_bin());
    for (int i = 0; FLAGS[i]; i++) arg(a, FLAGS[i]);
    for (int i = 0; SANITIZE[i]; i++) arg(a, SANITIZE[i]);
    const LynVal *more = lyn_obj_get(app->config, "cc");
    for (size_t i = 0; i < lyn_arr_len(more); i++) {
        const char *m = lyn_as_str(lyn_arr_get(more, i), "");
        if (m[0] == '-' && m[1] && strchr("IDUOWfmgs", m[1]) && strncmp(m, "-Wl,", 4) != 0 && strcmp(m, "-framework") != 0) arg(a, m);
    }
    snprintf(t, sizeof(t), "-I%s/.lyn-cache/sdk", app->root_dir);
    arg(a, t);
    snprintf(t, sizeof(t), "-I%s", app->root_dir);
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
    if (snprintf(dir, sizeof(dir), "%s/.lyn-cache/bin", app->root_dir) >= (int)sizeof(dir) - 80) return false;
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
        for (size_t i = 0; i < lyn_arr_len(more); i++) arg(&link, lyn_as_str(lyn_arr_get(more, i), ""));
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

/* Old builds and files that a killed process left; the newest ones stay */
static void clean_cache(const char *root) {
    char dir[PATH_MAX];
    if (snprintf(dir, sizeof(dir), "%s/.lyn-cache/bin", root) >= (int)sizeof(dir)) return;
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
typedef struct { LynVal *routes; char **layout, **notfound; } Pages;

static void add_route(Pages *app, const LynVal *comp, const char *path, LynVal *errors) {
    for (size_t i = 0; i < lyn_arr_len(app->routes); i++) {
        const LynVal *r = lyn_arr_get(app->routes, i);
        if (strcmp(lyn_obj_get_str(r, "path", ""), path) != 0) continue;
        char msg[1200];
        snprintf(msg, sizeof(msg), "%s already answers at %s", lyn_obj_get_str(r, "component", ""), path);
        add_error(errors, "DUPLICATE", lyn_obj_get_str(comp, "file", ""), lyn_obj_get_int(comp, "line", 1), msg);
        return;
    }
    LynVal *r = lyn_obj();
    lyn_obj_set_str(r, "path", path);
    lyn_obj_set_str(r, "component", lyn_obj_get_str(comp, "name", ""));
    lyn_obj_set_str(r, "file", lyn_obj_get_str(comp, "file", ""));
    lyn_arr_push(app->routes, r);
}

static void one_only(char **slot, const LynVal *comp, const char *what, LynVal *errors) {
    const char *name = lyn_obj_get_str(comp, "name", "");
    if (*slot && strcmp(*slot, name) != 0) {
        char msg[1200];
        snprintf(msg, sizeof(msg), "%s and %s are both the %s of this app. There can be one", *slot, name, what);
        add_error(errors, "DUPLICATE", lyn_obj_get_str(comp, "file", ""), lyn_obj_get_int(comp, "line", 1), msg);
        return;
    }
    free(*slot);
    *slot = lyn_strdup(name);
}

/* Which address, layout and "not found" page the components of one file are */
static void find_pages(Pages *app, const char *pages_dir, const char *file, const LynVal *comps, LynVal *errors) {
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;
    bool routed = false;
    for (size_t k = 0; k < lyn_arr_len(comps); k++) routed = routed || lyn_obj_has(lyn_obj_get(lyn_arr_get(comps, k), "annotations"), "Route");
    for (size_t k = 0; k < lyn_arr_len(comps); k++) {
        const LynVal *cm = lyn_arr_get(comps, k), *anns = lyn_obj_get(cm, "annotations");
        const char *name = lyn_obj_get_str(cm, "short", "");
        bool page = under(pages_dir, file) && k == 0;
        if (lyn_obj_has(anns, "Layout") || lyn_strcasecmp(name, "Layout") == 0 || (page && lyn_strcasecmp(base, "layout" LYN_EXT) == 0)) one_only(app->layout, cm, "layout", errors);
        else if (lyn_obj_has(anns, "NotFound") || lyn_strcasecmp(name, "NotFound") == 0 || (page && (lyn_strcasecmp(base, "notfound" LYN_EXT) == 0 || lyn_strcasecmp(base, "not_found" LYN_EXT) == 0)))
            one_only(app->notfound, cm, "page for wrong addresses", errors);
        else if (lyn_obj_has(anns, "Route")) add_route(app, cm, lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_obj_get(anns, "Route"), "_args"), 0), "/"), errors);
        else if (page && !routed) {
            char path[512];
            file_to_route(pages_dir, file, path, sizeof(path));
            add_route(app, cm, path, errors);
        }
    }
}

static void pages_dir_of(const char *root, const LynVal *config, char *out, size_t cap) {
    snprintf(out, cap, "%s/%s", root, lyn_obj_get_str(config, "pages", "ui/pages"));
    static const char *const OTHER[] = {"ui/Pages", "src/pages", NULL};
    for (int i = 0; access(out, F_OK) != 0 && OTHER[i]; i++) {
        char alt[PATH_MAX + 300];
        snprintf(alt, sizeof(alt), "%s/%s", root, OTHER[i]);
        if (access(alt, F_OK) == 0) snprintf(out, cap, "%s", alt);
    }
}

void lyn_app_pages(const char *root, const LynVal *config, LynCompileResult *const *files, const char *const *paths, size_t n, LynVal *routes, char **layout, char **notfound) {
    char pages_dir[PATH_MAX + 300];
    pages_dir_of(root, config, pages_dir, sizeof(pages_dir));
    Pages found = {routes, layout, notfound};
    LynVal *errors = lyn_arr();
    for (size_t i = 0; i < n; i++) find_pages(&found, pages_dir, paths[i], lyn_obj_get(files[i]->ast, "components"), errors);
    lyn_free(errors);
}

static void write_if_new(const char *path, const char *text) {
    size_t n = 0, len = strlen(text);
    char *old = lyn_read_file_alloc(path, &n);
    if (!old || n != len || memcmp(old, text, len) != 0) lyn_write_file_atomic(path, text, len, 0644);
    free(old);
}

/* The headers of Lyn are in the binary, so it needs nothing beside it. The C++ compiler gets them as files. */
static void write_sdk(const char *root, LynBuf *hash) {
    char path[PATH_MAX + 128];
    snprintf(path, sizeof(path), "%s/.lyn-cache/sdk/lyn", root);
    lyn_mkdir_p(path);
    for (const LynRuntimeFile *f = lyn_runtime_files; f->name; f++) {
        size_t n = strlen(f->name);
        bool api = strncmp(f->name, "include/lyn/", 12) == 0;
        if (!api && (strncmp(f->name, "src/", 4) != 0 || strcmp(f->name + n - 2, ".h") != 0)) continue;
        snprintf(path, sizeof(path), "%s/.lyn-cache/sdk/%s%s", root, api ? "lyn/" : "", strrchr(f->name, '/') + 1);
        write_if_new(path, (const char *)f->data);
        lynbuf_append(hash, (const char *)f->data, f->len);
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

static bool compile_and_load(LynApp *app, bool load_runtime, LynVal *errors) {
    char gen_dir[PATH_MAX];
    if (strlen(app->root_dir) > PATH_MAX - 200) { add_error(errors, "FILE", NULL, 0, "The path of this folder is too long"); return false; }
    snprintf(gen_dir, sizeof(gen_dir), "%s/.lyn-cache/gen", app->root_dir);
    lyn_mkdir_p(gen_dir);
    clean_cache(app->root_dir);

    LynVal *lync = lyn_arr(), *helpers = lyn_arr(), *headers = lyn_arr();
    lyn_source_files(app->root_dir, lync);
    lyn_c_helper_files(app->root_dir, helpers);
    scan_ext_files(app->root_dir, ".h", headers);
    scan_ext_files(app->root_dir, ".hpp", headers);
    if (headers->u.a.len > 1) qsort(headers->u.a.items, headers->u.a.len, sizeof(LynVal *), cmp_str_ptr);
    size_t n = lyn_arr_len(lync), nh = lyn_arr_len(helpers);

    const char **paths = (const char **)calloc(n + 1, sizeof(char *)), **hp = (const char **)calloc(nh + 1, sizeof(char *));
    for (size_t i = 0; i < n; i++) paths[i] = lyn_as_str(lyn_arr_get(lync, i), "");
    for (size_t i = 0; i < nh; i++) hp[i] = lyn_as_str(lyn_arr_get(helpers, i), "");
    app->files = lyn_compile_files(app->root_dir, paths, NULL, n, hp, nh);
    app->file_count = n;

    char pages_dir[PATH_MAX + 300];
    pages_dir_of(app->root_dir, app->config, pages_dir, sizeof(pages_dir));
    Pages found = {app->routes, &app->layout_comp, &app->notfound_comp};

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
        const char *file = strrchr(hp[i], '/');
        if (found > 0) boot = found;
        else if (found < 0 && file && strcmp(file, "/bootstrap" LYN_SRC_EXT) == 0) add_error(errors, "BOOTSTRAP", hp[i], 1, "This file has no void lyn_app_bootstrap(lyn::App& app) { ... }, so nothing here runs when the app starts");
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
        if (cr->ok) write_if_new(cpath, cr->c_src);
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
        EACH(l) lyn_schedule_add(&app->schedule, S(lyn_arr_get(l, k), "fn"), S(lyn_arr_get(l, k), "cron"));
        l = lyn_obj_get(cr->ast, "admin");
        EACH(l) lyn_arr_push(app->admin_items, lyn_clone(lyn_arr_get(l, k)));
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
    Args flags = {0};
    compile_flags(app, &flags);
    for (size_t i = 0; i < flags.n; i++) { lynbuf_puts(&in, flags.v[i]); lynbuf_putc(&in, '\0'); }
    args_free(&flags);
    hash_files(&in, headers);
    write_sdk(app->root_dir, &in);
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
        for (size_t i = 0; i < nc; i++) free(texts[i]);
        free(texts);
        free(lens);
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
    char path[PATH_MAX];
    if (strcmp(driver, "smtp") == 0)
        lyn_mailer_init_smtp(&app->mailer, lyn_env_get(&app->env, "SMTP_HOST", "127.0.0.1"), atoi(lyn_env_get(&app->env, "SMTP_PORT", "25")));
    else if (strcmp(driver, "log") == 0) {
        snprintf(path, sizeof(path), "%s/data/mail.log", app->root_dir);
        lyn_mailer_init_log(&app->mailer, path);
    } else if (strcmp(driver, "fake") == 0) {
        lyn_mailer_init_fake(&app->mailer); /* keeps them for a test to look at */
    } else {
        if (strcmp(driver, "none") != 0) fprintf(stderr, "[lyn] MAIL_DRIVER=%s isn't log, smtp, fake or none: no mail is sent\n", driver);
        lyn_mailer_init_none(&app->mailer);
    }
}

static void open_cache(LynApp *app) {
    const char *driver = lyn_env_get(&app->env, "CACHE_DRIVER", "memory");
    char path[PATH_MAX];
    if (strcmp(driver, "file") == 0) {
        snprintf(path, sizeof(path), "%s/data/cache", app->root_dir);
        lyn_cache_init_file(&app->cache, path);
    } else if (strcmp(driver, "redis") == 0)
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
    lyn_env_init(&app->env, app->root_dir);
    char why[256] = "";
    if (!check && !lyn_env_validate_app_key(&app->env, why, sizeof(why))) add_error(errors, "H-05", NULL, 0, why);

    snprintf(path, sizeof(path), "%.*s/lyn.json", PATH_MAX - 16, app->root_dir);
    char *raw = lyn_read_file_alloc(path, NULL);
    if (raw) {
        why[0] = '\0';
        app->config = lyn_json_parse(raw, why, sizeof(why));
        if (!app->config || app->config->type != LYN_OBJ) add_error(errors, "CONFIG", path, 1, *why ? why : "lyn.json must hold an object {...}");
        free(raw);
    }
    if (!app->config || app->config->type != LYN_OBJ) { lyn_free(app->config); app->config = lyn_obj(); }

    /* "database" in lyn.json, else one in memory: sessions and the queue need one */
    const char *db = check ? "" : lyn_obj_get_str(app->config, "database", lyn_obj_get_str(app->config, "db", ""));
    if (!check && (!*db || strcmp(db, ":memory:") == 0)) app->db = lyn_db_open(":memory:");
    else if (!check) {
        if (*db == '/') snprintf(path, sizeof(path), "%s", db);
        else snprintf(path, sizeof(path), "%s/%s", app->root_dir, db);
        char *sl = strrchr(path, '/');
        if (sl && sl != path) { *sl = '\0'; lyn_mkdir_p(path); *sl = '/'; }
        app->db = lyn_db_open(path);
        if (!app->db) {
            char msg[sizeof(path) + 64];
            snprintf(msg, sizeof(msg), "The database %s can't be opened", path);
            add_error(errors, "DB", NULL, 0, msg);
        }
    }
    if (app->db) {
        app->db->log_queries = !lyn_env_is_prod(&app->env);
        lyn_session_ensure_schema(app->db);
        lyn_db_set_hook(app->db, db_table_live_hook, app);
    }
    app->perms = lyn_perms_create(app->db);
    lyn_rl_init(&app->rl);
    open_cache(app);
    if (!check) {
        snprintf(path, sizeof(path), "%s/data/storage", app->root_dir);
        lyn_disk_init(&app->disk, path, lyn_env_app_key(&app->env));
    }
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
    LynBuf b;
    lynbuf_init(&b);
    lynbuf_puts(&b, "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\" /><title>This app doesn't compile</title>"
                    "<meta name=\"lyn-hmr\" content=\"/_lyn/hmr\" /></head><body style=\"font-family:system-ui;margin:40px\">"
                    "<h1>This app doesn't compile</h1><pre style=\"white-space:pre-wrap\">");
    for (size_t i = 0; i < lyn_arr_len(errors); i++) {
        const LynVal *e = lyn_arr_get(errors, i);
        const char *file = lyn_obj_get_str(e, "file", "");
        LynBuf line;
        lynbuf_init(&line);
        if (*file) lynbuf_appendf(&line, "%s:%lld: ", file, (long long)lyn_obj_get_int(e, "line", 1));
        lynbuf_appendf(&line, "%s\n", lyn_obj_get_str(e, "message", ""));
        lyn_html_escape_into(line.data, line.len, &b);
        lynbuf_free(&line);
    }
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
    lyn_free(app->components);
    lyn_free(app->comp_js);
    lyn_free(app->functions);
    lyn_free(app->rpc);
    lyn_free(app->jobs);
    lyn_free(app->routes);
    lyn_free(app->endpoints);
    lyn_free(app->admin_items);
    lyn_free(app->services);
    lyn_free(app->profiler_reqs);
    free(app->layout_comp);
    free(app->notfound_comp);
    free(app->error_page);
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
bool lyn_app_clear(const char *root_dir) {
    char p[PATH_MAX];
    return snprintf(p, sizeof(p), "%s/.lyn-cache", root_dir) < (int)sizeof(p) && delete_tree(p, 0);
}

bool lyn_app_scaffold_new(const char *target_dir, char *err, size_t cap) {
    char p[PATH_MAX];
    if (!target_dir || !*target_dir) { snprintf(err, cap, "Where to? " LYN_TOOL " new <dir>"); return false; }
    for (int writing = 0; writing < 2; writing++) { /* first look, so nothing half-made stays behind */
        for (const LynRuntimeFile *f = lyn_runtime_files; f->name; f++) {
            if (strncmp(f->name, "new/", 4) != 0) continue;
            const char *name = strcmp(f->name, "new/gitignore") == 0 ? ".gitignore" : f->name + 4;
            if (snprintf(p, sizeof(p), "%s/%s", target_dir, name) >= (int)sizeof(p)) { snprintf(err, cap, "The path is too long"); return false; }
            if (!writing && access(p, F_OK) == 0) { snprintf(err, cap, "%s is already there", p); return false; }
            char *sl = strrchr(p, '/');
            if (writing) { *sl = '\0'; lyn_mkdir_p(p); *sl = '/'; }
            if (writing && !lyn_write_file_atomic(p, f->data, f->len, 0644)) { snprintf(err, cap, "%s can't be written", p); return false; }
        }
    }
    return true;
}
