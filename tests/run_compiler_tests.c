#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "lyn_val.h"
#include "lyn_core.h"
#include "lyn_compiler.h"
#include "lyn_project.h"
#include "lyn_http.h"
#include "lyn_lsp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_pass = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); exit(1); } \
    g_pass++; \
} while (0)

static LynVal *mk_req(const char *method, const char *path) {
    LynVal *r = lyn_obj();
    lyn_obj_set_str(r, "method", method);
    lyn_obj_set_str(r, "path", path);
    lyn_obj_set_str(r, "ip", "127.0.0.1");
    LynVal *hdrs = lyn_obj();
    lyn_obj_set_str(hdrs, "Host", "127.0.0.1:8080");
    lyn_obj_set(r, "headers", hdrs);
    lyn_obj_set(r, "query", lyn_obj());
    lyn_obj_set(r, "cookies", lyn_obj());
    lyn_obj_set(r, "params", lyn_obj());
    return r;
}

int main(void) {
    printf("=== lyn-cpp Compiler, Native Bundle, HTTP, Studio, Admin & LSP Tests ===\n");

    /* 1. Static component -> 0 bytes of JS */
    const char *static_src =
        "// @Route(\"/about\")\n"
        "lyn::Node About() {\n"
        "    lyn::Page::title(\"About Tea Shop\");\n"
        "    const std::string msg = \"Zero JavaScript shipped\";\n"
        "    return (<section class=\"about\"><h1>{msg}</h1></section>);\n"
        "}\n";
    LynCompileResult *cr = lyn_compile_source(static_src, "about.lyncpp");
    CHECK(cr->ok, "Static .lyncpp compiles cleanly");
    CHECK(cr->js_src[0] == '\0', "Static component emits 0 bytes of JS");
    CHECK(strstr(cr->c_src, "__lyn_comp_About") != NULL, "Emits component in C++");
    lyn_compile_free(cr);

    /* 2. Reactive component -> emits __lyn.register with state/texts/blocks/events */
    const char *react_src =
        "// @Route(\"/counter\")\n"
        "lyn::Node Counter() {\n"
        "    auto count = lyn::state(3);\n"
        "    return (\n"
        "        <div class=\"box\">\n"
        "            <span>{count}</span>\n"
        "            {count > 0 ? <p>Positive</p> : <p>Zero</p>}\n"
        "            <button type=\"button\" onClick={[&]{ count = count + 1; }}>Inc</button>\n"
        "        </div>\n"
        "    );\n"
        "}\n";
    cr = lyn_compile_source(react_src, "counter.lyncpp");
    CHECK(cr->ok, "Reactive .lyncpp compiles cleanly");
    CHECK(strstr(cr->js_src, "__lyn.register(\"Counter\"") != NULL, "Emits __lyn.register");
    CHECK(strstr(cr->js_src, "s.count") != NULL, "Rewrites state variable to s.count");
    CHECK(strstr(cr->js_src, "__pe.h(\"p\"") != NULL, "Compiles block JSX to __pe.h");
    lyn_compile_free(cr);

    /* 3. Static JSX validation & H-02 javascript: URL check */
    cr = lyn_compile_source("lyn::Node Bad() { return (<div><span>oops</div>); }\n", "bad.lyncpp");
    CHECK(!cr->ok && lyn_arr_len(cr->errors) > 0, "Mismatched JSX tag caught");
    lyn_compile_free(cr);

    cr = lyn_compile_source("lyn::Node Xss() { return (<a href=\"javascript:alert(1)\">bad</a>); }\n", "xss.lyncpp");
    CHECK(!cr->ok && lyn_arr_len(cr->errors) > 0, "Unsafe javascript: href caught statically");
    lyn_compile_free(cr);

    /* 4. Full scaffold -> native cc compile -> dlopen -> HTTP SSR + Studio + Admin + Assets */
    const char *tmp = getenv("TMPDIR");
    char tmpdir[512];
    snprintf(tmpdir, sizeof(tmpdir), "%s/lyn-cpp-test-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(tmpdir) != NULL, "Create temp project dir");
    char err[256] = "";
    CHECK(lyn_app_scaffold_new(tmpdir, err, sizeof(err)), "Scaffold starter app");

    LynVal *errors = NULL;
    LynApp *app = lyn_app_load(tmpdir, &errors);
    if (!app) {
        for (size_t i = 0; i < lyn_arr_len(errors); i++) {
            fprintf(stderr, "LOAD ERR: %s\n", lyn_obj_get_str(lyn_arr_get(errors, i), "message", ""));
        }
    }
    CHECK(app != NULL, "Compile & dlopen starter app");
    lyn_free(errors);

    LynVal *req = mk_req("GET", "/");
    LynHttpResponse resp; lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200, "GET / returns 200");
    CHECK(resp.body && strstr(resp.body, "<h1>It works</h1>") != NULL, "SSR HTML contains heading");
    CHECK(strstr(resp.body, "data-pe-comp=\"app.components.Tickets\"") != NULL, "Reactive island marker present");
    CHECK(strstr(resp.body, "/_lyn/assets/lyn.js") != NULL, "lyn.js runtime tag emitted");
    CHECK(strcmp(lyn_obj_get_str(resp.headers, "X-Frame-Options", ""), "DENY") == 0, "H-01 X-Frame-Options header");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/assets/lyn.js");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && resp.body_len > 10000, "Embedded lyn.js served");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/studio");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "Lyn Studio") != NULL, "Studio HTML loads");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/studio/api/overview");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "\".lyncpp\"") != NULL, "Studio overview JSON");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/admin");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "Lyn Admin Console") != NULL, "Admin Console HTML loads");
    lyn_http_resp_free(&resp); lyn_free(req);

    lyn_app_free(app);
    char rm[512]; snprintf(rm, sizeof(rm), "rm -rf \"%s\"", tmpdir);
    (void)system(rm);

    /* 5. LSP 3.17 protocol handshake + diagnostics + symbols + completion */
    LynVal *init_msg = lyn_obj();
    lyn_obj_set_str(init_msg, "jsonrpc", "2.0"); lyn_obj_set_int(init_msg, "id", 1); lyn_obj_set_str(init_msg, "method", "initialize");
    LynVal *notif = NULL;
    LynVal *init_res = lyn_lsp_handle_message(init_msg, &notif);
    CHECK(init_res && strstr(lyn_obj_get_str(lyn_obj_get(lyn_obj_get(init_res, "result"), "serverInfo"), "name", ""), "lyn-cpp-lsp") != NULL, "LSP initialize");
    lyn_free(init_msg); lyn_free(init_res); lyn_free(notif);

    LynVal *open_msg = lyn_obj(), *op = lyn_obj(), *td = lyn_obj();
    lyn_obj_set_str(open_msg, "jsonrpc", "2.0"); lyn_obj_set_str(open_msg, "method", "textDocument/didOpen");
    lyn_obj_set_str(td, "uri", "file:///tmp/test.lyncpp"); lyn_obj_set_str(td, "text", static_src);
    lyn_obj_set(op, "textDocument", td); lyn_obj_set(open_msg, "params", op);
    LynVal *open_res = lyn_lsp_handle_message(open_msg, &notif);
    CHECK(notif && lyn_arr_len(lyn_obj_get(lyn_obj_get(notif, "params"), "diagnostics")) == 0, "LSP clean diagnostics on valid .lyncpp");
    lyn_free(open_msg); lyn_free(open_res); lyn_free(notif);

    LynVal *sym_msg = lyn_obj(), *sp = lyn_obj(), *std = lyn_obj();
    lyn_obj_set_str(sym_msg, "jsonrpc", "2.0"); lyn_obj_set_int(sym_msg, "id", 2); lyn_obj_set_str(sym_msg, "method", "textDocument/documentSymbol");
    lyn_obj_set_str(std, "uri", "file:///tmp/test.lyncpp"); lyn_obj_set(sp, "textDocument", std); lyn_obj_set(sym_msg, "params", sp);
    LynVal *sym_res = lyn_lsp_handle_message(sym_msg, &notif);
    CHECK(sym_res && lyn_arr_len(lyn_obj_get(sym_res, "result")) == 1, "LSP documentSymbol finds About");
    lyn_free(sym_msg); lyn_free(sym_res); lyn_free(notif);

    LynVal *odd_msg = lyn_obj();
    lyn_obj_set_int(odd_msg, "id", 3); lyn_obj_set_str(odd_msg, "method", "textDocument/unheardOf");
    LynVal *odd_res = lyn_lsp_handle_message(odd_msg, &notif);
    CHECK(lyn_obj_get_int(lyn_obj_get(odd_res, "error"), "code", 0) == -32601, "LSP answers a request it doesn't know");
    lyn_obj_set_str(odd_msg, "method", "textDocument/completion"); lyn_free(odd_res);
    odd_res = lyn_lsp_handle_message(odd_msg, &notif);
    char *offered = lyn_json_stringify(odd_res);
    CHECK(strstr(offered, "@Auth") && !strstr(offered, "@Server"), "LSP offers no annotation that is a mistake");
    free(offered); lyn_free(odd_msg); lyn_free(odd_res);

    /* clang and g++ say it in other words; the app's author reads the same */
    static const char *const SAID[][2] = {
        {"a.lyncpp:4:19: error: no member named 'stat' in namespace 'lyn'", "There is no lyn::stat"},
        {"a.lyncpp:4:19: error: 'stat' is not a member of 'lyn'", "There is no lyn::stat"},
        {"a.lyncpp:4:19: error: no member named 'state' in namespace 'lyn'; did you mean 'lyn::rt::state'?", "lyn::state(...) stands alone"},
        {"a.lyncpp:4:19: error: 'state' is not a member of 'lyn'; did you mean 'lyn::rt::state'?", "lyn::state(...) stands alone"},
    };
    for (size_t i = 0; i < sizeof(SAID) / sizeof(SAID[0]); i++) {
        LynVal *errs = lyn_arr();
        bool read = lyn_cc_errors(SAID[i][0], errs);
        const char *msg = lyn_obj_get_str(lyn_arr_get(errs, 0), "message", "");
        CHECK(read && strncmp(msg, SAID[i][1], strlen(SAID[i][1])) == 0, "What the C++ compiler says, in plain words");
        lyn_free(errs);
    }

    printf("PASS: %d/%d compiler, native bundle, HTTP & LSP checks passed!\n", g_pass, g_pass);
    return 0;
}
