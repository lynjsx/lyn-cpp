#include "lynpp_parse.hpp"
#include "lyn_html.h"

#include <array>
#include <functional>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lynpp {

static const int MAX_DEPTH = 160;

static bool sp(char c) { return isspace(static_cast<unsigned char>(c)) != 0; }
static bool dig(char c) { return isdigit(static_cast<unsigned char>(c)) != 0; }
static bool alpha(char c) { return isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; }

std::string fmt(const char *f, ...) {
    va_list ap, ap2;
    va_start(ap, f);
    va_copy(ap2, ap);
    int n = vsnprintf(nullptr, 0, f, ap);
    va_end(ap);
    std::string s(static_cast<size_t>(n > 0 ? n : 0) + 1, '\0');
    vsnprintf(s.data(), s.size(), f, ap2);
    va_end(ap2);
    s.resize(s.size() - 1);
    return s;
}
bool has_word(const char *const *l, const std::string &w) { for (; *l; l++) if (w == *l) return true; return false; }

/* ================= The file ================= */

Nd *Src::nd(Kind k, size_t s, size_t e) { mem.emplace_back(); Nd *n = &mem.back(); n->k = k; n->s = s; n->e = e; return n; }

int Src::line(size_t pos) {
    if (lines.empty()) { lines.push_back(0); for (size_t i = 0; i < text.size(); i++) if (text[i] == '\n') lines.push_back(i + 1); }
    return static_cast<int>(std::upper_bound(lines.begin(), lines.end(), pos) - lines.begin());
}

void Src::verror(size_t pos, const char *code, const char *f, va_list ap) {
    if (lyn_arr_len(errors) >= 200) return; /* enough to go on with; more would only take time */
    char msg[700];
    vsnprintf(msg, sizeof(msg), f, ap);
    if (pos > text.size()) pos = text.size();
    int ln = line(pos);
    LynVal *e = lyn_obj();
    lyn_obj_set_str(e, "file", path.c_str());
    lyn_obj_set_int(e, "line", ln);
    lyn_obj_set_int(e, "col", static_cast<int64_t>(pos - lines[static_cast<size_t>(ln - 1)]) + 1);
    lyn_obj_set_str(e, "code", code);
    lyn_obj_set_str(e, "message", msg);
    for (size_t i = 0; i < lyn_arr_len(errors); i++) if (lyn_equal(lyn_arr_get(errors, i), e)) { lyn_free(e); return; }
    lyn_arr_push(errors, e);
}
void Src::error(size_t pos, const char *code, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    verror(pos, code, f, ap);
    va_end(ap);
}

/* ================= Characters ================= */

bool word_char(char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; }
size_t word_end(const std::string &t, size_t i, size_t e) { while (i < e && word_char(t[i])) i++; return i; }
bool word_is(const std::string &t, size_t i, size_t e, const char *w) {
    size_t n = strlen(w);
    return i + n <= e && t.compare(i, n, w) == 0 && (i + n == e || !word_char(t[i + n]));
}

size_t skip(const std::string &t, size_t i, size_t end) {
    if (i >= end) return end;
    char q = t[i];
    if (dig(q) && (i == 0 || !word_char(t[i - 1]))) { /* 1'000'000 has no characters in it */
        size_t j = i;
        while (j < end && (word_char(t[j]) || t[j] == '.' || (t[j] == '\'' && j + 1 < end && word_char(t[j + 1]) && j > i))) j++;
        return j;
    }
    if (q == '"' && i && t[i - 1] == 'R') { /* R"x( ... )x" */
        size_t o = i + 1;
        while (o < end && t[o] != '(' && o - i < 18 && t[o] != '\n') o++;
        if (o < end && t[o] == '(') {
            std::string close = ")" + t.substr(i + 1, o - i - 1) + "\"";
            size_t c = t.find(close, o);
            return c == std::string::npos || c + close.size() > end ? end : c + close.size();
        }
    }
    if (q == '"' || q == '\'') {
        for (i++; i < end && t[i] != q; i++) {
            if (t[i] == '\\') i++;
            else if (t[i] == '\n') return i; /* no string goes over the end of a line */
        }
        return i < end ? i + 1 : end;
    }
    if (q == '/' && i + 1 < end && t[i + 1] == '/') { while (i < end && t[i] != '\n') i++; return i; }
    if (q == '/' && i + 1 < end && t[i + 1] == '*') {
        for (i += 2; i + 1 < end; i++) if (t[i] == '*' && t[i + 1] == '/') return i + 2;
        return end;
    }
    return i;
}

size_t space(const std::string &t, size_t i, size_t end) {
    for (;;) {
        while (i < end && (sp(t[i]) || (t[i] == '\\' && i + 1 < end && t[i + 1] == '\n'))) i++;
        if (i + 1 < end && t[i] == '/' && (t[i + 1] == '/' || t[i + 1] == '*')) { i = skip(t, i, end); continue; }
        return i;
    }
}

void trim(const std::string &t, size_t &s, size_t &e) {
    s = space(t, s, e);
    /* comments at the end: go through from the front, so that // in a string is none */
    size_t last = s;
    for (size_t i = s; i < e;) {
        if (sp(t[i])) { i++; continue; }
        size_t j = skip(t, i, e);
        bool comment = j != i && t[i] == '/';
        i = j == i ? i + 1 : j;
        if (!comment) last = i;
    }
    e = last;
}

/* Is the < at i the start of markup? It stands where a value is expected, and a name or > follows. */
bool starts_markup(const std::string &t, size_t i, size_t end, size_t from) {
    if (i + 1 >= end || t[i] != '<' || !(alpha(t[i + 1]) || t[i + 1] == '>')) return false;
    size_t j = i;
    while (j > from && sp(t[j - 1])) j--;
    if (j == from) return true;
    if (strchr("(,?:;=&|>{}[", t[j - 1])) {
        if (t[j - 1] == ':' && j >= 2 && t[j - 2] == ':') return false;
        if (t[j - 1] == '>' && j >= 2 && t[j - 2] == '>') return false;
        return true;
    }
    return j >= from + 6 && t.compare(j - 6, 6, "return") == 0 && (j == from + 6 || !word_char(t[j - 7]));
}

size_t angle_end(const std::string &t, size_t i, size_t end) {
    int depth = 0;
    for (size_t j = i; j < end;) {
        char c = t[j];
        if (c == '<') { depth++; j++; continue; }
        if (c == '>') { j++; if (--depth == 0) return j; continue; }
        if (c == '(' || c == '[') { /* std::function<int(int)>, std::array<int, 3> */
            int d = 0;
            size_t k = j;
            for (; k < end; k++) { if (strchr("([", t[k]) && t[k]) d++; else if (strchr(")]", t[k]) && t[k] && --d == 0) break; }
            if (k >= end) return i;
            j = k + 1;
            continue;
        }
        if (!(word_char(c) || sp(c) || strchr(":,*&.", c)) || j - i > 2000) return i;
        j++;
    }
    return i;
}

static const char *const CV[] = {"const", "constexpr", "static", "volatile", "typename", "mutable", "inline", "thread_local", "struct", "class", "enum", nullptr};
static const char *const BASIC[] = {"unsigned", "signed", "long", "short", "int", "char", "double", "float", "bool", "void", "auto", "wchar_t", "char8_t", "char16_t", "char32_t", nullptr};
static const char *const RESERVED[] = {"if", "else", "for", "while", "do", "return", "break", "continue", "throw", "try", "catch", "switch", "case", "default", "goto", "new", "delete",
    "using", "typedef", "namespace", "template", "operator", "public", "private", "protected", "sizeof", "co_await", "co_return", "co_yield", "this", "friend", "union", "requires",
    "static_cast", "dynamic_cast", "const_cast", "reinterpret_cast", "true", "false", "nullptr", "and", "or", "not", nullptr};

static size_t qualified(const std::string &t, size_t i, size_t end) { /* a::b<c>::d */
    size_t st = i;
    if (i + 1 < end && t[i] == ':' && t[i + 1] == ':') i = space(t, i + 2, end);
    for (;;) {
        size_t e = word_end(t, i, end);
        if (e == i || dig(t[i]) || has_word(RESERVED, t.substr(i, e - i))) return st;
        i = e;
        size_t j = space(t, i, end);
        if (j < end && t[j] == '<') { size_t k = angle_end(t, j, end); if (k != j) { i = k; j = space(t, i, end); } }
        if (j + 1 < end && t[j] == ':' && t[j + 1] == ':') { i = space(t, j + 2, end); continue; }
        return i;
    }
}

size_t type_end(const std::string &t, size_t i, size_t end) {
    size_t st = i, last = i;
    bool base = false;
    while (i < end) {
        size_t e = word_end(t, i, end);
        std::string w = t.substr(i, e - i);
        if (e > i && has_word(CV, w)) { i = space(t, e, end); if (base) last = e; continue; }
        if (e > i && has_word(BASIC, w)) { base = true; last = e; i = space(t, e, end); continue; }
        if (!base && (e > i || t[i] == ':')) {
            size_t q = qualified(t, i, end);
            if (q == i) return st;
            base = true; last = q; i = space(t, q, end);
            continue;
        }
        break;
    }
    if (!base) return st;
    while (i < end && (t[i] == '*' || t[i] == '&' || word_is(t, i, end, "const"))) { i = t[i] == 'c' ? i + 5 : i + 1; last = i; i = space(t, i, end); }
    return last;
}

bool lambda_at(const std::string &t, size_t i, size_t end, size_t from) {
    if (i >= end || t[i] != '[') return false;
    size_t j = i;
    while (j > from && sp(t[j - 1])) j--;
    if (j > from && (word_char(t[j - 1]) || t[j - 1] == ')' || t[j - 1] == ']' || t[j - 1] == '"') &&
        !(j >= from + 6 && t.compare(j - 6, 6, "return") == 0 && (j == from + 6 || !word_char(t[j - 7])))) return false;
    if (i + 1 < end && t[i + 1] == '[') return false; /* [[nodiscard]] */
    size_t c = i + 1;
    while (c < end && t[c] != ']') { if (t[c] == ';' || t[c] == '{') return false; c++; }
    c = space(t, c + 1, end);
    return c < end && (t[c] == '(' || t[c] == '{' || t[c] == '<' || word_is(t, c, end, "mutable"));
}

/* ================= Brackets, with markup inside ================= */

size_t match(Src &src, size_t i, size_t end) {
    const std::string &t = src.text;
    size_t from = i;
    int depth = 0;
    while (i < end) {
        char c = t[i];
        if (c == '<' && starts_markup(t, i, end, from)) {
            size_t after = end;
            if (!parse_markup(src, i, end, &after)) return end;
            i = after;
            continue;
        }
        size_t j = skip(t, i, end);
        if (j != i) { i = j; continue; }
        if (c == '(' || c == '[' || c == '{') depth++;
        else if ((c == ')' || c == ']' || c == '}') && --depth == 0) return i;
        i++;
    }
    return end;
}

int distance(const std::string &a, const std::string &b) {
    size_t n = a.size(), m = b.size();
    if (n > 60 || m > 60) return 99;
    int d[62];
    for (size_t j = 0; j <= m; j++) d[j] = static_cast<int>(j);
    for (size_t i = 1; i <= n; i++) {
        int prev = d[0];
        d[0] = static_cast<int>(i);
        for (size_t j = 1; j <= m; j++) {
            int up = d[j], same = prev + (tolower(static_cast<unsigned char>(a[i - 1])) != tolower(static_cast<unsigned char>(b[j - 1])));
            d[j] = std::min({same, d[j] + 1, d[j - 1] + 1});
            prev = up;
        }
    }
    return d[m];
}
std::string nearest(const std::string &word, const std::vector<std::string> &names) {
    std::string best;
    int d = word.size() <= 4 ? 2 : 3;
    for (const auto &n : names) { int x = distance(word, n); if (x < d) { d = x; best = n; } }
    return best;
}

/* ================= Reading values ================= */

static void put_utf8(std::string &b, unsigned long c) {
    if (c < 0x80) b += static_cast<char>(c);
    else if (c < 0x800) { b += static_cast<char>(0xC0 | (c >> 6)); b += static_cast<char>(0x80 | (c & 63)); }
    else if (c < 0x10000) { b += static_cast<char>(0xE0 | (c >> 12)); b += static_cast<char>(0x80 | ((c >> 6) & 63)); b += static_cast<char>(0x80 | (c & 63)); }
    else { b += static_cast<char>(0xF0 | (c >> 18)); b += static_cast<char>(0x80 | ((c >> 12) & 63)); b += static_cast<char>(0x80 | ((c >> 6) & 63)); b += static_cast<char>(0x80 | (c & 63)); }
}

struct Parser {
    Src               &src;
    const std::string &t;
    size_t             pos, end;
    int                depth = 0;
    bool               bad = false;
    std::string        why;
    size_t             why_at = 0;

    Parser(Src &s, size_t from, size_t to) : src(s), t(s.text), pos(from), end(to) {}

    Nd *fail(size_t at, const std::string &m) { if (!bad) { bad = true; why = m; why_at = at; } return nullptr; }
    char pk(size_t off = 0) const { return pos + off < end ? t[pos + off] : '\0'; }
    void ws() { pos = space(t, pos, end); }
    bool see(const char *tok, const char *not_next = nullptr) {
        ws();
        size_t n = strlen(tok);
        if (pos + n > end || t.compare(pos, n, tok) != 0) return false;
        char c = pk(n);
        if (word_char(tok[n - 1]) && word_char(c)) return false;
        return !(not_next && c && strchr(not_next, c));
    }
    bool take(const char *tok, const char *not_next = nullptr) { if (!see(tok, not_next)) return false; pos += strlen(tok); return true; }
    bool want(const char *tok, const char *after) {
        if (bad) return false;
        if (take(tok)) return true;
        ws();
        fail(pos, std::string("Expected ") + tok + " " + after + (pos >= end ? ", and the text ends here" : ""));
        return false;
    }
    std::string word() {
        ws();
        if (!alpha(pk())) return "";
        size_t st = pos;
        pos = word_end(t, pos, end);
        return t.substr(st, pos - st);
    }
    Nd *nd(Kind k, size_t s) { return src.nd(k, s, pos); }
    struct Deep { Parser &p; bool ok; explicit Deep(Parser &q) : p(q), ok(++q.depth <= MAX_DEPTH) { if (!ok) p.fail(p.pos, "This is nested too deeply"); } ~Deep() { p.depth--; } };

    bool hex_at(int n, unsigned long &v) {
        v = 0;
        for (int i = 0; i < n; i++) {
            char c = pk(static_cast<size_t>(i));
            if (!isxdigit(static_cast<unsigned char>(c))) return false;
            v = v * 16 + static_cast<unsigned long>(dig(c) ? c - '0' : tolower(static_cast<unsigned char>(c)) - 'a' + 10);
        }
        pos += static_cast<size_t>(n);
        return true;
    }
    bool escape(std::string &b) { /* pos stands behind the backslash */
        size_t at = pos - 1;
        char c = pk();
        pos++;
        unsigned long v = 0;
        switch (c) {
            case 'n': b += '\n'; return true;
            case 't': b += '\t'; return true;
            case 'r': b += '\r'; return true;
            case 'b': b += '\b'; return true;
            case 'f': b += '\f'; return true;
            case 'v': b += '\v'; return true;
            case 'a': b += '\a'; return true;
            case '\n': return true;
            case 'x': {
                int n = 0;
                while (isxdigit(static_cast<unsigned char>(pk())) && n < 8) { char h = pk(); v = v * 16 + static_cast<unsigned long>(dig(h) ? h - '0' : tolower(static_cast<unsigned char>(h)) - 'a' + 10); pos++; n++; }
                if (!n || v > 255 || !v) break;
                b += static_cast<char>(v); /* one byte */
                return true;
            }
            case 'u': if (!hex_at(4, v)) break; goto put;
            case 'U': if (!hex_at(8, v)) break; goto put;
            default:
                if (c >= '0' && c <= '7') {
                    v = static_cast<unsigned long>(c - '0');
                    for (int i = 0; i < 2 && pk() >= '0' && pk() <= '7'; i++) { v = v * 8 + static_cast<unsigned long>(pk() - '0'); pos++; }
                    if (!v || v > 255) break;
                    b += static_cast<char>(v);
                    return true;
                }
                if (!c || word_char(c)) break;
                b += c;
                return true;
        }
        fail(at, "This escape can't be read");
        return false;
    put:
        if (!v || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) { fail(at, "This character can't be in text"); return false; }
        put_utf8(b, v);
        return true;
    }
    bool one_text(std::string &b, char q) {
        size_t st = pos;
        for (pos++; pk() != q;) {
            if (pos >= end || pk() == '\n') { fail(st, std::string("This text has no closing ") + q + " on its line"); return false; }
            if (pk() == '\\') { pos++; if (!escape(b)) return false; continue; }
            b += pk();
            pos++;
        }
        pos++;
        return true;
    }
    bool raw_text(std::string &b) { /* at the " of R"x(...)x" */
        size_t o = t.find('(', pos), e = skip(t, pos, end);
        if (o == std::string::npos || o >= e) { fail(pos, "This raw string can't be read"); return false; }
        size_t tail = o - pos + 1;
        if (e < o + 1 + tail) { fail(pos, "This raw string has no end"); return false; }
        b += t.substr(o + 1, e - o - 1 - tail);
        pos = e;
        return true;
    }
    Nd *text_lit() {
        size_t st = pos;
        std::string b;
        if (pk() == '\'') {
            if (!one_text(b, '\'')) return nullptr;
            if (b.size() != 1) return fail(st, "A char holds one byte. Write text in \"...\"");
            Nd *n = nd(N_CHR, st);
            n->str = b;
            return n;
        }
        for (;;) { /* "a" "b" is one text */
            if (pk() == 'u' && pk(1) == '8') pos += 2;
            if (pk() == 'R' && pk(1) == '"') { pos++; if (!raw_text(b)) return nullptr; }
            else if (!one_text(b, '"')) return nullptr;
            if (pk() == 's' && pk(1) == 'v' && !word_char(pk(2))) pos += 2;
            else if (pk() == 's' && !word_char(pk(1))) pos++;
            size_t save = pos;
            ws();
            if (pk() == '"' || (pk() == 'R' && pk(1) == '"')) continue;
            pos = save;
            break;
        }
        if (b.find('\0') != std::string::npos) return fail(st, "Text can't hold the character 0");
        Nd *n = nd(N_STR, st);
        n->str = b;
        return n;
    }
    Nd *number() {
        size_t st = pos, e = skip(t, pos, end);
        if (pk() == '.') { e = pos + 1; while (e < end && word_char(t[e])) e++; }
        if (e < end && (t[e] == '+' || t[e] == '-') && e > st && (t[e - 1] == 'e' || t[e - 1] == 'E') && !(t[st] == '0' && st + 1 < end && (t[st + 1] == 'x' || t[st + 1] == 'X'))) e = word_end(t, e + 1, end);
        std::string d;
        for (size_t i = st; i < e; i++) if (t[i] != '\'') d += static_cast<char>(tolower(static_cast<unsigned char>(t[i])));
        pos = e;
        Nd *n = nd(N_NUM, st);
        bool hex = d.compare(0, 2, "0x") == 0, bin = d.compare(0, 2, "0b") == 0;
        bool fl = !hex && !bin && d.find_first_of(".e") != std::string::npos;
        std::string suf;
        while (!d.empty() && strchr(hex ? "ulz" : "ulzf", d.back())) { suf += d.back(); d.pop_back(); }
        char *stop = nullptr;
        if (fl || suf.find('f') != std::string::npos) n->num = strtod(d.c_str(), &stop);
        else {
            int base = hex ? 16 : bin ? 2 : d.size() > 1 && d[0] == '0' ? 8 : 10;
            n->num = static_cast<double>(strtoull(d.c_str() + (hex || bin ? 2 : 0), &stop, base));
            n->whole = true;
            if (n->num > 9007199254740992.0) return fail(st, "This number is too big for the browser: it counts exactly up to 9007199254740992");
        }
        if (!stop || *stop) return fail(st, "This number can't be read");
        return n;
    }

    Nd *params(Nd *n) { /* behind ( */
        while (!see(")") && !bad) {
            size_t at = pos, te = type_end(t, pos, end);
            if (te == pos) return fail(at, "Here goes a parameter: const auto& item");
            Nd *a = src.nd(N_PARAM, at, te);
            a->type = t.substr(at, te - at);
            a->ref = a->type.find('&') != std::string::npos;
            a->konst = a->type.compare(0, 5, "const") == 0;
            pos = te;
            ws();
            if (pk() == '[') { /* auto& [key, value] */ return fail(pos, "Parts of a value can't be named in a parameter: write auto& [a, b] = x; in the body"); }
            a->str = word();
            a->e = pos;
            n->v.push_back(a);
            if (see("=")) return fail(pos, "A parameter of a lambda can't have a default here");
            if (!take(",")) break;
        }
        return want(")", "after the parameters") ? n : nullptr;
    }
    Nd *lambda() {
        size_t st = pos;
        while (pos < end && t[pos] != ']') pos++;
        std::string cap = t.substr(st + 1, pos - st - 1);
        pos++;
        if (cap.find('=') != std::string::npos && cap.find_first_not_of("= \t") != std::string::npos) return fail(st, "A lambda for the browser takes what it needs with [&]");
        Nd *n = nd(N_LAMBDA, st);
        if (see("<")) return fail(pos, "Write auto for the types of a lambda for the browser");
        if (take("(") && !params(n)) return nullptr;
        while (take("mutable") || take("noexcept") || take("constexpr")) {}
        if (take("->")) { ws(); size_t te = type_end(t, pos, end); if (te == pos) return fail(pos, "Here goes the type that the lambda returns"); n->type = t.substr(pos, te - pos); pos = te; }
        ws();
        n->xs = st; n->xe = pos;
        n->b = block();
        n->e = pos;
        return bad ? nullptr : n;
    }
    bool args(Nd *n, const char *close) {
        while (!see(close) && !bad) {
            ws();
            size_t at = pos;
            Nd *x;
            if (*close == '}' && pk() == '.' && alpha(pk(1))) { /* .name = value */
                pos++;
                x = nd(N_FIELD, at);
                x->str = word();
                if (see("{")) x->a = assign(); else { if (!want("=", "after the name")) return false; x->a = assign(); }
                x->e = pos;
            } else x = assign();
            if (!x || bad) return false;
            n->v.push_back(x);
            if (!take(",")) break;
        }
        return want(close, *close == ')' ? "after the values" : "after the items");
    }
    Nd *list(const std::string &type, size_t st) { /* at { */
        pos++;
        Nd *n = nd(N_LIST, st);
        n->type = type;
        if (!args(n, "}")) return nullptr;
        n->e = pos;
        return n;
    }
    Nd *cast(const std::string &type, size_t st, Nd *a) { Nd *n = nd(N_CAST, st); n->type = type; n->a = a; return a ? n : nullptr; }

    /* std::greater<int>() as a value */
    static const char *order_of(const std::string &n) { return n == "std::greater" || n == "std::ranges::greater" ? "$greater" : n == "std::less" || n == "std::ranges::less" ? "$less" : nullptr; }

    Nd *primary() {
        ws();
        size_t st = pos;
        if (st >= end) return fail(st, "Here a value is missing");
        char c = pk();
        if (c == '<') {
            if (!starts_markup(t, pos, end, 0)) return fail(pos, "Here a value is expected, not <");
            size_t after = end;
            Nd *m = parse_markup(src, pos, end, &after);
            if (!m) return fail(st, "The markup here can't be read");
            pos = after;
            return m;
        }
        if (c == '(') {
            /* (int)x */
            size_t in = space(t, pos + 1, end), te = type_end(t, in, end), cl = space(t, te, end);
            if (te > in && cl < end && t[cl] == ')') {
                std::string ty = t.substr(in, te - in);
                size_t nx = space(t, cl + 1, end);
                static const char *const NUM[] = {"int", "long", "double", "float", "bool", "unsigned", "short", "char", "size_t", "std::size_t", "int64_t", "std::int64_t", "int32_t", "uint64_t", "uint32_t", "long long", "unsigned int", nullptr};
                bool value_next = nx < end && (word_char(t[nx]) || t[nx] == '(' || t[nx] == '"' || t[nx] == '\'' || ((t[nx] == '-' || t[nx] == '!') && has_word(NUM, ty)));
                if (value_next && !has_word(RESERVED, t.substr(nx, word_end(t, nx, end) - nx))) { pos = nx; Nd *x = unary(); return x ? cast(ty, st, x) : nullptr; }
            }
            pos++;
            Nd *x = assign();
            if (!x || !want(")", "after the value")) return nullptr;
            Nd *r = src.nd(x->k, 0, 0);
            *r = *x;
            r->paren = true; r->s = st; r->e = pos;
            return r;
        }
        if (c == '"' || c == '\'' || (c == 'R' && pk(1) == '"') || (c == 'u' && pk(1) == '8' && (pk(2) == '"' || pk(2) == 'R'))) return text_lit();
        if (dig(c) || (c == '.' && dig(pk(1)))) return number();
        if (c == '{') return list("", st);
        if (c == '[') { if (lambda_at(t, pos, end, pos)) return lambda(); return fail(st, "Here a value is expected, not ["); }
        if (word_is(t, pos, end, "true")) { pos += 4; return nd(N_TRUE, st); }
        if (word_is(t, pos, end, "false")) { pos += 5; return nd(N_FALSE, st); }
        if (word_is(t, pos, end, "nullptr")) { pos += 7; return nd(N_NULL, st); }
        static const char *const CASTS[] = {"static_cast", "const_cast", "dynamic_cast", "reinterpret_cast", nullptr};
        for (int i = 0; CASTS[i]; i++) {
            if (!word_is(t, pos, end, CASTS[i])) continue;
            if (i) return fail(st, std::string(CASTS[i]) + " can't be repeated in the browser");
            pos = space(t, pos + strlen(CASTS[i]), end);
            size_t ae = pk() == '<' ? angle_end(t, pos, end) : pos;
            if (ae == pos) return fail(pos, "static_cast needs a type in <...>");
            std::string ty = t.substr(pos + 1, ae - pos - 2);
            pos = ae;
            if (!want("(", "after the type")) return nullptr;
            Nd *x = assign();
            if (!x || !want(")", "after the value")) return nullptr;
            return cast(ty, st, x);
        }
        if (word_is(t, pos, end, "this")) return fail(st, "There is no `this` here: use the names of your values");
        size_t te = type_end(t, pos, end);
        if (te == pos) {
            std::string w = alpha(c) ? t.substr(pos, word_end(t, pos, end) - pos) : std::string(1, static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126 ? '?' : c);
            return fail(st, "Here a value is expected, not " + w);
        }
        size_t be = word_end(t, pos, end);
        bool basic = has_word(BASIC, t.substr(pos, be - pos)) || has_word(CV, t.substr(pos, be - pos));
        size_t qe = basic ? te : qualified(t, pos, end);
        size_t nx = space(t, qe, end);
        std::string name = t.substr(st, qe - st);
        if (basic) {
            pos = nx;
            if (pk() == '(') { pos++; if (take(")")) { Nd *z = nd(N_LIST, st); z->type = name; return z; } Nd *x = assign(); if (!x || !want(")", "after the value")) return nullptr; return cast(name, st, x); }
            if (pk() == '{') return list(name, st);
            return fail(st, "Here a value is expected, not " + name);
        }
        /* a name, perhaps with <...>: a template only when ( { or :: follows, otherwise < compares */
        size_t lt = name.find('<');
        if (lt != std::string::npos && !(nx < end && (t[nx] == '(' || t[nx] == '{' || t[nx] == ':'))) {
            qe = st;
            while (true) { qe = word_end(t, qe, end); size_t j = space(t, qe, end); if (j + 1 < end && t[j] == ':' && t[j + 1] == ':') { qe = space(t, j + 2, end); continue; } break; }
            name = t.substr(st, qe - st);
            lt = std::string::npos;
            nx = space(t, qe, end);
        }
        std::string clean;
        for (char x : name) if (!sp(x)) clean += x;
        pos = qe;
        if (nx < end && t[nx] == '{') { /* Form{...}; not the { of a block: `if (a) {` never comes here, its ( ) ends first */
            pos = nx;
            Nd *l = list(clean, st);
            const char *by = l && l->v.empty() ? order_of(clean.substr(0, clean.find('<'))) : nullptr;
            if (by) { l->k = N_ID; l->str = by; l->type.clear(); }
            return l;
        }
        Nd *n = nd(N_ID, st);
        n->str = clean;
        if (clean.compare(0, 2, "::") == 0) n->str = clean.substr(2);
        lt = n->str.find('<');
        if (lt != std::string::npos && n->str.back() == '>') { n->type = n->str.substr(lt + 1, n->str.size() - lt - 2); n->str = n->str.substr(0, lt); }
        return n;
    }
    Nd *postfix(Nd *x) {
        while (x && !bad) {
            size_t before = pos;
            ws();
            char c = pk();
            if ((c == '.' && pk(1) != '.' && pk(1) != '*') || (c == '-' && pk(1) == '>')) {
                pos += c == '.' ? 1 : 2;
                size_t at = pos;
                std::string w = word();
                if (w.empty()) return fail(at, "Here goes a name: value.name");
                Nd *m = nd(N_MEMBER, x->s);
                m->a = x; m->str = w; m->arrow = c == '-';
                size_t j = space(t, pos, end);
                if (j < end && t[j] == '<') { size_t k = angle_end(t, j, end); size_t q = space(t, k, end); if (k != j && q < end && t[q] == '(') { m->type = t.substr(j + 1, k - j - 2); pos = k; m->e = pos; } }
                x = m;
            } else if (c == '[') {
                pos++;
                Nd *i = assign();
                if (!i || !want("]", "after the place in the list")) return nullptr;
                Nd *m = nd(N_INDEX, x->s);
                m->a = x; m->b = i;
                x = m;
            } else if (c == '(') {
                pos++;
                Nd *m = nd(N_CALL, x->s);
                m->a = x;
                if (!args(m, ")")) return nullptr;
                m->e = pos;
                if (x->k == N_ID && m->v.empty() && order_of(x->str)) { m->k = N_ID; m->str = order_of(x->str); m->a = nullptr; }
                else if (x->k == N_ID && m->v.size() <= 1) { /* int64_t(x) */
                    static const char *const WHOLE[] = {"size_t", "std::size_t", "int64_t", "std::int64_t", "uint64_t", "std::uint64_t", "int32_t", "std::int32_t", "uint32_t", "std::uint32_t", "int16_t", "std::int16_t", "ptrdiff_t", "std::ptrdiff_t", nullptr};
                    if (has_word(WHOLE, x->str)) { m->k = m->v.empty() ? N_LIST : N_CAST; m->type = x->str; m->a = m->v.empty() ? nullptr : m->v[0]; m->v.clear(); }
                }
                x = m;
            } else if ((c == '+' && pk(1) == '+') || (c == '-' && pk(1) == '-')) {
                pos += 2;
                Nd *m = nd(N_POST, x->s);
                m->a = x; m->op = c == '+' ? "++" : "--";
                x = m;
            } else { pos = before; break; }
        }
        return x;
    }
    Nd *unary() {
        Deep d(*this);
        if (!d.ok) return nullptr;
        ws();
        size_t st = pos;
        static const struct { const char *t, *no; Kind k; } U[] = {{"!", "=", N_NOT}, {"++", nullptr, N_PRE}, {"--", nullptr, N_PRE}, {"-", nullptr, N_NEG}, {"+", nullptr, N_POS},
            {"~", nullptr, N_BITNOT}, {"*", nullptr, N_DEREF}, {"&", "&", N_ADDR}, {"not", nullptr, N_NOT}, {nullptr, nullptr, N_NOT}};
        for (int i = 0; U[i].t; i++) {
            if (!take(U[i].t, U[i].no)) continue;
            Nd *n = nd(U[i].k, st);
            n->op = U[i].t;
            n->a = unary();
            n->e = pos;
            return bad ? nullptr : n;
        }
        return postfix(primary());
    }
    struct Bin { const char *t, *no; int level; Kind k; };
    Nd *binary(int min) {
        static const Bin BIN[] = {{"||", nullptr, 1, N_OR}, {"or", nullptr, 1, N_OR}, {"&&", nullptr, 2, N_AND}, {"and", nullptr, 2, N_AND}, {"|", "=", 3, N_BIN}, {"^", "=", 4, N_BIN}, {"&", "=", 5, N_BIN},
            {"==", nullptr, 6, N_BIN}, {"!=", nullptr, 6, N_BIN}, {"<=>", nullptr, 8, N_BIN}, {"<<", "=", 9, N_BIN}, {">>", "=", 9, N_BIN}, {"<=", nullptr, 7, N_BIN}, {">=", nullptr, 7, N_BIN},
            {"<", nullptr, 7, N_BIN}, {">", nullptr, 7, N_BIN}, {"+", "=+", 10, N_BIN}, {"-", "=->", 10, N_BIN}, {"*", "=", 11, N_BIN}, {"/", "=", 11, N_BIN}, {"%", "=", 11, N_BIN}, {nullptr, nullptr, 0, N_BIN}};
        Deep d(*this);
        if (!d.ok) return nullptr;
        Nd *l = unary();
        int chain = 0;
        while (l && !bad) {
            const Bin *b = nullptr;
            size_t save = pos;
            for (int i = 0; BIN[i].t && !b; i++) if (see(BIN[i].t, BIN[i].no)) b = &BIN[i];
            if (!b || b->level < min) { pos = save; break; }
            if (++chain > 3000) return fail(pos, "This expression is too long");
            pos += strlen(b->t);
            Nd *r = binary(b->level + 1);
            if (!r) break;
            Nd *n = nd(b->k, l->s);
            n->a = l; n->b = r; n->op = b->k == N_OR ? "||" : b->k == N_AND ? "&&" : b->t;
            l = n;
        }
        return bad ? nullptr : l;
    }
    Nd *assign() {
        if (bad) return nullptr;
        Deep d(*this);
        if (!d.ok) return nullptr;
        ws();
        size_t st = pos;
        Nd *x = binary(1);
        if (!x) return nullptr;
        if (see("?")) {
            pos++;
            Nd *n = nd(N_COND, st);
            n->a = x;
            n->b = assign();
            if (n->b && want(":", "of the condition (a ? b : c)")) n->c = assign();
            n->e = pos;
            return bad ? nullptr : n;
        }
        static const char *const A[] = {"=", "+=", "-=", "*=", "/=", "%=", "|=", "&=", "^=", "<<=", ">>=", nullptr};
        for (int i = 0; A[i]; i++) {
            if (!see(A[i], i ? nullptr : "=")) continue;
            if (x->k != N_ID && x->k != N_MEMBER && x->k != N_INDEX && x->k != N_DEREF && x->k != N_CALL) return fail(pos, "Nothing can be put into this. A comparison is ==");
            pos += strlen(A[i]);
            Nd *n = nd(N_ASSIGN, st);
            n->op = A[i];
            n->a = x;
            n->b = assign();
            n->e = pos;
            return bad ? nullptr : n;
        }
        return x;
    }

    /* ---- statements ---- */

    bool semi() {
        if (bad) return false;
        if (take(";")) return true;
        ws();
        fail(pos, "Expected ; here");
        return false;
    }
    Nd *block() {
        ws();
        size_t st = pos;
        if (!want("{", "here")) return nullptr;
        Nd *n = nd(S_BLOCK, st);
        while (!see("}") && !bad) {
            if (pos >= end) return fail(st, "This { has no closing }");
            Nd *x = statement();
            if (x) n->v.push_back(x);
        }
        if (bad) return nullptr;
        pos++;
        n->e = pos;
        return n;
    }
    /* type name = value, b = 2 -- without the ;. nullptr without an error: this is no declaration */
    Nd *declaration(bool range) {
        ws();
        size_t st = pos, te = type_end(t, pos, end);
        if (te == pos) return nullptr;
        size_t nm = space(t, te, end);
        std::string type = t.substr(st, te - st);
        if (nm < end && t[nm] == '[' && type.find("auto") != std::string::npos) {
            pos = nm + 1;
            Nd *n = nd(S_BIND, st);
            n->type = type;
            n->ref = type.find('&') != std::string::npos;
            n->konst = type.find("const") != std::string::npos;
            do { ws(); size_t at = pos; std::string w = word(); if (w.empty()) return fail(at, "Here goes a name: auto [a, b] = x;"); Nd *i = nd(N_ID, at); i->str = w; n->v.push_back(i); } while (take(","));
            if (!want("]", "after the names")) return nullptr;
            if (range && see(":", ":")) { n->e = pos; return n; }
            if (take("=")) n->a = assign();
            else { ws(); if (pk() == '{' || pk() == '(') { char o = pk(); pos++; n->a = assign(); want(o == '{' ? "}" : ")", "after the value"); } else return fail(pos, "Expected = after the names"); }
            n->e = pos;
            return bad ? nullptr : n;
        }
        size_t ne = word_end(t, nm, end);
        if (ne == nm || dig(t[nm]) || has_word(RESERVED, t.substr(nm, ne - nm)) || (te == nm && word_char(t[te - 1]))) return nullptr;
        size_t after = space(t, ne, end);
        if (after < end && !strchr("=;{(,:)[", t[after])) return nullptr;
        if (after + 1 < end && ((t[after] == '=' && t[after + 1] == '=') || (t[after] == ':' && t[after + 1] == ':'))) return nullptr;
        if (has_word(CV, type)) return nullptr;
        pos = nm;
        Nd *n = src.nd(S_DECL, st, st);
        n->type = type;
        n->ref = type.find('&') != std::string::npos;
        n->konst = type.find("const") != std::string::npos;
        for (;;) {
            ws();
            while (pk() == '*' || pk() == '&') pos++;
            size_t at = pos;
            std::string w = word();
            if (w.empty()) return fail(at, "Here goes a name");
            Nd *v = nd(N_ID, at);
            v->str = w;
            ws();
            if (pk() == '[') return fail(pos, "Use std::vector or std::array for a list that the browser needs");
            if (range && see(":", ":")) { n->v.push_back(v); n->e = pos; return n; }
            if (take("=", "=")) { v->a = assign(); if (!v->a) return nullptr; }
            else if (pk() == '{') { v->a = list(type.find("auto") == std::string::npos ? type : "", pos); if (!v->a) return nullptr; }
            else if (pk() == '(') { size_t q = pos; pos++; Nd *l = nd(N_CALL, q); if (!args(l, ")")) return nullptr; l->e = pos; l->a = nullptr; l->type = type; v->a = l->v.size() == 1 ? cast(type, q, l->v[0]) : l; }
            n->v.push_back(v);
            if (!take(",")) break;
        }
        n->e = pos;
        return n;
    }
    Nd *statement() {
        Deep dp(*this);
        if (!dp.ok) return nullptr;
        ws();
        size_t st = pos;
        if (pk() == '{') return block();
        if (take(";")) return nd(S_EMPTY, st);
        if (pk() == '#') return fail(st, "A # line can't stand here");
        if (see("if")) {
            pos += 2;
            take("constexpr");
            Nd *n = nd(S_IF, st);
            if (!want("(", "after if")) return nullptr;
            Nd *init = declaration(false);
            if (bad) return nullptr;
            if (init && take(";")) { n->d = init; init = declaration(false); if (bad) return nullptr; }
            if (init) { /* if (auto x = f()) */
                if (init->k != S_DECL || init->v.size() != 1 || !init->v[0]->a) return fail(init->s, "Here goes a condition");
                if (n->d) return fail(init->s, "One declaration is possible here");
                n->d = init;
                n->a = nd(N_ID, init->v[0]->s);
                n->a->str = init->v[0]->str;
            } else {
                n->a = assign();
                if (!bad && take(";")) { Nd *x = nd(S_EXPR, n->a->s); x->a = n->a; n->d = x; n->a = assign(); }
            }
            if (!want(")", "after the condition")) return nullptr;
            n->b = statement();
            if (n->b && take("else")) n->c = statement();
            n->e = pos;
            return bad ? nullptr : n;
        }
        if (take("while")) {
            Nd *n = nd(S_WHILE, st);
            if (!want("(", "after while")) return nullptr;
            n->a = assign();
            if (!want(")", "after the condition")) return nullptr;
            n->b = statement();
            n->e = pos;
            return bad ? nullptr : n;
        }
        if (take("do")) {
            Nd *n = nd(S_DO, st);
            n->b = statement();
            if (!want("while", "after the block") || !want("(", "after while")) return nullptr;
            n->a = assign();
            if (!want(")", "after the condition") || !semi()) return nullptr;
            n->e = pos;
            return n;
        }
        if (take("for")) {
            if (!want("(", "after for")) return nullptr;
            Nd *decl = declaration(true);
            if (bad) return nullptr;
            if (decl && take(";")) { /* init; for (init; x : list) or a plain for */
                size_t save = pos;
                Nd *d2 = declaration(true);
                if (!bad && d2 && see(":", ":")) return fail(save, "Put the first part of this for above it");
                if (bad) { bad = false; why.clear(); }
                pos = save;
                Nd *n = nd(S_FOR, st);
                n->a = decl;
                return rest_of_for(n);
            }
            if (decl && take(":", ":")) {
                Nd *n = nd(S_RANGE, st);
                n->a = decl;
                n->b = assign();
                if (!want(")", "after the list")) return nullptr;
                n->c = statement();
                n->e = pos;
                return bad ? nullptr : n;
            }
            if (decl) return fail(pos, "Expected ; or : in for (...)");
            Nd *n = nd(S_FOR, st);
            if (!see(";")) { Nd *x = nd(S_EXPR, pos); x->a = assign(); n->a = x; }
            if (!want(";", "in for (...; ...; ...)")) return nullptr;
            return rest_of_for(n);
        }
        if (take("return")) {
            Nd *n = nd(S_RETURN, st);
            if (!see(";")) n->a = assign();
            n->e = pos;
            return semi() ? n : nullptr;
        }
        if (take("break")) { Nd *n = nd(S_BREAK, st); return semi() ? n : nullptr; }
        if (take("continue")) { Nd *n = nd(S_CONTINUE, st); return semi() ? n : nullptr; }
        if (take("throw")) { Nd *n = nd(S_THROW, st); if (!see(";")) n->a = assign(); n->e = pos; return semi() ? n : nullptr; }
        if (take("try")) {
            Nd *n = nd(S_TRY, st);
            n->a = block();
            if (bad) return nullptr;
            while (!bad && see("catch")) {
                size_t at = pos;
                pos += 5;
                Nd *c = nd(S_CATCH, at);
                if (!want("(", "after catch")) return nullptr;
                if (!take("...")) {
                    ws();
                    size_t te = type_end(t, pos, end);
                    if (te == pos) return fail(pos, "Here goes what is caught: const std::exception& err");
                    c->type = t.substr(pos, te - pos);
                    pos = te;
                    c->str = word();
                }
                if (!want(")", "after what is caught")) return nullptr;
                c->b = block();
                c->e = pos;
                if (bad) return nullptr;
                n->v.push_back(c);
            }
            if (n->v.empty()) return fail(pos, "After try { } comes catch (const std::exception& err) { }");
            n->e = pos;
            return n;
        }
        if (take("switch")) {
            Nd *n = nd(S_SWITCH, st);
            if (!want("(", "after switch")) return nullptr;
            n->a = assign();
            if (!want(")", "after the value") || !want("{", "after switch (...)")) return nullptr;
            while (!see("}") && !bad) {
                size_t at = pos;
                Nd *c = nd(S_CASE, at);
                if (take("case")) c->a = assign();
                else if (!take("default")) return fail(at, "Here goes case value: or default:");
                if (!want(":", "after the value")) return nullptr;
                while (!bad && !see("case") && !see("default") && !see("}")) {
                    if (pos >= end) return fail(st, "This switch has no closing }");
                    if (take("[[fallthrough]]")) { if (!semi()) return nullptr; continue; }
                    Nd *x = statement();
                    if (x) c->v.push_back(x);
                }
                n->v.push_back(c);
            }
            if (!want("}", "at the end of switch")) return nullptr;
            n->e = pos;
            return n;
        }
        static const char *const NO[] = {"using", "typedef", "struct", "class", "enum", "goto", "template", "namespace", "static", "co_await", "co_return", nullptr};
        for (int i = 0; NO[i]; i++) if (see(NO[i])) return fail(st, std::string(NO[i]) + " can't stand in code that the browser repeats. Put it above the component");
        Nd *dc = declaration(false);
        if (bad) return nullptr;
        if (dc) return semi() ? dc : nullptr;
        Nd *n = nd(S_EXPR, st);
        n->a = assign();
        while (n->a && see(",")) return fail(pos, "Write one step per statement, with ; between them");
        n->e = pos;
        return semi() ? n : nullptr;
    }
    Nd *rest_of_for(Nd *n) {
        if (!see(";")) n->b = assign();
        if (!want(";", "in for (...; ...; ...)")) return nullptr;
        while (!see(")") && !bad) { Nd *x = assign(); if (x) n->v.push_back(x); if (!take(",")) break; }
        if (!want(")", "at the end of for (...)")) return nullptr;
        n->d = statement();
        n->e = pos;
        return bad ? nullptr : n;
    }
};

static Nd *opaque(Src &src, size_t s, size_t e, const Parser &p) {
    Nd *n = src.nd(N_OPAQUE, s, e);
    n->why = p.why; n->why_at = p.why_at;
    return n;
}

Nd *parse_expr(Src &src, size_t s, size_t e) {
    auto key = std::make_pair(s, e);
    auto hit = src.exprs.find(key);
    if (hit != src.exprs.end()) return hit->second;
    size_t a = s, b = e;
    trim(src.text, a, b);
    Parser p(src, a, b);
    Nd *n = a >= b ? p.fail(a, "Here a value is missing") : p.assign();
    if (n) { p.ws(); if (p.pos < b) n = p.fail(p.pos, "This piece of C++ can't be repeated in the browser"); }
    if (!n) n = opaque(src, a, b, p);
    return src.exprs[key] = n;
}

Nd *parse_body(Src &src, size_t s, size_t e) {
    auto key = std::make_pair(s, e);
    auto hit = src.bodies.find(key);
    if (hit != src.bodies.end()) return hit->second;
    Parser p(src, s, e);
    Nd *n = src.nd(S_BLOCK, s, e);
    for (;;) {
        p.ws();
        if (p.bad || p.pos >= e) break;
        if (p.pk() == '}') { p.fail(p.pos, "This } is one too many"); break; }
        Nd *x = p.statement();
        if (x) n->v.push_back(x);
    }
    if (p.bad) n = opaque(src, s, e, p);
    return src.bodies[key] = n;
}

/* ================= Markup ================= */

static const struct { const char *name; unsigned code; } ENT[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 160}, {"iexcl", 161}, {"cent", 162}, {"pound", 163}, {"yen", 165},
    {"sect", 167}, {"copy", 169}, {"laquo", 171}, {"reg", 174}, {"deg", 176}, {"plusmn", 177}, {"sup2", 178}, {"sup3", 179}, {"micro", 181}, {"para", 182},
    {"middot", 183}, {"raquo", 187}, {"frac14", 188}, {"frac12", 189}, {"frac34", 190}, {"iquest", 191}, {"times", 215}, {"divide", 247}, {"ndash", 8211}, {"mdash", 8212},
    {"lsquo", 8216}, {"rsquo", 8217}, {"sbquo", 8218}, {"ldquo", 8220}, {"rdquo", 8221}, {"bdquo", 8222}, {"bull", 8226}, {"hellip", 8230}, {"prime", 8242}, {"euro", 8364},
    {"trade", 8482}, {"larr", 8592}, {"uarr", 8593}, {"rarr", 8594}, {"darr", 8595}, {"harr", 8596}, {"minus", 8722}, {"infin", 8734}, {"asymp", 8776}, {"ne", 8800},
    {"le", 8804}, {"ge", 8805}, {"check", 10003}, {"ensp", 8194}, {"emsp", 8195}, {"thinsp", 8201}, {"zwnj", 8204}, {"zwj", 8205}, {"shy", 173}};

struct Markup {
    Src               &src;
    const std::string &t;
    size_t             pos, end;
    static int         depth;

    char pk(size_t off = 0) const { return pos + off < end ? t[pos + off] : '\0'; }
    void ws() { pos = space(t, pos, end); }
    bool fail(size_t at, const std::string &m) { src.error(at, "SYNTAX", "%s", m.c_str()); return false; }

    bool entities(size_t from, size_t to, std::string &b) {
        for (size_t i = from; i < to; i++) {
            if (t[i] != '&') { b += t[i]; continue; }
            size_t j = i + 1;
            while (j < to && j - i < 12 && (isalnum(static_cast<unsigned char>(t[j])) || t[j] == '#')) j++;
            if (j >= to || t[j] != ';' || j == i + 1) { b += '&'; continue; }
            std::string name = t.substr(i + 1, j - i - 1);
            unsigned long c = 0;
            if (name[0] == '#') {
                char *stop = nullptr;
                bool hex = name.size() > 1 && (name[1] == 'x' || name[1] == 'X');
                c = strtoul(name.c_str() + (hex ? 2 : 1), &stop, hex ? 16 : 10);
                if (*stop || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0;
            } else for (const auto &x : ENT) if (name == x.name) c = x.code;
            if (!c) return fail(i, "&" + name + "; isn't known here. Write the character itself");
            put_utf8(b, c);
            i = j;
        }
        return true;
    }
    /* Text between tags: the line ends and the white space around them go, as in JSX everywhere */
    bool text(size_t from, size_t to, Nd *into) {
        std::string out;
        size_t ls = from;
        bool first = true, any = false;
        for (;;) {
            size_t le = ls;
            while (le < to && t[le] != '\n') le++;
            bool last = le >= to;
            size_t a = ls, b = le;
            if (!first) while (a < b && sp(t[a])) a++;
            if (!last) while (b > a && sp(t[b - 1])) b--;
            if (b > a) { if (any) out += ' '; if (!entities(a, b, out)) return false; any = true; }
            first = false;
            if (last) break;
            ls = le + 1;
        }
        if (!out.empty()) { Nd *n = src.nd(N_TEXT, from, to); n->str = out; into->v.push_back(n); }
        return true;
    }
    std::string tag_name() {
        size_t st = pos;
        while (word_char(pk()) || (pos > st && (pk() == '-' || pk() == ':' || pk() == '.'))) pos++;
        return t.substr(st, pos - st);
    }
    /* At '{'. The value stays text first: what the browser needs of it is read later. */
    Nd *braces() {
        size_t st = pos, was = lyn_arr_len(src.errors), close = match(src, st, end);
        if (close >= end) { if (lyn_arr_len(src.errors) == was) fail(st, "This { has no closing }"); return nullptr; }
        Nd *h = src.nd(N_HOLE, st, close + 1);
        h->xs = st + 1; h->xe = close;
        trim(t, h->xs, h->xe);
        if (h->xs < h->xe) {
            h->a = parse_expr(src, h->xs, h->xe);
            for (size_t i = h->xs; i < h->xe;) { /* { a; b } */
                size_t j = skip(t, i, h->xe);
                if (j != i) { i = j; continue; }
                if (t[i] == '<' && starts_markup(t, i, h->xe, h->xs)) { size_t after = h->xe; if (!parse_markup(src, i, h->xe, &after)) return nullptr; i = after; continue; }
                if (strchr("([{", t[i])) { i = match(src, i, h->xe) + 1; continue; }
                if (t[i] == ';') { fail(i, "One value goes here. For several steps write [&]{ ...; ... }"); return nullptr; }
                i++;
            }
        }
        pos = close + 1;
        return h;
    }
    bool attributes(Nd *n, bool comp) {
        for (;;) {
            ws();
            size_t at = pos;
            char c = pk();
            if (pos >= end) return fail(n->s, "The tag <" + n->str + " has no closing >");
            if (c == '>' || (c == '/' && pk(1) == '>')) return true;
            if (c == '{') return fail(at, "Write the attributes one by one: name={value}");
            std::string name = tag_name();
            if (name.empty()) return fail(at, "This doesn't belong in the tag <" + n->str + ">");
            Nd *a = src.nd(N_ATTR, at, pos);
            a->str = name == "className" ? "class" : name == "htmlFor" ? "for" : name;
            if (name.compare(0, 2, "on") == 0 && name.size() > 2 && islower(static_cast<unsigned char>(name[2])) && !comp)
                return fail(at, name + " is an event of HTML, which runs text as code. Write on" + static_cast<char>(toupper(static_cast<unsigned char>(name[2]))) + name.substr(3) + "={[&]{ ... }}");
            if (!comp && lyn_strcasecmp(name.c_str(), "srcdoc") == 0) return fail(at, "srcdoc isn't possible: it is a whole page inside an attribute");
            for (Nd *o : n->attr) if (o->str == a->str) return fail(at, "The attribute " + a->str + " is here twice");
            size_t save = pos;
            ws();
            if (pk() != '=') pos = save;
            else {
                pos++;
                ws();
                char q = pk();
                if (q == '"' || q == '\'') {
                    size_t vs = ++pos;
                    while (pos < end && pk() != q) pos++;
                    if (pos >= end) return fail(vs - 1, "The value of " + name + " has no closing " + q);
                    a->a = src.nd(N_STR, vs, pos);
                    if (!entities(vs, pos, a->a->str)) return false;
                    pos++;
                } else if (q == '{') {
                    size_t vs = pos;
                    Nd *h = braces();
                    if (!h) return false;
                    if (!h->a) return fail(vs, name + " has no value");
                    a->a = h->a; a->xs = h->xs; a->xe = h->xe;
                } else return fail(pos, "The value of " + name + " goes in \"...\" or {...}");
            }
            a->e = pos;
            n->attr.push_back(a);
        }
    }
    bool children(Nd *n) {
        size_t ts = pos;
        const std::string &what = n->str;
        bool raw = what == "script" || what == "style";
        for (;;) {
            while (pos < end && pk() != '<' && pk() != '{' && (raw || pk() != '}')) pos++;
            if (pos < end && pk() == '}') return fail(pos, "A } in text is written as {\"}\"}");
            if (pos > ts && !text(ts, pos, n)) return false;
            if (pos >= end) return fail(n->s, "<" + what + "> has no closing </" + what + ">");
            size_t at = pos;
            if (pk() == '{') {
                Nd *h = braces();
                if (!h) return false;
                if (h->a) n->v.push_back(h);
            } else if (pk(1) == '/') {
                pos += 2;
                std::string name = tag_name();
                ws();
                if (pk() != '>') return fail(at, "This closing tag has no >");
                if (name != what) return fail(at, "</" + name + "> stands here, and <" + what + "> of line " + std::to_string(src.line(n->s)) + " is still open");
                pos++;
                return true;
            } else if (t.compare(pos, 4, "<!--") == 0 && pos + 4 <= end) {
                size_t c = t.find("-->", pos + 4);
                if (c == std::string::npos || c + 3 > end) return fail(at, "This comment has no closing -->");
                pos = c + 3;
            } else if (alpha(pk(1)) || pk(1) == '>') {
                size_t after = end;
                Nd *x = parse_markup(src, pos, end, &after);
                if (!x) return false;
                pos = after;
                n->v.push_back(x);
            } else return fail(at, "A < in text is written as &lt;");
            ts = pos;
        }
    }
};
int Markup::depth = 0;

static bool comp_tag(const std::string &n) { size_t c = n.rfind("::"); char f = c == std::string::npos ? n[0] : n[c + 2]; return isupper(static_cast<unsigned char>(f)) != 0; }

Nd *parse_markup(Src &src, size_t i, size_t end, size_t *after) {
    auto hit = src.markup.find(i);
    if (hit != src.markup.end() && (!hit->second.first || hit->second.second <= end)) { if (after) *after = hit->second.second; return hit->second.first; }
    Markup p{src, src.text, i, end};
    src.markup[i] = {nullptr, end};
    struct D { D() { Markup::depth++; } ~D() { Markup::depth--; } } d;
    if (Markup::depth > 120) { src.error(i, "SYNTAX", "This is nested too deeply"); return nullptr; }
    p.pos++;
    Nd *n = src.nd(N_JSX, i, i);
    if (p.pk() == '>') { p.pos++; n->k = N_FRAG; if (!p.children(n)) return nullptr; }
    else {
        n->str = p.tag_name();
        if (n->str.empty()) { p.fail(i, "Here goes the name of a tag"); return nullptr; }
        while (n->str.size() > 2 && n->str.back() == ':') n->str.pop_back();
        bool comp = comp_tag(n->str);
        if (!p.attributes(n, comp)) return nullptr;
        if (p.pk() == '/') p.pos += 2;
        else { p.pos++; if ((comp || !lyn_is_void_element(n->str.c_str())) && !p.children(n)) return nullptr; }
    }
    n->e = p.pos;
    if (after) *after = p.pos;
    src.markup[i] = {n, p.pos};
    return n;
}

} // namespace lynpp
