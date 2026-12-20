    /* ================= What follows the state ================= */

    using EachName = std::function<void(Var *, size_t, size_t)>;

    static void hidden_names(const Nd *n, std::set<std::string> &hide) { /* names that a lambda has of its own */
        if (!n) return;
        if (n->k == N_PARAM) hide.insert(n->str);
        if (n->k == S_DECL || n->k == S_BIND) for (const Nd *x : n->v) hide.insert(x->str);
        if (n->k == S_CATCH) hide.insert(n->str);
        if (n->k == N_LAMBDA) { /* those of lambdas in it are theirs, and hiding them here does no harm */ }
        hidden_names(n->a, hide); hidden_names(n->b, hide); hidden_names(n->c, hide); hidden_names(n->d, hide);
        for (const Nd *x : n->v) hidden_names(x, hide);
    }

    void names_nd(const Nd *n, const Scope *sc, const std::set<std::string> &hide, const EachName &f, bool handlers) {
        if (!n) return;
        if (n->k == N_ID) { if (!hide.count(n->str)) { Var *v = lookup(sc, n->str); if (v) f(v, n->s, n->e); } return; }
        if (n->k == N_OPAQUE) { each_name(n->s, n->e, sc, [&](Var *v, size_t a, size_t b) { if (!hide.count(v->name)) f(v, a, b); }, handlers); return; }
        if (n->k == N_ATTR && is_event_attr(n) && !handlers) return; /* handlers read the state when they run */
        if (n->k == N_LAMBDA || n->k == S_BLOCK || n->k == S_FOR || n->k == S_RANGE || n->k == S_IF) {
            std::set<std::string> in = hide;
            hidden_names(n, in);
            names_nd(n->a, sc, in, f, handlers); names_nd(n->b, sc, n->k == S_RANGE ? hide : in, f, handlers); names_nd(n->c, sc, in, f, handlers); names_nd(n->d, sc, in, f, handlers);
            for (const Nd *x : n->v) names_nd(x, sc, in, f, handlers);
            return;
        }
        names_nd(n->a, sc, hide, f, handlers); names_nd(n->b, sc, hide, f, handlers); names_nd(n->c, sc, hide, f, handlers); names_nd(n->d, sc, hide, f, handlers);
        for (const Nd *x : n->v) names_nd(x, sc, hide, f, handlers);
        for (const Nd *x : n->attr) names_nd(x, sc, hide, f, handlers);
    }

    /* Every name of the component in C++ text */
    void each_name(size_t s, size_t e, const Scope *sc, const EachName &f, bool handlers = false) {
        size_t from = s;
        char before = 0;
        while (s < e) {
            if (t[s] == '<' && starts_markup(t, s, e, from)) {
                size_t after = e;
                Nd *n = parse_markup(src, s, e, &after);
                if (n) { names_nd(n, sc, {}, f, handlers); s = after; before = '>'; continue; }
            }
            if (t[s] == '[' && lambda_at(t, s, e, from)) {
                /* a lambda: read as a tree when that is possible, so that its own names hide those outside */
                size_t cl = s, ob = e;
                while (cl < e && t[cl] != ']') cl++;
                for (size_t p = cl + 1; p < e;) { p = space(t, p, e); if (p >= e) break; if (t[p] == '{') { ob = p; break; } if (t[p] == '(') { p = match(src, p, e) + 1; continue; } p++; }
                size_t be = ob < e ? match(src, ob, e) : e;
                if (be < e) { Nd *n = parse_expr(src, s, be + 1); if (n->k == N_LAMBDA) { names_nd(n, sc, {}, f, handlers); s = be + 1; before = '}'; continue; } }
            }
            size_t j = skip(t, s, e);
            if (j != s) { s = j; before = '"'; continue; }
            if (isspace(static_cast<unsigned char>(t[s]))) { s++; continue; }
            if (word_char(t[s])) {
                size_t we = word_end(t, s, e);
                bool member = before == '.' || (before == '>' && s >= 2 && t[s - 2] == '-') || (before == ':' && s >= 2 && t[s - 2] == ':');
                if (!member) { Var *v = lookup(sc, t.substr(s, we - s)); if (v) f(v, s, we); }
                s = we;
                before = 'a';
                continue;
            }
            before = t[s++];
        }
    }

    static bool follows_var(const Var *v) { return v->kind == V_STATE || v->kind == V_DERIVED || (v->kind == V_FN && v->reads); }
    std::string follows(size_t s, size_t e, const Scope *sc) { /* the state that [s, e) reads, or "" */
        std::string hit;
        each_name(s, e, sc, [&](Var *v, size_t, size_t) { if (hit.empty() && follows_var(v)) hit = v->name; });
        return hit;
    }
    bool has_handler(size_t s, size_t e) { /* markup with handlers in [s, e)? */
        bool hit = false;
        size_t from = s;
        std::function<void(const Nd *)> look = [&](const Nd *n) {
            if (!n || hit) return;
            if (n->k == N_ATTR && is_event_attr(n)) { hit = true; return; }
            if (n->k == N_OPAQUE) { hit = has_handler(n->s, n->e); return; }
            look(n->a); look(n->b); look(n->c); look(n->d);
            for (const Nd *x : n->v) look(x);
            for (const Nd *x : n->attr) look(x);
        };
        while (s < e && !hit) {
            if (t[s] == '<' && starts_markup(t, s, e, from)) { size_t after = e; Nd *n = parse_markup(src, s, e, &after); if (n) { look(n); s = after; continue; } }
            size_t j = skip(t, s, e);
            s = j == s ? s + 1 : j;
        }
        if (!hit && from < e) { /* a lambda of the component that gives such markup */ }
        return hit;
    }

    static bool ends_by_return(const Stmt *x) {
        if (!x) return false;
        if (x->k == ST_RETURN) return true;
        if (x->k == ST_IF) return x->b && ends_by_return(x->a) && ends_by_return(x->b);
        if (x->k == ST_BLOCK) { if (x->a) return ends_by_return(x->a); return !x->v.empty() && ends_by_return(x->v.back()); }
        return false;
    }
    static bool has_return(const Stmt *x) {
        if (!x) return false;
        if (x->k == ST_RETURN) return true;
        if (has_return(x->a) || has_return(x->b)) return true;
        for (const Stmt *y : x->v) if (has_return(y)) return true;
        return false;
    }
    static int page_kind(const std::string &op) { return op[0] == 't' ? 0 : op[0] == 'h' ? 1 : 2; }

    bool derive(Var *v) { if (v->kind != V_SERVER) return false; v->kind = V_DERIVED; return true; }

    /* One round: gives whether something new was found. depth: conditions on state around x */
    bool spread(Stmt *x, int depth) {
        if (!x) return false;
        bool ch = false;
        x->depth = depth;
        switch (x->k) {
            case ST_BLOCK:
                ch |= spread(x->a, depth);
                for (Stmt *y : x->v) ch |= spread(y, depth);
                break;
            case ST_IF: {
                ch |= spread(x->init, depth);
                bool st = !x->konst_if && !follows(x->xs, x->xe, x->sc).empty();
                if (st && (has_return(x->a) || has_return(x->b)) && !pending_any) { pending_any = true; ch = true; }
                ch |= spread(x->a, depth + st);
                ch |= spread(x->b, depth + st);
                break;
            }
            case ST_DECL:
                for (size_t i = 0; i < x->vars.size(); i++) {
                    Var *v = x->vars[i];
                    v->depth = depth;
                    size_t a = x->inits[x->bind ? 0 : i * 2], b = x->inits[x->bind ? 1 : i * 2 + 1];
                    if (v->kind == V_FN) {
                        if (v->reads) continue;
                        bool r = false;
                        std::set<std::string> hide;
                        hidden_names(v->fn, hide);
                        if (v->fn->k == N_LAMBDA) names_nd(v->fn->b, x->sc, hide, [&](Var *o, size_t, size_t) { r = r || follows_var(o); }, false);
                        else r = !follows(a, b, x->sc).empty();
                        if (r) { v->reads = true; ch = true; }
                        continue;
                    }
                    if (v->kind != V_SERVER || !b) continue;
                    if (!follows(a, b, x->sc).empty() || ((v->node || t[a] == '<') && has_handler(a, b))) ch |= derive(v);
                }
                break;
            case ST_MUT: {
                bool f = !follows(x->s, x->e, x->sc).empty() || has_handler(x->s, x->e);
                for (Var *v : x->vars) f = f || depth > v->depth;
                if (f) for (Var *v : x->vars) ch |= derive(v);
                break;
            }
            case ST_PAGE: {
                int k = page_kind(x->op);
                if (!page_any[k] && (depth || pending_any || !follows(x->xs, x->xe, x->sc).empty())) { page_any[k] = true; ch = true; }
                break;
            }
            default: break;
        }
        return ch;
    }

    /* ================= What the names in browser code mean ================= */

    struct Res { Scope *sc; bool handler; };

    static void take(Nd *n, const Nd *x) { if (x) { n->fl |= x->fl; n->loc |= x->loc; } }
    Decl *server_fn(const std::string &name, size_t pos) { return decl || true ? find_decl(m, name, ns, pos, D_FN, false) : nullptr; }

    /* Does a lambda wait for the server? */
    bool waits(const Nd *n, const Scope *sc) {
        if (!n || n->k == N_LAMBDA) return false;
        if (n->k == N_CALL && n->a && n->a->k == N_ID) {
            Var *v = lookup(sc, n->a->str);
            if (v && v->kind == V_FN) { if (fn_waits(v, sc)) return true; }
            else if (v && v->kind == V_LOCAL) { if (v->async_) return true; }
            else if (!v) {
                if (n->a->str == "lyn::upload" || lyn_name(n->a->str, "upload")) return true;
                if (!of_library(n->a->str)) { Decl *de = server_fn(n->a->str, n->s); if (de && de->guarded) return true; }
            }
        }
        if (waits(n->a, sc) || waits(n->b, sc) || waits(n->c, sc) || waits(n->d, sc)) return true;
        for (const Nd *x : n->v) if (waits(x, sc)) return true;
        return false;
    }
    bool fn_waits(Var *v, const Scope *sc) {
        if (v->async_ || v->busy || v->fn->k != N_LAMBDA) return v->async_;
        v->busy = true;
        bool w = waits(v->fn->b, sc);
        v->busy = false;
        return v->async_ = w;
    }

    Var *local(const Nd *at, const std::string &name, Res &r) {
        Var *v = new_var(name, V_LOCAL, at->s);
        v->level = level;
        r.sc = bind(r.sc, v);
        return v;
    }

    void res_lambda(Res &r, Nd *n, Nd *list, const char *how) {
        Scope *sc = r.sc;
        if (++level > 60) { level--; throw Cant{n->s, "SYNTAX", "This is nested too deeply"}; }
        bool handler = r.handler;
        for (size_t i = 0; i < n->v.size(); i++) {
            Nd *p = n->v[i];
            Var *v = local(p, p->str, r);
            v->type = p->type; v->kindc = type_kind(p->type); v->byref = p->ref && !p->konst;
            v->node = is_node_type(p->type);
            v->lam = n;
            p->var = v;
            if (how) {
                bool red = !strcmp(how, "reduce"), sort = !strcmp(how, "sorted");
                if (sort || i == (red ? 1u : 0u)) { v->from = list; v->seg = "[]"; }
                if (!strcmp(how, "map")) { v->list = list; v->idx = "$i" + std::to_string(level); }
            }
        }
        res(r, n->b);
        n->fl = n->b->fl & ~F_AWAIT;
        n->loc = n->b->loc & ~(uint64_t(1) << level);
        level--;
        r.sc = sc;
        r.handler = handler;
    }

    /* A lambda of the component, when browser code uses it */
    void use_fn(Var *v, Scope *sc, size_t at) {
        if (v->fn->k != N_LAMBDA) throw Cant{v->fn->why_at ? v->fn->why_at : at, "BROWSER", v->fn->why};
        if (v->done) return;
        v->done = true;
        /* the names that were there before it, and itself */
        Scope *own = sc;
        while (own && own->v != v) own = own->up;
        Res r{own ? own : sc, true};
        int lv = level;
        level = 0;
        try { res_lambda(r, v->fn, nullptr, nullptr); } catch (...) { level = lv; v->done = false; throw; }
        level = lv;
        fn_waits(v, sc);
        v->fnfl = v->fn->fl;
        fn_order.push_back(v);
    }

    void res_call(Res &r, Nd *n) {
        Nd *f = n->a;
        if (!f) { n->mode = M_OPAQUE; for (Nd *x : n->v) { res(r, x); take(n, x); } return; } /* Type x(1, 2) */
        if (f->k == N_ID) {
            Var *v = lookup(r.sc, f->str);
            if (v && (v->kind == V_FN || (v->kind == V_LOCAL))) {
                f->var = v;
                for (Nd *x : n->v) { if (x->k == N_LAMBDA) res_lambda(r, x, nullptr, nullptr); else res(r, x); take(n, x); }
                if (v->kind == V_FN) {
                    n->mode = M_FN;
                    use_fn(v, r.sc, n->s);
                    if (v->async_) { n->fl |= F_AWAIT; if (!r.handler) throw Cant{n->s, "CALL", v->name + "() asks the server, so markup can't show its result: call it in a handler and keep the result in state"}; }
                    if (v->reads) n->fl |= F_STATE;
                    n->fl |= v->fnfl & (F_MARK | F_EVENT | F_COMP);
                    if (r.handler) n->fl |= F_BROWSER;
                    if (n->v.size() != v->fn->v.size()) throw Cant{n->s, "CALL", fmt("%s takes %zu value%s, and here %s %zu", v->name.c_str(), v->fn->v.size(), v->fn->v.size() == 1 ? "" : "s", n->v.size() == 1 ? "is" : "are", n->v.size())};
                    for (size_t i = 0; i < n->v.size(); i++) if (static_cast<Var *>(v->fn->v[i]->var)->byref) throw Cant{n->v[i]->s, "CALL", v->name + " takes a reference to change it, and the browser can't repeat that: return the new value"};
                } else {
                    n->mode = M_LOCAL;
                    n->loc |= uint64_t(1) << v->level;
                    if (v->async_) n->fl |= F_AWAIT;
                    n->fl |= F_BROWSER;
                }
                return;
            }
            if (!v) {
                std::string p = plain_name(f->str);
                bool own = !of_library(f->str);
                Decl *de = own ? server_fn(f->str, f->s) : nullptr;
                if (!de && (lyn_name(f->str, "Page::path"))) { n->mode = M_PATH; if (reg) reg->nav = true; else hnav = true; return; }
                const Known *k = de ? nullptr : known(FUNCS, p), *b = de ? nullptr : known(BROWSER, p);
                if (b && own && !lyn_name(f->str, b->name)) b = nullptr;
                if (r.handler && b) {
                    if (static_cast<int>(n->v.size()) < b->min || static_cast<int>(n->v.size()) > b->max) throw Cant{n->s, "CALL", fmt("lyn::%s takes %d value%s", b->name, b->min, b->min == 1 ? "" : "s")};
                    n->mode = M_STD; n->str = p; n->fl |= F_BROWSER;
                    if (p == "js" && n->v[0]->k != N_STR) throw Cant{n->s, "CALL", "lyn::js takes text in quotes: lyn::js(\"document.title\")"};
                    for (Nd *x : n->v) { if (x->k == N_LAMBDA) { bool w = waits(x->b, r.sc); (void)w; res_lambda(r, x, nullptr, nullptr); } else res(r, x); take(n, x); }
                    if (p == "upload") n->fl |= F_AWAIT;
                    return;
                }
                if (b && !k && !r.handler) throw Cant{n->s, "CALL", "lyn::" + p + "() works in the browser only: call it in a handler, onClick={[&]{ ... }}"};
                if (k) {
                    if (static_cast<int>(n->v.size()) < k->min || static_cast<int>(n->v.size()) > k->max) { n->mode = M_OPAQUE; n->why = p + "() in this form can't be repeated in the browser"; }
                    else { n->mode = M_STD; n->str = p; }
                    Nd *list = (p == "map" || p == "filter" || p == "sorted") && !n->v.empty() ? n->v[0] : nullptr;
                    for (Nd *x : n->v) {
                        if (x->k == N_LAMBDA) { if (waits(x->b, r.sc)) throw Cant{x->s, "CALL", "A lambda in " + p + "() can't wait for the server: use a for loop"}; res_lambda(r, x, list, list ? p.c_str() : nullptr); }
                        else res(r, x);
                        take(n, x);
                    }
                    if (r.handler && has_word(CHANGING_FUNCS, p)) n->fl |= F_BROWSER;
                    return;
                }
                for (Nd *x : n->v) { if (x->k == N_LAMBDA) res_lambda(r, x, nullptr, nullptr); else res(r, x); take(n, x); }
                if (de && r.handler) {
                    if (!de->guarded) throw Cant{n->s, "CALL", f->str + " can't be called from the browser. Above it, say who may: // @Public (everybody), // @Auth (who is signed in) or // @Permission(\"...\")"};
                    size_t most = de->proto.params.size(), least = 0;
                    for (const Param &q : de->proto.params) if (q.def.empty()) least++;
                    if (n->v.size() < least || n->v.size() > most) throw Cant{n->s, "CALL", fmt("%s takes %zu value%s, and here %s %zu", f->str.c_str(), least, least == 1 ? "" : "s", n->v.size() == 1 ? "is" : "are", n->v.size())};
                    de->called = true;
                    n->mode = M_SERVER; n->str = de->wire;
                    n->fl |= F_AWAIT | F_BROWSER;
                    for (size_t i = 0; i < n->v.size(); i++) n->v[i]->op = n->v[i]->k == N_ID || n->v[i]->k == N_BIN ? n->v[i]->op : n->v[i]->op;
                    if (reg) reg->server = true; else hserver = true;
                    f->var = nullptr;
                    n->why = "";
                    server_args[n] = de;
                    return;
                }
                if (r.handler) {
                    if (f->str.compare(0, 5, "lyn::") == 0) throw Cant{n->s, "CALL", f->str + "() runs on the server only. Call it in a function of your own, with // @Public, // @Auth or // @Permission(\"...\") above it"};
                    if (isupper(static_cast<unsigned char>(f->str[f->str.rfind(':') == std::string::npos ? 0 : f->str.rfind(':') + 1])) == 0)
                        throw Cant{n->s, "CALL", f->str + "() is no function that the browser has. If it runs on the server, put it in a .lyncpp file and say above it who may call it: // @Public, // @Auth or // @Permission(\"...\"). If it only computes, write it as a lambda in the component"};
                }
                n->mode = M_OPAQUE;
                n->why = f->str + "() runs on the server only, and this part is worked out in the browser. Work it out above, write it as a lambda in the component, or call it in a handler";
                return;
            }
        }
        if (f->k == N_MEMBER) {
            const std::string &mname = f->str;
            Var *pv = f->a->k == N_ID ? lookup(r.sc, f->a->str) : nullptr;
            if (pv && pv->kind == V_PROPS && mname == "children") { n->mode = M_CHILDREN; n->fl |= F_HTML; f->a->var = pv; return; }
            res(r, f->a);
            take(f, f->a);
            take(n, f->a);
            const Known *k = known(METHODS, mname), *c2 = known(CHANGES, mname);
            int cnt = static_cast<int>(n->v.size());
            if (k && (cnt < k->min || cnt > k->max)) k = nullptr;
            if (c2 && (cnt < c2->min || cnt > c2->max)) c2 = nullptr;
            for (Nd *x : n->v) {
                if (x->k == N_LAMBDA) { if (waits(x->b, r.sc) && k) throw Cant{x->s, "CALL", "A lambda in ." + mname + "() can't wait for the server: use a for loop"}; res_lambda(r, x, f->a, k ? mname.c_str() : nullptr); }
                else if (x->k == N_ID && k && lookup(r.sc, x->str) && lookup(r.sc, x->str)->kind == V_FN) { Var *v = lookup(r.sc, x->str); x->var = v; use_fn(v, r.sc, x->s); x->fl = (v->reads ? F_STATE : 0) | (v->fnfl & (F_MARK | F_EVENT | F_COMP)); }
                else res(r, x);
                take(n, x);
            }
            bool event = r.handler && has_word(EVENT_METHODS, mname);
            if (event) { n->mode = M_METHOD; n->fl |= F_BROWSER; return; }
            if (k) { n->mode = M_METHOD; return; }
            if (c2) {
                Nd *to = root_of(f->a);
                if (to && to->k == N_ID) check_change(r, to, f->a);
                n->mode = M_METHOD;
                n->op = "change";
                if (r.handler) n->fl |= F_BROWSER;
                return;
            }
            n->mode = M_OPAQUE;
            n->why = "The browser has no ." + mname + "(). Work it out on the server, or write it as a lambda in the component";
            return;
        }
        if (f->k == N_LAMBDA) { /* [&]{ ... }() */
            for (Nd *x : n->v) { res(r, x); take(n, x); }
            if (waits(f->b, r.sc)) n->fl |= F_AWAIT;
            res_lambda(r, f, nullptr, nullptr);
            take(n, f);
            n->mode = M_NOW;
            return;
        }
        res(r, f);
        take(n, f);
        for (Nd *x : n->v) { res(r, x); take(n, x); }
        n->mode = M_OPAQUE;
        n->why = "This call can't be repeated in the browser";
    }
    std::map<Nd *, Decl *> server_args;

    void check_change(Res &r, Nd *to, Nd *) {
        Var *v = lookup(r.sc, to->str);
        if (!r.handler) {
            if (v && v->kind == V_STATE) throw Cant{to->s, "STATE", "Markup shows values, it can't change them. Do that in a handler: onClick={[&]{ ... }}"};
            return;
        }
        if (!v) return;
        if (v->computed) throw Cant{to->s, "STATE", "state variable \"" + v->name + "\" is computed in the component body and also changed in an event handler. Change it in one place: compute it in the body, or let handlers change it and compute a second variable from it"};
        if (v->kind == V_STATE || v->kind == V_LOCAL) return;
        throw Cant{to->s, "STATE", v->kind == V_DERIVED ? v->name + " follows the state by itself: change the state it comes from" : v->name + " can't change in the browser. For that it has to be state: auto " + v->name + " = lyn::state(...);"};
    }

    void use_ctx(Var *v) {
        if (v->ctx) (reg ? reg->ctx : hctx)[v->js] = v->key;
        if (v->live) { if (reg) reg->is_live = true; else hlive = true; }
    }

    void res(Res &r, Nd *n) {
        if (!n || (n->k == N_CALL && n->mode == M_PERM)) return;
        if (n->done) { if (n->k == N_ID && n->var) use_ctx(static_cast<Var *>(n->var)); return; }
        n->done = true;
        if (r.handler && (n->k == N_ASSIGN || n->k == N_PRE || n->k == N_POST || n->k == N_LAMBDA || n->k >= S_BLOCK)) n->fl |= F_BROWSER;
        switch (n->k) {
            case N_ID: {
                Var *v = lookup(r.sc, n->str);
                if (!v) { n->mode = M_OPAQUE; return; } /* something else of C++: a constant, an enum. The C++ compiler says when there is no such name */
                n->var = v;
                if (v->kind == V_STATE) { n->fl |= F_STATE; use_ctx(v); }
                if (v->kind == V_DERIVED) n->fl |= F_STATE | F_DERIVED;
                if (v->kind == V_CHILDREN) n->fl |= F_HTML;
                if (v->node) n->fl |= v->kind == V_DERIVED || v->kind == V_LOCAL ? F_MARK : F_HTML;
                if (v->kind == V_FN) { use_fn(v, r.sc, n->s); n->fl |= F_BROWSER; }
                if (v->kind == V_LOCAL) n->loc |= uint64_t(1) << v->level;
                return;
            }
            case N_CALL: res_call(r, n); return;
            case N_LAMBDA: res_lambda(r, n, nullptr, nullptr); return;
            case N_ASSIGN: case N_PRE: case N_POST: {
                Nd *to = root_of(n->a);
                if (to && to->k == N_ID) check_change(r, to, n->a);
                res(r, n->a); res(r, n->b);
                take(n, n->a); take(n, n->b);
                if (to && to->k == N_ID && to->var && n->a == to) {
                    Var *v = static_cast<Var *>(to->var);
                    if (v->kind == V_LOCAL && v->byref && v->alias.empty() && v->lam) throw Cant{to->s, "BROWSER", v->name + " is a reference, and a change through it can't be repeated in the browser: give the new value back"};
                }
                return;
            }
            case N_OPAQUE: {
                each_name(n->s, n->e, r.sc, [&](Var *v, size_t, size_t) {
                    if (follows_var(v)) n->fl |= F_STATE;
                    if (v->kind == V_LOCAL) n->loc |= uint64_t(1) << v->level;
                }, true);
                if (has_handler(n->s, n->e)) n->fl |= F_EVENT;
                n->mode = M_OPAQUE;
                if (r.handler) n->fl |= F_BROWSER;
                return;
            }
            case N_JSX: res_element(r, n); return;
            case N_FRAG: n->fl = F_MARK; break;
            case S_DECL:
                for (Nd *x : n->v) {
                    if (x->a && x->a->k == N_LAMBDA) { x->a->done = true; bool w = waits(x->a->b, r.sc); res_lambda(r, x->a, nullptr, nullptr); take(n, x->a); Var *v = local(x, x->str, r); v->fn = x->a; v->async_ = w; x->var = v; continue; }
                    res(r, x->a);
                    take(n, x->a); x->fl = n->fl;
                    Var *v = local(x, x->str, r);
                    v->type = n->type; v->kindc = type_kind(n->type);
                    if (!v->kindc && x->a && type_base(n->type) == "auto") v->kindc = evident(x->a);
                    v->byref = n->ref && !n->konst; v->konst = n->konst;
                    v->node = is_node_type(n->type) || (x->a && x->a->k == N_JSX);
                    v->from = x->a;
                    x->var = v;
                }
                return;
            case S_BIND:
                res(r, n->a); take(n, n->a);
                for (Nd *x : n->v) { Var *v = local(x, x->str, r); v->byref = n->ref && !n->konst; x->var = v; }
                return;
            case S_RANGE: {
                Scope *sc = r.sc;
                res(r, n->b);
                take(n, n->b);
                for (Nd *x : n->a->v) {
                    Var *v = local(x, x->str, r);
                    v->byref = n->a->ref && !n->a->konst; v->konst = n->a->konst;
                    v->type = n->a->type; v->kindc = type_kind(n->a->type);
                    if (n->a->k == S_DECL) { v->from = n->b; v->seg = "[]"; }
                    x->var = v;
                }
                res(r, n->c);
                take(n, n->c);
                r.sc = sc;
                return;
            }
            case S_TRY:
                res(r, n->a); take(n, n->a);
                for (Nd *c2 : n->v) {
                    Scope *sc = r.sc;
                    if (!c2->str.empty()) c2->var = local(c2, c2->str, r);
                    res(r, c2->b); take(n, c2->b); c2->fl = c2->b->fl;
                    r.sc = sc;
                }
                return;
            case S_BLOCK: case S_FOR: case S_IF: case S_SWITCH: case S_CASE: case S_WHILE: case S_DO: {
                Scope *sc = r.sc;
                if (n->k == S_IF) { res(r, n->d); take(n, n->d); }
                res(r, n->a); res(r, n->b); res(r, n->c);
                if (n->k != S_IF) res(r, n->d);
                take(n, n->a); take(n, n->b); take(n, n->c); take(n, n->d);
                for (Nd *x : n->v) { res(r, x); take(n, x); }
                r.sc = sc;
                return;
            }
            case S_EXPR:
                res(r, n->a); take(n, n->a);
                if (r.handler && n->a && !(n->a->fl & (F_BROWSER | F_AWAIT)) && n->a->k != N_ASSIGN) {
                    if (n->a->k == N_OPAQUE) throw Cant{n->a->why_at ? n->a->why_at : n->s, "BROWSER", n->a->why};
                    if (n->a->k == N_CAST && type_base(n->a->type) == "void") return;
                    throw Cant{n->s, "BROWSER", n->a->mode == M_OPAQUE && !n->a->why.empty() ? n->a->why : "This does nothing in the browser"};
                }
                return;
            case S_THROW:
                if (n->a && n->a->k == N_CALL) { for (Nd *x : n->a->v) { res(r, x); take(n, x); } n->a->done = true; n->a->mode = M_OPAQUE; return; }
                if (n->a && n->a->k == N_LIST) { for (Nd *x : n->a->v) { res(r, x); take(n, x); } n->a->done = true; return; }
                break;
            default: break;
        }
        res(r, n->a); res(r, n->b); res(r, n->c); res(r, n->d);
        take(n, n->a); take(n, n->b); take(n, n->c); take(n, n->d);
        for (Nd *x : n->v) { if (n->k == N_FIELD || n->k == N_LIST || true) res(r, x); take(n, x); }
        if (n->k == N_ADDR) { n->mode = M_OPAQUE; n->why = "The browser has no addresses: leave the & away"; }
        if (n->k == N_LIST && !n->type.empty() && !list_type(n)) n->mode = M_OPAQUE, n->why = "The browser doesn't know the names in " + n->type + "{...}: write " + n->type + "{.name = value}";
    }

    /* std::vector<int>{1, 2}, Form{.name = "x"}: what the browser can make itself */
    static bool list_type(const Nd *n) {
        std::string b = type_base(n->type);
        for (const char *p : {"vector<", "array<", "deque<", "list<", "set<", "map<", "unordered_map<", "unordered_set<", "pair<", "optional<", "vector", "pair", "optional"}) if (b.compare(0, strlen(p), p) == 0) return true;
        if (b == "string" || b == "Json" || type_kind(n->type)) return true;
        if (n->v.empty()) return false;
        for (const Nd *x : n->v) if (x->k != N_FIELD) return false;
        return true;
    }

    void res_element(Res &r, Nd *n) {
        n->fl = F_MARK;
        Nd *perm = nullptr;
        bool comp = is_comp_tag(n->str);
        if (comp) n->fl |= F_COMP;
        for (Nd *a : n->attr) {
            if (is_event_attr(a)) {
                if (comp) throw Cant{a->s, "EVENT", a->str + ": a component can't be given a function. Put the handler inside <" + n->str + ">"};
                if (!a->a) throw Cant{a->s, "EVENT", a->str + " needs a handler: " + a->str + "={[&]{ ... }}"};
                n->fl |= F_EVENT;
                bool h = r.handler;
                r.handler = true;
                Nd *f = a->a;
                f->done = true;
                if (f->k == N_ID) {
                    Var *v = lookup(r.sc, f->str);
                    if (!v) {
                        if (server_fn(f->str, f->s)) throw Cant{f->s, "EVENT", f->str + " runs on the server: write " + a->str + "={[&]{ " + f->str + "(...); }}"};
                        throw Cant{f->s, "NAME", "There is no " + f->str + " here. A handler is a lambda: " + a->str + "={[&]{ ... }}"};
                    }
                    if (v->kind != V_FN && !(v->kind == V_LOCAL && v->fn)) throw Cant{f->s, "EVENT", a->str + " needs a lambda: " + a->str + "={[&]{ ... }}"};
                    f->var = v;
                    if (v->kind == V_FN) use_fn(v, r.sc, f->s); else n->loc |= uint64_t(1) << v->level;
                } else if (f->k == N_LAMBDA) { res_lambda(r, f, nullptr, nullptr); n->loc |= f->loc; }
                else if (f->k == N_OPAQUE) throw Cant{f->why_at, "BROWSER", f->why};
                else throw Cant{f->s, "EVENT", a->str + " needs a lambda: " + a->str + "={[&]{ ... }}"};
                r.handler = h;
                continue;
            }
            if (a->str == "permission" && !comp) {
                if (!a->a || a->a->k != N_STR) throw Cant{a->s, "SYNTAX", "permission takes text: permission=\"loans.approve\""};
                perm = a;
                continue;
            }
            if (a->a) {
                res(r, a->a);
                if (a->a->fl & F_MARK) throw Cant{a->a->s, "SYNTAX", "Markup can't be the value of an attribute. Put it between the tags"};
                take(a, a->a); n->fl |= a->fl; n->loc |= a->loc;
            }
            if (!comp && a->a && a->a->k == N_STR) {
                static const char *const U[] = {"href", "src", "action", "formaction", "poster", "srcset", nullptr};
                char *u = lyn_safe_attr_url(a->str.c_str(), a->a->str.c_str());
                bool bad = has_word(U, a->str) && a->a->str != u;
                free(u);
                if (bad) throw Cant{a->s, "URL", a->str + " can't go to this address: it would run as code"};
            }
        }
        static const char *const RAW[] = {"script", "style", "textarea", "title", nullptr};
        for (Nd *x : n->v) {
            if (has_word(RAW, n->str) && x->k != N_TEXT) {
                Nd *y = x->k == N_HOLE ? x->a : x;
                if (y->k != N_STR) throw Cant{x->s, "SYNTAX", n->str == "textarea" ? "The text of a <textarea> is its value: <textarea value={...}></textarea>" : "In <" + n->str + "> stands plain text only"};
            }
            res(r, x);
            take(n, x);
        }
        if (comp) {
            Decl *de = find_decl(m, n->str, ns, n->s, D_COMP, !m.pr->alone);
            if (!de && !m.pr->alone) { failed = true; throw Cant{0, "", ""}; }
            n->var = de;
            if (de) check_props(n, de);
        }
        if (perm) { /* permission="x": the server decides, and the element counts as lyn::can("x") ? <element> : nullptr */
            Nd *el_ = src.nd(N_NULL, n->s, n->e), *can = src.nd(N_CALL, perm->s, perm->e), *no = src.nd(N_NULL, perm->s, perm->e);
            *el_ = *n;
            el_->attr.erase(std::find(el_->attr.begin(), el_->attr.end(), perm));
            can->str = "lyn::can(" + cq(perm->a->str) + ")";
            can->mode = M_PERM; can->done = true;
            Nd z;
            z.k = N_COND; z.s = n->s; z.e = n->e; z.a = can; z.b = el_; z.c = no; z.mode = M_PERM; z.done = true; z.fl = n->fl; z.loc = n->loc;
            *n = z;
        }
    }
    /* A component with parameters of its own says what it can be given */
    void check_props(Nd *n, Decl *de) {
        std::vector<std::string> names;
        for (const Param &p : de->proto.params) { if (type_base(p.type) == "Props") return; names.push_back(p.name); }
        for (Nd *a : n->attr) {
            if (a->str == "key") continue;
            if (std::find(names.begin(), names.end(), a->str) == names.end()) { std::string near = nearest(a->str, names); throw Cant{a->s, "PROPS", "<" + n->str + "> takes no " + a->str + (near.empty() ? "" : ". Did you mean " + near + "?")}; }
        }
        for (const Param &p : de->proto.params) {
            if (!p.def.empty() || type_base(p.type) == "Node") continue;
            bool there = false;
            for (Nd *a : n->attr) there = there || a->str == p.name;
            if (!there) throw Cant{n->s, "PROPS", "<" + n->str + "> needs " + p.name + "={...}"};
        }
        bool kids = false;
        for (const Param &p : de->proto.params) kids = kids || type_base(p.type) == "Node";
        if (!kids && !n->v.empty()) throw Cant{n->s, "PROPS", "<" + n->str + "> shows nothing that stands between its tags: it has no parameter const lyn::Node& children"};
    }

    /* ---- what is known of the type of a value ---- */
    static char evident(const Nd *n) {
        if (!n) return 0;
        switch (n->k) {
            case N_NUM: return n->whole ? 'i' : 'd';
            case N_STR: return 0; /* a const char *: text, but size and + need a std::string beside it */
            case N_CHR: return 'c';
            case N_TRUE: case N_FALSE: case N_NOT: case N_AND: case N_OR: return 'b';
            case N_CAST: return type_kind(n->type);
            case N_ID: return n->var ? static_cast<const Var *>(n->var)->kindc : 0;
            case N_BIN: {
                if (n->op[0] == '=' || n->op[0] == '!' || ((n->op[0] == '<' || n->op[0] == '>') && n->op != "<<" && n->op != ">>")) return 'b';
                char a = evident(n->a), b = evident(n->b);
                if (n->op == "+" && ((a == 's' && b) || (b == 's' && a) || (a == 's' && n->b->k == N_STR) || (b == 's' && n->a->k == N_STR))) return 's';
                if (!numeric(a) || !numeric(b)) return 0;
                if (a == 'd' || b == 'd') return 'd';
                const char *R = "iulU";
                return strchr(R, a) > strchr(R, b) ? a : b;
            }
            case N_NEG: case N_POS: return numeric(evident(n->a)) ? evident(n->a) : 0;
            case N_COND: return evident(n->b) == evident(n->c) ? evident(n->b) : 0;
            case N_CALL:
                if (n->mode == M_STD && (n->str == "to_string" || n->str.compare(0, 5, "Fmt::") == 0 || n->str == "upper" || n->str == "lower" || n->str == "trim" || n->str == "format" || n->str == "string" || n->str == "join")) return 's';
                if (n->mode == M_STD && (n->str == "stoi" || n->str == "toInt")) return n->str == "stoi" ? 'i' : 'l';
                if (n->mode == M_METHOD && n->a && n->a->k == N_MEMBER) {
                    const std::string &f = n->a->str;
                    if (f == "size" || f == "length") return 'U';
                    if (f == "str" || f == "asStr" || f == "substr") return 's';
                    if (f == "integer" || f == "asInt") return 'l';
                    if (f == "num" || f == "asDouble") return 'd';
                    if (f == "flag" || f == "asBool" || f == "empty" || f == "has" || f == "contains" || f == "starts_with" || f == "ends_with" || f == "has_value" || f == "some" || f == "every") return 'b';
                }
                return 0;
            default: return 0;
        }
    }
