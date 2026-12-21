/* The command lyncpp */
#define _POSIX_C_SOURCE 200809L
#include "lyn_core.h"
#include "lyn_project.h"
#include "lyn_serve.h"
#include "lyn_lsp.h"
#include "lyn_crypto.h"
#include "lyn_compiler.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void print_help(void) {
    printf("%s: pages, server functions and browser code in one .lyncpp file, written in C++20\n\n"
        "  lyncpp new <dir>                          a new project\n"
        "  lyncpp serve [dir] [--port N] [--host A]  the server; changed files are on the page at once\n"
        "               --reuse                      fine, too: this app is already served there\n"
        "               --debug                      in one process, compiled for lldb or gdb\n"
        "  lyncpp check [dir]                        compiles everything and names every mistake\n"
        "  lyncpp list [dir] [--json]                pages, endpoints and functions of an app\n"
        "  lyncpp compile <file.lyncpp>                prints the C++ and the JavaScript made from a file\n"
        "  lyncpp queue:work [dir] [--once]          does the jobs of the queue\n"
        "  lyncpp queue:stats [dir]                  how many jobs wait, run, are done, failed\n"
        "  lyncpp migrate [dir] [--back]             runs migrations/*.sql that haven't run; --back undoes the last batch\n"
        "  lyncpp schedule:list [dir]                the functions with @Scheduled\n"
        "  lyncpp ui:list                            the components of the UI kit\n"
        "  lyncpp ui:add <Name> [dir]                copies one into ui/components\n"
        "  lyncpp service:keygen                     keys for calls between services\n"
        "  lyncpp split:plan [dir]                   the functions with @Service\n"
        "  lyncpp clear [dir]                        deletes .lyn-cache\n"
        "  lyncpp lsp                                the language server, for editors\n"
        "  lyncpp version\n", LYN_VERSION);
}

static const char *folder(int argc, char **argv) {
    for (int i = 2; i < argc; i++) if (argv[i][0] != '-') return argv[i];
    return ".";
}
static bool flag(int argc, char **argv, const char *name) {
    for (int i = 2; i < argc; i++) if (strcmp(argv[i], name) == 0) return true;
    return false;
}

static LynApp *open_app(int argc, char **argv) {
    LynVal *errors = NULL;
    LynApp *app = lyn_app_load(folder(argc, argv), &errors);
    if (!app) lyn_print_errors(errors);
    lyn_free(errors);
    return app;
}

static void print_json(LynVal *v) {
    char *js = lyn_json_stringify(v);
    puts(js);
    free(js);
    lyn_free(v);
}

static int serve(int argc, char **argv) {
    const char *dir = ".", *host = "127.0.0.1", *port = NULL;
    bool reuse = false, debug = false;
    for (int i = 2; i < argc; i++) {
        bool more = i + 1 < argc;
        if (strcmp(argv[i], "--port") == 0 && more) port = argv[++i];
        else if (strncmp(argv[i], "--port=", 7) == 0) port = argv[i] + 7;
        else if (strcmp(argv[i], "--host") == 0 && more) host = argv[++i];
        else if (strncmp(argv[i], "--host=", 7) == 0) host = argv[i] + 7;
        else if (strcmp(argv[i], "--reuse") == 0) reuse = true;
        else if (strcmp(argv[i], "--debug") == 0) debug = true;
        else if (argv[i][0] == '-') { fprintf(stderr, "serve doesn't know %s. Usage: lyncpp serve [dir] [--port N] [--host ADDRESS] [--reuse] [--debug]\n", argv[i]); return 1; }
        else dir = argv[i];
    }
    char path[PATH_MAX], *end = NULL;
    snprintf(path, sizeof(path), "%s/lyn.json", dir);
    char *raw = lyn_read_file_alloc(path, NULL);
    LynVal *cfg = raw ? lyn_json_parse(raw, NULL, 0) : NULL;
    long n = port ? strtol(port, &end, 10) : (long)lyn_obj_get_int(cfg, "port", 8080);
    lyn_free(cfg);
    free(raw);
    if ((port && (!*port || *end)) || n < 0 || n > 65535) { fprintf(stderr, "%s is not a port\n", port ? port : "\"port\" in lyn.json"); return 1; }
    return lyn_serve(dir, host, (int)n, reuse, debug);
}

static int list(int argc, char **argv) {
    LynApp *app = open_app(argc, argv);
    if (!app) return 1;
    if (flag(argc, argv, "--json")) {
        LynVal *out = lyn_obj();
        lyn_obj_set(out, "routes", lyn_clone(app->routes));
        lyn_obj_set(out, "endpoints", lyn_clone(app->endpoints));
        lyn_obj_set(out, "rpc", lyn_clone(app->rpc));
        lyn_obj_set(out, "admin", lyn_clone(app->admin_items));
        lyn_obj_set(out, "services", lyn_clone(app->services));
        print_json(out);
    } else {
        printf("Pages (%zu):\n", lyn_arr_len(app->routes));
        for (size_t i = 0; i < lyn_arr_len(app->routes); i++) {
            const LynVal *r = lyn_arr_get(app->routes, i);
            printf("  %-28s %s\n", lyn_obj_get_str(r, "path", "/"), lyn_obj_get_str(r, "component", ""));
        }
        printf("Endpoints (%zu):\n", lyn_arr_len(app->endpoints));
        for (size_t i = 0; i < lyn_arr_len(app->endpoints); i++) {
            const LynVal *e = lyn_arr_get(app->endpoints, i);
            printf("  %-6s %-21s %s\n", lyn_obj_get_str(e, "method", "GET"), lyn_obj_get_str(e, "path", "/"), lyn_obj_get_str(e, "fn", ""));
        }
        printf("Functions the browser calls (%zu):\n", app->rpc ? app->rpc->u.o.len : 0);
        for (size_t i = 0; app->rpc && i < app->rpc->u.o.len; i++) printf("  %s\n", app->rpc->u.o.entries[i].key);
        printf("Admin views (%zu):\n", lyn_arr_len(app->admin_items));
        for (size_t i = 0; i < lyn_arr_len(app->admin_items); i++) {
            const LynVal *a = lyn_arr_get(app->admin_items, i);
            printf("  %s: %s (%s)\n", lyn_obj_get_str(a, "group", ""), lyn_obj_get_str(a, "label", ""), lyn_obj_get_str(a, "renderer", ""));
        }
    }
    lyn_app_free(app);
    return 0;
}

static int ui_add(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "Usage: lyncpp ui:add <Name> [dir]\n"); return 1; }
    const char *name = argv[2], *dir = argc >= 4 ? argv[3] : ".";
    char *code = lyn_uikit_scaffold(name), out[PATH_MAX];
    if (!code) { fprintf(stderr, "The kit has no %s. See: lyncpp ui:list\n", name); return 1; }
    int rc = 1;
    if (snprintf(out, sizeof(out), "%s/ui/components", dir) >= (int)sizeof(out) - 130) fprintf(stderr, "The path is too long\n");
    else {
        lyn_mkdir_p(out);
        snprintf(out, sizeof(out), "%s/ui/components/%s.lyncpp", dir, name);
        if (access(out, F_OK) == 0) fprintf(stderr, "%s is already there\n", out);
        else if (!lyn_write_file_atomic(out, code, strlen(code), 0644)) fprintf(stderr, "%s can't be written\n", out);
        else { printf("Added %s\n", out); rc = 0; }
    }
    free(code);
    return rc;
}

static int migrate(int argc, char **argv) {
    LynApp *app = open_app(argc, argv);
    if (!app) return 1;
    char dir[PATH_MAX];
    bool back = flag(argc, argv, "--back");
    snprintf(dir, sizeof(dir), "%s/migrations", app->root_dir);
    LynVal *done = app->db ? lyn_migrate_dir(app->db, dir, back) : NULL;
    if (!done) fprintf(stderr, "Nothing was changed: %s\n", app->db ? app->db->last_err : "the app has no \"database\" in lyn.json");
    for (size_t i = 0; i < lyn_arr_len(done); i++) printf("%s %s\n", back ? "undone" : "done  ", lyn_as_str(lyn_arr_get(done, i), ""));
    if (done && !lyn_arr_len(done)) puts(back ? "Nothing to undo" : "Nothing to do");
    int rc = done ? 0 : 1;
    lyn_free(done);
    lyn_app_free(app);
    return rc;
}

int main(int argc, char **argv) {
    const char *cmd = argc < 2 ? "help" : argv[1];
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) { print_help(); return 0; }
    if (strcmp(cmd, "version") == 0 || strcmp(cmd, "--version") == 0 || strcmp(cmd, "-v") == 0) { puts(LYN_VERSION); return 0; }
    if (strcmp(cmd, "lsp") == 0) return lyn_lsp_run_stdio();
    if (strcmp(cmd, "serve") == 0 || strcmp(cmd, "dev") == 0) return serve(argc, argv);
    if (strcmp(cmd, "list") == 0) return list(argc, argv);
    if (strcmp(cmd, "ui:add") == 0) return ui_add(argc, argv);
    if (strcmp(cmd, "migrate") == 0) return migrate(argc, argv);
    if (strcmp(cmd, "queue:work") == 0) return lyn_queue_work(folder(argc, argv), flag(argc, argv, "--once"));
    if (strcmp(cmd, "new") == 0) {
        char err[PATH_MAX + 64];
        if (argc < 3) { fprintf(stderr, "Usage: lyncpp new <dir>\n"); return 1; }
        if (!lyn_app_scaffold_new(argv[2], err, sizeof(err))) { fprintf(stderr, "%s\n", err); return 1; }
        printf("Made a new project in %s. Start it: lyncpp serve %s\n", argv[2], argv[2]);
        return 0;
    }
    if (strcmp(cmd, "compile") == 0) {
        if (argc < 3) { fprintf(stderr, "Usage: lyncpp compile <file.lyncpp>\n"); return 1; }
        LynCompileResult *cr = lyn_compile_file(argv[2]);
        bool ok = cr->ok;
        if (ok) printf("/* ========== C++ ========== */\n%s\n/* ========== JavaScript ========== */\n%s\n", cr->c_src ? cr->c_src : "", cr->js_src && *cr->js_src ? cr->js_src : "// none: nothing here follows state");
        else lyn_print_errors(cr->errors);
        lyn_compile_free(cr);
        return ok ? 0 : 1;
    }
    if (strcmp(cmd, "check") == 0 || strcmp(cmd, "build") == 0) {
        LynVal *errors = NULL;
        bool ok = lyn_app_build(folder(argc, argv), &errors);
        if (ok) printf("OK: %s\n", folder(argc, argv)); else lyn_print_errors(errors);
        lyn_free(errors);
        return ok ? 0 : 1;
    }
    if (strcmp(cmd, "queue:stats") == 0 || strcmp(cmd, "schedule:list") == 0 || strcmp(cmd, "split:plan") == 0) {
        LynApp *app = open_app(argc, argv);
        if (!app) return 1;
        if (*cmd == 'q') print_json(lyn_queue_stats(&app->queue));
        else {
            LynVal *l = strcmp(cmd, "split:plan") == 0 ? lyn_clone(app->services) : lyn_schedule_list(&app->schedule);
            for (size_t i = 0; i < lyn_arr_len(l); i++) {
                const LynVal *t = lyn_arr_get(l, i);
                if (*cmd == 's' && cmd[1] == 'p') printf("  %-12s %-32s %s\n", lyn_obj_get_str(t, "service", ""), lyn_obj_get_str(t, "fn", ""), lyn_obj_get_str(t, "file", ""));
                else printf("  %-32s %s\n", lyn_obj_get_str(t, "name", ""), lyn_obj_get_str(t, "cron", ""));
            }
            lyn_free(l);
        }
        lyn_app_free(app);
        return 0;
    }
    if (strcmp(cmd, "ui:list") == 0) {
        LynVal *cat = lyn_uikit_catalog();
        for (size_t i = 0; i < lyn_arr_len(cat); i++) printf("  %-12s %s\n", lyn_obj_get_str(lyn_arr_get(cat, i), "name", ""), lyn_obj_get_str(lyn_arr_get(cat, i), "description", ""));
        lyn_free(cat);
        return 0;
    }
    if (strcmp(cmd, "service:keygen") == 0) {
        uint8_t pk[32], sk[64];
        lyn_ed25519_keygen(pk, sk);
        char *pub = lyn_b64_encode(pk, 32, true), *sec = lyn_b64_encode(sk, 64, true), *hmac = lyn_random_hex(32);
        printf("ED25519_PUBLIC_KEY=%s\nED25519_SECRET_KEY=%s\nSERVICE_HMAC_SECRET=%s\n", pub, sec, hmac);
        free(pub); free(sec); free(hmac);
        return 0;
    }
    if (strcmp(cmd, "clear") == 0) {
        if (!lyn_app_clear(folder(argc, argv))) { fprintf(stderr, "%s/.lyn-cache can't be deleted\n", folder(argc, argv)); return 1; }
        return 0;
    }
    fprintf(stderr, "Unknown command %s. See: lyncpp help\n", cmd);
    return 1;
}
