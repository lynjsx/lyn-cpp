#pragma once
/* What the compiler knows about the .lyncpp files of an app while it works. lynpp_compiler.cpp reads the files, the
 * annotations and the names; lynpp_component.cpp turns the body of one component into C++ and browser code. */

#include "lynpp_parse.hpp"
#include "lyn_compiler.h"

#include <functional>
#include <set>

namespace lynpp {

struct Param { std::string type, name, def; };
struct CtxUse { std::string key, var, first; bool writes = false; };   /* a lyn::context of a component: first as written */
struct Proto { std::string name, ret; std::vector<Param> params; bool is_static = false; };

enum DeclKind { D_RAW, D_FN, D_COMP };
struct Decl {
    DeclKind    kind = D_RAW;
    size_t      s = 0, e = 0;             /* the whole text */
    size_t      name_at = 0, body = 0;    /* body: position of { */
    std::string name, ns;                 /* ns: shop::cart */
    std::string qname, sym, wire;         /* shop.cart.add, shop__cart__add, what the browser calls it */
    bool        hidden = false;           /* static or in a namespace without a name: only for its own file */
    bool        called = false;           /* functions: browser code calls it */
    bool        guarded = false;          /* says who may call it */
    bool        reactive = false;         /* components: has state or handlers */
    Proto       proto;
    LynVal     *anns = nullptr;
    std::set<std::string> callers;        /* functions: the components that call it from the browser */
    std::string doc;                      /* the first line of the comment above it */
    std::vector<CtxUse> ctx;              /* components: the contexts they read, and write in a handler */
};

struct Using { size_t at, end; std::string name, alias; bool space; };   /* using namespace a::b; using a::b; namespace x = a::b; */

struct Project;
struct Module {
    Src                src;
    std::vector<Decl>  d;
    std::vector<Using> uses;
    std::set<std::string> spaces;         /* every namespace of the file */
    std::set<std::string> own_types;      /* every struct, class, enum and using of the file */
    size_t             after_includes = 0;
    Project           *pr = nullptr;
    int                index = 0;
};

struct Project {
    std::deque<Module>    m;
    std::set<std::string> header_names;   /* functions that a header of the app declares */
    bool                  alone = false;  /* one file without its app: what other files have isn't known */
};

struct CompOut {
    std::string cpp, js;                  /* js: "" for a component without interactive parts */
    bool blocks = false, context = false, server = false, live = false;
    int  kinds = 0;                       /* how many types the browser code asks for */
    std::vector<CtxUse> contexts;
};

bool compile_component(Module &m, Decl &d, CompOut &out);
/* C++ text outside of components, with the markup in it as C++ */
std::string plain_text(Module &m, size_t s, size_t e, const std::string &ns);

/* The component or function that a name means at a place of a file; nullptr: none. With `say` an error is reported. */
Decl *find_decl(Module &m, const std::string &name, const std::string &ns, size_t pos, DeclKind kind, bool say);
/* The .lyncpp files of an app, as lyn_compile_files; look sees what was read before it is let go (Studio's graph) */
LynCompileResult **compile_all(const char *root, const char *const *paths, const char *const *sources, size_t n, const char *const *helpers, size_t nh, bool alone,
                               const std::function<void(Project &)> &look);
std::string type_base(const std::string &type);   /* without const, & and std:: */
char        type_kind(const std::string &type);   /* i l u U b d s c j, n a Node, or 0: not known here */

} // namespace lynpp
