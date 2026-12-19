#pragma once
/* Reads C++ as far as Lyn needs it: markup, the expressions and statements that the browser has to repeat, and
 * where strings, comments and brackets end. What can't be read becomes an N_OPAQUE node: the C++ compiler reads it
 * anyway, and it is an error only where the browser would need it. Positions count in the file. */

#include "lyn_val.h"

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace lynpp {

enum Kind {
    /* values */
    N_NUM, N_STR, N_CHR, N_ID, N_TRUE, N_FALSE, N_NULL, N_LIST, N_FIELD, N_MEMBER, N_INDEX, N_CALL, N_CAST, N_NOT, N_NEG, N_POS,
    N_BITNOT, N_DEREF, N_ADDR, N_PRE, N_POST, N_BIN, N_AND, N_OR, N_COND, N_ASSIGN, N_LAMBDA, N_PARAM, N_OPAQUE,
    /* markup */
    N_JSX, N_FRAG, N_TEXT, N_HOLE, N_ATTR,
    /* statements */
    S_BLOCK, S_DECL, S_BIND, S_IF, S_FOR, S_RANGE, S_WHILE, S_DO, S_RETURN, S_BREAK, S_CONTINUE, S_THROW, S_TRY, S_CATCH,
    S_EXPR, S_SWITCH, S_CASE, S_EMPTY
};

struct Nd {
    Kind        k = N_NULL;
    size_t      s = 0, e = 0;     /* where it stands */
    std::string str;              /* name, text, tag, attribute */
    std::string op;               /* operator */
    std::string type;             /* a type as written: casts, parameters, declarations, Type{...}, f<Type>(...) */
    double      num = 0;
    bool        whole = false;    /* a number without a point */
    bool        arrow = false;    /* a->b */
    bool        paren = false, ref = false, konst = false;
    Nd         *a = nullptr, *b = nullptr, *c = nullptr, *d = nullptr;
    std::vector<Nd *> v;          /* items, arguments, children, parameters, statements */
    std::vector<Nd *> attr;       /* markup: attributes */
    size_t      xs = 0, xe = 0;   /* holes: the text between the braces; lambdas: what stands before the body */
    /* filled in by lynpp_component.cpp */
    void       *var = nullptr;
    int         id = -1, mode = 0, fl = 0;
    uint64_t    loc = 0;
    bool        done = false;
    std::string why;              /* N_OPAQUE: what can't be read */
    size_t      why_at = 0;
};

struct Src {
    std::string path, text;
    LynVal     *errors = nullptr;        /* array of { file, line, col, code, message } */
    std::deque<Nd> mem;
    std::map<size_t, std::pair<Nd *, size_t>> markup;   /* what was read at a <, and where it ended */
    std::map<std::pair<size_t, size_t>, Nd *> exprs, bodies;
    std::vector<size_t> lines;

    Nd  *nd(Kind k, size_t s, size_t e);
    int  line(size_t pos);
    void verror(size_t pos, const char *code, const char *fmt, va_list ap);
    void error(size_t pos, const char *code, const char *fmt, ...);
    std::string cut(size_t s, size_t e) const { return e > s ? text.substr(s, e - s) : std::string(); }
};

/* C++ text: strings, characters, raw strings and comments are skipped. All give a position <= end. */
bool   word_char(char c);
size_t skip(const std::string &t, size_t i, size_t end);     /* behind a string/char/comment/number at i, or i */
size_t space(const std::string &t, size_t i, size_t end);    /* behind white space and comments */
size_t word_end(const std::string &t, size_t i, size_t end);
bool   word_is(const std::string &t, size_t i, size_t end, const char *w);
bool   starts_markup(const std::string &t, size_t i, size_t end, size_t from);   /* is the < at i the start of a tag? */
size_t type_end(const std::string &t, size_t i, size_t end);  /* behind the type that starts at i, or i */
size_t angle_end(const std::string &t, size_t i, size_t end); /* at <: behind the > that closes it, or i */
bool   lambda_at(const std::string &t, size_t i, size_t end, size_t from);       /* is the [ at i the start of a lambda? */
void   trim(const std::string &t, size_t &s, size_t &e);      /* white space and comments around */

/* At ( [ {: its partner, with markup inside, or end (an error was reported when markup inside is broken) */
size_t match(Src &src, size_t i, size_t end);

Nd *parse_markup(Src &src, size_t i, size_t end, size_t *after);   /* at '<'; nullptr after an error */
Nd *parse_expr(Src &src, size_t s, size_t e);                      /* never nullptr: N_OPAQUE when it can't be read */
Nd *parse_body(Src &src, size_t s, size_t e);                      /* statements; S_BLOCK or N_OPAQUE */

int         distance(const std::string &a, const std::string &b);
std::string nearest(const std::string &word, const std::vector<std::string> &names);
std::string fmt(const char *f, ...);
bool        has_word(const char *const *list, const std::string &w);

} // namespace lynpp
