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
    lyn_obj_set_str(r, "peer", "127.0.0.1");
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
    CHECK(lyn_app_scaffold_new(tmpdir, NULL, NULL, err, sizeof(err)), "Scaffold starter app");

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

    req = mk_req("GET", "/_lyn/studio");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(strstr(resp.body, "data-tab=\"graph\">Components<") != NULL, "Studio has the Components tab");
    CHECK(strstr(resp.body, "window.LynGraph") != NULL && strstr(resp.body, "LynGraph.mount(box, data)") != NULL, "Studio carries the graph view");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/studio/api/graph");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "\"components\"") != NULL && strstr(resp.body, "app.components.Tickets") != NULL, "Studio graph JSON");
    lyn_http_resp_free(&resp); lyn_free(req);

    req = mk_req("GET", "/_lyn/admin");
    lyn_http_resp_init(&resp);
    lyn_http_handle(app, req, &resp);
    CHECK(resp.status == 200 && strstr(resp.body, "Application Admin Console</title>") != NULL, "Admin Console HTML loads");
    lyn_http_resp_free(&resp); lyn_free(req);

    lyn_app_free(app);
    char rm[512]; snprintf(rm, sizeof(rm), "rm -rf \"%s\"", tmpdir);
    (void)system(rm);

    /* 5. The component graph of Studio */
    {
        char gdir[512];
        snprintf(gdir, sizeof(gdir), "%s/lyn-cpp-graph-XXXXXX", tmp && *tmp ? tmp : "/tmp");
        CHECK(mkdtemp(gdir) != NULL, "Create temp graph project");
        static const char *const FILES[][2] = {
            {"ui/components/Card.lyncpp",
             "#include <lyn/lyn.hpp>\n"
             "namespace shop {\n"
             "lyn::Node Badge(int count) { return <span>{count}</span>; }\n"
             "\n"
             "lyn::Node Card(const lyn::Node& children, const std::string& title, int count = 2) {\n"
             "    auto basket = lyn::context(\"basket\", 0);\n"
             "    return <div><h2>{title}</h2>{count > 0 ? <Badge count={count} /> : <i>none</i>}{children}<p>{basket}</p></div>;\n"
             "}\n"
             "\n"
             "lyn::Node AddButton() {\n"
             "    auto basket = lyn::context(\"basket\", 0);\n"
             "    return <button onClick={[&]{ basket++; }}>Add</button>;\n"
             "}\n"
             "}\n"},
            {"ui/pages/Layout.lyncpp", "lyn::Node Layout(const lyn::Node& children) { return <main>{children}</main>; }\n"},
            {"ui/pages/Index.lyncpp",
             "using namespace shop;\n"
             "lyn::Node Index() {\n"
             "    return (\n"
             "        <section>\n"
             "            <Card title=\"Tea\"><AddButton /></Card>\n"
             "        </section>\n"
             "    );\n"
             "}\n"},
            {"ui/pages/Receipt.lyncpp", "// @NoLayout\nlyn::Node Receipt() { return <p>Paid</p>; }\n"},
            {"ui/components/Broken.lyncpp", "lyn::Node Fine() { return <p>ok</p>; }\n\nlyn::Node Broken() { return <div><span>oops</div>; }\n"},
        };
        for (size_t i = 0; i < sizeof(FILES) / sizeof(FILES[0]); i++) {
            char path[700], dir[700];
            snprintf(path, sizeof(path), "%s/%s", gdir, FILES[i][0]);
            snprintf(dir, sizeof(dir), "%s", path);
            *strrchr(dir, '/') = '\0';
            lyn_mkdir_p(dir);
            CHECK(lyn_write_file_atomic(path, FILES[i][1], strlen(FILES[i][1]), 0644), "Write a graph project file");
        }
        LynVal *g = lyn_app_graph(gdir, NULL);
        LynVal *comps = lyn_obj_get(g, "components");
        const LynVal *card = NULL, *add = NULL, *index = NULL, *layout = NULL, *receipt = NULL, *fine = NULL;
        for (size_t i = 0; i < lyn_arr_len(comps); i++) {
            const LynVal *c = lyn_arr_get(comps, i);
            const char *id = lyn_obj_get_str(c, "id", "");
            if (!strcmp(id, "shop.Card")) card = c;
            if (!strcmp(id, "shop.AddButton")) add = c;
            if (!strcmp(id, "Index")) index = c;
            if (!strcmp(id, "Layout")) layout = c;
            if (!strcmp(id, "Receipt")) receipt = c;
            if (!strcmp(id, "Fine")) fine = c;
        }
        CHECK(card && add && index && layout && receipt, "Graph: every component, with its id");
        CHECK(!strcmp(lyn_obj_get_str(lyn_arr_get(comps, 0), "file", ""), "ui/components/Broken.lyncpp"), "Graph: sorted by file, shown from the app's folder");
        CHECK(!strcmp(lyn_obj_get_str(card, "name", ""), "Card") && lyn_obj_get_int(card, "line", 0) == 5 && !strcmp(lyn_obj_get_str(card, "kind", ""), "component"), "Graph: name, line and kind");
        LynVal *props = lyn_obj_get(card, "props");
        CHECK(lyn_arr_len(props) == 3, "Graph: the parameters are the props");
        CHECK(!strcmp(lyn_obj_get_str(lyn_arr_get(props, 1), "name", ""), "title") && !strcmp(lyn_obj_get_str(lyn_arr_get(props, 1), "type", ""), "const std::string&")
              && lyn_obj_get_bool(lyn_arr_get(props, 1), "required", false), "Graph: a prop's type as written, required");
        CHECK(!strcmp(lyn_obj_get_str(lyn_arr_get(props, 2), "default", ""), "2") && !lyn_obj_get_bool(lyn_arr_get(props, 2), "required", true), "Graph: a default makes a prop optional");
        CHECK(!lyn_obj_get_bool(lyn_arr_get(props, 0), "required", true) && lyn_obj_get(lyn_arr_get(props, 0), "default")->type == LYN_NULL, "Graph: children are never missing");
        LynVal *renders = lyn_obj_get(card, "renders");
        CHECK(lyn_arr_len(renders) == 1 && !strcmp(lyn_obj_get_str(lyn_arr_get(renders, 0), "component", ""), "shop.Badge")
              && !strcmp(lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_arr_get(renders, 0), "props"), 0), ""), "count") && lyn_obj_get_int(lyn_arr_get(renders, 0), "line", 0) == 7,
              "Graph: a tag inside {...} is rendered, with its props");
        renders = lyn_obj_get(index, "renders");
        CHECK(lyn_arr_len(renders) == 2 && !strcmp(lyn_obj_get_str(lyn_arr_get(renders, 0), "component", ""), "shop.Card") && !strcmp(lyn_obj_get_str(lyn_arr_get(renders, 1), "component", ""), "shop.AddButton"),
              "Graph: tags found through using namespace, nested ones too");
        LynVal *cp = lyn_obj_get(lyn_arr_get(renders, 0), "props");
        CHECK(lyn_arr_len(cp) == 2 && !strcmp(lyn_as_str(lyn_arr_get(cp, 1), ""), "children"), "Graph: content is the children prop");
        CHECK(!strcmp(lyn_obj_get_str(index, "kind", ""), "page") && !strcmp(lyn_obj_get_str(index, "route", ""), "/")
              && !strcmp(lyn_as_str(lyn_arr_get(lyn_obj_get(index, "layouts"), 0), ""), "Layout"), "Graph: a page with its route and its layout");
        CHECK(!strcmp(lyn_obj_get_str(layout, "kind", ""), "layout") && lyn_arr_len(lyn_obj_get(layout, "layouts")) == 0, "Graph: the layout");
        CHECK(!strcmp(lyn_obj_get_str(receipt, "route", ""), "/receipt") && lyn_arr_len(lyn_obj_get(receipt, "layouts")) == 0, "Graph: @NoLayout has no layout");
        const LynVal *cu = lyn_arr_get(lyn_obj_get(card, "contexts"), 0), *au = lyn_arr_get(lyn_obj_get(add, "contexts"), 0);
        CHECK(cu && !strcmp(lyn_obj_get_str(cu, "id", ""), "client:basket") && !strcmp(lyn_obj_get_str(cu, "access", ""), "read") && !strcmp(lyn_obj_get_str(cu, "variable", ""), "basket"), "Graph: a component that reads a context");
        CHECK(au && !strcmp(lyn_obj_get_str(au, "access", ""), "write"), "Graph: a handler that changes it writes it");
        LynVal *ctxs = lyn_obj_get(g, "contexts");
        const LynVal *basket = lyn_arr_get(ctxs, 0);
        CHECK(lyn_arr_len(ctxs) == 1 && !strcmp(lyn_obj_get_str(basket, "key", ""), "basket") && !strcmp(lyn_obj_get_str(basket, "kind", ""), "client") && !strcmp(lyn_obj_get_str(basket, "default", ""), "0"), "Graph: the context with its first value");
        CHECK(lyn_arr_len(lyn_obj_get(basket, "readers")) == 2 && lyn_arr_len(lyn_obj_get(basket, "writers")) == 1 && !strcmp(lyn_as_str(lyn_arr_get(lyn_obj_get(basket, "writers"), 0), ""), "shop.AddButton"), "Graph: who reads and who writes it");
        LynVal *problems = lyn_obj_get(g, "problems");
        CHECK(lyn_arr_len(problems) == 1 && !strcmp(lyn_obj_get_str(lyn_arr_get(problems, 0), "file", ""), "ui/components/Broken.lyncpp") && lyn_obj_get_int(lyn_arr_get(problems, 0), "line", 0) == 3, "Graph: a broken file is a problem");
        CHECK(fine != NULL, "Graph: and what could be read of it is still drawn");
        lyn_free(g);
        char rmg[700]; snprintf(rmg, sizeof(rmg), "rm -rf \"%s\"", gdir);
        (void)system(rmg);
    }

    /* 6. LSP 3.17 protocol handshake + diagnostics + symbols + completion */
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
