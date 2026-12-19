#ifndef LYN_RT_H
#define LYN_RT_H

/* What a compiled component calls while it draws (lyn_component.c writes these calls). It collects what the
 * browser needs of the component: the values that browser code reads, and of objects only the fields it reads. */

#include "lyn_eval.h"
#include "lyn_ops.h"
#include "lyn_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LynRtBag LynRtBag;
typedef struct LynRtVar LynRtVar;
typedef struct {
    LynReqCtx  *rc;
    const char *name;
    LynBuf      b;            /* the HTML */
    size_t      root;         /* where attributes of the outer element go */
    bool        has_root, marked;
    LynRtBag   *bags;
    int         nbags, cbags;
    LynRtVar   *vars;
    int         nvars;
} LynRt;

void    lyn_rt_begin(LynRt *rt, LynReqCtx *rc, const char *name);
void    lyn_rt_drop(LynRt *rt);
LynVal *lyn_rt_state(LynRt *rt, const char *name, LynVal *first);
LynVal *lyn_rt_context(LynRt *rt, const char *name, const char *key, LynVal *first);
LynVal *lyn_rt_live(LynRt *rt, const char *name, const char *channel, LynVal *first, const char *wire, const LynVal *args);

/* Bag 0 is what the page needs. A derived value has its own bag, and it counts when something reads that value.
 * path: ".name" a field, "[]" every item, "#" the length, "@" the keys, "*" all of it, "" that it is there */
int  lyn_rt_bag(LynRt *rt);
void lyn_rt_dep(LynRt *rt, int to, int from);
void lyn_rt_cap(LynRt *rt, int bag, const char *key, const LynVal *val, const char *path);
void lyn_rt_cap_state(LynRt *rt, int bag, const char *name, const char *path);

void  lyn_rt_root(LynRt *rt, LynBuf *b);
void  lyn_rt_mark(LynRt *rt);                          /* something interactive was drawn */
void  lyn_rt_open(LynRt *rt);
void  lyn_rt_close(LynRt *rt);
char *lyn_rt_finish(LynRt *rt, const char *reg, const char *contexts);
char *lyn_rt_finish_root(LynRt *rt, const char *reg, const char *contexts);
char *lyn_rt_html(LynRt *rt, const char *html);
void  lyn_draw_component(LynReqCtx *rc, LynBuf *b, const char *name, const LynVal *props, const char *children);

/* What a function gives back, as a value of its own */
LynVal *lyn_rt_result(const LynVal *v);

#ifdef __cplusplus
}
#endif

#endif
