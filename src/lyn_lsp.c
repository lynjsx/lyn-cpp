/* The language server. A page gets what Lyn finds in it and then what the C++ compiler finds in the C++ that Lyn makes
 * of it (c++ -fsyntax-only, with the flags and include paths of the app): names that aren't declared and code that isn't
 * C++. The C++ compiler runs on a thread of its own a while after the last change, so the server keeps answering; its
 * messages come back to the lines of the .lyncpp file through #line. Lyn compiles the page together with the other
 * files of its app (the folder with lyn.json), as lyncpp check does, so names of other files are known. */
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "lyn_lsp.h"
#include "lyn_compiler.h"
#include "lyn_core.h"
#include "lyn_project.h"
#include "lyn_runtime_files.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* What differs from Lyn C */
#define LSP_SOURCE LYN_TOOL
#define LSP_CODE "LYN"
#define LSP_CC_SOURCE "c++"
#define LSP_GEN "check" LYN_SRC_EXT
#define LSP_CC_WHAT "a C++ compiler"
#define LSP_CC_ENV "LYN_CXX"
#define LSP_TIMEOUT_MS 30000
#define LSP_PCH 1 /* lyn/rt.hpp and the standard headers, compiled once */
static const char *const LSP_FLAGS[] = {"-O1", "-std=c++20", "-fvisibility=hidden", "-fvisibility-inlines-hidden", "-Wno-unused",
    "-Werror=return-type", NULL};
#define LSP_DEBOUNCE_MS 300

static LynVal *g_open_docs = NULL;     /* uri -> text */
static bool g_async = false;           /* over stdio: the C++ compiler runs on the thread below */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;  /* the open documents, what is due, the compiler of Lyn */
static pthread_mutex_t g_out_mu = PTHREAD_MUTEX_INITIALIZER; /* stdout */
static pthread_cond_t g_wake = PTHREAD_COND_INITIALIZER;
static LynVal *g_due = NULL;           /* uri -> when to check it (ms) */
static LynVal *g_gen = NULL;           /* uri -> how many times it changed: an older result isn't published */
static LynVal *g_lyn_said = NULL;      /* uri -> true when what was published last are errors of Lyn */
static atomic_bool g_stop;
static char g_tmp[PATH_MAX];           /* a folder of this server: the headers of Lyn and the C++ file it checks */
static bool g_tmp_failed = false, g_cc_missing = false, g_cc_late = false;

static void lsp_send(const LynVal *obj);

static int64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* file:///a/b%20c.lyncpp -> /a/b c.lyncpp; NULL for another kind of uri */
static char *uri_path(const char *uri) {
    if (!uri || strncmp(uri, "file://", 7) != 0) return NULL;
    const char *p = uri + 7;
    if (strncmp(p, "localhost/", 10) == 0) p += 9;
    if (*p != '/') return NULL;
    LynBuf b;
    lynbuf_init(&b);
    lynbuf_puts(&b, "");
    for (; *p; p++) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            char h[3] = {p[1], p[2], 0};
            int c = (int)strtol(h, NULL, 16);
            if (c == 0) { lynbuf_free(&b); return NULL; }
            lynbuf_putc(&b, (char)c);
            p += 2;
        } else lynbuf_putc(&b, *p);
    }
    return lynbuf_steal(&b);
}

/* The folder through realpath, as the app sees it; the file needn't exist */
static char *norm_path(const char *path) {
    const char *sl = strrchr(path, '/');
    char dir[PATH_MAX], real[PATH_MAX];
    if (!sl || (size_t)(sl - path) >= sizeof(dir)) return lyn_strdup(path);
    memcpy(dir, path, (size_t)(sl - path));
    dir[sl - path] = '\0';
    if (!*dir) strcpy(dir, "/");
    if (!realpath(dir, real)) return lyn_strdup(path);
    LynBuf b;
    lynbuf_init(&b);
    lynbuf_appendf(&b, "%s/%s", strcmp(real, "/") == 0 ? "" : real, sl + 1);
    return lynbuf_steal(&b);
}

/* The nearest folder above the file with a lyn.json, or NULL */
static char *app_root(const char *file) {
    char dir[PATH_MAX], probe[PATH_MAX + 16];
    snprintf(dir, sizeof(dir), "%s", file);
    for (int i = 0; i < 15; i++) {
        char *sl = strrchr(dir, '/');
        if (!sl) return NULL;
        if (sl == dir) sl[1] = '\0'; else *sl = '\0';
        snprintf(probe, sizeof(probe), "%s/lyn.json", strcmp(dir, "/") == 0 ? "" : dir);
        struct stat st;
        if (stat(probe, &st) == 0 && S_ISREG(st.st_mode)) return lyn_strdup(dir);
        if (strcmp(dir, "/") == 0) return NULL;
    }
    return NULL;
}

/* What Lyn makes of one open document */
typedef struct {
    LynVal *errors;   /* of Lyn, in this file */
    char   *c_src;    /* the C of this file, when Lyn found nothing wrong in the app */
    char   *file;     /* its path, as #line has it */
    char   *root;     /* the app, or NULL: then the file is compiled alone */
} LspDoc;

static void doc_free(LspDoc *d) {
    lyn_free(d->errors);
    free(d->c_src); free(d->file); free(d->root);
    memset(d, 0, sizeof(*d));
}

/* A task that never runs is no error, but its author should see it: beside the errors, once they are counted */
static void add_warnings(LynVal *errors, const LynVal *ast) {
    const LynVal *l = lyn_obj_get(ast, "scheduled");
    for (size_t i = 0; i < lyn_arr_len(l); i++) {
        const LynVal *t = lyn_arr_get(l, i);
        if (!lyn_obj_has(t, "problem")) continue;
        LynVal *e = lyn_obj();
        lyn_obj_set_int(e, "line", lyn_obj_get_int(t, "line", 1));
        lyn_obj_set_int(e, "severity", 2);
        lyn_obj_set_str(e, "code", "SCHEDULE");
        lyn_obj_set_str(e, "message", lyn_obj_get_str(t, "problem", ""));
        lyn_arr_push(errors, e);
    }
}

/* With the other files of the app, as lync check compiles it: what is open in the editor as it is there */
static void compile_doc(const char *uri, const char *text, LspDoc *d) {
    memset(d, 0, sizeof(*d));
    char *path = uri_path(uri);
    d->file = path ? norm_path(path) : NULL;
    free(path);
    d->root = d->file ? app_root(d->file) : NULL;
    if (!d->root) {
        LynCompileResult *cr = lyn_compile_source(text, uri);
        d->errors = cr->errors;
        cr->errors = NULL;
        if (!d->errors) d->errors = lyn_arr();
        add_warnings(d->errors, cr->ast);
        lyn_compile_free(cr);
        return;
    }
    LynVal *files = lyn_arr(), *helpers = lyn_arr();
    LynPaths *where = (LynPaths *)calloc(1, sizeof(LynPaths));
    lyn_paths_resolve(d->root, NULL, where, false);
    lyn_project_sources(where, files);
    lyn_c_helper_files(where, helpers);
    free(where);
    size_t n = lyn_arr_len(files), nh = lyn_arr_len(helpers), at = (size_t)-1;
    const char **paths = (const char **)calloc(n + 2, sizeof(char *)), **sources = (const char **)calloc(n + 2, sizeof(char *));
    const char **hp = (const char **)calloc(nh + 1, sizeof(char *));
    for (size_t i = 0; i < nh; i++) hp[i] = lyn_as_str(lyn_arr_get(helpers, i), "");
    for (size_t i = 0; i < n; i++) {
        paths[i] = lyn_as_str(lyn_arr_get(files, i), "");
        if (strcmp(paths[i], d->file) == 0) at = i;
    }
    if (at == (size_t)-1) { at = n; paths[n++] = d->file; } /* not where the app looks: still with the names of the app */
    LynVal *opened = lyn_obj(); /* path -> the text in the editor */
    for (size_t i = 0; g_open_docs && i < g_open_docs->u.o.len; i++) {
        char *p = uri_path(g_open_docs->u.o.entries[i].key), *np = p ? norm_path(p) : NULL;
        if (np) lyn_obj_set_str(opened, np, lyn_as_str(g_open_docs->u.o.entries[i].val, ""));
        free(p); free(np);
    }
    for (size_t i = 0; i < n; i++) sources[i] = i == at ? text : lyn_obj_get_str(opened, paths[i], NULL);
    LynCompileResult **all = lyn_compile_files(d->root, paths, sources, n, hp, nh);
    bool others_ok = true;
    LynVal *tasks = lyn_obj();
    d->errors = lyn_arr();
    for (size_t i = 0; i < n; i++) {
        LynCompileResult *cr = all[i];
        for (size_t k = 0; i == at && k < lyn_arr_len(cr->errors); k++) {
            const LynVal *e = lyn_arr_get(cr->errors, k);
            const char *f = lyn_obj_get_str(e, "file", "");
            if (!*f || strcmp(f, d->file) == 0) lyn_arr_push(d->errors, lyn_clone(e));
        }
        if (i != at && lyn_arr_len(cr->errors)) others_ok = false;
        if (i == at) lyn_obj_set(tasks, "scheduled", lyn_clone(lyn_obj_get(cr->ast, "scheduled")));
        if (i == at && cr->c_src && *cr->c_src) { d->c_src = cr->c_src; cr->c_src = NULL; }
        lyn_compile_free(cr);
    }
    free(all);
    /* With a mistake in another file, what this file gets of it may be missing: the C++ compiler would blame this one */
    if (!others_ok || lyn_arr_len(d->errors)) { free(d->c_src); d->c_src = NULL; }
    add_warnings(d->errors, tasks);
    lyn_free(tasks);
    lyn_free(opened);
    free(paths); free(sources); free(hp);
    lyn_free(files); lyn_free(helpers);
}

static LynVal *lyn_diags(const LynVal *errors) {
    LynVal *diags = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(errors); i++) {
        const LynVal *e = lyn_arr_get(errors, i);
        int64_t ln = lyn_obj_get_int(e, "line", 1) - 1;
        if (ln < 0) ln = 0;
        LynVal *d = lyn_obj(), *rng = lyn_obj(), *st = lyn_obj(), *en = lyn_obj();
        lyn_obj_set_int(st, "line", ln); lyn_obj_set_int(st, "character", 0);
        lyn_obj_set_int(en, "line", ln); lyn_obj_set_int(en, "character", 80);
        lyn_obj_set(rng, "start", st); lyn_obj_set(rng, "end", en);
        lyn_obj_set(d, "range", rng);
        lyn_obj_set_int(d, "severity", lyn_obj_get_int(e, "severity", 1));
        lyn_obj_set_str(d, "source", LSP_SOURCE);
        lyn_obj_set_str(d, "code", lyn_obj_get_str(e, "code", LSP_CODE));
        lyn_obj_set_str(d, "message", lyn_obj_get_str(e, "message", "Syntax error"));
        lyn_arr_push(diags, d);
    }
    return diags;
}

static LynVal *mk_notification(const char *uri, LynVal *diags) {
    LynVal *notif = lyn_obj(), *params = lyn_obj();
    lyn_obj_set_str(notif, "jsonrpc", "2.0");
    lyn_obj_set_str(notif, "method", "textDocument/publishDiagnostics");
    lyn_obj_set_str(params, "uri", uri ? uri : "");
    lyn_obj_set(params, "diagnostics", diags);
    lyn_obj_set(notif, "params", params);
    return notif;
}

static void publish(const char *uri, LynVal *diags) {
    LynVal *n = mk_notification(uri, diags);
    lsp_send(n);
    lyn_free(n);
}

/* Without the compiler of C++: what Lyn finds, at once */
static LynVal *mk_diagnostics_notification(const char *uri, const char *text) {
    LspDoc d;
    compile_doc(uri, text, &d);
    LynVal *n = mk_notification(uri, lyn_diags(d.errors));
    doc_free(&d);
    return n;
}

/* ---------------- The C++ compiler ---------------- */

static void rm_tree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *dp = opendir(path);
        struct dirent *de;
        while (dp && (de = readdir(dp))) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            char sub[PATH_MAX + 260];
            snprintf(sub, sizeof(sub), "%s/%s", path, de->d_name);
            rm_tree(sub);
        }
        if (dp) closedir(dp);
        rmdir(path);
    } else unlink(path);
}

/* The headers of Lyn, as lyncpp build gives them to the compiler: in <folder>/.lyn-cache/sdk, so that its messages
 * about them read as about the headers of Lyn (lyn_cc_errors goes back to the line of the app that led there) */
static bool write_sdk(const char *sdk) {
    char path[PATH_MAX + 128];
    snprintf(path, sizeof(path), "%s/lyn", sdk);
    if (!lyn_mkdir_p(path)) return false;
    for (const LynRuntimeFile *f = lyn_runtime_files; f->name; f++) {
        size_t n = strlen(f->name);
        bool api = strncmp(f->name, "include/lyn/", 12) == 0;
        if (!api && (strncmp(f->name, "src/", 4) != 0 || n < 3 || strcmp(f->name + n - 2, ".h") != 0)) continue;
        snprintf(path, sizeof(path), "%s/%s%s", sdk, api ? "lyn/" : "", strrchr(f->name, '/') + 1);
        if (!lyn_write_file_atomic(path, f->data, f->len, 0644)) return false;
    }
    return true;
}

static bool ensure_tmp(void) {
    if (*g_tmp) return true;
    if (g_tmp_failed) return false;
    const char *t = getenv("TMPDIR");
    char tmpl[PATH_MAX], sdk[PATH_MAX + 32];
    snprintf(tmpl, sizeof(tmpl), "%s/lyn-lsp-XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(tmpl)) {
        g_tmp_failed = true;
        fprintf(stderr, "[lyn lsp] %s can't be made, so the editor shows only what Lyn finds\n", tmpl);
        return false;
    }
    snprintf(g_tmp, sizeof(g_tmp), "%s", tmpl);
    snprintf(sdk, sizeof(sdk), "%s/.lyn-cache/sdk", g_tmp);
    if (!write_sdk(sdk)) {
        rm_tree(g_tmp);
        g_tmp[0] = '\0';
        g_tmp_failed = true;
        fprintf(stderr, "[lyn lsp] the headers of Lyn can't be written to %s, so the editor shows only what Lyn finds\n", sdk);
        return false;
    }
    return true;
}

enum { RUN_OK = 0, RUN_FAILED = 1, RUN_CANT = -1, RUN_LATE = -2 };

/* Without a shell, stdin from /dev/null, in a process group of its own so that a compiler that takes too long goes
 * with everything it started */
static int run_cc(char *const argv[], LynBuf *out, int ms) {
    int fd[2];
    if (pipe(fd) != 0) return RUN_CANT;
    fcntl(fd[0], F_SETFD, FD_CLOEXEC);
    size_t ne = 0;
    while (environ && environ[ne]) ne++;
    char **envp = (char **)calloc(ne + 2, sizeof(char *));
    size_t k = 0;
    for (size_t i = 0; i < ne; i++) if (strncmp(environ[i], "LC_ALL=", 7) != 0) envp[k++] = environ[i];
    envp[k++] = (char *)"LC_ALL=C"; /* messages in English, as lyn_cc_errors reads them */
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 1);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 2);
    posix_spawn_file_actions_addclose(&fa, fd[1]);
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&at, 0);
    pid_t pid = 0;
    int e = posix_spawnp(&pid, argv[0], &fa, &at, argv, envp);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    free(envp);
    close(fd[1]);
    if (e != 0) { close(fd[0]); return RUN_CANT; }
    int64_t end = now_ms() + ms;
    bool late = false;
    for (;;) {
        int64_t left = end - now_ms();
        if (left <= 0 || atomic_load(&g_stop)) { late = true; break; }
        struct pollfd p = {.fd = fd[0], .events = POLLIN};
        int r = poll(&p, 1, left > 100 ? 100 : (int)left);
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        char buf[4096];
        ssize_t n = read(fd[0], buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        if (out->len < (1u << 20)) lynbuf_append(out, buf, (size_t)n);
    }
    if (late) { kill(-pid, SIGKILL); kill(pid, SIGKILL); }
    close(fd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    if (late) return RUN_LATE;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return RUN_OK;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 127) return RUN_CANT;
    return RUN_FAILED;
}

/* A diagnostic on a whole line of the text, from its first character that isn't blank; LSP counts in UTF-16 */
static LynVal *line_diag(const char *text, int64_t line, const char *code, const char *msg) {
    const char *p = text;
    int64_t at = 1;
    while (at < line) { /* past the end: the last line */
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
        at++;
    }
    size_t len = strcspn(p, "\n");
    while (len && p[len - 1] == '\r') len--;
    int64_t from = 0, to = 0;
    bool lead = true;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)p[i];
        if ((c & 0xC0) == 0x80) continue;
        int w = c >= 0xF0 ? 2 : 1;
        if (lead && (c == ' ' || c == '\t')) from += w; else lead = false;
        to += w;
    }
    if (from >= to) from = 0;
    int64_t ln = at - 1;
    LynVal *d = lyn_obj(), *rng = lyn_obj(), *st = lyn_obj(), *en = lyn_obj();
    lyn_obj_set_int(st, "line", ln < 0 ? 0 : ln); lyn_obj_set_int(st, "character", from);
    lyn_obj_set_int(en, "line", ln < 0 ? 0 : ln); lyn_obj_set_int(en, "character", to);
    lyn_obj_set(rng, "start", st); lyn_obj_set(rng, "end", en);
    lyn_obj_set(d, "range", rng);
    lyn_obj_set_int(d, "severity", 1);
    lyn_obj_set_str(d, "source", LSP_CC_SOURCE);
    lyn_obj_set_str(d, "code", code);
    lyn_obj_set_str(d, "message", msg);
    return d;
}

/* -I, -D, -U, -std, -f, -W, -m of "cc" in lyn.json; libraries don't matter here */
static void more_flags(const char *root, LynVal *argv) {
    char path[PATH_MAX + 16], why[128] = "";
    snprintf(path, sizeof(path), "%s/lyn.json", root);
    char *raw = lyn_read_file_alloc(path, NULL);
    LynVal *cfg = raw ? lyn_json_parse(raw, why, sizeof(why)) : NULL;
    free(raw);
    const LynVal *more = lyn_obj_get(cfg, "cc");
    for (size_t i = 0; i < lyn_arr_len(more); i++) {
        const char *m = lyn_as_str(lyn_arr_get(more, i), "");
        if (m[0] == '-' && m[1] && strchr("IDUOWfmgs", m[1]) && strncmp(m, "-Wl,", 4) != 0 && strcmp(m, "-framework") != 0 && strcmp(m, "-shared") != 0)
            lyn_arr_push(argv, lyn_str(m));
    }
    lyn_free(cfg);
}

#ifdef LSP_PCH
/* lyn/rt.hpp and the standard headers take longer than most pages: compiled once for each set of flags, as lyncpp
 * build does; NULL when that can't be done, then the check goes without */
static const char *pch_for(const LynVal *args) {
    static char pre[PATH_MAX + 64];
    char gch[PATH_MAX + 80], bad[PATH_MAX + 80];
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < lyn_arr_len(args); i++)
        for (const char *c = lyn_as_str(lyn_arr_get(args, i), ""); ; c++) { h = (h ^ (unsigned char)*c) * 1099511628211ULL; if (!*c) break; }
    snprintf(pre, sizeof(pre), "%s/pre_%016llx.hpp", g_tmp, (unsigned long long)h);
    snprintf(gch, sizeof(gch), "%s.gch", pre);
    snprintf(bad, sizeof(bad), "%s.failed", pre);
    if (access(gch, R_OK) == 0) return pre;
    if (access(bad, F_OK) == 0) return NULL;
    static const char TEXT[] = "#include \"lyn/rt.hpp\"\n";
    if (!lyn_write_file_atomic(pre, TEXT, sizeof(TEXT) - 1, 0600)) return NULL;
    size_t na = lyn_arr_len(args);
    char **argv = (char **)calloc(na + 6, sizeof(char *));
    for (size_t i = 0; i < na; i++) argv[i] = (char *)lyn_as_str(lyn_arr_get(args, i), "");
    argv[na] = (char *)"-x"; argv[na + 1] = (char *)"c++-header"; argv[na + 2] = pre; argv[na + 3] = (char *)"-o"; argv[na + 4] = gch;
    LynBuf out;
    lynbuf_init(&out);
    int rc = run_cc(argv, &out, LSP_TIMEOUT_MS);
    free(argv);
    lynbuf_free(&out);
    if (rc == RUN_OK) return pre;
    unlink(gch);
    if (rc == RUN_FAILED) lyn_write_file_atomic(bad, "", 0, 0600);
    return NULL;
}
#endif

/* The C++ compiler's errors in the file, as diagnostics; NULL when it couldn't say (not there, too slow) */
static LynVal *host_check(const LspDoc *d, const char *text) {
    if (!ensure_tmp()) return NULL;
    char src[PATH_MAX + 32], t[PATH_MAX + 64];
    snprintf(src, sizeof(src), "%s/" LSP_GEN, g_tmp);
    if (!lyn_write_file_atomic(src, d->c_src, strlen(d->c_src), 0600)) return NULL;
    LynVal *args = lyn_arr();
    lyn_arr_push(args, lyn_str(lyn_cc_bin()));
    for (int i = 0; LSP_FLAGS[i]; i++) lyn_arr_push(args, lyn_str(LSP_FLAGS[i]));
    more_flags(d->root, args);
    snprintf(t, sizeof(t), "-I%s/.lyn-cache/sdk", g_tmp);
    lyn_arr_push(args, lyn_str(t));
    snprintf(t, sizeof(t), "-I%s", d->root);
    lyn_arr_push(args, lyn_str(t));
    snprintf(t, sizeof(t), "-I%s/app", d->root);
    lyn_arr_push(args, lyn_str(t));
#if defined(__APPLE__)
    if (access("/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include/sqlite3.h", R_OK) == 0) /* for a compiler that isn't Apple's */
        lyn_arr_push(args, lyn_str("-idirafter/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include"));
#endif
#ifdef LSP_PCH
    const char *pre = pch_for(args);
    if (pre) { lyn_arr_push(args, lyn_str("-include")); lyn_arr_push(args, lyn_str(pre)); }
#endif
    lyn_arr_push(args, lyn_str("-fsyntax-only"));
    lyn_arr_push(args, lyn_str(src));
    size_t na = lyn_arr_len(args);
    char **argv = (char **)calloc(na + 1, sizeof(char *));
    for (size_t i = 0; i < na; i++) argv[i] = (char *)lyn_as_str(lyn_arr_get(args, i), "");
    LynBuf out;
    lynbuf_init(&out);
    lynbuf_puts(&out, "");
    int rc = run_cc(argv, &out, LSP_TIMEOUT_MS);
    free(argv);
    LynVal *diags = NULL;
    if (rc == RUN_CANT) {
        if (!g_cc_missing) fprintf(stderr, "[lyn lsp] %s can't be started, so the editor shows only what Lyn finds. Install " LSP_CC_WHAT ", or name one in " LSP_CC_ENV "\n", lyn_cc_bin());
        g_cc_missing = true;
    } else if (rc == RUN_LATE) {
        if (!g_cc_late && !atomic_load(&g_stop)) fprintf(stderr, "[lyn lsp] %s took more than %d s for %s: stopped\n", lyn_cc_bin(), LSP_TIMEOUT_MS / 1000, d->file);
        g_cc_late = true;
    } else {
        diags = lyn_arr();
        LynVal *errs = lyn_arr();
        if (rc == RUN_FAILED) lyn_cc_errors(out.data, errs);
        /* Only what is in this file: messages about the headers or about names of other files aren't the page's */
        for (size_t i = 0; i < lyn_arr_len(errs); i++) {
            const LynVal *e = lyn_arr_get(errs, i);
            if (strcmp(lyn_obj_get_str(e, "file", ""), d->file) != 0) continue;
            lyn_arr_push(diags, line_diag(text, lyn_obj_get_int(e, "line", 1), lyn_obj_get_str(e, "code", "C++"), lyn_obj_get_str(e, "message", "")));
        }
        lyn_free(errs);
    }
    lynbuf_free(&out);
    lyn_free(args);
    return diags;
}

/* With g_mu held; let go of while the C++ compiler runs */
static void check_doc(const char *uri) {
    const char *now = lyn_obj_get_str(g_open_docs, uri, NULL);
    if (!now) return;
    char *text = lyn_strdup(now);
    int64_t gen = lyn_obj_get_int(g_gen, uri, 0);
    LspDoc d;
    compile_doc(uri, text, &d);
    LynVal *diags = lyn_diags(d.errors);
    if (!d.c_src) { /* there are errors, or nothing to compile (diags may be a warning only) */
        lyn_obj_set_bool(g_lyn_said, uri, lyn_arr_len(diags) > 0);
        publish(uri, diags);
        doc_free(&d);
        free(text);
        return;
    }
    /* Lyn's own errors went away: they go at once, the compiler's come when it is done */
    if (lyn_obj_get_bool(g_lyn_said, uri, false)) { publish(uri, lyn_arr()); lyn_obj_set_bool(g_lyn_said, uri, false); }
    pthread_mutex_unlock(&g_mu);
    LynVal *found = host_check(&d, text);
    pthread_mutex_lock(&g_mu);
    if (lyn_obj_get_int(g_gen, uri, 0) == gen && lyn_obj_has(g_open_docs, uri)) { /* else a newer check follows */
        if (found) {
            for (size_t i = 0; i < lyn_arr_len(diags); i++) lyn_arr_push(found, lyn_clone(lyn_arr_get(diags, i)));
            publish(uri, found);
            found = NULL;
            lyn_free(diags);
        }
        else publish(uri, diags);
        diags = NULL;
    }
    lyn_free(found);
    lyn_free(diags);
    doc_free(&d);
    free(text);
}

static void *checker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_mu);
    while (!atomic_load(&g_stop)) {
        const char *uri = NULL;
        int64_t due = 0;
        for (size_t i = 0; i < g_due->u.o.len; i++) {
            int64_t t = lyn_as_int(g_due->u.o.entries[i].val, 0);
            if (!uri || t < due) { uri = g_due->u.o.entries[i].key; due = t; }
        }
        if (!uri) { pthread_cond_wait(&g_wake, &g_mu); continue; }
        int64_t wait = due - now_ms();
        if (wait > 0) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += wait / 1000;
            ts.tv_nsec += (long)(wait % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&g_wake, &g_mu, &ts);
            continue;
        }
        char *u = lyn_strdup(uri);
        lyn_obj_del(g_due, u);
        check_doc(u);
        free(u);
    }
    pthread_mutex_unlock(&g_mu);
    return NULL;
}

/* With g_mu held: check this document in a while */
static void check_later(const char *uri, int64_t ms) {
    lyn_obj_set_int(g_gen, uri, lyn_obj_get_int(g_gen, uri, 0) + 1);
    lyn_obj_set_int(g_due, uri, now_ms() + ms);
    pthread_cond_signal(&g_wake);
}

/* A new text: published now without the C++ compiler, or checked a while later with it */
static void changed(const char *uri, const char *txt, int64_t ms, LynVal **notification_out) {
    lyn_obj_set_str(g_open_docs, uri, txt);
    if (g_async) check_later(uri, ms);
    else if (notification_out) *notification_out = mk_diagnostics_notification(uri, txt);
}

/* kind: 5 a class (here a component), 12 a function */
static void add_symbols(LynVal *syms, const LynVal *list, int kind) {
    for (size_t i = 0; i < lyn_arr_len(list); i++) {
        const LynVal *of = lyn_arr_get(list, i);
        const char *name = lyn_obj_get_str(of, "short", lyn_obj_get_str(of, "name", ""));
        int64_t line = lyn_obj_get_int(of, "line", 1) - 1;
        LynVal *s = lyn_obj(), *range = lyn_obj(), *from = lyn_obj(), *to = lyn_obj();
        lyn_obj_set_int(from, "line", line < 0 ? 0 : line); lyn_obj_set_int(from, "character", 0);
        lyn_obj_set_int(to, "line", line < 0 ? 0 : line); lyn_obj_set_int(to, "character", 80);
        lyn_obj_set(range, "start", from); lyn_obj_set(range, "end", to);
        lyn_obj_set_str(s, "name", name);
        lyn_obj_set_int(s, "kind", kind);
        lyn_obj_set(s, "range", range);
        lyn_obj_set(s, "selectionRange", lyn_clone(range));
        lyn_arr_push(syms, s);
    }
}

LynVal *lyn_lsp_handle_message(const LynVal *msg, LynVal **notification_out) {
    if (notification_out) *notification_out = NULL;
    if (!msg || msg->type != LYN_OBJ) return NULL;
    if (!g_open_docs) g_open_docs = lyn_obj();

    const char *method = lyn_obj_get_str(msg, "method", "");
    LynVal *id = lyn_obj_get(msg, "id");
    LynVal *params = lyn_obj_get(msg, "params");

    if (strcmp(method, "initialize") == 0) {
        LynVal *resp = lyn_obj();
        lyn_obj_set_str(resp, "jsonrpc", "2.0");
        lyn_obj_set(resp, "id", lyn_clone(id));
        LynVal *res = lyn_obj(), *caps = lyn_obj(), *comp = lyn_obj(), *trigs = lyn_arr(), *info = lyn_obj();
        lyn_obj_set_int(caps, "textDocumentSync", 1);
        lyn_obj_set_bool(caps, "hoverProvider", true);
        lyn_obj_set_bool(caps, "documentSymbolProvider", true);
        lyn_arr_push(trigs, lyn_str("@")); lyn_arr_push(trigs, lyn_str(".")); lyn_arr_push(trigs, lyn_str("<"));
        lyn_obj_set(comp, "triggerCharacters", trigs);
        lyn_obj_set(caps, "completionProvider", comp);
        lyn_obj_set(res, "capabilities", caps);
        lyn_obj_set_str(info, "name", "lyn-cpp-lsp");
        lyn_obj_set_str(info, "version", LYN_C_VERSION);
        lyn_obj_set(res, "serverInfo", info);
        lyn_obj_set(resp, "result", res);
        return resp;
    }

    if (strcmp(method, "textDocument/didOpen") == 0) {
        LynVal *td = lyn_obj_get(params, "textDocument");
        if (td) {
            const char *uri = lyn_obj_get_str(td, "uri", "");
            const char *txt = lyn_obj_get_str(td, "text", "");
            changed(uri, txt, 0, notification_out);
        }
        return NULL;
    }

    if (strcmp(method, "textDocument/didChange") == 0) {
        LynVal *td = lyn_obj_get(params, "textDocument");
        LynVal *changes = lyn_obj_get(params, "contentChanges");
        if (td && lyn_arr_len(changes) > 0) {
            const char *uri = lyn_obj_get_str(td, "uri", "");
            const char *txt = lyn_obj_get_str(lyn_arr_get(changes, 0), "text", "");
            changed(uri, txt, LSP_DEBOUNCE_MS, notification_out);
        }
        return NULL;
    }

    if (strcmp(method, "textDocument/didClose") == 0) { /* what it said goes, too */
        const char *uri = lyn_obj_get_str(lyn_obj_get(params, "textDocument"), "uri", "");
        if (*uri) {
            lyn_obj_del(g_open_docs, uri);
            if (g_async) { lyn_obj_del(g_due, uri); lyn_obj_set_int(g_gen, uri, lyn_obj_get_int(g_gen, uri, 0) + 1); lyn_obj_del(g_lyn_said, uri); }
            if (notification_out) *notification_out = mk_notification(uri, lyn_arr());
        }
        return NULL;
    }

    if (strcmp(method, "textDocument/documentSymbol") == 0) {
        const char *uri = lyn_obj_get_str(lyn_obj_get(params, "textDocument"), "uri", "");
        const char *txt = lyn_obj_get_str(g_open_docs, uri, "");
        LynCompileResult *cr = lyn_compile_source(txt, uri);
        LynVal *syms = lyn_arr();
        add_symbols(syms, lyn_obj_get(cr->ast, "components"), 5);
        add_symbols(syms, lyn_obj_get(cr->ast, "functions"), 12);
        lyn_compile_free(cr);
        LynVal *resp = lyn_obj();
        lyn_obj_set_str(resp, "jsonrpc", "2.0");
        lyn_obj_set(resp, "id", lyn_clone(id));
        lyn_obj_set(resp, "result", syms);
        return resp;
    }

    if (strcmp(method, "textDocument/completion") == 0) {
        static const char *const KW[][2] = {
            {"lyn::state", "A value that the browser may change"},
            {"lyn::context", "State that all components share under one name"},
            {"lyn::live", "State that follows a live channel"},
            {"lyn::Page::title", "The <title> of the page"},
            {"lyn::Page::head", "Adds a tag to the <head>"},
            {"lyn::Page::redirect", "Sends the visitor to another address of this site"},
            {"lyn::Page::status", "The HTTP status of the page"},
            {"lyn::Db::query", "Rows of a SELECT, with ? for values"},
            {"lyn::Db::one", "The first row of a SELECT, or null"},
            {"lyn::Db::exec", "INSERT, UPDATE or DELETE, with ? for values"},
            {"lyn::Auth::user", "Who is signed in, or null"},
            {"lyn::can", "May the account that is signed in do this?"},
            {"LYN_JSON", "Lets a struct go to the browser and the database"},
            {"@Route", "Map page or REST endpoint route"},
            {"@Rpc", "Give a server function another name for the browser"},
            {"@Auth", "Require authenticated user or role"},
            {"@Permission", "Require granular RBAC permission key"},
            {"@Admin", "Expose panel in /_lyn/admin console"},
            {"@RateLimit", "Attach fixed-window IP rate limit"},
            {"@Job", "Register durable background queue handler"},
            {"@Scheduled", "Register 5-field Vixie cron job"},
            {"@Init", "Run startup initialization hook"},
            {NULL, NULL}
        };
        LynVal *items = lyn_arr();
        for (int i = 0; KW[i][0]; i++) {
            LynVal *it = lyn_obj();
            lyn_obj_set_str(it, "label", KW[i][0]);
            lyn_obj_set_int(it, "kind", 14);
            lyn_obj_set_str(it, "detail", KW[i][1]);
            lyn_arr_push(items, it);
        }
        LynVal *resp = lyn_obj();
        lyn_obj_set_str(resp, "jsonrpc", "2.0");
        lyn_obj_set(resp, "id", lyn_clone(id));
        lyn_obj_set(resp, "result", items);
        return resp;
    }

    if (strcmp(method, "textDocument/hover") == 0) {
        LynVal *resp = lyn_obj(), *res = lyn_obj(), *cnt = lyn_obj();
        lyn_obj_set_str(resp, "jsonrpc", "2.0");
        lyn_obj_set(resp, "id", lyn_clone(id));
        lyn_obj_set_str(cnt, "kind", "markdown");
        lyn_obj_set_str(cnt, "value", "**Lyn C++ (`" LYN_EXT "`, `" LYN_EXT_SHORT "`)** — C++20 and JSX in one file: pages, server functions and browser code");
        lyn_obj_set(res, "contents", cnt);
        lyn_obj_set(resp, "result", res);
        return resp;
    }

    if (strcmp(method, "shutdown") == 0) {
        LynVal *resp = lyn_obj();
        lyn_obj_set_str(resp, "jsonrpc", "2.0");
        lyn_obj_set(resp, "id", lyn_clone(id));
        lyn_obj_set(resp, "result", lyn_null());
        return resp;
    }
    if (id && *method) { /* a request always gets an answer, or the editor waits for it */
        LynVal *resp = lyn_obj(), *error = lyn_obj();
        lyn_obj_set_str(resp, "jsonrpc", "2.0");
        lyn_obj_set(resp, "id", lyn_clone(id));
        lyn_obj_set_int(error, "code", -32601);
        lyn_obj_set_str(error, "message", "Method not found");
        lyn_obj_set(resp, "error", error);
        return resp;
    }
    return NULL;
}

static void lsp_send(const LynVal *obj) {
    if (!obj) return;
    char *js = lyn_json_stringify(obj);
    pthread_mutex_lock(&g_out_mu);
    fprintf(stdout, "Content-Length: %zu\r\n\r\n%s", strlen(js), js);
    fflush(stdout);
    pthread_mutex_unlock(&g_out_mu);
    free(js);
}

static void on_signal(int sig) { (void)sig; atomic_store(&g_stop, true); }

int lyn_lsp_run_stdio(void) {
    char line[1024];
    pthread_t th;
    if (!g_open_docs) g_open_docs = lyn_obj();
    g_due = lyn_obj(); g_gen = lyn_obj(); g_lyn_said = lyn_obj();
    atomic_store(&g_stop, false);
    /* Stopped by a signal (editors send exit, then kill), the server still cleans up its folder: without SA_RESTART
     * the read in the loop below returns. The checking thread leaves the signals to this one. */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGTERM); sigaddset(&block, SIGINT); sigaddset(&block, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &block, &old);
    g_async = pthread_create(&th, NULL, checker, NULL) == 0;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    while (!atomic_load(&g_stop) && fgets(line, sizeof(line), stdin)) {
        if (lyn_strncasecmp(line, "Content-Length:", 15) != 0) continue;
        size_t len = (size_t)strtoull(line + 15, NULL, 10);
        while (fgets(line, sizeof(line), stdin)) {
            if (strcmp(line, "\r\n") == 0 || strcmp(line, "\n") == 0) break;
        }
        if (len == 0 || len > 16 * 1024 * 1024) continue;
        char *body = (char *)malloc(len + 1);
        if (fread(body, 1, len, stdin) != len) { free(body); break; }
        body[len] = '\0';
        char eb[128] = "";
        LynVal *msg = lyn_json_parse(body, eb, sizeof(eb));
        free(body);
        if (!msg) continue;
        const char *m = lyn_obj_get_str(msg, "method", "");
        if (strcmp(m, "exit") == 0) { lyn_free(msg); break; }
        LynVal *notif = NULL;
        pthread_mutex_lock(&g_mu);
        LynVal *resp = lyn_lsp_handle_message(msg, &notif);
        pthread_mutex_unlock(&g_mu);
        if (resp) { lsp_send(resp); lyn_free(resp); }
        if (notif) { lsp_send(notif); lyn_free(notif); }
        lyn_free(msg);
    }
    if (g_async) {
        pthread_mutex_lock(&g_mu);
        atomic_store(&g_stop, true);
        pthread_cond_broadcast(&g_wake);
        pthread_mutex_unlock(&g_mu);
        pthread_join(th, NULL);
        g_async = false;
    }
    if (*g_tmp) { rm_tree(g_tmp); g_tmp[0] = '\0'; }
    lyn_free(g_open_docs); g_open_docs = NULL;
    lyn_free(g_due); lyn_free(g_gen); lyn_free(g_lyn_said);
    g_due = g_gen = g_lyn_said = NULL;
    return 0;
}
