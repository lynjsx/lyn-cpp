#define _POSIX_C_SOURCE 200809L
#include "lyn_ops.h"
#include "lyn_html.h"
#include "lyn_runtime.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAFE 9007199254740992.0

/* ================= Values of C ================= */

LynVal *lyn_v_val(const LynVal *v)  { return v ? (LynVal *)v : lyn_p(lyn_null()); }
LynVal *lyn_v_str(const char *s)    { return lyn_p(s ? lyn_str(s) : lyn_null()); }
LynVal *lyn_v_int(int64_t i)        { return lyn_p(lyn_int(i)); }
LynVal *lyn_v_uint(uint64_t i)      { return lyn_p(i <= INT64_MAX ? lyn_int((int64_t)i) : lyn_double((double)i)); }
LynVal *lyn_v_dbl(double d)         { return lyn_p(lyn_double(d)); }
LynVal *lyn_v_bool(bool b)          { return lyn_p(lyn_bool(b)); }
LynVal *lyn_v_char(char c)          { return lyn_p(lyn_strn(&c, c ? 1 : 0)); }

static LynVal *num(double d) { return lyn_p(d == floor(d) && fabs(d) < SAFE && !(d == 0 && signbit(d)) ? lyn_int((int64_t)d) : lyn_double(d)); }
static LynVal *boolean(bool b) { return lyn_p(lyn_bool(b)); }
static LynVal *text_n(const char *s, size_t n) { return lyn_p(lyn_strn(s, n)); }
static LynVal *take(LynBuf *b) { LynVal *v = lyn_p(lyn_strn(b->data ? b->data : "", b->len)); lynbuf_free(b); return v; }

static bool is_num(const LynVal *v) { return v && (v->type == LYN_INT || v->type == LYN_DOUBLE); }
static bool is_str(const LynVal *v) { return v && v->type == LYN_STR; }
static bool is_nul(const LynVal *v) { return !v || v->type == LYN_NULL; }
static double dbl(const LynVal *v) { return v->type == LYN_INT ? (double)v->u.i : v->u.d; }

/* ================= Numbers ================= */

/* The first n digits that count, and the power of ten of the first. Halves go up. */
static int digits_of(double v, int n, char *out) {
    char t[128], d[100];
    snprintf(t, sizeof(t), "%.70e", fabs(v));
    char *e = strchr(t, 'e');
    int exp = atoi(e + 1), k = 0;
    for (char *p = t; p < e; p++) if (*p != '.' && *p != ',') d[k++] = *p;
    bool up = d[n] >= '5';
    memcpy(out, d, (size_t)n);
    out[n] = '\0';
    for (int i = n - 1; up && i >= 0; i--) {
        if (out[i] == '9') { out[i] = '0'; if (i == 0) { memmove(out + 1, out, (size_t)n - 1); out[0] = '1'; exp++; } }
        else { out[i]++; up = false; }
    }
    return exp;
}

void lyn_js_number_text(double v, char out[40]) {
    if (isnan(v)) { strcpy(out, "NaN"); return; }
    if (isinf(v)) { strcpy(out, v < 0 ? "-Infinity" : "Infinity"); return; }
    if (v == 0) { strcpy(out, "0"); return; }
    if (v == floor(v) && fabs(v) < SAFE) { snprintf(out, 40, "%.0f", v); return; }
    char d[80];
    int exp = 0, n;
    for (n = 1; n <= 17; n++) { /* the fewest digits that give the same number again */
        char t[100];
        exp = digits_of(v, n, d);
        snprintf(t, sizeof(t), "%c.%se%d", d[0], d + 1, exp);
        if (strtod(t, NULL) == fabs(v)) break;
    }
    if (n > 17) n = 17;
    while (n > 1 && d[n - 1] == '0') n--;
    d[n] = '\0';
    char *o = out;
    if (v < 0) *o++ = '-';
    if (exp >= 0 && exp < 21) {
        int i = 0;
        for (; i <= exp; i++) *o++ = i < n ? d[i] : '0';
        if (i < n) { *o++ = '.'; while (i < n) *o++ = d[i++]; }
        *o = '\0';
    } else if (exp < 0 && exp >= -6) {
        *o++ = '0'; *o++ = '.';
        for (int i = -1; i > exp; i--) *o++ = '0';
        strcpy(o, d);
    } else {
        *o++ = d[0];
        if (n > 1) { *o++ = '.'; strcpy(o, d + 1); o += n - 1; }
        snprintf(o, 8, "e%c%d", exp < 0 ? '-' : '+', abs(exp));
    }
}

/* toFixed: from the exact value, a half goes up */
static void fixed_text(double v, int dec, LynBuf *b) {
    if (!isfinite(v) || fabs(v) >= 1e21) { char t[40]; lyn_js_number_text(v, t); lynbuf_puts(b, t); return; }
    if (dec < 0) dec = 0;
    if (dec > 20) dec = 20;
    char t[120];
    snprintf(t, sizeof(t), "%.60f", fabs(v));
    for (char *p = t; *p; p++) if (*p == ',') *p = '.';
    char *dot = strchr(t, '.');
    bool up = dot[1 + dec] >= '5';
    size_t end = (size_t)(dot - t) + (dec ? 1 + (size_t)dec : 0);
    t[end] = '\0';
    for (size_t i = end; up && i-- > 0;) {
        if (t[i] == '.') continue;
        if (t[i] == '9') t[i] = '0'; else { t[i]++; up = false; }
    }
    if (v < 0 && strpbrk(t, "123456789")) lynbuf_putc(b, '-');
    else if (v < 0 && v != 0) lynbuf_putc(b, '-');
    if (up) lynbuf_putc(b, '1');
    lynbuf_puts(b, t);
}

static bool blank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

/* Number("...") when whole, parseFloat("...") otherwise */
static double number_at(const char *s, bool whole) {
    while (blank(*s)) s++;
    if (!*s) return whole ? 0 : NAN;
    const char *p = s + (*s == '+' || *s == '-'), *d = p;
    double v;
    if (strncmp(p, "Infinity", 8) == 0) { v = INFINITY; p += 8; }
    else if (whole && p == s && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        if (!isxdigit((unsigned char)p[2])) return NAN;
        for (v = 0, p += 2; isxdigit((unsigned char)*p); p++) v = v * 16 + (isdigit((unsigned char)*p) ? *p - '0' : tolower((unsigned char)*p) - 'a' + 10);
    } else {
        size_t a = strspn(p, "0123456789"), b = 0;
        p += a;
        if (*p == '.') { b = strspn(p + 1, "0123456789"); if (a || b) p += b + 1; }
        if (!a && !b) return NAN;
        if (*p == 'e' || *p == 'E') { const char *q = p + 1 + (p[1] == '+' || p[1] == '-'); size_t x = strspn(q, "0123456789"); if (x) p = q + x; }
        char *t = lyn_strndup(d, (size_t)(p - d));
        v = strtod(t, NULL);
        free(t);
    }
    if (whole) { while (blank(*p)) p++; if (*p) return NAN; }
    return *s == '-' ? -v : v;
}

double lyn_js_num(const LynVal *v) {
    if (!v) return NAN;
    switch (v->type) {
        case LYN_NULL: return 0;
        case LYN_BOOL: return v->u.b;
        case LYN_INT: case LYN_DOUBLE: return dbl(v);
        case LYN_STR: return number_at(v->u.s.ptr, true);
        case LYN_ARR: return v->u.a.len == 0 ? 0 : v->u.a.len == 1 ? number_at(lyn_js_text(v), true) : NAN;
        default: return NAN;
    }
}

/* ================= Text ================= */

const char *lyn_js_text(const LynVal *v) {
    if (!v) return "undefined";
    char t[40];
    switch (v->type) {
        case LYN_NULL: return "null";
        case LYN_BOOL: return v->u.b ? "true" : "false";
        case LYN_INT:
            if (v->u.i > (int64_t)SAFE || v->u.i < -(int64_t)SAFE) lyn_js_number_text((double)v->u.i, t);
            else snprintf(t, sizeof(t), "%lld", (long long)v->u.i);
            return lyn_pstr(lyn_strdup(t));
        case LYN_DOUBLE: lyn_js_number_text(v->u.d, t); return lyn_pstr(lyn_strdup(t));
        case LYN_STR: return v->u.s.ptr;
        case LYN_ARR: {
            LynBuf b; lynbuf_init(&b);
            for (size_t i = 0; i < v->u.a.len; i++) { if (i) lynbuf_putc(&b, ','); if (!is_nul(v->u.a.items[i])) lynbuf_puts(&b, lyn_js_text(v->u.a.items[i])); }
            return take(&b)->u.s.ptr;
        }
        default: return "[object Object]";
    }
}

/* Text counts as in JavaScript: a character above U+FFFF is two */
static size_t units(const char *s, size_t n) {
    size_t u = 0;
    for (size_t i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; u += ((c & 0xC0) != 0x80) + (c >= 0xF0); }
    return u;
}
static size_t byte_of(const char *s, size_t n, size_t unit) {
    size_t i = 0, u = 0;
    while (i < n && u < unit) {
        unsigned char c = (unsigned char)s[i];
        u += 1 + (c >= 0xF0);
        for (i++; i < n && ((unsigned char)s[i] & 0xC0) == 0x80; i++) { }
    }
    return i;
}

static LynVal *change_case(const char *in, bool up) {
    char *s = lyn_strdup(in);
    for (unsigned char *p = (unsigned char *)s; *p; p++) {
        if (up && *p >= 'a' && *p <= 'z') *p -= 32;
        else if (!up && *p >= 'A' && *p <= 'Z') *p += 32;
        else if (*p == 0xC3 && p[1]) { /* the accented letters of Latin-1 */
            p++;
            if (up && *p >= 0xA0 && *p <= 0xBE && *p != 0xB7) *p -= 32;
            else if (!up && *p >= 0x80 && *p <= 0x9E && *p != 0x97) *p += 32;
        }
    }
    LynVal *v = lyn_p(lyn_str(s));
    free(s);
    return v;
}

static LynVal *trim(const char *s, bool front, bool back) {
    size_t n = strlen(s);
    while (front && n && blank(*s)) { s++; n--; }
    while (back && n && blank(s[n - 1])) n--;
    return text_n(s, n);
}

/* ================= Comparing and calculating ================= */

bool lyn_js_true(const LynVal *v) {
    if (is_nul(v)) return false;
    switch (v->type) {
        case LYN_BOOL: return v->u.b;
        case LYN_INT: return v->u.i != 0;
        case LYN_DOUBLE: return v->u.d != 0 && !isnan(v->u.d);
        case LYN_STR: return v->u.s.len > 0;
        default: return true;
    }
}

bool lyn_js_same(const LynVal *a, const LynVal *b) {
    if (a == b) return !(a && a->type == LYN_DOUBLE && isnan(a->u.d));
    if (is_nul(a) && is_nul(b)) return true; /* what the server sends has no undefined: both count as nothing */
    if (is_nul(a) || is_nul(b)) return false;
    if (is_num(a) && is_num(b)) return a->type == LYN_INT && b->type == LYN_INT ? a->u.i == b->u.i : dbl(a) == dbl(b);
    if (a->type != b->type) return false;
    if (a->type == LYN_BOOL) return a->u.b == b->u.b;
    if (a->type == LYN_STR) return a->u.s.len == b->u.s.len && memcmp(a->u.s.ptr, b->u.s.ptr, a->u.s.len) == 0;
    return false;
}

static bool loose(const LynVal *a, const LynVal *b) {
    if (is_nul(a) || is_nul(b)) return is_nul(a) && is_nul(b);
    if (a->type == b->type || (is_num(a) && is_num(b))) return lyn_js_same(a, b);
    bool ao = a->type >= LYN_ARR, bo = b->type >= LYN_ARR;
    if (ao && bo) return false;
    if ((ao && is_str(b)) || (bo && is_str(a))) return strcmp(lyn_js_text(a), lyn_js_text(b)) == 0;
    return lyn_js_num(a) == lyn_js_num(b);
}

/* Order of text by UTF-16 units, as JavaScript has it */
static int order(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
    if ((x >= 0xF0) != (y >= 0xF0) && x >= 0xEE && y >= 0xEE) return x >= 0xF0 ? -1 : 1;
    return (int)x - (int)y;
}

LynVal *lyn_js_op(const char *op, const LynVal *a, const LynVal *b) {
    switch (op[0]) {
        case '=': return boolean(op[2] ? lyn_js_same(a, b) : loose(a, b));
        case '!': return boolean(!(op[2] ? lyn_js_same(a, b) : loose(a, b)));
        case '<': case '>': {
            bool eq = op[1] == '=', less = op[0] == '<';
            if ((is_str(a) || (a && a->type >= LYN_ARR)) && (is_str(b) || (b && b->type >= LYN_ARR))) {
                int c = order(lyn_js_text(a), lyn_js_text(b));
                return boolean((less ? c < 0 : c > 0) || (eq && c == 0));
            }
            double x = lyn_js_num(a), y = lyn_js_num(b);
            return boolean(less ? (eq ? x <= y : x < y) : (eq ? x >= y : x > y));
        }
        case '+':
            if (is_str(a) || is_str(b) || (a && a->type >= LYN_ARR) || (b && b->type >= LYN_ARR)) {
                LynBuf t; lynbuf_init(&t);
                lynbuf_puts(&t, lyn_js_text(a));
                lynbuf_puts(&t, lyn_js_text(b));
                return take(&t);
            }
            return num(lyn_js_num(a) + lyn_js_num(b));
        case '-': return num(lyn_js_num(a) - lyn_js_num(b));
        case '*': return num(op[1] ? pow(lyn_js_num(a), lyn_js_num(b)) : lyn_js_num(a) * lyn_js_num(b));
        case '/': return num(lyn_js_num(a) / lyn_js_num(b));
        case '%': return num(fmod(lyn_js_num(a), lyn_js_num(b)));
        case 'i': /* in */ return boolean(b && b->type == LYN_OBJ && lyn_obj_has(b, lyn_js_text(a)));
        default: return NULL;
    }
}

LynVal *lyn_js_un(const char *op, const LynVal *a) {
    switch (op[0]) {
        case '!': return boolean(!lyn_js_true(a));
        case '-': return num(-lyn_js_num(a));
        case '+': return num(lyn_js_num(a));
        case 't': return lyn_v_str(!a ? "undefined" : a->type == LYN_BOOL ? "boolean" : is_num(a) ? "number" : is_str(a) ? "string" : "object");
        default: return NULL;
    }
}

LynVal *lyn_js_cast(const char *type, const LynVal *v, const LynVal *fallback) {
    switch (type[0]) {
        case 's': return is_str(v) ? (LynVal *)v : (LynVal *)fallback;
        case 'i': return is_nul(v) ? (LynVal *)fallback : lyn_v_int(lyn_to_int(v));
        case 'd': return is_nul(v) ? (LynVal *)fallback : num(lyn_to_double(v));
        case 'b': return is_nul(v) ? (LynVal *)fallback : boolean(lyn_is_truthy(v));
        case 'u': return lyn_v_int(is_str(v) ? (int64_t)units(v->u.s.ptr, v->u.s.len) : 0); /* strlen(x) */
        case 'f': return is_str(v) ? text_n(v->u.s.ptr, byte_of(v->u.s.ptr, v->u.s.len, 1)) : lyn_v_str(""); /* *x */
        case 't': return num(trunc(lyn_js_num(v)));                       /* (int)x */
        default: return boolean(lyn_js_true(v));                          /* (bool)x */
    }
}

/* ================= Parts ================= */

LynVal *lyn_js_get(const LynVal *o, const char *k) {
    if (is_nul(o)) return NULL;
    if (o->type == LYN_OBJ) return lyn_obj_get(o, k);
    if (strcmp(k, "length") == 0) return o->type == LYN_STR ? num((double)units(o->u.s.ptr, o->u.s.len)) : o->type == LYN_ARR ? num((double)o->u.a.len) : NULL;
    return NULL;
}

LynVal *lyn_js_at(const LynVal *o, const LynVal *k) {
    if (is_nul(o)) return NULL;
    if (o->type == LYN_ARR || o->type == LYN_STR) {
        double i = -1;
        if (is_num(k)) i = dbl(k);
        else if (is_str(k) && k->u.s.len && strspn(k->u.s.ptr, "0123456789") == k->u.s.len) i = strtod(k->u.s.ptr, NULL);
        else if (is_str(k)) return lyn_js_get(o, k->u.s.ptr);
        size_t n = o->type == LYN_ARR ? o->u.a.len : units(o->u.s.ptr, o->u.s.len);
        if (i != floor(i) || i < 0 || i >= (double)n) return NULL;
        if (o->type == LYN_ARR) return o->u.a.items[(size_t)i];
        size_t a = byte_of(o->u.s.ptr, o->u.s.len, (size_t)i), b = byte_of(o->u.s.ptr, o->u.s.len, (size_t)i + 1);
        return text_n(o->u.s.ptr + a, b - a);
    }
    return o->type == LYN_OBJ ? lyn_obj_get(o, lyn_js_text(k)) : NULL;
}

/* They hold values that belong to others */
LynVal *lyn_js_list(void) { LynVal *a = lyn_p(lyn_arr()); a->own |= LYN_BORROWS; return a; }
LynVal *lyn_js_object(void) { LynVal *o = lyn_p(lyn_obj()); o->own |= LYN_BORROWS; return o; }
void lyn_js_push(LynVal *list, const LynVal *v) { lyn_arr_push(list, v ? (LynVal *)v : lyn_p(lyn_null())); }
void lyn_js_set(LynVal *o, const char *k, const LynVal *v) { if (v) lyn_obj_set(o, k, (LynVal *)v); }
void lyn_js_spread(LynVal *into, const LynVal *v) {
    if (into->type == LYN_ARR && v && v->type == LYN_ARR) for (size_t i = 0; i < v->u.a.len; i++) lyn_js_push(into, v->u.a.items[i]);
    if (into->type == LYN_OBJ && v && v->type == LYN_OBJ) for (size_t i = 0; i < v->u.o.len; i++) lyn_js_set(into, v->u.o.entries[i].key, v->u.o.entries[i].val);
}

/* slice, substring: where from and to */
static void cut_at(const LynVal *from, const LynVal *to, bool sub, size_t n, size_t *a, size_t *b) {
    double len = (double)n, s = from ? trunc(lyn_js_num(from)) : 0, t = to ? trunc(lyn_js_num(to)) : len;
    if (isnan(s)) s = 0;
    if (isnan(t)) t = 0;
    if (sub) { s = fmin(fmax(s, 0), len); t = fmin(fmax(t, 0), len); if (s > t) { double x = s; s = t; t = x; } }
    else { s = s < 0 ? fmax(0, len + s) : fmin(s, len); t = t < 0 ? fmax(0, len + t) : fmin(t, len); if (t < s) t = s; }
    *a = (size_t)s;
    *b = (size_t)t;
}

static bool zero_same(const LynVal *a, const LynVal *b) { return lyn_js_same(a, b) || (a && b && a->type == LYN_DOUBLE && b->type == LYN_DOUBLE && isnan(a->u.d) && isnan(b->u.d)); }

static const struct { const char *name; int min, max; } METHODS[] = {
    {"map", 1, 1}, {"filter", 1, 1}, {"find", 1, 1}, {"findIndex", 1, 1}, {"some", 1, 1}, {"every", 1, 1}, {"reduce", 2, 2}, {"flatMap", 1, 1},
    {"sort", 0, 1}, {"reverse", 0, 0}, {"join", 0, 1}, {"slice", 0, 2}, {"concat", 0, 8}, {"includes", 1, 1}, {"indexOf", 1, 1}, {"at", 1, 1}, {"flat", 0, 0},
    {"toUpperCase", 0, 0}, {"toLowerCase", 0, 0}, {"trim", 0, 0}, {"trimStart", 0, 0}, {"trimEnd", 0, 0}, {"startsWith", 1, 1}, {"endsWith", 1, 1},
    {"split", 1, 1}, {"substring", 1, 2}, {"charAt", 1, 1}, {"repeat", 1, 1}, {"padStart", 1, 2}, {"padEnd", 1, 2}, {"replaceAll", 2, 2}, {"replace", 2, 2},
    {"toFixed", 0, 1}, {"toString", 0, 0}, {NULL, 0, 0}};
static const struct { const char *name; int min, max; } FNS[] = {
    {"String", 1, 1}, {"Number", 1, 1}, {"Boolean", 1, 1}, {"parseInt", 1, 2}, {"parseFloat", 1, 1}, {"isNaN", 1, 1}, {"encodeURIComponent", 1, 1},
    {"Math.max", 1, 8}, {"Math.min", 1, 8}, {"Math.round", 1, 1}, {"Math.floor", 1, 1}, {"Math.ceil", 1, 1}, {"Math.abs", 1, 1}, {"Math.trunc", 1, 1}, {"Math.sign", 1, 1},
    {"Math.sqrt", 1, 1}, {"Math.pow", 2, 2}, {"Object.keys", 1, 1}, {"Object.values", 1, 1}, {"Object.entries", 1, 1}, {"Array.isArray", 1, 1}, {"JSON.stringify", 1, 1},
    {"fmtMoney", 1, 2}, {"fmtPhp", 1, 1}, {NULL, 0, 0}};

bool lyn_js_known_method(const char *name, int *min, int *max) {
    for (int i = 0; METHODS[i].name; i++) if (strcmp(METHODS[i].name, name) == 0) { *min = METHODS[i].min; *max = METHODS[i].max; return true; }
    return false;
}
bool lyn_js_known_fn(const char *name, int *min, int *max) {
    for (int i = 0; FNS[i].name; i++) if (strcmp(FNS[i].name, name) == 0) { *min = FNS[i].min; *max = FNS[i].max; return true; }
    return false;
}
const char *const *lyn_js_methods(void) {
    static const char *names[64];
    for (int i = 0; METHODS[i].name; i++) names[i] = METHODS[i].name;
    return names;
}

static int by_text(const void *a, const void *b) { return order(lyn_js_text(*(LynVal *const *)a), lyn_js_text(*(LynVal *const *)b)); }

static LynVal *pad(const char *s, const LynVal *want, const LynVal *with, bool front) {
    const char *f = with ? lyn_js_text(with) : " ";
    size_t have = units(s, strlen(s)), fl = strlen(f);
    double w = lyn_js_num(want);
    LynBuf p, b; lynbuf_init(&p); lynbuf_init(&b);
    if (fl && w > (double)have && w < 100000) {
        size_t n = (size_t)w - have;
        while (units(p.data ? p.data : "", p.len) < n) lynbuf_puts(&p, f);
        size_t cut = byte_of(p.data, p.len, n);
        p.data[cut] = '\0';
    }
    if (front && p.data) lynbuf_puts(&b, p.data);
    lynbuf_puts(&b, s);
    if (!front && p.data) lynbuf_puts(&b, p.data);
    lynbuf_free(&p);
    return take(&b);
}

LynVal *lyn_js_call(const LynVal *o, const char *m, int n, LynVal *const *a) {
    if (is_nul(o)) return NULL;
    const LynVal *a0 = n > 0 ? a[0] : NULL, *a1 = n > 1 ? a[1] : NULL;
    if (strcmp(m, "toString") == 0) return lyn_v_str(lyn_js_text(o));
    if (o->type == LYN_ARR) {
        size_t len = o->u.a.len;
        LynVal *const *it = o->u.a.items;
        if (!strcmp(m, "join")) {
            LynBuf b; lynbuf_init(&b);
            for (size_t i = 0; i < len; i++) { if (i) lynbuf_puts(&b, n ? lyn_js_text(a0) : ","); if (!is_nul(it[i])) lynbuf_puts(&b, lyn_js_text(it[i])); }
            return take(&b);
        }
        if (!strcmp(m, "includes") || !strcmp(m, "indexOf")) {
            for (size_t i = 0; i < len; i++) if (*m == 'i' && m[2] == 'c' ? zero_same(it[i], a0) : lyn_js_same(it[i], a0)) return m[2] == 'c' ? boolean(true) : num((double)i);
            return m[2] == 'c' ? boolean(false) : num(-1);
        }
        if (!strcmp(m, "at")) { double i = trunc(lyn_js_num(a0)); if (isnan(i)) i = 0; if (i < 0) i += (double)len; return i >= 0 && i < (double)len ? it[(size_t)i] : NULL; }
        LynVal *r = lyn_js_list();
        if (!strcmp(m, "slice")) { size_t x, y; cut_at(a0, a1, false, len, &x, &y); for (; x < y; x++) lyn_js_push(r, it[x]); return r; }
        if (!strcmp(m, "reverse")) { for (size_t i = len; i-- > 0;) lyn_js_push(r, it[i]); return r; }
        if (!strcmp(m, "concat") || !strcmp(m, "sort")) {
            lyn_js_spread(r, o);
            for (int i = 0; i < n; i++) { if (a[i] && a[i]->type == LYN_ARR) lyn_js_spread(r, a[i]); else lyn_js_push(r, a[i]); }
            if (*m == 's' && r->u.a.len > 1) qsort(r->u.a.items, r->u.a.len, sizeof(LynVal *), by_text);
            return r;
        }
        if (!strcmp(m, "flat")) { for (size_t i = 0; i < len; i++) { if (it[i]->type == LYN_ARR) lyn_js_spread(r, it[i]); else lyn_js_push(r, it[i]); } return r; }
        return NULL;
    }
    if (is_num(o)) {
        if (strcmp(m, "toFixed") != 0) return NULL;
        LynBuf b; lynbuf_init(&b);
        fixed_text(dbl(o), a0 ? (int)lyn_js_num(a0) : 0, &b);
        return take(&b);
    }
    if (o->type != LYN_STR) return NULL;
    const char *s = o->u.s.ptr;
    size_t sl = o->u.s.len;
    if (!strcmp(m, "toUpperCase")) return change_case(s, true);
    if (!strcmp(m, "toLowerCase")) return change_case(s, false);
    if (!strcmp(m, "trim")) return trim(s, true, true);
    if (!strcmp(m, "trimStart")) return trim(s, true, false);
    if (!strcmp(m, "trimEnd")) return trim(s, false, true);
    if (!strcmp(m, "slice") || !strcmp(m, "substring")) {
        size_t x, y;
        cut_at(a0, a1, m[1] == 'u', units(s, sl), &x, &y);
        x = byte_of(s, sl, x); y = byte_of(s, sl, y);
        return text_n(s + x, y > x ? y - x : 0);
    }
    if (!strcmp(m, "charAt") || !strcmp(m, "at")) {
        double i = trunc(lyn_js_num(a0)), len = (double)units(s, sl);
        if (isnan(i)) i = 0;
        if (*m == 'a' && i < 0) i += len;
        if (i < 0 || i >= len) return *m == 'a' ? NULL : lyn_v_str("");
        return lyn_js_at(o, num(i));
    }
    if (!strcmp(m, "includes")) return boolean(strstr(s, lyn_js_text(a0)) != NULL);
    if (!strcmp(m, "indexOf")) { const char *p = strstr(s, lyn_js_text(a0)); return num(p ? (double)units(s, (size_t)(p - s)) : -1); }
    if (!strcmp(m, "startsWith")) { const char *t = lyn_js_text(a0); return boolean(strncmp(s, t, strlen(t)) == 0); }
    if (!strcmp(m, "endsWith")) { const char *t = lyn_js_text(a0); size_t tl = strlen(t); return boolean(sl >= tl && strcmp(s + sl - tl, t) == 0); }
    if (!strcmp(m, "padStart")) return pad(s, a0, a1, true);
    if (!strcmp(m, "padEnd")) return pad(s, a0, a1, false);
    if (!strcmp(m, "repeat")) {
        double k = trunc(lyn_js_num(a0));
        LynBuf b; lynbuf_init(&b);
        for (double i = 0; sl && i < k && b.len < 1000000; i++) lynbuf_puts(&b, s);
        return take(&b);
    }
    if (!strcmp(m, "concat")) {
        LynBuf b; lynbuf_init(&b);
        lynbuf_puts(&b, s);
        for (int i = 0; i < n; i++) lynbuf_puts(&b, lyn_js_text(a[i]));
        return take(&b);
    }
    if (!strcmp(m, "split")) {
        LynVal *r = lyn_js_list();
        const char *sep = lyn_js_text(a0), *p = s, *q;
        size_t k = strlen(sep);
        if (!k) { for (size_t i = 0; i < sl;) { size_t j = i + 1; while (j < sl && ((unsigned char)s[j] & 0xC0) == 0x80) j++; lyn_js_push(r, text_n(s + i, j - i)); i = j; } return r; }
        for (; (q = strstr(p, sep)); p = q + k) lyn_js_push(r, text_n(p, (size_t)(q - p)));
        lyn_js_push(r, lyn_v_str(p));
        return r;
    }
    if (!strcmp(m, "replaceAll") || !strcmp(m, "replace")) {
        const char *f = lyn_js_text(a0), *t = lyn_js_text(a1), *p = s, *q;
        size_t k = strlen(f);
        LynBuf b; lynbuf_init(&b);
        if (!k) { lynbuf_puts(&b, t); lynbuf_puts(&b, s); return take(&b); }
        while ((q = strstr(p, f))) { lynbuf_append(&b, p, (size_t)(q - p)); lynbuf_puts(&b, t); p = q + k; if (!m[7]) break; }
        lynbuf_puts(&b, p);
        return take(&b);
    }
    return NULL;
}

static LynVal *money(const LynVal *v, const char *sign) {
    double d = lyn_js_num(v);
    LynBuf t, b; lynbuf_init(&t); lynbuf_init(&b);
    if (!isfinite(d)) d = 0;
    fixed_text(fabs(d), 2, &t);
    bool neg = d < 0 && strpbrk(t.data, "123456789");
    if (neg) lynbuf_putc(&b, '-');
    lynbuf_puts(&b, sign);
    size_t n = strspn(t.data, "0123456789");
    for (size_t i = 0; i < n; i++) { if (i && (n - i) % 3 == 0) lynbuf_putc(&b, ','); lynbuf_putc(&b, t.data[i]); }
    lynbuf_puts(&b, t.data + n);
    lynbuf_free(&t);
    return take(&b);
}

LynVal *lyn_js_fn(const char *name, int n, LynVal *const *a) {
    const LynVal *a0 = n > 0 ? a[0] : NULL, *a1 = n > 1 ? a[1] : NULL;
    if (!strcmp(name, "String")) return lyn_v_str(lyn_js_text(a0));
    if (!strcmp(name, "Number")) return num(lyn_js_num(a0));
    if (!strcmp(name, "Boolean")) return boolean(lyn_js_true(a0));
    if (!strcmp(name, "isNaN")) return boolean(isnan(lyn_js_num(a0)));
    if (!strcmp(name, "parseFloat")) return num(number_at(lyn_js_text(a0), false));
    if (!strcmp(name, "parseInt")) {
        const char *s = lyn_js_text(a0);
        while (blank(*s)) s++;
        bool neg = *s == '-';
        if (*s == '-' || *s == '+') s++;
        int base = a1 ? (int)lyn_js_num(a1) : 10;
        if ((!a1 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        if (base == 0) base = 10;
        double v = 0;
        bool any = false;
        for (; *s; s++, any = true) {
            int d = isdigit((unsigned char)*s) ? *s - '0' : isalpha((unsigned char)*s) ? tolower((unsigned char)*s) - 'a' + 10 : 99;
            if (d >= base) break;
            v = v * base + d;
        }
        return num(any ? (neg ? -v : v) : NAN);
    }
    if (!strcmp(name, "encodeURIComponent")) {
        LynBuf b; lynbuf_init(&b);
        for (const unsigned char *p = (const unsigned char *)lyn_js_text(a0); *p; p++) {
            if (isalnum(*p) || strchr("-_.!~*'()", *p)) lynbuf_putc(&b, (char)*p);
            else lynbuf_appendf(&b, "%%%02X", *p);
        }
        return take(&b);
    }
    if (!strncmp(name, "Math.", 5)) {
        const char *m = name + 5;
        double x = lyn_js_num(a0);
        if (!strcmp(m, "max") || !strcmp(m, "min")) {
            for (int i = 1; i < n; i++) { double y = lyn_js_num(a[i]); if (isnan(y) || isnan(x)) x = NAN; else if (*m == 'm' && m[1] == 'a' ? y > x : y < x) x = y; }
            return num(x);
        }
        return num(!strcmp(m, "round") ? floor(x + 0.5) : !strcmp(m, "floor") ? floor(x) : !strcmp(m, "ceil") ? ceil(x) : !strcmp(m, "abs") ? fabs(x) : !strcmp(m, "trunc") ? trunc(x)
                 : !strcmp(m, "sqrt") ? sqrt(x) : !strcmp(m, "pow") ? pow(x, lyn_js_num(a1)) : x > 0 ? 1 : x < 0 ? -1 : x);
    }
    if (!strncmp(name, "Object.", 7)) {
        LynVal *r = lyn_js_list();
        char k = name[7];
        size_t len = a0 && a0->type == LYN_ARR ? a0->u.a.len : a0 && a0->type == LYN_OBJ ? a0->u.o.len : 0;
        for (size_t i = 0; i < len; i++) {
            char t[24];
            snprintf(t, sizeof(t), "%zu", i);
            const char *key = a0->type == LYN_ARR ? t : a0->u.o.entries[i].key;
            const LynVal *v = a0->type == LYN_ARR ? a0->u.a.items[i] : a0->u.o.entries[i].val;
            if (k == 'k') lyn_js_push(r, lyn_v_str(key));
            else if (k == 'v') lyn_js_push(r, v);
            else { LynVal *e = lyn_js_list(); lyn_js_push(e, lyn_v_str(key)); lyn_js_push(e, v); lyn_js_push(r, e); }
        }
        return r;
    }
    if (!strcmp(name, "Array.isArray")) return boolean(a0 && a0->type == LYN_ARR);
    if (!strcmp(name, "JSON.stringify")) return a0 ? lyn_v_str(lyn_pstr(lyn_json_stringify(a0))) : NULL;
    if (!strcmp(name, "fmtMoney")) return money(a0, a1 ? lyn_js_text(a1) : "$");
    if (!strcmp(name, "fmtPhp")) return money(a0, "\xE2\x82\xB1");
    return NULL;
}

/* ================= HTML ================= */

static bool in_list(const char *const *list, const char *s) { for (int i = 0; list[i]; i++) if (lyn_strcasecmp(list[i], s) == 0) return true; return false; }

bool lyn_html_is_bool_attr(const char *name) {
    static const char *const B[] = {"disabled", "checked", "selected", "readonly", "required", "multiple", "hidden", "open", "autofocus", "novalidate", NULL};
    return in_list(B, name);
}

char *lyn_safe_attr_url(const char *attr, const char *url) {
    static const char *const IMG[] = {"src", "poster", "srcset", NULL}, *const OK[] = {"http", "https", "mailto", "tel", "sms", "blob", NULL};
    if (lyn_strcasecmp(attr, "srcset") == 0) {
        const char *p = url;
        for (;;) {
            const char *c = p + strcspn(p, ",");
            while (p < c && strchr(" \t\n\f\r", *p)) p++;
            size_t w = 0;
            while (p + w < c && !strchr(" \t\n\f\r", p[w])) w++;
            char *one = lyn_strndup(p, w), *r = lyn_safe_attr_url("src", one);
            bool ok = strcmp(one, r) == 0;
            free(one); free(r);
            if (!ok) return lyn_strdup("about:blank");
            if (!*c) return lyn_strdup(url);
            p = c + 1;
        }
    }
    LynBuf b; lynbuf_init(&b);
    lynbuf_puts(&b, "");
    const unsigned char *p = (const unsigned char *)url;
    while (*p && *p <= 32) p++;
    for (; *p; p++) if (*p != '\t' && *p != '\n' && *p != '\r') lynbuf_putc(&b, (char)*p);
    size_t n = 0;
    while (isalnum((unsigned char)b.data[n]) || (n && b.data[n] && strchr("+.-", b.data[n]))) n++;
    bool ok = true;
    if (b.data[n] == ':' && isalpha((unsigned char)b.data[0])) {
        char *scheme = lyn_strndup(b.data, n);
        ok = in_list(OK, scheme) || (lyn_strcasecmp(scheme, "data") == 0 && in_list(IMG, attr) && lyn_strncasecmp(b.data, "data:image/", 11) == 0);
        free(scheme);
    }
    lynbuf_free(&b);
    return lyn_strdup(ok ? url : "about:blank");
}

void lyn_draw_text(LynBuf *b, const LynVal *v) {
    if (is_nul(v) || v->type == LYN_BOOL) return;
    if (v->type == LYN_ARR) { for (size_t i = 0; i < v->u.a.len; i++) lyn_draw_text(b, v->u.a.items[i]); return; }
    const char *s = lyn_js_text(v);
    lyn_html_escape_into(s, strlen(s), b);
}

/* The value of a field: that of true is 1, as the browser's runtime has it */
static const char *value_text(const LynVal *v) { return is_nul(v) || (v->type == LYN_BOOL && !v->u.b) ? "" : v->type == LYN_BOOL ? "1" : lyn_js_text(v); }

void lyn_draw_attr(LynBuf *b, const char *an, const LynVal *v) {
    static const char *const WORDS[] = {"draggable", "spellcheck", "contenteditable", NULL},
        *const URLS[] = {"href", "xlink:href", "src", "action", "formaction", "poster", "cite", "srcset", "data", "ping", NULL};
    if (lyn_html_is_bool_attr(an)) { if (lyn_js_true(v) && !(is_str(v) && strcmp(v->u.s.ptr, "0") == 0)) lynbuf_appendf(b, " %s", an); return; }
    if (v && v->type == LYN_BOOL && (in_list(WORDS, an) || !lyn_strncasecmp(an, "aria-", 5))) { lynbuf_appendf(b, " %s=\"%s\"", an, v->u.b ? "true" : "false"); return; }
    if (is_nul(v) || (v->type == LYN_BOOL && !v->u.b)) return;
    if (v->type == LYN_BOOL && strcmp(an, "value") != 0) { lynbuf_appendf(b, " %s=\"\"", an); return; }
    const char *s = value_text(v);
    if (!*s && !strcmp(an, "class")) return;
    char *u = in_list(URLS, an) ? lyn_safe_attr_url(an, s) : NULL;
    if (u) s = u;
    lynbuf_appendf(b, " %s=\"", an);
    lyn_html_escape_into(s, strlen(s), b);
    lynbuf_putc(b, '"');
    free(u);
}

const char *lyn_js_html(const LynVal *v) { return is_nul(v) || v->type == LYN_BOOL ? "" : lyn_js_text(v); }

void lyn_draw_textarea(LynBuf *b, const LynVal *v) {
    const char *s = value_text(v);
    if (*s == '\n') lynbuf_putc(b, '\n'); /* the parser drops one */
    lyn_html_escape_into(s, strlen(s), b);
}

void lyn_draw_select(LynBuf *b, size_t from, const LynVal *v) {
    char *want = lyn_html_escape(value_text(v));
    LynBuf o; lynbuf_init(&o);
    lynbuf_puts(&o, "");
    char *t = lyn_strndup(b->data + from, b->len - from), *p = t;
    bool done = false;
    for (char *q; !done && (q = strstr(p, "<option")); ) {
        char *e = strchr(q, '>'), *val, *end = NULL;
        if (!e) break;
        *e = '\0';
        val = strstr(q, " value=\"");
        bool hit;
        size_t w = strlen(want);
        if (val) hit = strncmp(val + 8, want, w) == 0 && val[8 + w] == '"';
        else { end = strchr(e + 1, '<'); const char *s = e + 1; while (blank(*s)) s++; hit = end && strncmp(s, want, w) == 0 && strspn(s + w, " \t\r\n") == (size_t)(end - s) - w; }
        lynbuf_puts(&o, p);
        if (hit && !strstr(q, " selected")) lynbuf_puts(&o, " selected");
        lynbuf_putc(&o, '>');
        done = hit;
        p = e + 1;
    }
    lynbuf_puts(&o, p);
    b->len = from;
    b->data[from] = '\0';
    lynbuf_append(b, o.data, o.len);
    lynbuf_free(&o);
    free(t);
    free(want);
}

int64_t lyn_js_whole(const LynVal *v) {
    if (v && v->type == LYN_INT) return v->u.i;
    double d = lyn_js_num(v);
    return d != d ? 0 : d >= 9223372036854775807.0 ? INT64_MAX : d <= -9223372036854775808.0 ? INT64_MIN : (int64_t)d;
}
