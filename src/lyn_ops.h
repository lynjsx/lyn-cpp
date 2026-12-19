#ifndef LYN_OPS_H
#define LYN_OPS_H

/* What markup means, worked out on the server: the rules of JavaScript, because runtime/dist/c.js works out the
 * same markup in the browser (change both; tests/test_same_on_both_sides.mjs compares them). Compiled .lyncpp files
 * call these. `undefined` is a NULL pointer, `null` a LYN_NULL. Every result belongs to the request. */

#include "lyn_val.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A value of C becomes a value of markup */
LynVal *lyn_v_val(const LynVal *v);
LynVal *lyn_v_str(const char *s);
LynVal *lyn_v_int(int64_t i);
LynVal *lyn_v_uint(uint64_t i);
LynVal *lyn_v_dbl(double d);
LynVal *lyn_v_bool(bool b);
LynVal *lyn_v_char(char c);

#ifndef __cplusplus
#define LYN_V(x) _Generic((x), \
    bool: lyn_v_bool, char: lyn_v_char, char *: lyn_v_str, const char *: lyn_v_str, \
    float: lyn_v_dbl, double: lyn_v_dbl, \
    signed char: lyn_v_int, short: lyn_v_int, int: lyn_v_int, long: lyn_v_int, long long: lyn_v_int, \
    unsigned char: lyn_v_uint, unsigned short: lyn_v_uint, unsigned int: lyn_v_uint, unsigned long: lyn_v_uint, unsigned long long: lyn_v_uint, \
    LynVal *: lyn_v_val, const LynVal *: lyn_v_val)(x)
#endif

bool        lyn_js_true(const LynVal *v);
double      lyn_js_num(const LynVal *v);
int64_t     lyn_js_whole(const LynVal *v);                    /* a whole number, as close as C has it */
const char *lyn_js_text(const LynVal *v);
void        lyn_js_number_text(double d, char out[40]);
bool        lyn_js_same(const LynVal *a, const LynVal *b);   /* === */
LynVal     *lyn_js_op(const char *op, const LynVal *a, const LynVal *b);
LynVal     *lyn_js_un(const char *op, const LynVal *a);
LynVal     *lyn_js_get(const LynVal *o, const char *key);
LynVal     *lyn_js_at(const LynVal *o, const LynVal *key);
LynVal     *lyn_js_call(const LynVal *o, const char *method, int n, LynVal *const *a);
LynVal     *lyn_js_fn(const char *name, int n, LynVal *const *a);
LynVal     *lyn_js_list(void);
LynVal     *lyn_js_object(void);
void        lyn_js_push(LynVal *list, const LynVal *v);
void        lyn_js_spread(LynVal *into, const LynVal *v);
void        lyn_js_set(LynVal *obj, const char *key, const LynVal *v);
/* lyn_as_int and so on of a value that state can change */
LynVal     *lyn_js_cast(const char *type, const LynVal *v, const LynVal *fallback);

/* Methods and functions that markup knows on both sides */
bool lyn_js_known_method(const char *name, int *min, int *max);
bool lyn_js_known_fn(const char *name, int *min, int *max);
const char *const *lyn_js_methods(void);

/* HTML */
bool  lyn_html_is_bool_attr(const char *name);
char *lyn_safe_attr_url(const char *attr, const char *url);   /* "javascript:..." becomes "about:blank"; free it */
void  lyn_draw_text(LynBuf *b, const LynVal *v);
void  lyn_draw_attr(LynBuf *b, const char *name, const LynVal *v);
const char *lyn_js_html(const LynVal *v);                                   /* html={...}: text as it is, "" for nothing */
void  lyn_draw_textarea(LynBuf *b, const LynVal *v);
void  lyn_draw_select(LynBuf *b, size_t from, const LynVal *v);             /* marks the chosen <option> of what was drawn since */

#ifdef __cplusplus
}
#endif

#endif
