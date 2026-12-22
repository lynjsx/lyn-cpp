/* The component graph of Lyn Studio: every component with its props, the component tags it renders (and the props
 * it gives them), the pages and the layout, and who reads or changes each lyn::context. It is read with the compiler
 * itself: its declarations and parameters, its markup, its name lookup (find_decl) and what the component compiler
 * found out about the contexts (a change in a handler is a write). The view is runtime/ui/studio-graph.js, the
 * same file in every Lyn port. */
#include "lynpp_module.hpp"
#include "lyn_core.h"
#include "lyn_project.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace lynpp {
namespace {

struct Use { std::string component, tag; std::vector<std::string> props; int line = 0; };
struct Comp {
    std::string id, name, file;
    int         line = 0;
    bool        no_layout = false;
    std::vector<Param> props;
    std::vector<Use>   renders;
    std::vector<CtxUse> ctx;
};
struct Problem { std::string file; int line = 0; std::string message; };

std::string shown(const std::string &root, const std::string &path) {
    if (!root.empty() && path.compare(0, root.size(), root) == 0 && path.size() > root.size() && path[root.size()] == '/') return path.substr(root.size() + 1);
    return path;
}

/* Every tag in the body of a component, nested ones in {...}, in attributes and in lambdas included */
std::vector<Nd *> tags_of(Module &m, const Decl &d) {
    Src &src = m.src;
    const std::string &t = src.text;
    size_t from = d.body + 1, end = d.e > 0 ? d.e - 1 : d.e;
    for (size_t i = from; i < end;) {
        size_t j = skip(t, i, end);
        if (j != i) { i = j; continue; }
        if (t[i] == '<' && starts_markup(t, i, end, from)) {
            size_t after = end;
            if (parse_markup(src, i, end, &after) && after > i) { i = after; continue; }
        }
        i++;
    }
    std::vector<Nd *> out;
    for (auto it = src.markup.lower_bound(from); it != src.markup.end() && it->first < end; ++it)
        if (it->second.first && it->second.first->k == N_JSX) out.push_back(it->second.first);
    return out;
}

bool comp_tag(const std::string &n) {
    size_t c = n.rfind("::");
    char f = c == std::string::npos ? n[0] : n[c + 2];
    return isupper(static_cast<unsigned char>(f)) != 0;
}

Comp read_component(Module &m, Decl &d, const std::string &root) {
    Comp c;
    c.id = d.qname;
    c.name = d.name;
    c.file = shown(root, m.src.path);
    c.line = m.src.line(d.name_at);
    c.no_layout = lyn_obj_has(d.anns, "NoLayout");
    for (const Param &p : d.proto.params) if (!p.name.empty()) c.props.push_back(p);
    for (Nd *n : tags_of(m, d)) {
        if (n->str.empty() || !comp_tag(n->str)) continue;
        Use u;
        Decl *to = find_decl(m, n->str, d.ns, n->s, D_COMP, false);
        u.component = to ? to->qname : "";
        u.tag = n->str;
        for (Nd *a : n->attr) if (std::find(u.props.begin(), u.props.end(), a->str) == u.props.end()) u.props.push_back(a->str);
        if (!n->v.empty() && std::find(u.props.begin(), u.props.end(), "children") == u.props.end()) u.props.push_back("children");
        u.line = m.src.line(n->s);
        c.renders.push_back(u);
    }
    c.ctx = d.ctx;
    return c;
}

LynVal *strings(const std::vector<std::string> &list) {
    LynVal *a = lyn_arr();
    for (const std::string &s : list) lyn_arr_push(a, lyn_str(s.c_str()));
    return a;
}

} // namespace
} // namespace lynpp

extern "C" LynVal *lyn_app_graph(const char *root, const LynVal *config) {
    using namespace lynpp;
    std::string top = root ? root : ".";
    while (top.size() > 1 && top.back() == '/') top.pop_back();
    LynVal *files = lyn_arr(), *helpers = lyn_arr();
    auto where = std::make_unique<LynPaths>();
    lyn_paths_resolve(top.c_str(), config, where.get(), false);
    lyn_project_sources(where.get(), files);
    lyn_c_helper_files(where.get(), helpers);
    size_t n = lyn_arr_len(files), nh = lyn_arr_len(helpers);
    std::vector<const char *> paths(n + 1), hp(nh + 1);
    for (size_t i = 0; i < n; i++) paths[i] = lyn_as_str(lyn_arr_get(files, i), "");
    for (size_t i = 0; i < nh; i++) hp[i] = lyn_as_str(lyn_arr_get(helpers, i), "");

    std::vector<Comp> comps;
    std::vector<Problem> problems;
    LynCompileResult **res = compile_all(top.c_str(), paths.data(), nullptr, n, hp.data(), nh, false, [&](Project &pr) {
        for (Module &m : pr.m) {
            /* a file that can't be read: what was read before the error is still drawn */
            for (size_t k = 0; k < lyn_arr_len(m.src.errors); k++) {
                const LynVal *e = lyn_arr_get(m.src.errors, k);
                const char *code = lyn_obj_get_str(e, "code", "");
                if (strcmp(code, "SYNTAX") != 0 && strcmp(code, "FILE") != 0) continue;
                problems.push_back({shown(top, m.src.path), static_cast<int>(lyn_obj_get_int(e, "line", 0)), lyn_obj_get_str(e, "message", "")});
                break;
            }
            for (Decl &d : m.d) if (d.kind == D_COMP) comps.push_back(read_component(m, d, top));
        }
    });

    LynVal *routes = lyn_arr();
    char *layout = nullptr, *notfound = nullptr;
    lyn_app_pages(where.get(), res, paths.data(), n, routes, &layout, &notfound);
    std::map<std::string, std::string> page;
    for (size_t i = 0; i < lyn_arr_len(routes); i++) {
        const LynVal *r = lyn_arr_get(routes, i);
        page.emplace(lyn_obj_get_str(r, "component", ""), lyn_obj_get_str(r, "path", "/"));
    }
    std::string lay = layout ? layout : "", nf = notfound ? notfound : "";
    free(layout);
    free(notfound);
    lyn_free(routes);
    for (size_t i = 0; i < n; i++) lyn_compile_free(res[i]);
    free(res);
    lyn_free(files);
    lyn_free(helpers);

    std::stable_sort(comps.begin(), comps.end(), [](const Comp &a, const Comp &b) { return a.file != b.file ? a.file < b.file : a.line < b.line; });
    struct Ctx { std::string key, first; bool has_first = false; std::vector<std::string> readers, writers; };
    std::map<std::string, Ctx> contexts;
    auto add = [](std::vector<std::string> &list, const std::string &who) { if (std::find(list.begin(), list.end(), who) == list.end()) list.push_back(who); };

    LynVal *out = lyn_obj(), *list = lyn_arr();
    for (const Comp &c : comps) {
        bool is_page = page.count(c.id) || c.id == nf, is_layout = !lay.empty() && c.id == lay;
        LynVal *o = lyn_obj();
        lyn_obj_set_str(o, "id", c.id.c_str());
        lyn_obj_set_str(o, "name", c.name.c_str());
        lyn_obj_set_str(o, "file", c.file.c_str());
        lyn_obj_set_int(o, "line", c.line);
        lyn_obj_set_str(o, "kind", is_layout ? "layout" : is_page ? "page" : "component");
        if (!is_layout && page.count(c.id)) lyn_obj_set_str(o, "route", page[c.id].c_str());
        else lyn_obj_set(o, "route", lyn_null());
        std::vector<std::string> around;
        if (is_page && !is_layout && !lay.empty() && !c.no_layout) around.push_back(lay);
        lyn_obj_set(o, "layouts", strings(around));

        LynVal *props = lyn_arr();
        for (const Param &p : c.props) {
            std::string base = type_base(p.type);
            LynVal *x = lyn_obj();
            lyn_obj_set_str(x, "name", p.name.c_str());
            lyn_obj_set_str(x, "type", p.type.c_str());
            /* const lyn::Props& takes every value, and the children are there even when the tag has none */
            lyn_obj_set_bool(x, "required", p.def.empty() && base != "Props" && base != "Node");
            if (p.def.empty()) lyn_obj_set(x, "default", lyn_null());
            else lyn_obj_set_str(x, "default", p.def.c_str());
            lyn_arr_push(props, x);
        }
        lyn_obj_set(o, "props", props);

        LynVal *renders = lyn_arr();
        for (const Use &u : c.renders) {
            LynVal *x = lyn_obj();
            if (u.component.empty()) lyn_obj_set(x, "component", lyn_null());
            else lyn_obj_set_str(x, "component", u.component.c_str());
            lyn_obj_set_str(x, "tag", u.tag.c_str());
            lyn_obj_set(x, "props", strings(u.props));
            lyn_obj_set_int(x, "line", u.line);
            lyn_arr_push(renders, x);
        }
        lyn_obj_set(o, "renders", renders);

        LynVal *uses = lyn_arr();
        std::map<std::string, size_t> seen;
        for (const CtxUse &u : c.ctx) {
            std::string id = "client:" + u.key;
            Ctx &x = contexts[id];
            x.key = u.key;
            if (!x.has_first && !u.first.empty()) { x.first = u.first; x.has_first = true; }
            add(x.readers, c.id);
            if (u.writes) add(x.writers, c.id);
            auto at = seen.find(id);
            if (at != seen.end()) { /* the same context twice in one component */
                if (u.writes) lyn_obj_set_str(lyn_arr_get(uses, at->second), "access", "write");
                continue;
            }
            seen[id] = lyn_arr_len(uses);
            LynVal *y = lyn_obj();
            lyn_obj_set_str(y, "id", id.c_str());
            lyn_obj_set_str(y, "key", u.key.c_str());
            lyn_obj_set_str(y, "kind", "client");
            lyn_obj_set_str(y, "access", u.writes ? "write" : "read");
            lyn_obj_set_str(y, "variable", u.var.c_str());
            lyn_arr_push(uses, y);
        }
        lyn_obj_set(o, "contexts", uses);
        lyn_arr_push(list, o);
    }
    lyn_obj_set(out, "components", list);

    LynVal *cs = lyn_arr();
    for (const auto &kv : contexts) {
        LynVal *x = lyn_obj();
        lyn_obj_set_str(x, "id", kv.first.c_str());
        lyn_obj_set_str(x, "key", kv.second.key.c_str());
        lyn_obj_set_str(x, "kind", "client");
        if (kv.second.has_first) lyn_obj_set_str(x, "default", kv.second.first.c_str());
        else lyn_obj_set(x, "default", lyn_null());
        lyn_obj_set(x, "readers", strings(kv.second.readers));
        lyn_obj_set(x, "writers", strings(kv.second.writers));
        lyn_arr_push(cs, x);
    }
    lyn_obj_set(out, "contexts", cs);

    LynVal *ps = lyn_arr();
    for (const Problem &p : problems) {
        LynVal *x = lyn_obj();
        lyn_obj_set_str(x, "file", p.file.c_str());
        lyn_obj_set_int(x, "line", p.line);
        lyn_obj_set_str(x, "message", p.message.c_str());
        lyn_arr_push(ps, x);
    }
    lyn_obj_set(out, "problems", ps);
    return out;
}
