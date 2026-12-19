#define _POSIX_C_SOURCE 200809L
#include "lyn_lsp.h"
#include "lyn_compiler.h"
#include "lyn_core.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static LynVal *g_open_docs = NULL;

static LynVal *mk_diagnostics_notification(const char *uri, const char *text) {
    LynCompileResult *cr = lyn_compile_source(text, uri);
    LynVal *diags = lyn_arr();
    for (size_t i = 0; i < lyn_arr_len(cr->errors); i++) {
        LynVal *e = lyn_arr_get(cr->errors, i);
        int64_t ln = lyn_obj_get_int(e, "line", 1) - 1;
        if (ln < 0) ln = 0;
        LynVal *d = lyn_obj(), *rng = lyn_obj(), *st = lyn_obj(), *en = lyn_obj();
        lyn_obj_set_int(st, "line", ln); lyn_obj_set_int(st, "character", 0);
        lyn_obj_set_int(en, "line", ln); lyn_obj_set_int(en, "character", 80);
        lyn_obj_set(rng, "start", st); lyn_obj_set(rng, "end", en);
        lyn_obj_set(d, "range", rng);
        lyn_obj_set_int(d, "severity", 1);
        lyn_obj_set_str(d, "source", LYN_TOOL);
        lyn_obj_set_str(d, "code", lyn_obj_get_str(e, "code", "LYN"));
        lyn_obj_set_str(d, "message", lyn_obj_get_str(e, "message", "Syntax error"));
        lyn_arr_push(diags, d);
    }
    lyn_compile_free(cr);

    LynVal *notif = lyn_obj();
    lyn_obj_set_str(notif, "jsonrpc", "2.0");
    lyn_obj_set_str(notif, "method", "textDocument/publishDiagnostics");
    LynVal *params = lyn_obj();
    lyn_obj_set_str(params, "uri", uri ? uri : "");
    lyn_obj_set(params, "diagnostics", diags);
    lyn_obj_set(notif, "params", params);
    return notif;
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
            lyn_obj_set_str(g_open_docs, uri, txt);
            if (notification_out) *notification_out = mk_diagnostics_notification(uri, txt);
        }
        return NULL;
    }

    if (strcmp(method, "textDocument/didChange") == 0) {
        LynVal *td = lyn_obj_get(params, "textDocument");
        LynVal *changes = lyn_obj_get(params, "contentChanges");
        if (td && lyn_arr_len(changes) > 0) {
            const char *uri = lyn_obj_get_str(td, "uri", "");
            const char *txt = lyn_obj_get_str(lyn_arr_get(changes, 0), "text", "");
            lyn_obj_set_str(g_open_docs, uri, txt);
            if (notification_out) *notification_out = mk_diagnostics_notification(uri, txt);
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
        lyn_obj_set_str(cnt, "value", "**Lyn C++ (`" LYN_EXT "`)** — C++20 and JSX in one file: pages, server functions and browser code");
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
    fprintf(stdout, "Content-Length: %zu\r\n\r\n%s", strlen(js), js);
    fflush(stdout);
    free(js);
}

int lyn_lsp_run_stdio(void) {
    char line[1024];
    while (fgets(line, sizeof(line), stdin)) {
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
        LynVal *resp = lyn_lsp_handle_message(msg, &notif);
        if (resp) { lsp_send(resp); lyn_free(resp); }
        if (notif) { lsp_send(notif); lyn_free(notif); }
        lyn_free(msg);
    }
    lyn_free(g_open_docs); g_open_docs = NULL;
    return 0;
}
