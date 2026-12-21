#define _POSIX_C_SOURCE 200809L
#include "lyn_rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *key, *path; const LynVal *val; bool state; } Cap;
struct LynRtBag { Cap *c; int n, cap; int *dep, nd, cd; bool seen; };
struct LynRtVar { const char *name, *key; LynVal *val, *live; };

void lyn_rt_begin(LynRt *rt, LynReqCtx *rc, const char *name) {
    memset(rt, 0, sizeof(*rt));
    rt->rc = rc;
    rt->name = name;
    lynbuf_init(&rt->b);
    lynbuf_puts(&rt->b, "");
    lyn_rt_bag(rt);
}

void lyn_rt_drop(LynRt *rt) {
    for (int i = 0; i < rt->nbags; i++) { free(rt->bags[i].c); free(rt->bags[i].dep); }
    for (int i = 0; i < rt->nvars; i++) lyn_free(rt->vars[i].live);
    free(rt->bags);
    free(rt->vars);
    lynbuf_free(&rt->b);
    memset(rt, 0, sizeof(*rt));
}

static void *grow(void *p, size_t n) { void *q = realloc(p, n); if (!q) abort(); return q; }

/* ================= State ================= */

static LynRtVar *add_var(LynRt *rt, const char *name, LynVal *v) {
    rt->vars = (LynRtVar *)grow(rt->vars, (size_t)(rt->nvars + 1) * sizeof(LynRtVar));
    LynRtVar *x = &rt->vars[rt->nvars++];
    memset(x, 0, sizeof(*x));
    x->name = name;
    x->val = v;
    return x;
}

LynVal *lyn_rt_state(LynRt *rt, const char *name, LynVal *first) { return add_var(rt, name, lyn_v_val(first))->val; }

/* The first component of the page that has it says what it is */
LynVal *lyn_rt_context(LynRt *rt, const char *name, const char *key, LynVal *first) {
    LynVal *v = rt->rc ? lyn_ctx_get(&rt->rc->ctx, key) : NULL;
    if (v) v = lyn_p(lyn_clone(v));
    else {
        v = lyn_v_val(first);
        if (rt->rc) lyn_ctx_set(&rt->rc->ctx, key, lyn_clone(v), LYN_CTX_SAFE);
    }
    add_var(rt, name, v)->key = key;
    return v;
}

LynVal *lyn_rt_live(LynRt *rt, const char *name, const char *channel, LynVal *first, const char *wire, const LynVal *args) {
    LynRtVar *x = add_var(rt, name, lyn_v_val(first));
    LynVal *m = x->live = lyn_obj();
    lyn_obj_set_str(m, "channel", channel ? channel : "");
    if (rt->rc && rt->rc->app) lyn_obj_set_int(m, "cursor", rt->rc->app->live.cursor);
    if (wire) {
        lyn_obj_set_str(m, "rpc", wire);
        LynVal *a;
        if (args && args->type != LYN_ARR) { a = lyn_arr(); lyn_arr_push(a, lyn_clone(args)); }
        else a = args ? lyn_clone(args) : lyn_arr();
        lyn_obj_set(m, "args", a);
    }
    return x->val;
}

/* ================= What the browser needs ================= */

int lyn_rt_bag(LynRt *rt) {
    if (rt->nbags == rt->cbags) {
        rt->cbags = rt->cbags ? rt->cbags * 2 : 8;
        rt->bags = (LynRtBag *)grow(rt->bags, (size_t)rt->cbags * sizeof(LynRtBag));
    }
    memset(&rt->bags[rt->nbags], 0, sizeof(LynRtBag));
    return rt->nbags++;
}

void lyn_rt_dep(LynRt *rt, int to, int from) {
    LynRtBag *b = &rt->bags[to > 0 ? to : 0];
    for (int i = 0; i < b->nd; i++) if (b->dep[i] == from) return;
    if (b->nd == b->cd) { b->cd = b->cd ? b->cd * 2 : 4; b->dep = (int *)grow(b->dep, (size_t)b->cd * sizeof(int)); }
    b->dep[b->nd++] = from;
}

static void put(LynRt *rt, int bag, Cap c) {
    LynRtBag *b = &rt->bags[bag > 0 ? bag : 0];
    for (int i = 0; i < b->n; i++) if (b->c[i].state == c.state && strcmp(b->c[i].key, c.key) == 0 && strcmp(b->c[i].path, c.path) == 0) { b->c[i].val = c.val; return; }
    if (b->n == b->cap) { b->cap = b->cap ? b->cap * 2 : 8; b->c = (Cap *)grow(b->c, (size_t)b->cap * sizeof(Cap)); }
    b->c[b->n++] = c;
}
void lyn_rt_cap(LynRt *rt, int bag, const char *key, const LynVal *val, const char *path) { put(rt, bag, (Cap){key, path, val, false}); }
void lyn_rt_cap_state(LynRt *rt, int bag, const char *name, const char *path) { put(rt, bag, (Cap){name, path, NULL, true}); }

static bool same_word(const char *path, const char *key) { size_t n = strlen(key); return *path == '.' && strncmp(path + 1, key, n) == 0 && (!path[1 + n] || strchr(".[#@*", path[1 + n])); }

/* The part of v that the paths name. Columns with secrets never go along. */
static LynVal *part(const LynVal *v, const char *const *p, int n) {
    if (!v) return lyn_null();
    if (v->type != LYN_ARR && v->type != LYN_OBJ) return lyn_clone(v);
    for (int i = 0; i < n; i++) if (*p[i] == '*') { LynVal *all = lyn_clone(v); lyn_db_drop_secrets(all); return all; }
    const char **q = (const char **)malloc((size_t)(n + 1) * sizeof(char *));
    if (!q) abort();
    LynVal *o = v->type == LYN_ARR ? lyn_arr() : lyn_obj();
    int each = 0;
    bool count = false;
    for (int i = 0; i < n; i++) { if (strncmp(p[i], "[]", 2) == 0) q[each++] = p[i] + 2; else if (*p[i] == '#') count = true; }
    if (v->type == LYN_ARR) { for (size_t i = 0; (each || count) && i < v->u.a.len; i++) lyn_arr_push(o, each ? part(v->u.a.items[i], q, each) : lyn_null()); }
    else for (size_t i = 0; i < v->u.o.len; i++) {
        const LynKV *kv = &v->u.o.entries[i];
        if (lyn_db_is_secret_column(kv->key)) continue;
        int k = each;
        bool key = false;
        const char **w = (const char **)malloc((size_t)(n + 1) * sizeof(char *));
        if (!w) abort();
        if (k) memcpy(w, q, (size_t)k * sizeof(char *));
        for (int j = 0; j < n; j++) { if (same_word(p[j], kv->key)) w[k++] = p[j] + 1 + strlen(kv->key); else if (*p[j] == '@' || (*p[j] == '#' && strcmp(kv->key, "length") == 0)) key = true; }
        if (k) lyn_obj_set(o, kv->key, part(kv->val, w, k));
        else if (key) lyn_obj_set(o, kv->key, strcmp(kv->key, "length") == 0 ? part(kv->val, w, 0) : lyn_null());
        free(w);
    }
    free(q);
    return o;
}

static void walk(LynRt *rt, int i) {
    if (rt->bags[i].seen) return;
    rt->bags[i].seen = true;
    for (int k = 0; k < rt->bags[i].nd; k++) walk(rt, rt->bags[i].dep[k]);
}

static int paths_of(const LynRt *rt, const char *key, bool state, const char ***out, int *cap, const LynVal **val) {
    int n = 0;
    for (int i = 0; i < rt->nbags; i++) for (int k = 0; rt->bags[i].seen && k < rt->bags[i].n; k++) {
        const Cap *c = &rt->bags[i].c[k];
        if (c->state != state || strcmp(c->key, key) != 0) continue;
        if (n == *cap) { *cap = *cap ? *cap * 2 : 16; *out = (const char **)grow((void *)*out, (size_t)*cap * sizeof(char *)); }
        (*out)[n++] = c->path;
        *val = c->val;
    }
    return n;
}

static LynVal *payload(LynRt *rt, const char *contexts, LynBuf *missing) {
    LynVal *pay = lyn_obj(), *state = lyn_obj(), *props = lyn_obj(), *live = lyn_obj();
    const char **p = NULL;
    int cap = 0;
    const LynVal *val;
    walk(rt, 0);
    for (int i = 0; i < rt->nvars; i++) {
        LynRtVar *x = &rt->vars[i];
        int n = paths_of(rt, x->name, true, &p, &cap, &val);
        if (!n) continue;
        static const char *const ALL[] = {"*"};
        lyn_obj_set(state, x->name, x->key ? part(x->val, ALL, 1) : part(x->val, p, n)); /* a context is shared: all of it */
        if (x->live) lyn_obj_set(live, x->name, lyn_clone(x->live));
    }
    for (int i = 0; i < rt->nbags; i++) for (int k = 0; rt->bags[i].seen && k < rt->bags[i].n; k++) {
        const Cap *c = &rt->bags[i].c[k];
        if (c->state || lyn_obj_has(props, c->key)) continue;
        int n = paths_of(rt, c->key, false, &p, &cap, &val);
        lyn_obj_set(props, c->key, part(val, p, n));
    }
    free((void *)p);
    for (const char *c = contexts; *c;) {
        size_t n = strcspn(c, ",");
        char one[200];
        snprintf(one, sizeof(one), "%.*s", (int)n, c);
        if (!lyn_obj_has(state, one)) lynbuf_appendf(missing, "%s%s", missing->len ? "," : "", one);
        c += n + (c[n] == ',');
    }
    lyn_obj_set(pay, "state", state);
    lyn_obj_set(pay, "props", props);
    if (live->u.o.len) lyn_obj_set(pay, "live", live); else lyn_free(live);
    return pay;
}

/* The browser code of the component goes into the page when one of its interactive parts is there */
static void use_code(LynReqCtx *rc, const char *comp, const char *reg, const char *missing, LynBuf *name) {
    LynVal *info = rc->app ? lyn_obj_get(rc->app->comp_js, comp) : NULL;
    rc->needs_lyn = true;
    if (lyn_obj_get_bool(info, "needs_blocks", false))  rc->needs_blocks = true;
    if (lyn_obj_get_bool(info, "needs_context", false)) rc->needs_context = true;
    if (lyn_obj_get_bool(info, "needs_server", false))  rc->needs_server = true;
    if (lyn_obj_get_bool(info, "needs_live", false))    rc->needs_live = true;
    if (!lyn_obj_has(rc->used_comps, comp)) lyn_obj_set_str(rc->used_comps, comp, lyn_obj_get_str(info, rc->dev ? "js_debug" : "js", ""));
    lynbuf_puts(name, reg);
    if (!*missing) return;
    lynbuf_appendf(name, "!%s", missing); /* a context that only a part reads which isn't there */
    if (lyn_obj_has(rc->used_comps, name->data)) return;
    LynBuf js; lynbuf_init(&js);
    lynbuf_appendf(&js, "__lc.vary(\"%s\",\"%s\",\"%s\");\n", reg, name->data, missing);
    lyn_obj_set_str(rc->used_comps, name->data, js.data);
    lynbuf_free(&js);
}

/* ================= HTML ================= */

void lyn_rt_root(LynRt *rt, LynBuf *b) { if (b == &rt->b) { rt->root = b->len; rt->has_root = true; } }
void lyn_rt_mark(LynRt *rt) { rt->marked = true; }
void lyn_rt_open(LynRt *rt) { rt->has_root = false; }
void lyn_rt_close(LynRt *rt) { (void)rt; }

static char *finish(LynRt *rt, const char *reg, const char *contexts, bool block) {
    if (!rt->rc || !(rt->marked || block)) {
        char *h = lynbuf_steal(&rt->b);
        lyn_rt_drop(rt);
        return h ? h : lyn_strdup("");
    }
    LynBuf o, missing, name, at;
    lynbuf_init(&o); lynbuf_init(&missing); lynbuf_init(&name); lynbuf_init(&at);
    lynbuf_puts(&missing, "");
    LynVal *pay = payload(rt, contexts, &missing);
    use_code(rt->rc, rt->name, reg, missing.data, &name);
    int id = ++rt->rc->island_seq;
    lynbuf_appendf(&at, " data-pe-id=\"c%d\" data-pe-comp=\"%s\"", id, name.data);
    if (block || !rt->has_root) {
        lynbuf_appendf(&o, "<div%s style=\"display:contents\">%s", at.data, block ? "<!--pe:b:root-->" : "");
        lynbuf_append(&o, rt->b.data, rt->b.len);
        lynbuf_appendf(&o, "%s</div>", block ? "<!--/pe:b:root-->" : "");
    } else {
        lynbuf_append(&o, rt->b.data, rt->root);
        lynbuf_puts(&o, at.data);
        lynbuf_append(&o, rt->b.data + rt->root, rt->b.len - rt->root);
    }
    char *j = lyn_json_stringify_safe(pay);
    lynbuf_appendf(&o, "<script type=\"application/json\" data-pe-state=\"c%d\">", id);
    lynbuf_puts(&o, j);
    lynbuf_puts(&o, "</script>");
    free(j);
    lyn_free(pay);
    lynbuf_free(&missing); lynbuf_free(&name); lynbuf_free(&at);
    lyn_rt_drop(rt);
    return lynbuf_steal(&o);
}

char *lyn_rt_finish(LynRt *rt, const char *reg, const char *contexts) { return finish(rt, reg, contexts, false); }
char *lyn_rt_finish_root(LynRt *rt, const char *reg, const char *contexts) { return finish(rt, reg, contexts, true); }

char *lyn_rt_html(LynRt *rt, const char *html) {
    char *h = lyn_strdup(html ? html : "");
    lyn_rt_drop(rt);
    return h;
}

void lyn_draw_component(LynReqCtx *rc, LynBuf *b, const char *name, const LynVal *props, const char *children) {
    char *h = lyn_render_component(rc, name, props, children);
    lynbuf_puts(b, h);
    free(h);
}

LynVal *lyn_rt_result(const LynVal *v) { return v ? lyn_clone(v) : lyn_null(); }
