/* One component of a .lyncpp file -> a function in C++ and its browser code.
 *
 * On the server the body runs as it was written, with markup turned into drawing. What follows the state of the
 * component is worked out again in the browser, by a function D that repeats those lines after every change:
 *   - A variable that gets its value from state, or under a condition on state, is "derived": D makes it, too.
 *   - A condition that reads no state is decided on the server. The browser gets the answer ($c1), not the parts.
 *   - A condition on state can go both ways later. The way that doesn't count now runs, too, as far as it stands on
 *     its own, so that the browser has what it needs for it ("captures"); it draws nothing.
 * Captures are collected while the page is drawn, and only for what is drawn or can be: what a hidden branch reads
 * never reaches the page. Of objects and lists only the fields that browser code reads are sent.
 * Types: the C++ compiler knows them, not this file. Where the browser needs one (7 / 2 is 3), the expression goes
 * through lyn::rt::t<>(), which writes the kind of its type into the table $t when the app is loaded. */
#include "lynpp_module.hpp"
#include "lyn_html.h"
#include "lyn_ops.h"

#include <cstdlib>
#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstring>
#include <functional>

namespace lynpp {

enum { F_STATE = 1, F_EVENT = 2, F_MARK = 4, F_COMP = 8, F_HTML = 16, F_DERIVED = 32, F_AWAIT = 64, F_BROWSER = 128, F_NOTE = 256 };
enum Mode { M_NONE, M_STD, M_METHOD, M_FN, M_SERVER, M_LOCAL, M_PATH, M_OPAQUE, M_CHILDREN, M_ROOT, M_NOW, M_PERM };
enum VKind { V_SERVER, V_STATE, V_DERIVED, V_FN, V_CHILDREN, V_PROPS, V_LOCAL };

struct Stmt;
struct Var {
    std::string name, js, type;
    VKind       kind = V_SERVER;
    size_t      pos = 0;
    int         depth = 0;        /* conditions on state around its declaration */
    int         level = 0;        /* V_LOCAL: which lambda */
    bool        node = false, multi = false, ctx = false, live = false, konst = false, byref = false;
    char        kindc = 0;        /* what is known of its type */
    std::string key;              /* name of a context */
    std::string first;            /* ... its first value as written */
    bool        changed = false;  /* state that a handler changes */
    bool        bad = false;      /* browser code can't have its value */
    size_t      bad_at = 0;
    std::string bad_why;
    Nd         *from = nullptr;   /* V_LOCAL: where its value comes from, and the way to it */
    std::string seg;
    Nd         *lam = nullptr;    /* V_LOCAL: the lambda it is a parameter of */
    Nd         *list = nullptr;   /* ... and the list that this lambda goes over */
    std::string idx;              /* name of the place in that list, in browser code */
    std::string alias;            /* V_LOCAL that is a reference: the place in JavaScript */
    Nd         *fn = nullptr;     /* V_FN: its lambda. V_LOCAL: the same */
    bool        reads = false;    /* V_FN: reads state */
    bool        async_ = false, busy = false;
    int         fnfl = 0;
    bool        done = false;
};
struct Scope { Var *v; Scope *up; };

enum StKind { ST_RAW, ST_DECL, ST_HOOK, ST_MUT, ST_IF, ST_BLOCK, ST_RETURN, ST_PAGE };
struct Stmt {
    StKind      k = ST_RAW;
    size_t      s = 0, e = 0;     /* whole text */
    size_t      xs = 0, xe = 0;   /* the expression */
    bool        has_x = false, loop = false, konst_if = false;
    std::vector<Var *> vars;      /* declared, or changed */
    std::vector<size_t> inits;    /* ST_DECL: from, to of each first value (0, 0: none) */
    std::string type, op;         /* op: state, context, live; title, head, redirect */
    bool        bind = false;
    Scope      *sc = nullptr;     /* names before it */
    Stmt       *a = nullptr, *b = nullptr, *init = nullptr;
    std::vector<Stmt *> v;
    Nd         *ast = nullptr;
    int         depth = 0, nret = 0;
    std::vector<size_t> args;     /* ST_HOOK: from, to */
};

struct Cant { size_t at; std::string code, msg; };   /* browser code for this isn't possible */

struct Reg { std::string texts, attrs, events, blocks; bool server = false, nav = false, is_live = false; std::map<std::string, std::string> ctx; };

/* ================= What the browser has of C++ ================= */

struct Known { const char *name; int min, max; };
static const Known FUNCS[] = { /* std:: and lyn:: */
    {"to_string", 1, 1}, {"stoi", 1, 1}, {"stol", 1, 1}, {"stoll", 1, 1}, {"stod", 1, 1}, {"stof", 1, 1}, {"min", 1, 3}, {"max", 1, 3}, {"clamp", 3, 3}, {"abs", 1, 1}, {"fabs", 1, 1},
    {"round", 1, 1}, {"lround", 1, 1}, {"llround", 1, 1}, {"floor", 1, 1}, {"ceil", 1, 1}, {"trunc", 1, 1}, {"sqrt", 1, 1}, {"pow", 2, 2}, {"fmod", 2, 2}, {"log", 1, 1}, {"log10", 1, 1}, {"log2", 1, 1},
    {"exp", 1, 1}, {"sin", 1, 1}, {"cos", 1, 1}, {"tan", 1, 1}, {"atan2", 2, 2}, {"hypot", 2, 2}, {"move", 1, 1}, {"forward", 1, 1}, {"as_const", 1, 1}, {"make_pair", 2, 2}, {"make_optional", 1, 1},
    {"size", 1, 1}, {"ssize", 1, 1}, {"empty", 1, 1}, {"begin", 1, 1}, {"end", 1, 1}, {"find", 2, 3}, {"find_if", 2, 3}, {"find_if_not", 2, 3}, {"count", 2, 3}, {"count_if", 2, 3}, {"any_of", 2, 3}, {"all_of", 2, 3},
    {"none_of", 2, 3}, {"accumulate", 3, 4}, {"sort", 1, 3}, {"stable_sort", 1, 3}, {"reverse", 1, 2}, {"max_element", 1, 3}, {"min_element", 1, 3}, {"remove_if", 2, 3}, {"remove", 3, 3}, {"unique", 1, 2},
    {"erase_if", 2, 2}, {"erase", 2, 2}, {"for_each", 2, 3}, {"distance", 2, 2}, {"next", 1, 2}, {"prev", 1, 2}, {"iota", 2, 3}, {"fill", 2, 3}, {"toupper", 1, 1}, {"tolower", 1, 1}, {"isdigit", 1, 1}, {"isalpha", 1, 1},
    {"isalnum", 1, 1}, {"isspace", 1, 1}, {"isupper", 1, 1}, {"islower", 1, 1}, {"ispunct", 1, 1}, {"format", 1, 30}, {"swap", 2, 2}, {"exchange", 2, 2}, {"string", 0, 2}, {"contains", 2, 3}, {"equal", 3, 3},
    {"upper", 1, 1}, {"lower", 1, 1}, {"trim", 1, 1}, {"split", 2, 2}, {"join", 1, 2}, {"slice", 2, 3}, {"replace", 3, 3}, {"sumValues", 1, 1}, {"map", 2, 2}, {"filter", 2, 2}, {"sorted", 1, 2}, {"reversed", 1, 1}, {"sum", 1, 2},
    {"range", 1, 2}, {"toInt", 1, 2}, {"toDouble", 1, 2}, {"initials", 1, 1}, {"Fmt::money", 1, 2}, {"Fmt::moneyCents", 1, 2}, {"Fmt::fixed", 1, 2}, {"Fmt::count", 1, 1}, {"Json::object", 0, 1}, {"Json::array", 0, 1}, {"Json::parse", 1, 1}, {"Json", 0, 1},
    {"toJson", 1, 1}, {"urlEncode", 1, 1}, {nullptr, 0, 0}};
static const Known BROWSER[] = { /* lyn:: in handlers */
    {"navigate", 1, 1}, {"reload", 0, 0}, {"confirm", 1, 1}, {"alert", 1, 1}, {"prompt", 1, 2}, {"later", 2, 2}, {"every", 2, 2}, {"stop", 1, 1}, {"store", 2, 2}, {"stored", 1, 2}, {"copyText", 1, 1}, {"focus", 1, 1},
    {"print", 0, 0}, {"upload", 2, 3}, {"setStyle", 2, 3}, {"setAttribute", 3, 3}, {"removeAttribute", 2, 2}, {"js", 1, 1}, {"Page::title", 1, 1}, {"Page::redirect", 1, 1}, {"Date::now", 0, 0}, {"Date::nowMs", 0, 0}, {"Date::today", 0, 0}, {"debug", 1, 1}, {nullptr, 0, 0}};
static const Known METHODS[] = { /* they give a value */
    {"size", 0, 0}, {"length", 0, 0}, {"empty", 0, 0}, {"find", 1, 2}, {"rfind", 1, 2}, {"substr", 0, 2}, {"starts_with", 1, 1}, {"ends_with", 1, 1}, {"contains", 1, 1}, {"front", 0, 0}, {"back", 0, 0}, {"at", 1, 1},
    {"count", 1, 1}, {"c_str", 0, 0}, {"data", 0, 0}, {"begin", 0, 0}, {"end", 0, 0}, {"cbegin", 0, 0}, {"cend", 0, 0}, {"has_value", 0, 0}, {"value", 0, 0}, {"value_or", 1, 1}, {"what", 0, 0}, {"status", 0, 0}, {"compare", 1, 1},
    {"has", 1, 1}, {"get", 0, 1}, {"str", 1, 2}, {"integer", 1, 2}, {"num", 1, 2}, {"flag", 1, 2}, {"keys", 0, 0}, {"values", 0, 0}, {"entries", 0, 0}, {"asStr", 0, 1}, {"asInt", 0, 1}, {"asDouble", 0, 1}, {"asBool", 0, 1},
    {"isNull", 0, 0}, {"isArray", 0, 0}, {"isObject", 0, 0}, {"isString", 0, 0}, {"isNumber", 0, 0}, {"isBool", 0, 0}, {"isInt", 0, 0}, {"isDouble", 0, 0}, {"stringify", 0, 0}, {"arr", 0, 0}, {"map", 1, 1}, {"filter", 1, 1}, {"findIndex", 1, 1}, {"some", 1, 1},
    {"every", 1, 1}, {"reduce", 2, 2}, {"sorted", 0, 1}, {"reversed", 0, 0}, {"slice", 1, 2}, {"join", 0, 1}, {"indexOf", 1, 1}, {"merged", 1, 1}, {"sum", 0, 1}, {"capacity", 0, 0}, {nullptr, 0, 0}};
static const Known CHANGES[] = { /* they change what they are called on */
    {"push_back", 1, 1}, {"emplace_back", 0, 1}, {"push_front", 1, 1}, {"push", 1, 1}, {"pop_back", 0, 0}, {"pop_front", 0, 0}, {"clear", 0, 0}, {"insert", 1, 3}, {"erase", 1, 2}, {"resize", 1, 2}, {"assign", 1, 2}, {"append", 1, 1}, {"insert_or_assign", 2, 2},
    {"emplace", 1, 2}, {"try_emplace", 2, 2}, {"set", 2, 2}, {"reset", 0, 0}, {"reserve", 1, 1}, {"shrink_to_fit", 0, 0}, {"remove", 1, 1}, {nullptr, 0, 0}};
static const char *const EVENT_METHODS[] = {"preventDefault", "stopPropagation", "getData", "setData", "closest", "matches", "getAttribute", "select", "blur", "click", "requestSubmit", nullptr};
static const char *const CHANGING_FUNCS[] = {"sort", "stable_sort", "reverse", "erase_if", "erase", "remove_if", "remove", "iota", "fill", "swap", "for_each", "unique", "exchange", nullptr};

static const Known *known(const Known *l, const std::string &n) { for (; l->name; l++) if (n == l->name) return l; return nullptr; }

static std::string plain_name(const std::string &n) { /* std::ranges::sort -> sort */
    std::string s = n;
    for (const char *p : {"std::ranges::", "std::", "lyn::"}) if (s.compare(0, strlen(p), p) == 0) { s = s.substr(strlen(p)); break; }
    return s;
}
static bool of_library(const std::string &n) { return n.compare(0, 5, "std::") == 0 || n.compare(0, 5, "lyn::") == 0; }

std::string type_base(const std::string &type) {
    std::string t = type, o;
    for (size_t i = 0; i < t.size();) {
        if (word_char(t[i])) { size_t e = word_end(t, i, t.size()); std::string w = t.substr(i, e - i); i = e; if (w == "const" || w == "constexpr" || w == "static") continue; if (!o.empty() && word_char(o.back())) o += ' '; o += w; continue; }
        if (!isspace(static_cast<unsigned char>(t[i]))) o += t[i];
        i++;
    }
    while (!o.empty() && (o.back() == '&')) o.pop_back();
    if (o.compare(0, 5, "std::") == 0) o = o.substr(5);
    if (o.compare(0, 5, "lyn::") == 0) o = o.substr(5);
    return o;
}
char type_kind(const std::string &type) {
    static const struct { const char *t; char k; } K[] = {{"int", 'i'}, {"short", 'i'}, {"int32_t", 'i'}, {"int16_t", 'i'}, {"int8_t", 'i'}, {"signed", 'i'}, {"uint8_t", 'i'}, {"uint16_t", 'i'}, {"long", 'l'}, {"long long", 'l'}, {"long int", 'l'}, {"long long int", 'l'}, {"int64_t", 'l'},
        {"ptrdiff_t", 'l'}, {"time_t", 'l'}, {"unsigned", 'u'}, {"unsigned int", 'u'}, {"uint32_t", 'u'}, {"size_t", 'U'}, {"uint64_t", 'U'}, {"unsigned long", 'U'}, {"unsigned long long", 'U'}, {"bool", 'b'}, {"double", 'd'}, {"float", 'd'}, {"string", 's'}, {"string_view", 's'},
        {"char", 'c'}, {"Json", 'j'}, {"Node", 'n'}};
    std::string b = type_base(type);
    for (const auto &k : K) if (b == k.t) return k.k;
    if (b == "char*") return 's';
    return 0;
}
static bool numeric(char k) { return k && strchr("iluUd", k); }
static bool integral(char k) { return k && strchr("iluU", k); }

static void cstr(std::string &b, const std::string &s) {
    b += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { b += '\\'; b += static_cast<char>(c); }
        else if (c == '\n') b += "\\n";
        else if (c == '?') b += "\\?";
        else if (c < 32 || c == 127) b += fmt("\\%03o", c);
        else b += static_cast<char>(c);
    }
    b += '"';
}
static std::string cq(const std::string &s) { std::string b; cstr(b, s); return b; }
static std::string jq(const std::string &s) { /* also safe inside <script> */
    std::string b = "\"";
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') { b += '\\'; b += static_cast<char>(c); }
        else if (c == '\n') b += "\\n";
        else if (c == '<') b += "\\x3c";
        else if (c < 32 || c == 127) b += fmt("\\x%02x", c);
        else if (c == 0xE2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x80 && (static_cast<unsigned char>(s[i + 2]) | 1) == 0xA9) { b += static_cast<unsigned char>(s[i + 2]) == 0xA8 ? "\\u2028" : "\\u2029"; i += 2; }
        else b += static_cast<char>(c);
    }
    return b + "\"";
}
static std::string number_js(double d) { char t[40]; lyn_js_number_text(d, t); return t; }
static bool is_ident(const std::string &s) { if (s.empty() || isdigit(static_cast<unsigned char>(s[0]))) return false; for (char c : s) if (!word_char(c)) return false; return true; }
static bool is_comp_tag(const std::string &n) { size_t c = n.rfind("::"); return isupper(static_cast<unsigned char>(c == std::string::npos ? n[0] : n[c + 2])) != 0; }
static bool is_event_attr(const Nd *a) { return a->str.size() > 2 && a->str.compare(0, 2, "on") == 0 && isupper(static_cast<unsigned char>(a->str[2])); }
static std::string html(const std::string &s) { char *h = lyn_html_escape(s.c_str()); std::string r = h ? h : ""; free(h); return r; }
static bool is_node_type(const std::string &t) { return t.find("Node") != std::string::npos && (type_base(t) == "Node" || t.find("lyn::Node") != std::string::npos || t.find("<Node>") != std::string::npos); }

static const std::string YES = "1", NO = "0";

struct Span { size_t s, e; int id; };   /* an expression whose type the browser needs */

struct Cx {
    Module             &m;
    Src                &src;
    const std::string  &t;
    Decl               *decl;           /* nullptr: text outside of components */
    std::string         ns;
    std::string        *c;              /* C++ so far */
    std::string        *d;              /* body of D so far */
    std::deque<Var>     vars;
    std::deque<Scope>   scopes;
    std::deque<Stmt>    stmts;
    std::vector<Span>   spans, want;    /* known from the first round; asked for in this one */
    std::map<std::pair<size_t, size_t>, int> ids, conds, kinds;
    int                 tmp = 0, idn = 0, el = 0, place = 0, nret = 0, level = 0;
    bool                pending_any = false, page_any[3] = {false, false, false}, uses_d = false, root_used = false;
    bool                failed = false, passive = false, in_handler = false, in_fn = false, in_d = false, plain = false, want_spans = true;
    Reg                *reg = nullptr;
    std::string         fns, regs, root;
    std::map<std::string, std::string> hctx;
    bool                hserver = false, hnav = false, hlive = false, blocks = false, context = false, server = false, live = false;
    std::string         contexts_ns;
    Var                *self = nullptr; /* the state that gets a value here */
    std::string         rethrow;
    std::vector<Var *>  fn_order;       /* lambdas the browser has */
    std::string         props_name;

    Cx(Module &mod, Decl *de, const std::string &n) : m(mod), src(mod.src), t(mod.src.text), decl(de), ns(n), c(nullptr), d(nullptr) {}

    void err(size_t pos, const char *code, const std::string &msg) { src.error(pos, code, "%s", msg.c_str()); failed = true; }
    void err(const Cant &x) { err(x.at, x.code.c_str(), x.msg); }
    void out(const std::string &s) { *c += s; }
    void called_from(Decl *f) { f->called = true; if (decl) f->callers.insert(decl->qname); }   /* browser code of this component calls f */
    std::string newtmp() { return "__t" + std::to_string(++tmp); }
    std::string line(size_t pos) { return "\n#line " + std::to_string(src.line(pos)) + "\n"; }

    /* ---- names ---- */
    static Var *lookup(const Scope *sc, const std::string &name) { for (; sc; sc = sc->up) if (sc->v->name == name) return sc->v; return nullptr; }
    Scope *bind(Scope *up, Var *v) { scopes.push_back({v, up}); return &scopes.back(); }
    Var *new_var(const std::string &name, VKind k, size_t pos) {
        vars.emplace_back();
        Var *v = &vars.back();
        v->name = name; v->kind = k; v->pos = pos;
        int same = 0;
        for (const Var &o : vars) same += &o != v && o.name == name;
        v->js = same || k == V_LOCAL ? name + "$" + std::to_string(vars.size()) : name;
        return v;
    }
    Stmt *new_st(StKind k, size_t s, Scope *sc) { stmts.emplace_back(); Stmt *x = &stmts.back(); x->k = k; x->s = s; x->sc = sc; return x; }

    /* lyn::state, or state with `using namespace lyn` or `using lyn::state` */
    bool lyn_name(const std::string &n, const char *what) const {
        if (n == std::string("lyn::") + what) return true;
        if (n != what) return false;
        std::string full = std::string("lyn::") + what;
        for (const Using &u : m.uses) {
            if (u.space && u.name == "lyn") return true;
            if (!u.space && u.name == full) return true;
            size_t q = full.rfind("::");
            if (u.space && u.name == full.substr(0, q) && full.substr(q + 2) == what) return true;
        }
        return false;
    }

    std::string value_of(Nd *n, Scope *) { if (n->mode == M_PERM && n->k == N_CALL) return n->str; if (n->k == N_STR) return cq(n->str); return line(n->s) + text_of(n->s, n->e) + "\n"; }

#include "lynpp_body.inc"
#include "lynpp_names.inc"
#include "lynpp_caps.inc"
#include "lynpp_js.inc"
#include "lynpp_draw.inc"
#include "lynpp_flow.inc"
};

std::string plain_text(Module &m, size_t s, size_t e, const std::string &ns) {
    Cx cx(m, nullptr, ns);
    std::string c, d;
    cx.c = &c; cx.d = &d; cx.plain = true;
    try { return cx.text_of(s, e); } catch (const Cant &x) { cx.err(x); return ""; }
}

bool compile_component(Module &m, Decl &d, CompOut &out) {
    std::vector<Span> spans;
    size_t mem = m.src.mem.size();
    (void)mem;
    for (int round = 0; round < 2; round++) { /* the first round finds where types are needed */
        for (auto &n : m.src.mem) { n.var = nullptr; n.done = false; n.fl = 0; n.loc = 0; if (n.mode != M_PERM) n.mode = 0; n.id = -1; }
        Cx cx(m, &d, d.ns);
        cx.spans = spans;
        std::string c, dj;
        cx.c = &c; cx.d = &dj;
        out = CompOut();
        if (!cx.component(out)) return false;
        spans = cx.want;
        out.kinds = static_cast<int>(cx.want.size());
    }
    return true;
}

} // namespace lynpp
