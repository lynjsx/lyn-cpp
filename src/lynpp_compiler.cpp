/* A .lyncpp file is C++ with markup. This file reads what stands outside of the bodies: namespaces, functions,
 * components and annotations (// @Auth); it finds out what each name means across the files of an app, and writes a
 * .cpp file for each. Components are the work of lynpp_component.cpp. The C++ compiler gets the lines of the
 * .lyncpp file through #line, so its messages point there. */
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include "lynpp_module.hpp"
#include "lyn_compiler.h"
#include "lyn_sandbox.h"
#include "lyn_cron.h"
#include "lyn_core.h"
#include "lyn_html.h"
#include "lyn_project.h"
#include "lyn_runtime_files.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cxxabi.h>
#include <fcntl.h>
#include <poll.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

namespace lynpp {

/* ================= Annotations ================= */

enum { A_COMP = 1, A_FN = 2 };
typedef struct {
    const char *name;
    int         on, min, max;   /* values in brackets */
    char        arg;            /* 's' text, 'i' whole numbers above 0, 'e' GET, "/path" */
    const char *keys;           /* key="text" that it takes, between blanks */
    const char *example;
} AnnSpec;

static const AnnSpec ANN[] = {
    {"Route", A_COMP, 1, 1, 's', NULL, "@Route(\"/products/{sku}\")"},
    {"Layout", A_COMP, 0, 0, 0, NULL, "@Layout"},
    {"NoLayout", A_COMP, 0, 0, 0, NULL, "@NoLayout"},
    {"NotFound", A_COMP, 0, 0, 0, NULL, "@NotFound"},
    {"Public", A_FN, 0, 0, 0, NULL, "@Public"},
    {"Auth", A_COMP | A_FN, 0, 16, 's', NULL, "@Auth or @Auth(\"admin\")"},
    {"Permission", A_COMP | A_FN, 1, 1, 's', " group label ", "@Permission(\"loans.approve\")"},
    {"RateLimit", A_COMP | A_FN, 2, 2, 'i', NULL, "@RateLimit(10, 60): 10 times in 60 seconds"},
    {"Rpc", A_FN, 1, 1, 's', NULL, "@Rpc(\"signIn\")"},
    {"Admin", A_FN, 0, 0, 0, " group type renderer kind title label description icon order groupOrder confirm danger submitLabel ability columns fields autoLoad hidden ", "@Admin(title=\"Members\", type=\"table\", group=\"People\")"},
    {"Scheduled", A_FN, 1, 1, 's', NULL, "@Scheduled(\"30 8 * * 1-5\")"},
    {"Job", A_FN, 1, 1, 's', NULL, "@Job(\"send_digest\")"},
    {"Service", A_FN, 0, 1, 's', NULL, "@Service"},
    {"Endpoint", A_FN, 2, 2, 'e', NULL, "@Endpoint(\"GET\", \"/api/health\")"},
    {"Init", A_FN, 0, 0, 0, NULL, "@Init"},
    {NULL, 0, 0, 0, 0, NULL, NULL}};

static const AnnSpec *ann_spec(const char *name) {
    for (int i = 0; ANN[i].name; i++) if (strcmp(ANN[i].name, name) == 0) return &ANN[i];
    return NULL;
}

static const char *ann_near(const char *name) {
    static const char *const other[][2] = {
        {"Server", "Public, @Auth or @Permission"}, {"Guard", "Auth"}, {"Authenticated", "Auth"}, {"Login", "Auth"},
        {"Role", "Auth"}, {"Roles", "Auth"}, {"Can", "Permission"}, {"Throttle", "RateLimit"}, {"Middleware", "Auth or @Permission"},
        {"Cron", "Scheduled"}, {NULL, NULL}};
    for (int i = 0; other[i][0]; i++) if (lyn_strcasecmp(other[i][0], name) == 0) return other[i][1];
    const char *best = NULL;
    int d = strlen(name) <= 4 ? 2 : 3;
    for (int i = 0; ANN[i].name; i++) {
        int x = distance(name, ANN[i].name);
        if (x < d) { d = x; best = ANN[i].name; }
    }
    return best;
}

/* words of documentation comments, which aren't ours */
static bool doc_word(const char *w) {
    static const char *const D[] = {"param", "return", "returns", "brief", "file", "note", "see", "todo", "author", "since", "deprecated", "example", "code", "endcode", "link", "version", "date", "warning", "details", NULL};
    for (int i = 0; D[i]; i++) if (strcmp(D[i], w) == 0) return true;
    return false;
}

static bool name_at(const std::string &t, size_t i, size_t e, char *out, size_t cap) {
    if (t[i] != '@' || (i && (word_char(t[i - 1]) || t[i - 1] == '.'))) return false;
    size_t j = i + 1;
    while (j < e && t[j] == ' ') j++;
    size_t st = j;
    while (j < e && word_char(t[j])) j++;
    if (j == st || j - st >= cap || (j + 1 < e && t[j] == '.' && isalpha((unsigned char)t[j + 1]))) return false;
    memcpy(out, t.data() + st, j - st);
    out[j - st] = '\0';
    return true;
}

struct Cur { const Src *s; size_t p, e; };
static void ws(Cur *c) { while (c->p < c->e && isspace((unsigned char)c->s->text[c->p])) c->p++; }
static char at(Cur *c) { return c->p < c->e ? c->s->text[c->p] : '\0'; }

static LynVal *ann_value(Cur *c, bool *quoted) {
    ws(c);
    *quoted = at(c) == '"' || at(c) == '\'';
    size_t st = c->p;
    if (*quoted) {
        char q = at(c);
        st = ++c->p;
        while (c->p < c->e && at(c) != q) c->p++;
        if (at(c) != q) return NULL;
        return lyn_strn(c->s->text.data() + st, c->p++ - st);
    }
    while (c->p < c->e && (word_char(at(c)) || at(c) == '-')) c->p++;
    if (c->p == st) return NULL;
    char *w = lyn_strndup(c->s->text.data() + st, c->p - st), *end;
    long long n = strtoll(w, &end, 10);
    LynVal *v = !*end && strlen(w) < 18 ? lyn_int(n) : strcmp(w, "true") == 0 || strcmp(w, "false") == 0 ? lyn_bool(*w == 't') : lyn_str(w);
    free(w);
    return v;
}

static LynVal *ann_args(Cur *c, const AnnSpec *a, char *why, size_t cap) {
    LynVal *val = lyn_obj(), *args = lyn_arr();
    lyn_obj_set(val, "_args", args);
    c->p++;
    ws(c);
    while (at(c) && at(c) != ')') {
        size_t st = c->p, e = st;
        while (e < c->e && word_char(c->s->text[e])) e++;
        size_t eq = e;
        while (eq < c->e && c->s->text[eq] == ' ') eq++;
        bool quoted;
        if (e > st && eq < c->e && c->s->text[eq] == '=') {
            char k[40], look[44];
            snprintf(k, sizeof(k), "%.*s", (int)(e - st < 38 ? e - st : 38), c->s->text.data() + st);
            snprintf(look, sizeof(look), " %s ", k);
            if (!a->keys || !strstr(a->keys, look)) { snprintf(why, cap, "it has no %s=", k); { lyn_free(val); return NULL; } }
            if (lyn_obj_has(val, k)) { snprintf(why, cap, "%s= is here twice", k); { lyn_free(val); return NULL; } }
            c->p = eq + 1;
            LynVal *v = ann_value(c, &quoted);
            bool num = strcmp(k, "order") == 0 || strcmp(k, "groupOrder") == 0;
            bool yes = strcmp(k, "danger") == 0 || strcmp(k, "autoLoad") == 0 || strcmp(k, "hidden") == 0;
            if (!v || (num ? v->type != LYN_INT : yes ? v->type != LYN_BOOL : !quoted)) { lyn_free(v); snprintf(why, cap, num ? "%s= takes a whole number" : yes ? "%s= takes true or false" : "%s= takes text in quotes", k); { lyn_free(val); return NULL; } }
            if (strcmp(k, "type") == 0 || strcmp(k, "renderer") == 0 || strcmp(k, "kind") == 0) {
                static const char *const R[] = {"stats", "table", "chart", "log", "detail", "form", "action", "import", "custom", "cards", "timeline", "kv", "json", "markdown", "html", NULL};
                bool ok = false;
                for (int i = 0; R[i]; i++) ok = ok || strcmp(R[i], lyn_as_str(v, "")) == 0;
                if (!ok) { snprintf(why, cap, "there is no %s \"%s\"", k, lyn_as_str(v, "")); lyn_free(v); { lyn_free(val); return NULL; } }
            }
            if (strcmp(k, "fields") == 0) { /* fields='{"role": {"options": ["admin", "member"]}}' */
                LynVal *f = lyn_json_parse(lyn_as_str(v, ""), NULL, 0);
                bool ok = f && f->type == LYN_OBJ;
                for (size_t i = 0; ok && i < f->u.o.len; i++) ok = f->u.o.entries[i].val->type == LYN_OBJ;
                lyn_free(v);
                if (!ok) { lyn_free(f); lyn_free(val); snprintf(why, cap, "fields= takes JSON in single quotes: fields='{\"role\": {\"label\": \"Role\"}}'"); return NULL; }
                v = f;
            }
            lyn_obj_set(val, k, v);
        } else {
            LynVal *v = ann_value(c, &quoted);
            bool ok = v && (a->arg == 'i' ? v->type == LYN_INT && v->u.i > 0 && v->u.i < 1000000000 : v->type == LYN_STR && v->u.s.len > 0 && (quoted || a->arg == 'e'));
            if (!ok) { lyn_free(v); snprintf(why, cap, !a->max ? "it takes no such value" : a->arg == 'i' ? "it takes whole numbers above 0" : "its value isn't text in quotes"); { lyn_free(val); return NULL; } }
            lyn_arr_push(args, v);
        }
        ws(c);
        if (at(c) != ',') break;
        c->p++;
        ws(c);
    }
    if (at(c) != ')') { snprintf(why, cap, "the closing bracket is missing"); { lyn_free(val); return NULL; } }
    c->p++;
    int n = (int)lyn_arr_len(args);
    if (n < a->min || n > a->max) { snprintf(why, cap, "it takes %d value%s", a->min, a->min == 1 ? "" : "s"); { lyn_free(val); return NULL; } }
    const char *a0 = lyn_as_str(lyn_arr_get(args, 0), "");
    if (a->arg == 'e') {
        static const char *const M[] = {"GET", "POST", "PUT", "PATCH", "DELETE", NULL};
        bool ok = false;
        for (int i = 0; M[i]; i++) ok = ok || strcmp(M[i], a0) == 0;
        if (!ok || lyn_as_str(lyn_arr_get(args, 1), "")[0] != '/') { snprintf(why, cap, "it takes a method and a path that starts with /"); { lyn_free(val); return NULL; } }
    }
    if (strcmp(a->name, "Route") == 0 && *a0 != '/') { snprintf(why, cap, "the path starts with /"); { lyn_free(val); return NULL; } }
    return val;
}

/* Annotations between other words: they do nothing, and a page that lost its @Auth would be open */
static void annotations_in_text(Src *src, size_t s, size_t e) {
    char name[64];
    for (size_t i = s; i < e; i++) {
        if (!name_at(src->text, i, e, name, sizeof(name)) || doc_word(name)) continue;
        if (ann_spec(name)) { src->error(i, "ANNOTATION", "@%s in the middle of a comment does nothing. Put it in a comment of its own (// @%s), or write it without the @", name, name); return; }
    }
}

/* The text of one comment. into: what the annotations are for. */
static void read_annotations(Module &m, size_t s, size_t e, LynVal *into) {
    Src *src = &m.src;
    Cur c = {src, s, e};
    while (c.p < c.e && (at(&c) == '*' || at(&c) == '/' || isspace((unsigned char)at(&c)))) c.p++;
    char name[64];
    if (at(&c) != '@') {
        annotations_in_text(src, s, e);
        return;
    }
    while (at(&c) == '@') {
        size_t pos = c.p;
        if (!name_at(src->text, c.p, e, name, sizeof(name))) { src->error(pos, "ANNOTATION", "This annotation can't be read. Write it as // @Name or // @Name(\"value\")"); return; }
        if (doc_word(name)) { annotations_in_text(src, pos, e); return; } /* @brief ... and what else is in it */
        c.p++;
        if (at(&c) == ' ') { src->error(pos, "ANNOTATION", "Write @%s without a space after the @", name); return; }
        c.p += strlen(name);
        const AnnSpec *a = ann_spec(name);
        if (!a) {
            const char *near = ann_near(name);
            src->error(pos, "ANNOTATION", "There is no annotation @%s%s%s%s", name, near ? ". Did you mean @" : "", near ? near : "", near ? "?" : "");
            return;
        }
        size_t save = c.p;
        ws(&c);
        char why[200] = "";
        LynVal *val = NULL;
        if (at(&c) == '(') { if (a->max || a->keys) val = ann_args(&c, a, why, sizeof(why)); else snprintf(why, sizeof(why), "it takes no values"); }
        else {
            c.p = save;
            if (a->min) snprintf(why, sizeof(why), "it needs a value");
            else { val = lyn_obj(); lyn_obj_set(val, "_args", lyn_arr()); }
        }
        if (!val) { src->error(pos, "ANNOTATION", "@%s: %s. Example: %s", name, why, a->example); return; }
        if (!into) { src->error(pos, "ANNOTATION", "@%s does nothing here. It goes in a comment above the function it is for", name); lyn_free(val); return; }
        lyn_obj_set_int(val, "_pos", (int64_t)pos);
        if (lyn_obj_has(into, name)) { src->error(pos, "ANNOTATION", "@%s is here twice", name); lyn_free(val); return; }
        else lyn_obj_set(into, name, val);
        while (at(&c) == ',' || at(&c) == '*' || isspace((unsigned char)at(&c))) c.p++;
    }
    if (at(&c) && at(&c) != '/') src->error(c.p, "ANNOTATION", "Only annotations can be in this comment. Put the text in a comment of its own");
}

/* Comments in a body: an annotation there does nothing, and that is worth an error */
static void annotations_in_body(Module &m, size_t s, size_t e) {
    const std::string &t = m.src.text;
    for (size_t i = s; i < e;) {
        size_t j = skip(t, i, e);
        bool html = j == i && e - i > 4 && t.compare(i, 4, "<!--") == 0;
        if (html) { while (j < e && t.compare(j, 3, "-->") != 0) j++; }
        if (j == i) { i++; continue; }
        if (t[i] == '/' || html) {
            size_t k = i + (html ? 4 : 2);
            while (k < j && (t[k] == ' ' || t[k] == '*')) k++;
            char name[64];
            if (k < j && name_at(t, k, j, name, sizeof(name)) && ann_spec(name)) m.src.error(k, "ANNOTATION", "@%s does nothing here. It goes in a comment above the function it is for", name);
        }
        i = j;
    }
}

/* ================= Functions of C++ ================= */

static std::string one_line(const std::string &t, size_t s, size_t e) {
    std::string o;
    for (size_t i = s; i < e;) {
        size_t j = space(t, i, e);
        if (j != i) { if (!o.empty() && j < e) o += ' '; i = j; continue; }
        j = skip(t, i, e);
        if (j == i) j = i + 1;
        o.append(t, i, j - i);
        i = j;
    }
    return o;
}

static size_t comma(Src &src, size_t i, size_t e) { /* the next , outside of brackets and <...> */
    const std::string &t = src.text;
    while (i < e && t[i] != ',') {
        size_t j = skip(t, i, e);
        if (j != i) { i = j; continue; }
        if (strchr("([{", t[i])) { j = match(src, i, e); i = j < e ? j + 1 : e; continue; }
        if (t[i] == '<') { j = angle_end(t, i, e); if (j != i) { i = j; continue; } }
        i++;
    }
    return i < e ? i : e;
}

static bool read_params(Src &src, size_t s, size_t e, Proto &p) {
    const std::string &t = src.text;
    while (space(t, s, e) < e) {
        size_t x = comma(src, s, e), a = s, b = x;
        s = x + 1;
        size_t eq = a;
        while (eq < b && t[eq] != '=') {
            size_t j = skip(t, eq, b);
            if (j == eq && t[eq] == '<') j = angle_end(t, eq, b);
            if (j == eq && strchr("([{", t[eq])) j = match(src, eq, b) + 1;
            eq = j == eq ? eq + 1 : j;
        }
        Param q;
        if (eq < b) { q.def = one_line(t, eq + 1, b); b = eq; }
        trim(t, a, b);
        std::string one = one_line(t, a, b);
        if (one == "void" && p.params.empty()) return true;
        if (one.compare(0, 16, "[[maybe_unused]]") == 0) one = one.substr(one.size() > 16 && one[16] == ' ' ? 17 : 16);
        size_t w = one.size();
        while (w && word_char(one[w - 1])) w--;
        std::string name = one.substr(w), type = one.substr(0, w);
        while (!type.empty() && type.back() == ' ') type.pop_back();
        if (type.empty() || type == "const" || type.back() == ':' || (type_kind(name) && type_kind(type) == 'u' && type != "unsigned int")) { type = one; name.clear(); }
        q.type = type; q.name = name;
        p.params.push_back(q);
    }
    return true;
}

/* "std::string add(int a, const std::string& b)" in [s, e): o is the ( */
static bool read_proto(Src &src, size_t s, size_t o, size_t c, size_t e, Proto &p, size_t &name_pos) {
    const std::string &t = src.text;
    size_t ne = o;
    while (ne > s && isspace(static_cast<unsigned char>(t[ne - 1]))) ne--;
    size_t ns = ne;
    while (ns > s && word_char(t[ns - 1])) ns--;
    if (ns == ne || isdigit(static_cast<unsigned char>(t[ns])) || (ns > s && (t[ns - 1] == ':' || t[ns - 1] == '~'))) return false;
    p = Proto();
    p.name = t.substr(ns, ne - ns);
    if (p.name == "operator" || p.name == "if" || p.name == "while") return false;
    std::string ret = one_line(t, s, ns);
    while (ret.compare(0, 2, "[[") == 0) { size_t q = ret.find("]]"); if (q == std::string::npos) return false; ret = ret.substr(q + 2); while (!ret.empty() && ret[0] == ' ') ret.erase(0, 1); }
    for (bool hit = true; hit;) {
        hit = false;
        for (const char *w : {"static ", "inline ", "extern ", "constexpr ", "consteval "}) if (ret.compare(0, strlen(w), w) == 0) { if (*w == 's') p.is_static = true; ret = ret.substr(strlen(w)); hit = true; }
    }
    while (!ret.empty() && ret.back() == ' ') ret.pop_back();
    if (ret.empty() || ret.compare(0, 8, "template") == 0 || ret == "return" || ret == "new" || ret == "delete" || ret == "else") return false;
    size_t arrow = t.find("->", c);
    if (arrow != std::string::npos && arrow < e) { size_t a = arrow + 2, b = e; trim(t, a, b); ret = one_line(t, a, b); }
    p.ret = ret;
    name_pos = ns;
    return read_params(src, o + 1, c, p);
}

static size_t directive_end(const std::string &t, size_t i, size_t e) { while (i < e && t[i] != '\n') i += t[i] == '\\' && i + 1 < e ? 2 : 1; return i < e ? i : e; }

/* Names that the headers of the app have: functions, and types for the lines that announce functions of other files */
struct Headers { std::map<std::string, std::set<std::string>> words; std::set<std::string> seen; };
static Headers g_headers;
static std::string g_root;

static std::string read_text(const std::string &path, bool *ok = nullptr) {
    size_t n = 0;
    char *t = lyn_read_file_alloc(path.c_str(), &n);
    if (ok) *ok = t != nullptr;
    std::string s = t ? std::string(t, n) : std::string();
    free(t);
    return s;
}

static void header_words(const std::string &path, std::set<std::string> &into, int deep);
static void local_include(const std::string &t, size_t s, size_t e, const std::string &dir, std::set<std::string> &into, int deep) {
    while (s < e && (isspace(static_cast<unsigned char>(t[s])) || t[s] == '#')) s++;
    if (t.compare(s, 7, "include") != 0) return;
    size_t q = t.find('"', s);
    if (q == std::string::npos || q >= e) return;
    size_t z = t.find('"', q + 1);
    if (z == std::string::npos || z >= e) return;
    for (const std::string &d : {dir, g_root, g_root + "/app", g_root + "/src"}) {
        std::string p = d + "/" + t.substr(q + 1, z - q - 1);
        if (!d.empty() && access(p.c_str(), R_OK) == 0) { header_words(p, into, deep + 1); return; }
    }
}
static std::string dir_of(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos ? "." : p.substr(0, s); }
static void header_words(const std::string &path, std::set<std::string> &into, int deep) {
    if (deep > 16) return;
    auto it = g_headers.words.find(path);
    if (it == g_headers.words.end()) {
        std::set<std::string> w;
        g_headers.words[path] = w;
        std::string t = read_text(path);
        size_t e = t.size();
        for (size_t i = 0; i < e;) {
            size_t j = skip(t, i, e);
            if (t[i] == '#') { j = directive_end(t, i, e); local_include(t, i, j, dir_of(path), w, deep); }
            if (j != i) { i = j; continue; }
            if (word_char(t[i])) { j = word_end(t, i, e); w.insert(t.substr(i, j - i)); i = j; continue; }
            i++;
        }
        it = g_headers.words.insert_or_assign(path, w).first;
    }
    into.insert(it->second.begin(), it->second.end());
}

/* ================= Reading one file ================= */

static bool returns_markup(const std::string &t, size_t s, size_t e) {
    size_t from = s;
    while (s < e) {
        size_t j = skip(t, s, e);
        if (j != s) { s = j; continue; }
        if (t[s] == '[' && lambda_at(t, s, e, from)) { while (s < e && t[s] != '{') s++; int deep = 0; while (s < e) { j = skip(t, s, e); if (j != s) { s = j; continue; } if (t[s] == '{') deep++; if (t[s] == '}' && --deep == 0) break; s++; } continue; }
        if (word_is(t, s, e, "return")) {
            s = space(t, s + 6, e);
            while (s < e && t[s] == '(') s = space(t, s + 1, e);
            if (s < e && t[s] == '<' && starts_markup(t, s, e, from)) return true;
            continue;
        }
        if (word_char(t[s])) { s = word_end(t, s, e); continue; }
        s++;
    }
    return false;
}

static bool reacts(const std::string &t, size_t s, size_t e) {
    for (size_t i = s; i < e; i++) {
        if (i && word_char(t[i - 1])) continue;
        for (const char *h : {"state", "context", "live"}) if (word_is(t, i, e, h)) { size_t j = space(t, i + strlen(h), e); if (j < e && t[j] == '<') j = space(t, angle_end(t, j, e), e); if (j < e && t[j] == '(' && i && (t[i - 1] == ':' || t[i - 1] == ' ' || t[i - 1] == '=')) return true; }
        if (t[i] == 'o' && i + 2 < e && t[i + 1] == 'n' && isupper(static_cast<unsigned char>(t[i + 2]))) { size_t j = space(t, word_end(t, i, e), e); if (j < e && t[j] == '=') return true; }
    }
    return false;
}

static const char *const NOT_ABOVE = ". It goes in a comment above the function it is for";
static LynVal *unused(Module &m, LynVal *anns, const char *why) { /* annotations that aren't above a function */
    for (size_t k = 0; k < anns->u.o.len; k++)
        m.src.error(static_cast<size_t>(lyn_obj_get_int(anns->u.o.entries[k].val, "_pos", 0)), "ANNOTATION", "@%s does nothing here%s", anns->u.o.entries[k].key, why);
    lyn_free(anns);
    return lyn_obj();
}

/* The first line of text in the comment [s, e), or "" for one with annotations */
static std::string doc_line(const std::string &t, size_t s, size_t e) {
    while (s < e && (strchr("*/-=", t[s]) || isspace(static_cast<unsigned char>(t[s])))) s++;
    if (s >= e || t[s] == '@') return "";
    size_t end = std::min(t.find_first_of("\r\n", s), e);
    while (end > s && (strchr("*-=", t[end - 1]) || isspace(static_cast<unsigned char>(t[end - 1])))) end--;
    return t.substr(s, end - s);
}

static std::string space_name(const std::string &t, size_t s, size_t e) { std::string o; for (size_t i = s; i < e; i++) if (word_char(t[i]) || t[i] == ':') o += t[i]; while (!o.empty() && o[0] == ':') o.erase(0, 1); return o; }

struct Reader {
    Module &m;
    std::set<std::string> &words;
    bool ok = true, first = true;
    std::string doc{}; /* of the comment that stands above what comes now */

    void scope(size_t i, size_t n, const std::string &ns, bool hidden) {
        Src &src = m.src;
        const std::string &t = src.text;
        LynVal *anns = lyn_obj();
        while (ok) {
            int lines = 0;
            while (i < n && isspace(static_cast<unsigned char>(t[i]))) lines += t[i++] == '\n';
            if (lines > 1) doc.clear(); /* an empty line: that comment isn't about what comes now */
            if (i >= n) break;
            if (t[i] == ';') { i++; continue; }
            if (t[i] == '/' && i + 1 < n && (t[i + 1] == '/' || t[i + 1] == '*')) {
                size_t e = skip(t, i, n);
                if (doc.empty()) doc = doc_line(t, i + 2, t[i + 1] == '*' && e >= i + 4 ? e - 2 : e);
                read_annotations(m, i + 2, t[i + 1] == '*' && e >= i + 4 ? e - 2 : e, anns);
                i = e > i ? e : n;
                continue;
            }
            if (t[i] == '#') {
                size_t e = directive_end(t, i, n), k = i + 1;
                while (k < e && (t[k] == ' ' || t[k] == '\t')) k++;
                static const char *const DIR[] = {"include", "define", "undef", "if", "ifdef", "ifndef", "elif", "else", "endif", "pragma", "error", "warning", "line", "elifdef", "elifndef", nullptr};
                if (k < e && !has_word(DIR, t.substr(k, word_end(t, k, e) - k))) src.error(i, "SYNTAX", "C++ has no such # line. A comment starts with //");
                anns = unused(m, anns, NOT_ABOVE);
                if (t.compare(k, 7, "include") == 0) { if (first && ns.empty()) m.after_includes = e; local_include(t, i, e, dir_of(src.path), words, 0); }
                i = e;
                doc.clear();
                continue;
            }
            size_t we = word_end(t, i, n);
            std::string w = t.substr(i, we - i);
            size_t k = space(t, we, n);
            if (w == "inline" && word_is(t, k, n, "namespace")) { w = "namespace"; k = space(t, k + 9, n); }
            if (w == "namespace") {
                size_t q = k;
                while (q < n && t[q] != '{' && t[q] != ';' && t[q] != '=') { size_t j = skip(t, q, n); q = j == q ? q + 1 : j; }
                std::string name = space_name(t, k, q);
                if (q >= n) { src.error(i, "SYNTAX", "After namespace comes { ... }"); ok = false; break; }
                anns = unused(m, anns, NOT_ABOVE);
                if (t[q] == ';') { src.error(i, "SYNTAX", "After namespace %s comes { ... }: namespace %s { and } at the end of the file", name.c_str(), name.c_str()); ok = false; break; }
                if (t[q] == '=') { size_t e = t.find(';', q); if (e == std::string::npos || e >= n) e = n - 1; m.uses.push_back({i, n, space_name(t, q + 1, e), name, true}); i = e + 1; continue; }
                size_t e = close(q, n);
                if (!ok) break;
                std::string full = name.empty() ? ns : ns.empty() ? name : ns + "::" + name;
                doc.clear();
                for (size_t p = 0;; p++) { p = full.find("::", p); m.spaces.insert(full.substr(0, p)); if (p == std::string::npos) break; }
                scope(q + 1, e, full, hidden || name.empty());
                i = e + 1;
                first = false;
                continue;
            }
            if (w == "using") {
                size_t e = t.find(';', k);
                if (e == std::string::npos || e >= n) { src.error(i, "SYNTAX", "This line has no ; at its end"); ok = false; break; }
                if (word_is(t, k, n, "namespace")) m.uses.push_back({i, n, space_name(t, k + 9, e), "", true});
                else if (t.substr(k, e - k).find('=') == std::string::npos) m.uses.push_back({i, n, space_name(t, k, e), "", false});
                else words.insert(t.substr(k, word_end(t, k, n) - k));
                anns = unused(m, anns, NOT_ABOVE);
                i = e + 1;
                continue;
            }
            if (w == "extern" && k < n && t[k] == '"') {
                size_t q = space(t, skip(t, k, n), n);
                if (q < n && t[q] == '{') { size_t e = close(q, n); if (!ok) break; scope(q + 1, e, ns, hidden); i = e + 1; continue; }
            }
            i = item(i, n, ns, hidden, &anns);
            doc.clear();
        }
        if (ok) anns = unused(m, anns, ": nothing follows it");
        lyn_free(anns);
    }

    size_t close(size_t q, size_t n) {
        size_t was = lyn_arr_len(m.src.errors), e = match(m.src, q, n);
        if (e >= n) { if (lyn_arr_len(m.src.errors) == was) m.src.error(q, "SYNTAX", "This %c is never closed", m.src.text[q]); ok = false; return n; }
        return e;
    }

    size_t item(size_t s, size_t n, const std::string &ns, bool hidden, LynVal **anns) {
        Src &src = m.src;
        const std::string &t = src.text;
        size_t i = s, open = 0, shut = 0;
        bool plain = false, is_type = false, tmpl = word_is(t, s, n, "template");
        if (tmpl) { i = space(t, s + 8, n); if (i < n && t[i] == '<') i = angle_end(t, i, n); }
        const size_t proto_at = tmpl ? space(t, i, n) : s;
        for (const char *w : {"struct", "class", "enum", "union", "typedef", "static_assert"}) is_type = is_type || word_is(t, space(t, i, n), n, w);
        if (is_type) { size_t a = space(t, word_end(t, space(t, i, n), n), n); if (word_is(t, a, n, "class") || word_is(t, a, n, "struct")) a = space(t, word_end(t, a, n), n); words.insert(t.substr(a, word_end(t, a, n) - a)); m.own_types.insert(t.substr(a, word_end(t, a, n) - a)); }
        while (i < n && t[i] != ';') {
            size_t j = skip(t, i, n);
            if (j != i) { i = j; continue; }
            if (t[i] == '{' && !plain && open && !is_type) break;
            if (t[i] == '=' && !open) plain = true;
            if (t[i] == '=' && open && i + 1 < n && t[i + 1] != '=' && t[i - 1] != '=' ) plain = true;
            if (t[i] == '<') { j = angle_end(t, i, n); if (j != i && !plain) { i = j; continue; } if (plain && starts_markup(t, i, n, s)) { size_t after = n; if (!parse_markup(src, i, n, &after)) { ok = false; return n; } i = after; continue; } }
            if (strchr("([{", t[i])) {
                if (t[i] == '(' && !plain && !open && !(i + 2 < n && i && t[i - 1] == 'e' && i >= 8 && t.compare(i - 8, 8, "decltype") == 0)) { open = i; i = close(i, n); shut = i; if (!ok) return n; i++; continue; }
                i = close(i, n);
                if (!ok) return n;
                if (is_type && t[i] == '}') { size_t a = space(t, i + 1, n); if (a < n && t[a] != ';') { /* struct X { } x; */ } }
            }
            i++;
        }
        Proto p;
        size_t at_ = 0;
        bool fn = open && !plain && !is_type && i < n && t[i] == '{' && read_proto(src, proto_at, open, shut, i, p, at_);
        /* what a constructor sets: X() : a(1) {} stands in a struct, so a : here is an error of C++ */
        if (!fn) {
            if (i < n && t[i] == '{') { size_t e = close(i, n); if (!ok) return n; *anns = unused(m, *anns, NOT_ABOVE); first = false; return e + 1; }
            if (i >= n) { src.error(s, "SYNTAX", "What starts here has no ; or { } at its end"); ok = false; return n; }
            *anns = unused(m, *anns, NOT_ABOVE);
            first = false;
            return i + 1;
        }
        size_t e = close(i, n);
        if (!ok) return n;
        bool node = type_base(p.ret) == "Node", big = isupper(static_cast<unsigned char>(p.name[0])) != 0, mark = !node && returns_markup(t, i + 1, e);
        Decl d;
        d.kind = node && big ? D_COMP : D_FN;
        d.s = s; d.e = e + 1; d.body = i; d.name_at = at_; d.name = p.name; d.ns = ns; d.hidden = hidden || p.is_static; d.proto = p;
        d.anns = *anns;
        *anns = lyn_obj();
        d.doc = doc;
        if (mark && big) src.error(at_, "SYNTAX", "%s returns markup, so its type is lyn::Node: lyn::Node %s(...)", p.name.c_str(), p.name.c_str());
        for (size_t k = s; (k = t.find("[[", k)) < at_; k += 2) {
            char an[64];
            size_t w = space(t, k + 2, at_), we = word_end(t, w, at_);
            snprintf(an, sizeof(an), "%.63s", t.substr(w, we - w).c_str());
            if (ann_spec(an)) src.error(k, "ANNOTATION", "[[%s]] does nothing. Write it in a comment above the function: // @%s", an, an);
        }
        if (tmpl && d.anns->u.o.len) src.error(at_, "ANNOTATION", "%s is a template, and those can't have annotations: what the browser calls has one type", p.name.c_str());
        if (tmpl && d.kind == D_COMP) src.error(at_, "SYNTAX", "A component can't be a template");
        if (node && !big && reacts(t, i + 1, e)) src.error(at_, "SYNTAX", "The name of a component starts with a capital letter: %c%s. Other functions that give lyn::Node can't have state or handlers", toupper(static_cast<unsigned char>(p.name[0])), p.name.c_str() + 1);
        annotations_in_body(m, i + 1, e);
        if (!tmpl) m.d.push_back(d); else lyn_free(d.anns);
        first = false;
        return e + 1;
    }
};

static bool has(const Decl &d, const char *ann) { return lyn_obj_has(d.anns, ann); }
static std::string ann_arg(const Decl &d, const char *ann, size_t i, const char *none) { return lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_obj_get(d.anns, ann), "_args"), i), none); }
static bool is_request(const std::string &type) { std::string b = type_base(type); return b == "Request"; }

/* (const lyn::Json& args) alone, in a function for the console only, takes whatever comes */
static bool takes_all(const Decl &d) {
    const Param *one = nullptr;
    int take = 0;
    for (const Param &q : d.proto.params) if (!is_request(q.type)) { take++; one = &q; }
    return take == 1 && !d.guarded && has(d, "Admin") && type_base(one->type) == "Json" && one->name == "args";
}

static std::string replace_all(std::string s, const std::string &a, const std::string &b) { for (size_t p = 0; (p = s.find(a, p)) != std::string::npos; p += b.size()) s.replace(p, a.size(), b); return s; }

static void name_decls(Module &m) {
    for (Decl &d : m.d) {
        d.qname = (d.ns.empty() ? "" : replace_all(d.ns, "::", ".") + ".") + d.name;
        d.sym = (d.ns.empty() ? "" : replace_all(d.ns, "::", "__") + "__") + d.name;
        if (d.hidden) d.sym += "__" + std::to_string(m.index);
        d.wire = ann_arg(d, "Rpc", 0, d.qname.c_str());
        bool ep = has(d, "Endpoint");
        d.guarded = d.kind == D_FN && !ep && (has(d, "Public") || has(d, "Auth") || has(d, "Permission"));
        d.called = d.guarded && has(d, "Rpc");
        if (d.kind == D_COMP) d.reactive = reacts(m.src.text, d.body, d.e);
        const char *n = d.name.c_str();
        for (size_t k = 0; k < d.anns->u.o.len; k++) {
            const char *an = d.anns->u.o.entries[k].key;
            const AnnSpec *a = ann_spec(an);
            size_t pos = static_cast<size_t>(lyn_obj_get_int(d.anns->u.o.entries[k].val, "_pos", 0));
            if (a && !(a->on & (d.kind == D_COMP ? A_COMP : A_FN)))
                m.src.error(pos, "ANNOTATION", "@%s does nothing for %s: that is %s. Example: %s", an, n, d.kind == D_COMP ? "a component" : "a function without markup", a->example);
        }
        size_t pos = d.name_at;
        if (has(d, "Public") && (has(d, "Auth") || has(d, "Permission"))) m.src.error(pos, "GUARD", "@Public lets everybody in, and @%s doesn't. Take one of them away", has(d, "Auth") ? "Auth" : "Permission");
        if (has(d, "Rpc") && !d.guarded) m.src.error(pos, "GUARD", "%s can be called from the browser. Say who may: // @Public (everybody), // @Auth (who is signed in) or // @Permission(\"...\")", n);
        if (d.hidden && d.kind == D_FN && d.anns->u.o.len) m.src.error(pos, "ANNOTATION", "%s has annotations, so it can't be static or in a namespace without a name", n);
        if (d.kind != D_FN || !d.anns->u.o.len) continue;
        bool init = has(d, "Init"), job = has(d, "Job"), timer = has(d, "Scheduled");
        for (const Param &q : d.proto.params) {
            std::string b = type_base(q.type);
            if (init && b != "App") m.src.error(pos, "SYNTAX", "@Init functions take (lyn::App& app) or nothing");
            else if (ep && !is_request(q.type)) m.src.error(pos, "SYNTAX", "%s takes (const lyn::Request& req) or nothing. What is in the address comes from req.param(\"id\") and req.query(\"page\")", n);
            else if (timer && !is_request(q.type) && q.def.empty()) m.src.error(pos, "SYNTAX", "%s is started by the clock: it takes nothing", n);
            else if (job && b != "Json" && b != "Job") m.src.error(pos, "SYNTAX", "A job takes (const lyn::Json& payload) or (const lyn::Job& job)");
            else if (!init && !ep && b.find('*') != std::string::npos) m.src.error(pos, "SYNTAX", "%s can't be given a pointer. It can take text, bool, numbers, lyn::Json, vectors, and structs with LYN_JSON", n);
            else if (!init && !ep && !is_request(q.type) && q.type.find('&') != std::string::npos && q.type.find("const") == std::string::npos) m.src.error(pos, "SYNTAX", "%s takes a reference to change it, and nothing can come back that way: write const %s", n, q.type.c_str());
        }
        const LynVal *ad = lyn_obj_get(d.anns, "Admin"), *fl = lyn_obj_get(ad, "fields");
        for (size_t k = 0; fl && !ep && k < fl->u.o.len; k++) {
            bool there = takes_all(d);
            for (const Param &q : d.proto.params) there = there || q.name == fl->u.o.entries[k].key;
            if (!there) m.src.error(static_cast<size_t>(lyn_obj_get_int(ad, "_pos", 0)), "ANNOTATION", "@Admin: fields= describes \"%s\", but %s has no such parameter", fl->u.o.entries[k].key, n);
        }
        if (type_base(d.proto.ret) == "Node") m.src.error(pos, "SYNTAX", "%s returns markup, and that can't be sent. Return the data, and draw it in the component", n);
    }
}

/* ================= Names across the files ================= */

static Decl *in_space(Project &pr, const Module *own, const std::string &ns, const std::string &name) {
    for (Module &m : pr.m) for (Decl &d : m.d) if (d.name == name && d.ns == ns && (!d.hidden || &m == own)) return &d;
    return nullptr;
}

Decl *find_decl(Module &m, const std::string &full, const std::string &ns, size_t pos, DeclKind kind, bool say) {
    Project &pr = *m.pr;
    std::string name = full, path;
    bool global = full.compare(0, 2, "::") == 0;
    if (global) name = name.substr(2);
    size_t c = name.rfind("::");
    if (c != std::string::npos) { path = name.substr(0, c); name = name.substr(c + 2); }
    std::string first = path.substr(0, path.find("::"));
    for (const Using &u : m.uses) if (!u.alias.empty() && u.alias == first && u.at < pos) path = u.name + path.substr(first.size());
    auto wanted = [&](Decl *d) { return d && (d->kind == kind || kind == D_RAW) ? d : nullptr; };
    for (std::string at = global ? "" : ns;;) {
        std::string in = path.empty() ? at : at.empty() ? path : at + "::" + path;
        if (Decl *d = wanted(in_space(pr, &m, in, name))) return d;
        if (path.empty()) {
            Decl *f = nullptr;
            for (const Using &u : m.uses) {
                if (u.at > pos || !u.alias.empty()) continue;
                Decl *h = nullptr;
                size_t q = u.name.rfind("::");
                std::string was = at;
                for (std::string up = ns;;) { /* a::b in namespace x::y can be x::y::a::b, x::a::b or a::b */
                    std::string pre = up.empty() ? "" : up + "::";
                    if (u.space) h = wanted(in_space(pr, &m, pre + u.name, name));
                    else if (q != std::string::npos && u.name.substr(q + 2) == name) h = wanted(in_space(pr, &m, pre + u.name.substr(0, q), name));
                    if (h || up.empty()) break;
                    q = u.name.rfind("::");
                    size_t k = up.rfind("::");
                    up = k == std::string::npos ? "" : up.substr(0, k);
                }
                if (h && f && h != f) { if (say) m.src.error(pos, "NAMESPACE", "%s is in two of the namespaces this file uses. Name the one you want: %s::%s", name.c_str(), f->ns.c_str(), name.c_str()); return f; }
                if (h) f = h;
            }
            if (f) return f;
        }
        if (at.empty()) break;
        size_t k = at.rfind("::");
        at = k == std::string::npos ? "" : at.substr(0, k);
    }
    if (!say) return nullptr;
    std::vector<std::string> names;
    const Decl *elsewhere = nullptr;
    for (Module &x : pr.m) for (Decl &d : x.d) if (d.kind == kind) { names.push_back(d.name); if (d.name == name && !d.hidden) elsewhere = &d; }
    std::string near = nearest(name, names);
    if (elsewhere) m.src.error(pos, "NAMESPACE", "%s is in another namespace: write %s%s::%s, or using namespace %s; at the top of this file", full.c_str(), kind == D_COMP ? "<" : "", elsewhere->ns.c_str(), name.c_str(), elsewhere->ns.c_str());
    else m.src.error(pos, kind == D_COMP ? "COMPONENT" : "NAME", "There is no %s %s%s%s%s", kind == D_COMP ? "component" : "function", full.c_str(), near.empty() ? "" : ". Did you mean ", near.c_str(), near.empty() ? "" : "?");
    return nullptr;
}

static std::string types_of(const Decl &d) { std::string o; for (const Param &p : d.proto.params) o += type_base(p.type) + ","; return o; }

static void check_names(Project &pr) {
    std::map<std::string, std::string> names, wires, addr, jobs;
    for (Module &m : pr.m) for (Decl &d : m.d) {
        std::string here = m.src.path + ":" + std::to_string(m.src.line(d.name_at));
        bool plain = d.kind == D_FN && !d.anns->u.o.len; /* C++ has several functions with one name */
        std::string key = d.hidden ? std::to_string(m.index) + "/" + d.sym : d.sym;
        auto it = names.find(key);
        if (it == names.end() && !plain) it = names.find(key + "(");
        if (it == names.end() && plain) it = names.find(key + "(" + types_of(d));
        if (it != names.end()) {
            bool same = it->second.compare(0, m.src.path.size() + 1, m.src.path + ":") == 0;
            if (same) m.src.error(d.name_at, "DUPLICATE", "There is already a %s in this file, on line %s", d.name.c_str(), it->second.c_str() + m.src.path.size() + 1);
            else m.src.error(d.name_at, "DUPLICATE", "There is already a %s in %s. Rename one, or give this file its own namespace", d.qname.c_str(), it->second.c_str());
            continue;
        }
        if (plain) { names[key + "(" + types_of(d)] = here; names.insert({key + "(", here}); } else names[key] = here;
        if (d.guarded) {
            if (wires.count(d.wire)) m.src.error(d.name_at, "DUPLICATE", "The browser already calls %s by the name %s. Give one of the two another name: // @Rpc(\"...\")", wires[d.wire].c_str(), d.wire.c_str());
            else wires[d.wire] = d.qname;
        }
        if (has(d, "Endpoint") || has(d, "Route")) {
            std::string a = has(d, "Endpoint") ? ann_arg(d, "Endpoint", 0, "") + " " + ann_arg(d, "Endpoint", 1, "") : "page " + ann_arg(d, "Route", 0, "");
            if (addr.count(a)) m.src.error(d.name_at, "DUPLICATE", "%s already answers at this address", addr[a].c_str()); else addr[a] = d.qname;
        }
        if (has(d, "Job")) {
            std::string j = ann_arg(d, "Job", 0, "");
            if (jobs.count(j)) m.src.error(d.name_at, "DUPLICATE", "%s already does the job \"%s\"", jobs[j].c_str(), j.c_str()); else jobs[j] = d.qname;
        }
    }
}

/* ================= Permissions ================= */

/* Every text in quotes in the C++ code of the app: roles get their permissions there (lyn::Perms::grantRole) */
static void texts_of(std::set<std::string> &into, const std::string &t, size_t s, size_t e) {
    while (s < e) {
        size_t j = skip(t, s, e);
        if (j == s) { s++; continue; }
        if (t[s] == '"' && j - s > 2 && j - s < 100) {
            size_t b = s;
            while (b && isspace(static_cast<unsigned char>(t[b - 1]))) b--;
            if (!(b >= 4 && t.compare(b - 4, 4, "can(") == 0)) into.insert(t.substr(s + 1, j - s - 2));
        }
        s = j;
    }
}

static void check_permission(Module &m, const std::set<std::string> &texts, const std::string &perm, size_t pos) {
    for (size_t p = 0; p <= perm.size();) { /* "a.b|c.d": one of them is enough */
        size_t q = perm.find('|', p);
        if (q == std::string::npos) q = perm.size();
        std::string one = perm.substr(p, q - p);
        for (const std::string &g : texts) if (g == one || (g.size() > 2 && g.back() == '*' && one.compare(0, g.size() - 1, g, 0, g.size() - 1) == 0)) return;
        p = q + 1;
    }
    std::vector<std::string> names;
    for (const std::string &g : texts) if (g.find('.') != std::string::npos && g.find_first_of(" /%<") == std::string::npos) names.push_back(g);
    std::string near = nearest(perm, names);
    if (near.empty() && texts.count("*")) return; /* a role that may do everything */
    m.src.error(pos, "GUARD", "No role has the permission \"%s\", so nobody gets past this. Give it with lyn::Perms::grantRole%s%s%s", perm.c_str(), near.empty() ? "" : ", or did you mean \"", near.c_str(), near.empty() ? "" : "\"?");
}

/* Where markup of a component begins: behind "return" */
static size_t markup_at(const std::string &t, size_t s, size_t e) {
    while (s < e) {
        size_t j = skip(t, s, e);
        if (j != s) { s = j; continue; }
        if (word_is(t, s, e, "return") && (!s || !word_char(t[s - 1]))) {
            size_t k = space(t, s + 6, e);
            if (k < e && t[k] == '(') k = space(t, k + 1, e);
            if (k < e && t[k] == '<') return s;
        }
        s++;
    }
    return e;
}

/* For Access Control: {key, kind, tag, component, file, line} of each place that names a permission ("a|b" is two) */
static void permission_use(LynVal *into, Module &m, const Decl &d, const std::string &keys, const char *kind, const std::string &tag, size_t pos) {
    for (size_t p = 0; p <= keys.size();) {
        size_t q = std::min(keys.find('|', p), keys.size()), a = p, b = q;
        trim(keys, a, b);
        if (b > a) {
            LynVal *o = lyn_obj();
            lyn_obj_set_str(o, "key", keys.substr(a, b - a).c_str());
            lyn_obj_set_str(o, "kind", kind);
            lyn_obj_set_str(o, "tag", tag.c_str());
            lyn_obj_set_str(o, "component", d.name.c_str());
            lyn_obj_set_str(o, "file", m.src.path.c_str());
            lyn_obj_set_int(o, "line", m.src.line(pos));
            lyn_arr_push(into, o);
        }
        p = q + 1;
    }
}

/* <Name ... permission="...">: the tag around pos, "" when there is none */
static std::string tag_around(const std::string &t, size_t from, size_t pos) {
    size_t i = pos;
    while (i > from && !(t[i] == '<' && isalpha(static_cast<unsigned char>(t[i + 1])))) i--;
    if (t[i] != '<') return "";
    size_t e = i + 1;
    while (e < pos && (word_char(t[e]) || strchr("-.:", t[e]))) e++;
    return t.substr(i + 1, e - i - 1);
}

static void check_permissions(Project &pr, std::set<std::string> texts, LynCompileResult **out) {
    for (Module &m : pr.m) for (Decl &d : m.d) if (d.kind == D_FN) texts_of(texts, m.src.text, d.body, d.e);
    for (Module &m : pr.m) for (Decl &d : m.d) {
        LynVal *uses = lyn_obj_get(out[m.index]->ast, "permissionUses");
        const LynVal *a = lyn_obj_get(d.anns, "Permission");
        if (a) {
            const std::string key = ann_arg(d, "Permission", 0, "");
            check_permission(m, texts, key, static_cast<size_t>(lyn_obj_get_int(a, "_pos", 0)));
            permission_use(uses, m, d, key, d.kind == D_COMP ? "component_attr" : "function_attr", "// @Permission", d.name_at);
        }
        const std::string &t = m.src.text;
        const size_t markup = d.kind == D_COMP ? markup_at(t, d.body, d.e) : d.e;
        for (size_t j = d.body; j < d.e; j++) {
            bool call = t.compare(j, 5, "can(\"") == 0, attr = d.kind == D_COMP && t.compare(j, 12, "permission=\"") == 0;
            if ((!call && !attr) || word_char(t[j - 1])) continue;
            size_t s = t.find('"', j) + 1, q = t.find('"', s);
            if (q == std::string::npos || q >= d.e) continue;
            const std::string key = t.substr(s, q - s);
            check_permission(m, texts, key, j);
            if (call) { permission_use(uses, m, d, key, j > markup ? "jsx_flow" : "component_body", "can()", j); continue; }
            const std::string tag = tag_around(t, d.body, j);
            permission_use(uses, m, d, key, isupper(static_cast<unsigned char>(tag[0])) ? "jsx_component" : "jsx_tag", "<" + tag + " permission>", j);
        }
    }
}

/* ================= Writing ================= */

static std::string quoted(const std::string &s) { std::string o = "\""; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o + "\""; }

/* A type that every file knows, written so that it means the same everywhere; "" when only its own file knows it */
static std::string known_type(const std::string &type, const std::set<std::string> &words) {
    static const char *const CPP[] = {"const", "char", "int", "long", "short", "unsigned", "signed", "double", "float", "bool", "void", "std", "lyn", nullptr};
    static const char *const STD[] = {"string", "string_view", "vector", "map", "set", "unordered_map", "unordered_set", "optional", "pair", "deque", "array", "tuple", "size_t", "int64_t", "int32_t", "int16_t", "int8_t", "uint64_t", "uint32_t", "uint16_t", "uint8_t", "ptrdiff_t", "time_t", "function", nullptr};
    static const char *const LYN[] = {"Json", "Request", "Response", "Job", "App", "Node", "Props", nullptr};
    std::string o;
    for (size_t i = 0; i < type.size();) {
        if (!word_char(type[i])) { o += type[i++]; continue; }
        size_t e = word_end(type, i, type.size());
        std::string w = type.substr(i, e - i);
        bool qualified = i >= 2 && type[i - 1] == ':' && type[i - 2] == ':';
        if (!qualified && has_word(STD, w)) o += "std::" + w;
        else if (!qualified && has_word(LYN, w)) o += "lyn::" + w;
        else if (has_word(CPP, w) || isdigit(static_cast<unsigned char>(w[0])) || (qualified && (has_word(STD, w) || has_word(LYN, w))) || words.count(w)) o += w;
        else return "";
        i = e;
    }
    return o;
}

static void announce(const Decl &d, bool defaults, const std::set<std::string> &words, std::string &o) {
    std::string ret = known_type(d.proto.ret, words), ps;
    if (ret.empty()) return;
    for (const Param &p : d.proto.params) {
        std::string ty = known_type(p.type, words);
        if (ty.empty()) return;
        ps += (ps.empty() ? "" : ", ") + ty + (defaults && !p.def.empty() ? " " + (p.name.empty() ? "" : p.name) + " = " + p.def : "");
    }
    o += (d.ns.empty() ? "" : "namespace " + d.ns + " { ") + ret + " " + d.name + "(" + ps + ");" + (d.ns.empty() ? "" : " }") + "\n";
}

static std::string names_of_others(Module &m, const std::set<std::string> &words) {
    std::string o;
    std::set<std::string> used;
    const std::string &t = m.src.text;
    for (size_t i = 0; i < t.size();) { size_t j = skip(t, i, t.size()); if (j != i) { i = j; continue; } if (word_char(t[i])) { j = word_end(t, i, t.size()); used.insert(t.substr(i, j - i)); i = j; } else i++; }
    std::set<std::string> above = words; /* this stands above the types of the file itself */
    for (const std::string &x : m.own_types) above.erase(x);
    for (Decl &d : m.d) if (d.kind == D_FN && !d.hidden && !words.count(d.name)) announce(d, false, above, o); /* so that it can stand below what uses it */
    for (Module &x : m.pr->m) {
        if (&x == &m) continue;
        for (Decl &d : x.d) if (d.kind == D_FN && !d.hidden && used.count(d.name) && !words.count(d.name)) announce(d, true, words, o);
        for (const std::string &s : x.spaces) if (!s.empty()) o += "namespace " + s + " {}\n"; /* using namespace works, also for components alone */
    }
    return o;
}

static void write_wrappers(const Decl &d, std::string &o) {
    const std::vector<Param> &ps = d.proto.params;
    const std::string n = "extern \"C\" LynVal *__lyn_";
    if (has(d, "Init")) { o += "extern \"C\" void __lyn_init_" + d.sym + "(LynApp *app){lyn::rt::init(app,[&](lyn::App& __a){(void)__a;" + d.name + "(" + (ps.empty() ? "" : "__a") + ");});}\n"; return; }
    if (has(d, "Job")) {
        std::string a;
        for (const Param &p : ps) a += (a.empty() ? "" : ",") + std::string(type_base(p.type) == "Job" ? "__j" : "__j.payload");
        o += n + "job_" + d.sym + "(LynReqCtx *rc,const LynVal *payload,int64_t id,const char *lease){return lyn::rt::job(rc,payload,id,lease,[&](const lyn::Job& __j){(void)__j;return " + d.name + "(" + a + ");});}\n";
        return;
    }
    size_t most = 0, least = 0;
    for (const Param &p : ps) if (!is_request(p.type)) { most++; if (p.def.empty()) least = most; }
    /* The values are read one after the other, so that every compiler names the same one of two wrong ones (GCC reads the
     * arguments of a call from the last to the first) */
    auto call = [&](size_t count) {
        std::string a, read;
        size_t k = 0;
        for (const Param &p : ps) {
            if (is_request(p.type)) { a += (a.empty() ? "" : ",") + std::string("__a.req"); continue; }
            if (k >= count) break;
            const std::string v = "__v" + std::to_string(k), at = std::to_string(k++) + ",\"" + p.name + "\"";
            if (!a.empty()) a += ",";
            if (takes_all(d)) { a += "__a.all()"; continue; }
            a += "std::move(" + v + ")";
            if (p.def.empty()) read += "auto " + v + "=__a.at<" + p.type + ">(" + at + ");";
            else read += "auto " + v + "=__a.at_or<" + p.type + ">(" + at + ",[&]()->std::remove_cvref_t<" + p.type + ">{return " + p.def + ";});"; /* the console leaves one out in the middle */
        }
        return read + "return " + d.name + "(" + a + ");";
    };
    if (has(d, "Endpoint")) o += n + "ep_" + d.sym + "(LynReqCtx *rc){return lyn::rt::endpoint(rc,[&](lyn::rt::Args& __a){(void)__a;" + call(0) + "});}\n";
    o += n + "rpc_" + d.sym + "(LynReqCtx *rc,const LynVal *args){return lyn::rt::rpc(rc,args,[&](lyn::rt::Args& __a){(void)__a;";
    for (size_t k = least; k < most; k++) o += "if(__a.count()<=" + std::to_string(k) + "){" + call(k) + "}";
    o += call(most) + "});}\n";
}

/* 5, 2.5, true or "text" as a value; nullptr for anything else */
static LynVal *literal(const std::string &s) {
    if (s == "true" || s == "false") return lyn_bool(s == "true");
    LynVal *v = s[0] == '"' || s[0] == '-' || isdigit(static_cast<unsigned char>(s[0])) ? lyn_json_parse(s.c_str(), nullptr, 0) : nullptr;
    if (!v || v->type == LYN_INT || v->type == LYN_DOUBLE || v->type == LYN_STR) return v;
    lyn_free(v);
    return nullptr;
}

/* std::string order_tickets(int quantity) */
static std::string signature_of(const Proto &p) {
    std::string o;
    for (const Param &q : p.params) o += (o.empty() ? "" : ", ") + q.type + (q.name.empty() ? "" : " " + q.name) + (q.def.empty() ? "" : " = " + q.def);
    return p.ret + " " + p.name + "(" + o + ")";
}

static LynVal *params_of(const Proto &p) {
    LynVal *out = lyn_arr();
    for (const Param &q : p.params) {
        if (is_request(q.type) || type_base(q.type) == "App" || type_base(q.type) == "Job") continue;
        LynVal *o = lyn_obj();
        std::string b = type_base(q.type);
        const bool maybe = b.compare(0, 9, "optional<") == 0 && b.back() == '>';
        const std::string type = maybe ? b.substr(9, b.size() - 10) : q.type;
        char k = type_kind(type);
        if (maybe) b = type_base(type);
        bool whole = k && strchr("iluU", k);
        lyn_obj_set_str(o, "name", q.name.c_str());
        lyn_obj_set_str(o, "type", whole ? "int" : k == 'd' ? "float" : k == 'b' ? "bool" : k == 's' || k == 'c' ? "string" : "any");
        if (whole) {
            lyn_obj_set_int(o, "bits", k == 'l' || k == 'U' ? 64 : b.find("16") != std::string::npos || b == "short" ? 16 : b.find("int8") != std::string::npos ? 8 : 32);
            lyn_obj_set_bool(o, "unsigned", k == 'u' || k == 'U' || b[0] == 'u');
        }
        lyn_obj_set_bool(o, "optional", !q.def.empty());
        if (maybe) lyn_obj_set_bool(o, "nullable", true);
        if (LynVal *v = !q.def.empty() && k ? literal(q.def) : nullptr) lyn_obj_set(o, "default", v); /* what the console's form shows */
        lyn_arr_push(out, o);
    }
    return out;
}

static LynVal *base_of(Module &m, const Decl &d) {
    LynVal *o = lyn_obj(), *anns = lyn_clone(d.anns);
    for (size_t i = 0; i < anns->u.o.len; i++) lyn_obj_del(anns->u.o.entries[i].val, "_pos");
    lyn_obj_set_str(o, "name", d.qname.c_str());
    lyn_obj_set_str(o, "short", d.name.c_str());
    lyn_obj_set_str(o, "sym", d.sym.c_str());
    lyn_obj_set_str(o, "file", m.src.path.c_str());
    lyn_obj_set_int(o, "line", m.src.line(d.name_at));
    lyn_obj_set_str(o, "doc", d.doc.c_str());
    lyn_obj_set(o, "annotations", anns);
    return o;
}

static void describe_fn(Module &m, const Decl &d, LynVal *ast) {
    const LynVal *an = d.anns, *ep = lyn_obj_get(lyn_obj_get(an, "Endpoint"), "_args"), *ad = lyn_obj_get(an, "Admin"), *pm = lyn_obj_get(an, "Permission");
    LynVal *params = takes_all(d) ? lyn_arr() : params_of(d.proto);
    if (lyn_obj_has(an, "Init")) { LynVal *o = base_of(m, d); lyn_arr_push(lyn_obj_get(ast, "inits"), o); }
    if (lyn_obj_has(an, "Job")) {
        LynVal *o = base_of(m, d);
        lyn_obj_set_str(o, "type", lyn_as_str(lyn_arr_get(lyn_obj_get(lyn_obj_get(an, "Job"), "_args"), 0), ""));
        lyn_obj_set_str(o, "fn", d.qname.c_str());
        lyn_arr_push(lyn_obj_get(ast, "jobs"), o);
    }
    if (lyn_obj_has(an, "Scheduled")) {
        LynVal *o = base_of(m, d);
        const LynVal *when = lyn_obj_get(an, "Scheduled");
        const char *cron = lyn_as_str(lyn_arr_get(lyn_obj_get(when, "_args"), 0), "");
        lyn_obj_set_str(o, "cron", cron);
        if (!lyn_cron_valid(cron)) { /* no error: the app starts, and the other tasks run */
            lyn_obj_set_int(o, "line", m.src.line(static_cast<size_t>(lyn_obj_get_int(when, "_pos", static_cast<int64_t>(d.name_at)))));
            lyn_obj_set_str(o, "problem", ("@Scheduled(\"" + std::string(cron).substr(0, 100) + "\") isn't a time: minute hour day month weekday. " + d.name + " doesn't run").c_str());
        }
        lyn_obj_set_str(o, "fn", d.qname.c_str());
        lyn_arr_push(lyn_obj_get(ast, "scheduled"), o);
    }
    if (pm && (lyn_obj_has(pm, "label") || lyn_obj_has(pm, "group"))) { LynVal *c = lyn_clone(pm); lyn_obj_del(c, "_pos"); lyn_arr_push(lyn_obj_get(ast, "permissions"), c); }
    if (ep) {
        LynVal *o = base_of(m, d);
        lyn_obj_set_str(o, "method", lyn_as_str(lyn_arr_get(ep, 0), "GET"));
        lyn_obj_set_str(o, "path", lyn_as_str(lyn_arr_get(ep, 1), "/"));
        lyn_obj_set_str(o, "fn", d.qname.c_str());
        lyn_obj_set(o, "params", lyn_clone(params));
        lyn_arr_push(lyn_obj_get(ast, "endpoints"), o);
    }
    if (d.guarded || ad || lyn_obj_has(an, "Scheduled") || lyn_obj_has(an, "Service")) {
        LynVal *o = base_of(m, d);
        lyn_obj_set_str(o, "wire", d.wire.c_str());
        lyn_obj_set_bool(o, "browser", d.guarded && d.called);
        lyn_obj_set_str(o, "signature", signature_of(d.proto).c_str());
        lyn_obj_set(o, "params", lyn_clone(params));
        lyn_obj_set_bool(o, "takesAll", takes_all(d));
        lyn_arr_push(lyn_obj_get(ast, "functions"), o);
    }
    if (ad) {
        LynVal *o = base_of(m, d);
        static const char *const COPY[] = {"confirm", "submitLabel", "groupOrder", NULL};
        const char *title = lyn_obj_get_str(ad, "title", lyn_obj_get_str(ad, "label", d.name.c_str()));
        const char *type = lyn_obj_get_str(ad, "type", lyn_obj_get_str(ad, "renderer", lyn_obj_get_str(ad, "kind", "table")));
        lyn_obj_set_str(o, "fn", d.qname.c_str());
        lyn_obj_set_str(o, "group", lyn_obj_get_str(ad, "group", "General"));
        lyn_obj_set_str(o, "label", title);
        lyn_obj_set_str(o, "title", title);
        lyn_obj_set_str(o, "description", lyn_obj_get_str(ad, "description", d.doc.c_str()));
        lyn_obj_set_str(o, "renderer", type);
        lyn_obj_set_str(o, "type", type);
        lyn_obj_set_str(o, "icon", lyn_obj_get_str(ad, "icon", ""));
        lyn_obj_set_int(o, "order", lyn_obj_get_int(ad, "order", 100));
        lyn_obj_set_bool(o, "danger", lyn_obj_get_bool(ad, "danger", false));
        for (int i = 0; COPY[i]; i++) if (lyn_obj_has(ad, COPY[i])) lyn_obj_set(o, COPY[i], lyn_clone(lyn_obj_get(ad, COPY[i])));
        lyn_obj_set_str(o, "kind", ep ? "endpoint" : d.guarded ? "rpc" : "admin_rpc");
        lyn_obj_set_str(o, "method", ep ? lyn_as_str(lyn_arr_get(ep, 0), "GET") : "POST");
        if (ep) lyn_obj_set_str(o, "path", lyn_as_str(lyn_arr_get(ep, 1), "/"));
        lyn_obj_set(o, "params", lyn_clone(params));
        lyn_arr_push(lyn_obj_get(ast, "admin"), o);
    }
    lyn_free(params);
}


static void write_module(Module &m, LynCompileResult *res, const std::set<std::string> &words) {
    const std::string &t = m.src.text;
    std::string o = "/* Made by lyncpp from the .lyncpp file below */\n#include \"lyn/rt.hpp\"\n", js;
    size_t p = 0, inc = m.after_includes;
    auto line = [&](size_t pos) { return "\n#line " + std::to_string(m.src.line(pos)) + " " + quoted(m.src.path) + "\n"; };
    auto upto = [&](size_t e) {
        if (p < inc && e >= inc) { o += line(p) + t.substr(p, inc - p) + "\n#line 1 \"names of other files\"\n" + names_of_others(m, words); p = inc; }
        if (p >= e) return;
        std::string ns;
        for (const Decl &d : m.d) if (d.s >= p) { ns = d.ns; break; }
        o += line(p) + plain_text(m, p, e, ns);
        p = e;
    };
    if (!inc) o += "#line 1 \"names of other files\"\n" + names_of_others(m, words);
    for (Decl &d : m.d) {
        if (d.kind == D_FN) {
            if (!d.anns->u.o.len) continue;
            upto(d.e);
            o += "\n";
            write_wrappers(d, o);
            describe_fn(m, d, res->ast);
            continue;
        }
        upto(d.s);
        CompOut c;
        o += line(d.s);
        compile_component(m, d, c);
        d.ctx = c.contexts;
        o += c.cpp;
        o += "extern \"C\" char *__lyn_comp_" + d.sym + "(LynReqCtx *rc,const LynVal *props,const char *children){return lyn::rt::run(rc,\"" + d.qname + "\",props,children,&__comp_" + d.sym + ");}\n";
        if (c.kinds) o += "extern \"C\" const char *__lyn_kinds_" + d.sym + "(){return __K_" + d.sym + ";}\n";
        js += c.js;
        p = d.e;
        LynVal *cm = base_of(m, d);
        lyn_obj_set_bool(cm, "is_reactive", !c.js.empty());
        lyn_obj_set_str(cm, "js", c.js.c_str());
        lyn_obj_set_int(cm, "kinds", c.kinds);
        lyn_obj_set_bool(cm, "needs_blocks", c.blocks);
        lyn_obj_set_bool(cm, "needs_context", c.context);
        lyn_obj_set_bool(cm, "needs_server", c.server);
        lyn_obj_set_bool(cm, "needs_live", c.live);
        lyn_arr_push(lyn_obj_get(res->ast, "components"), cm);
        const LynVal *pm = lyn_obj_get(d.anns, "Permission");
        if (pm && (lyn_obj_has(pm, "label") || lyn_obj_has(pm, "group"))) { LynVal *x = lyn_clone(pm); lyn_obj_del(x, "_pos"); lyn_arr_push(lyn_obj_get(res->ast, "permissions"), x); }
    }
    upto(t.size());
    o += "\n";
    res->c_src = lyn_strdup(o.c_str());
    res->js_src = lyn_strdup(js.c_str());
}

LynCompileResult **compile_all(const char *root, const char *const *paths, const char *const *sources, size_t n, const char *const *helpers, size_t nh, bool alone,
                               const std::function<void(Project &)> &look) {
    static std::mutex one_at_a_time; /* the headers read and the root are kept between the files */
    std::lock_guard<std::mutex> hold(one_at_a_time);
    LynCompileResult **out = static_cast<LynCompileResult **>(calloc(n + 1, sizeof(*out)));
    auto keep = std::make_unique<Project>();
    Project &pr = *keep;
    pr.alone = alone;
    g_root = root ? root : "";
    g_headers = Headers();
    std::vector<std::set<std::string>> words(n);
    static const char *const LISTS[] = {"components", "functions", "endpoints", "inits", "jobs", "scheduled", "permissions", "permissionUses", "admin", nullptr};
    for (size_t i = 0; i < n; i++) {
        pr.m.emplace_back();
        Module &m = pr.m.back();
        out[i] = static_cast<LynCompileResult *>(calloc(1, sizeof(LynCompileResult)));
        out[i]->errors = lyn_arr();
        out[i]->ast = lyn_obj();
        for (int k = 0; LISTS[k]; k++) lyn_obj_set(out[i]->ast, LISTS[k], lyn_arr());
        bool ok = true;
        m.src.path = paths[i];
        m.src.text = sources && sources[i] ? std::string(sources[i]) : read_text(paths[i], &ok);
        m.src.errors = out[i]->errors;
        m.pr = &pr;
        m.index = static_cast<int>(i);
        if (m.src.text.compare(0, 3, "\xEF\xBB\xBF") == 0) m.src.text.replace(0, 3, "   ");
        size_t zero = m.src.text.find('\0');
        if (!ok) m.src.error(0, "FILE", "This file can't be read");
        else if (zero != std::string::npos) { m.src.error(zero, "SYNTAX", "There is a character with the number 0 here. A source file is text"); m.src.text.clear(); }
        else { Reader r{m, words[i]}; r.scope(0, m.src.text.size(), "", false); if (!lyn_arr_len(m.src.errors)) { } }
    }
    for (Module &m : pr.m) name_decls(m);
    check_names(pr);
    if (!alone) {
        std::set<std::string> said;
        for (size_t i = 0; i < nh; i++) { std::string t = read_text(helpers[i]); texts_of(said, t, 0, t.size()); }
        check_permissions(pr, said, out);
    }
    /* components first: they say which functions the browser calls */
    for (size_t i = 0; i < n; i++) {
        if (lyn_arr_len(pr.m[i].src.errors) && pr.m[i].d.empty()) { out[i]->c_src = lyn_strdup(""); out[i]->js_src = lyn_strdup(""); continue; }
        write_module(pr.m[i], out[i], words[i]);
    }
    for (size_t i = 0; i < n; i++) {
        LynVal *fns = lyn_obj_get(out[i]->ast, "functions");
        for (size_t k = 0; k < lyn_arr_len(fns); k++) {
            LynVal *f = lyn_arr_get(fns, k);
            std::string q = lyn_obj_get_str(f, "name", "");
            for (const Decl &d : pr.m[i].d) {
                if (d.qname != q || d.kind != D_FN || !d.anns->u.o.len) continue;
                LynVal *callers = lyn_arr();
                for (const std::string &c : d.callers) lyn_arr_push(callers, lyn_str(c.c_str()));
                lyn_obj_set_bool(f, "browser", d.guarded && d.called);
                lyn_obj_set(f, "callers", callers);
            }
        }
        lyn_obj_set_str(out[i]->ast, "file", paths[i]);
        std::string ns;
        for (const Decl &d : pr.m[i].d) if (!d.ns.empty()) { ns = replace_all(d.ns, "::", "."); break; }
        lyn_obj_set_str(out[i]->ast, "namespace", ns.c_str());
        out[i]->ok = lyn_arr_len(out[i]->errors) == 0;
    }
    if (look) look(pr);
    for (Module &m : pr.m) for (Decl &d : m.d) lyn_free(d.anns);
    return out;
}

/* ================= Another namespace, for what Studio installs ================= */

/* source with the namespace of its first component called ns; "" with why when that can't be done */
static std::string in_namespace(const std::string &source, const std::string &file, const std::string &ns, std::string &why) {
    LynVal *errors = lyn_arr();
    auto pr = std::make_unique<Project>();
    pr->alone = true;
    pr->m.emplace_back();
    Module &m = pr->m.back();
    m.pr = pr.get();
    m.src.path = file;
    m.src.text = source;
    m.src.errors = errors;
    std::set<std::string> words;
    Reader r{m, words};
    r.scope(0, source.size(), "", false);
    const Decl *comp = nullptr;
    for (const Decl &d : m.d) if (!comp && d.kind == D_COMP) comp = &d;
    const std::string was = comp ? comp->ns : ns, &t = source;
    std::string o;
    if (was == ns) o = source;
    else if (was.empty()) {
        const size_t at = m.after_includes;
        o = t.substr(0, at) + (at ? "\n\n" : "") + "namespace " + ns + " {" + (at < t.size() && t[at] == '\n' ? "" : "\n") + t.substr(at) + (t.empty() || t.back() == '\n' ? "" : "\n") + "\n}  // namespace " + ns + "\n";
    } else {
        bool found = false;
        for (size_t i = 0; i < t.size();) {
            size_t j = skip(t, i, t.size());
            if (j == i && word_char(t[i])) {
                j = word_end(t, i, t.size());
                const bool own = t.compare(i, was.size(), was) == 0 && (i + was.size() >= t.size() || !word_char(t[i + was.size()])) && !(i && t[i - 1] == ':');
                if (own) { /* its header, using namespace a::b; and a::b::Thing */
                    size_t b = i, k = space(t, i + was.size(), t.size());
                    while (b && isspace(static_cast<unsigned char>(t[b - 1]))) b--;
                    const bool said = b >= 9 && t.compare(b - 9, 9, "namespace") == 0;
                    if (said && k < t.size() && t[k] == '{') found = true;
                    if (said || (k + 1 < t.size() && t[k] == ':' && t[k + 1] == ':')) { o += ns; i += was.size(); continue; }
                }
            }
            if (j == i) j = i + 1;
            o.append(t, i, j - i);
            i = j;
        }
        if (!found) { why = file + " can't be moved to the namespace " + ns + ": write its own in one line, namespace " + was + " { ... }"; o.clear(); }
    }
    for (Decl &d : m.d) lyn_free(d.anns);
    lyn_free(errors);
    return o;
}

/* ================= What the C++ compiler says ================= */

/* A name that isn't there, as clang and gcc say it -> in the words of the other messages */
static std::string plain_words(std::string msg) {
    static const std::string GCC = "' is not a member of 'lyn'";
    size_t gcc = msg[0] == '\'' ? msg.find(GCC) : std::string::npos;
    if (gcc != std::string::npos && msg.find('\'', 1) == gcc) msg = "no member named '" + msg.substr(1, gcc - 1) + "' in namespace 'lyn'" + msg.substr(gcc + GCC.size()); /* as clang says it */
    static const struct { const char *before, *after; bool fn; } W[] = {{"use of undeclared identifier '", "", false}, {"'", "' was not declared in this scope", false}, {nullptr, nullptr, false}};
    size_t own = msg.find("lyn: ");
    if (msg.compare(0, 13, "static assert") == 0 && own != std::string::npos) return msg.substr(own + 5);
    if (msg.find("deleted operator '&&'") != std::string::npos || (msg.compare(0, 23, "use of deleted function") == 0 && msg.find("operator&&") != std::string::npos))
        return "Here && would make true or false of the markup, and nothing would be shown. Write condition ? markup : nullptr";
    size_t in_lyn = msg.find("' in namespace 'lyn'"), no_member = msg.find("no member named '");
    for (const char *h : {"state", "context", "live"}) if (no_member == 0 && msg.compare(17, in_lyn - 17, h) == 0) return std::string("lyn::") + h + "(...) stands alone, at the start of a component: auto name = lyn::" + h + "(...)";
    if (no_member == 0 && in_lyn != std::string::npos) return "There is no lyn::" + msg.substr(17, in_lyn - 17) + msg.substr(in_lyn + 20);
    for (int i = 0; W[i].before; i++) {
        size_t n = strlen(W[i].before);
        if (msg.compare(0, n, W[i].before) != 0) continue;
        size_t e = msg.find('\'', n);
        if (e == std::string::npos || msg.compare(e, strlen(W[i].after), W[i].after) != 0) continue;
        std::string name = msg.substr(n, e - n);
        for (const char *h : {"state", "context", "live"}) if (name == h) return std::string("Write lyn::") + h + "(...)";
        std::string o = "There is no " + name + " here";
        size_t near = msg.find("did you mean '", e), q = near == std::string::npos ? near : msg.find('\'', near + 14);
        if (q != std::string::npos && msg.compare(near + 14, 2, "__") != 0) o += ". Did you mean " + msg.substr(near + 14, q - near - 14) + "?";
        return o;
    }
    return msg;
}

struct Where { std::string file; int line = 1, col = 1; bool ok = false; };
static Where where(const std::string &l) { /* file:line:col */
    Where w;
    size_t a = l.rfind(':');
    if (a == std::string::npos || a + 1 >= l.size()) return w;
    auto num = [](const std::string &s) { return !s.empty() && s.find_first_not_of("0123456789") == std::string::npos; };
    std::string last = l.substr(a + 1);
    if (!num(last)) return w;
    size_t b = l.rfind(':', a - 1);
    if (b != std::string::npos && num(l.substr(b + 1, a - b - 1))) { w.file = l.substr(0, b); w.line = atoi(l.substr(b + 1, a - b - 1).c_str()); w.col = atoi(last.c_str()); }
    else { w.file = l.substr(0, a); w.line = atoi(last.c_str()); }
    w.ok = true;
    return w;
}

/* "file:line:col: error: text" -> errors; false when nothing could be read from it. An error in a header of Lyn is
 * shown where the app uses it: clang says that after the error, gcc before it. */
static bool cc_errors(const std::string &said, LynVal *errors) {
    size_t before = lyn_arr_len(errors);
    auto app = [](const std::string &f) { return f.find(".lyn-cache/sdk/") == std::string::npos && f.find("/include/") == std::string::npos && f.find("/lib/") == std::string::npos && f[0] != '<'; };
    Where from; /* the last place of the app that led here */
    LynVal *open = nullptr;
    std::set<std::string> seen;
    for (size_t p = 0; p < said.size();) {
        size_t nl = said.find('\n', p);
        if (nl == std::string::npos) nl = said.size();
        std::string l = said.substr(p, nl - p);
        p = nl + 1;
        size_t e = l.find(": error: "), skip_ = 9;
        size_t fatal = l.find(": fatal error: ");
        if (fatal != std::string::npos) { e = fatal; skip_ = 15; }
        if (e == std::string::npos) {
            size_t r = l.find(":   required from"), note = l.find(": note: ");
            size_t cut = r != std::string::npos ? r : note;
            if (cut == std::string::npos) continue;
            Where w = where(l.substr(0, cut));
            if (!w.ok || !app(w.file)) continue;
            if (r != std::string::npos) from = w;
            else if (open && l.find("requested here") != std::string::npos) { lyn_obj_set_str(open, "file", w.file.c_str()); lyn_obj_set_int(open, "line", w.line); lyn_obj_set_int(open, "col", w.col); open = nullptr; }
            continue;
        }
        Where w = where(l.substr(0, e));
        if (!w.ok) continue;
        std::string msg = plain_words(l.substr(e + skip_));
        size_t flag = msg.find(" [-W");
        if (flag != std::string::npos) msg.resize(flag);
        bool inside = !app(w.file);
        if (inside && from.ok) { w = from; inside = false; }
        from.ok = false;
        std::string key = w.file + ":" + std::to_string(w.line) + msg;
        open = nullptr;
        if (seen.count(key) || lyn_arr_len(errors) > 100) continue;
        seen.insert(key);
        LynVal *o = lyn_obj();
        lyn_obj_set_str(o, "file", w.file.c_str());
        lyn_obj_set_int(o, "line", w.line);
        lyn_obj_set_int(o, "col", w.col);
        lyn_obj_set_str(o, "code", "C++");
        lyn_obj_set_str(o, "message", msg.c_str());
        lyn_arr_push(errors, o);
        if (inside) open = o;
    }
    return lyn_arr_len(errors) > before;
}

} // namespace lynpp

extern "C" {

/* ================= The C++ compiler ================= */

const char *lyn_cc_bin(void) {
    for (const char *n : {"LYN_CXX", "LYN_CC", "CXX"}) { const char *env = getenv(n); if (env && *env) return env; }
    return "c++";
}

static long long cc_file_limit = 0;
void lyn_cc_file_limit(long long bytes) { cc_file_limit = bytes; }
static const char *cc_reads_only = nullptr;
void lyn_cc_reads_only(const char *dir) { cc_reads_only = dir; }

/* Without a shell in between; everything they say goes to outs */
void lyn_run_ccs(char *const *const *argvs, size_t n, int at_once, LynBuf *outs, bool *oks) {
    struct Run { pid_t pid = -1; int fd = -1; size_t i = 0; };
    std::vector<Run> runs;
    size_t next = 0;
    if (at_once < 1) at_once = 1;
    fflush(nullptr);
    while (next < n || !runs.empty()) {
        while (next < n && runs.size() < static_cast<size_t>(at_once)) {
            size_t i = next++;
            int fd[2];
            oks[i] = false;
            if (pipe(fd) != 0) continue;
            fcntl(fd[0], F_SETFD, FD_CLOEXEC);
            fcntl(fd[1], F_SETFD, FD_CLOEXEC);
            pid_t pid = fork();
            if (pid < 0) { close(fd[0]); close(fd[1]); continue; }
            if (pid == 0) {
                if (cc_file_limit) { struct rlimit most = {static_cast<rlim_t>(cc_file_limit), static_cast<rlim_t>(cc_file_limit)}; setrlimit(RLIMIT_FSIZE, &most); }
                setenv("LC_ALL", "C", 1);
                dup2(fd[1], STDOUT_FILENO);
                dup2(fd[1], STDERR_FILENO);
                char why[300] = "";
                if (cc_reads_only && !lyn_sandbox_compiler(cc_reads_only, argvs[i][0], why, sizeof(why))) {
                    fprintf(stderr, "The compiler wasn't started: it can't be kept from other files (%s)\n", why);
                    _exit(127);
                }
                execvp(argvs[i][0], argvs[i]);
                fprintf(stderr, "%s can't be started. Install a C++ compiler, or name one in LYN_CXX\n", argvs[i][0]);
                _exit(127);
            }
            close(fd[1]);
            runs.push_back({pid, fd[0], i});
        }
        std::vector<struct pollfd> p;
        for (const Run &r : runs) p.push_back({r.fd, POLLIN, 0});
        if (p.empty()) continue;
        if (poll(p.data(), static_cast<nfds_t>(p.size()), -1) < 0 && errno != EINTR) break;
        for (size_t k = runs.size(); k-- > 0;) {
            if (!p[k].revents) continue;
            char buf[4096];
            ssize_t got = read(runs[k].fd, buf, sizeof(buf));
            if (got < 0 && errno == EINTR) continue;
            if (got > 0) { lynbuf_append(&outs[runs[k].i], buf, static_cast<size_t>(got)); continue; }
            close(runs[k].fd);
            int st = 0;
            while (waitpid(runs[k].pid, &st, 0) < 0 && errno == EINTR) { }
            oks[runs[k].i] = WIFEXITED(st) && WEXITSTATUS(st) == 0;
            runs.erase(runs.begin() + static_cast<std::ptrdiff_t>(k));
        }
    }
}
bool lyn_run_cc(char *const argv[], LynBuf *out) {
    LynBuf mine;
    lynbuf_init(&mine);
    bool ok = false;
    lyn_run_ccs(&argv, 1, 1, out ? out : &mine, &ok);
    lynbuf_free(&mine);
    return ok;
}

/* _ZN4shop3addEi -> shop::add(int); to free */
char *lyn_cc_name(const char *sym) {
    int st = 0;
    char *s = abi::__cxa_demangle(strncmp(sym, "__Z", 3) == 0 ? sym + 1 : sym, nullptr, nullptr, &st);
    return st == 0 && s ? s : lyn_strdup(sym);
}

LynCompileResult **lyn_compile_files(const char *root, const char *const *paths, const char *const *sources, size_t n, const char *const *helpers, size_t nh) {
    return lynpp::compile_all(root, paths, sources, n, helpers, nh, false, nullptr);
}

static LynCompileResult *alone(const char *path, const char *source) {
    LynCompileResult **all = lynpp::compile_all(nullptr, &path, source ? &source : nullptr, 1, nullptr, 0, true, nullptr), *one = all[0];
    free(all);
    return one;
}
LynCompileResult *lyn_compile_source(const char *source, const char *filename) { return alone(filename ? filename : "App.lyncpp", source ? source : ""); }
LynCompileResult *lyn_compile_file(const char *filepath) { return alone(filepath, nullptr); }

char *lyn_move_to_namespace(const char *source, const char *filename, const char *ns, char *err, size_t cap) {
    std::string why, o = lynpp::in_namespace(source ? source : "", filename ? filename : "", ns, why);
    if (!why.empty()) { snprintf(err, cap, "%s", why.c_str()); return nullptr; }
    return lyn_strdup(o.c_str());
}

void lyn_compile_free(LynCompileResult *res) {
    if (!res) return;
    lyn_free(res->ast);
    free(res->c_src);
    free(res->js_src);
    lyn_free(res->errors);
    free(res);
}

bool lyn_cc_errors(const char *said, LynVal *errors) { return lynpp::cc_errors(said ? said : "", errors); }

} // extern "C"
