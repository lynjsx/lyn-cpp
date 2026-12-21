    /* ================= The statements, in C++ and for the browser ================= */

    struct Flow {
        std::string reach;        /* C++ variable that says whether the end is reached; "": not needed */
        bool pending = false;     /* a return that hangs on state stands before this */
    };

    struct Quiet { /* what is written for the browser goes nowhere: this way is only looked at */
        Cx &x; bool was; std::string *d, none;
        explicit Quiet(Cx &cx) : x(cx), was(cx.passive), d(cx.d) { x.passive = true; x.d = &none; }
        ~Quiet() { x.passive = was; x.d = d; }
        Quiet(const Quiet &) = delete;
        Quiet &operator=(const Quiet &) = delete;
    };

    Nd *flow_expr(size_t s, size_t e, Scope *sc) { Nd *x = parse_expr(src, s, e); Res r{sc, false}; res(r, x); return x; }

    void verbatim(Stmt *x) { out(line(x->s) + text_of(x->s, x->e) + "\n"); }
    void unused(Var *v) { out("(void)" + v->name + ";"); }

    void companions(Var *v) { out("bool " + v->name + "__y=1," + v->name + "__n=1;int " + v->name + "__b=0;(void)" + v->name + "__y;(void)" + v->name + "__n;(void)" + v->name + "__b;"); }

    /* a value that can't follow: an error only where browser code reads it */
    void bad(Var *v, const Cant &why) { v->bad = true; v->bad_at = why.at; v->bad_why = "comes from state in a way that the browser can't repeat: " + why.msg; }

    void emit_decl(Stmt *x) {
        bool any = false, all = true;
        for (Var *v : x->vars) { any = any || v->kind == V_DERIVED; all = all && v->kind == V_DERIVED; }
        if (x->vars.size() == 1 && x->vars[0]->kind == V_FN) {
            Var *v = x->vars[0];
            if (!passive || !v->reads) verbatim(x);
            unused_fn(v);
            return;
        }
        if (any && !all && !x->bind) { err(x->s, "STATE", "Declare these one by one: some of them follow the state, and some don't"); return; }
        if (!passive || !any) { verbatim(x); for (Var *v : x->vars) unused(v); }
        if (!any) return;
        for (Var *v : x->vars) companions(v);
        for (size_t i = 0; i < x->vars.size(); i++) {
            Var *v = x->vars[x->bind ? 0 : i];
            size_t a = x->inits[x->bind ? 0 : i * 2], b = x->inits[x->bind ? 1 : i * 2 + 1];
            if (v->bad) continue;
            std::string code, *was = c, one;
            c = &code;
            try {
                Nd *n = b ? flow_expr(a, b, x->sc) : nullptr;
                if (n && n->fl & F_AWAIT) throw Cant{n->s, "CALL", "it waits for the server"};
                out("{int __b=__rt.bag();");
                std::string y = YES, f = YES;
                char k = v->kindc ? v->kindc : n ? evident(n) : 0;
                if (!v->kindc && n && k && type_base(v->type) == "auto") v->kindc = k;
                if (n) { if (k == 'b') cap_cond(n, "__b", y, f); else cap(n, "*", "__b"); }
                else if (zero_js(v->type).empty()) cap_default(v->type, "__b");
                if (x->bind) { out("(void)0;"); for (Var *w : x->vars) out(w->name + "__b=__b;"); }
                else out(v->name + "__y=" + y + ";" + v->name + "__n=" + f + ";" + v->name + "__b=__b;");
                out("}");
                if (!passive) {
                    if (x->bind) { std::string names; for (Var *w : x->vars) names += (names.empty() ? "" : ",") + std::string("$d.") + w->js; one = "[" + names + "]=$c.parts(" + js(n) + ");\n"; }
                    else if (!n) { std::string z = zero_js(v->type); one = "$d." + v->js + "=" + (z.empty() ? "$c.copy($p." + default_key(v->type) + ")" : z) + ";\n"; }
                    else if (n->k == N_LIST && n->type.empty()) one = "$d." + v->js + "=" + list_js(n, v->type) + ";\n";
                    else one = "$d." + v->js + "=" + (n->fl & F_MARK ? js_show(n) : to_js(n, type_base(v->type) == "auto" ? 0 : v->kindc, "")) + ";\n";
                }
            } catch (const Cant &why) {
                c = was;
                if (failed) return;
                if (x->bind) for (Var *w : x->vars) bad(w, why); else bad(v, why);
                if (x->bind) return;
                continue;
            }
            c = was;
            out(code);
            *d += one;
            if (x->bind) return;
        }
    }
    void unused_fn(Var *v) { if (!passive || !v->reads) unused(v); out("int " + v->name + "__b=__rt.bag();(void)" + v->name + "__b;"); }

    void emit_mut(Stmt *x) {
        bool any = false, all = true;
        for (Var *v : x->vars) { any = any || v->kind == V_DERIVED; all = all && v->kind == V_DERIVED; }
        if (!any) { verbatim(x); return; }
        if (!passive) {
            for (Var *v : x->vars) if (v->kind == V_DERIVED && follows_pending) { }
            verbatim(x);
        }
        (void)all;
        for (Var *v : x->vars) if (v->bad) { for (Var *w : x->vars) if (!w->bad) bad(w, Cant{v->bad_at, "STATE", v->bad_why}); return; }
        std::string code, *was = c, one;
        c = &code;
        try {
            Nd *n = x->ast;
            Res r{x->sc, false};
            res(r, n);
            if (n->fl & F_AWAIT) throw Cant{n->s, "CALL", "it waits for the server"};
            Nd *s1 = n->k == S_BLOCK && n->v.size() == 1 && n->v[0]->k == S_EXPR ? n->v[0]->a : nullptr;
            Var *v = x->vars[0];
            bool simple = s1 && s1->k == N_ASSIGN && s1->op == "=" && s1->a->k == N_ID && s1->a->var == v;
            out("{int __b=__rt.bag();");
            std::string y = YES, f = YES;
            if (simple) { if (v->kindc == 'b' || evident(s1->b) == 'b') cap_cond(s1->b, "__b", y, f); else cap(s1->b, "*", "__b"); }
            else { for (Var *w : x->vars) out("__rt.dep(__b," + w->name + "__b);"); cap(n, "*", "__b"); }
            for (Var *w : x->vars) out(w->name + "__y=" + (simple ? y : YES) + ";" + w->name + "__n=" + (simple ? f : YES) + ";" + w->name + "__b=__b;");
            out("}");
            if (!passive) { if (n->k == S_BLOCK) for (Nd *y2 : n->v) one += js(y2); else one = js(n); one += "\n"; }
        } catch (const Cant &why) {
            c = was;
            if (failed) return;
            for (Var *v : x->vars) bad(v, why);
            return;
        }
        c = was;
        out(code);
        *d += one;
    }
    bool follows_pending = false;

    static std::string ctx_names(const std::map<std::string, std::string> &m1) { std::string o; for (const auto &kv : m1) o += (o.empty() ? "" : ",") + kv.first; return o; }

    bool page_js(std::string &b) {
        static const char *const K[] = {"title", "head", "redirect"};
        bool any = false;
        for (int i = 0; i < 3; i++) if (page_any[i]) { b += std::string(any ? "," : "") + "{kind:\"" + K[i] + "\",fn:function($s,$p){return D($s,$p).$" + K[i] + "}}"; any = true; }
        if (any) uses_d = true;
        return any;
    }

    void close_reg(Reg &g, const std::string &name) {
        std::string pg;
        bool page = page_js(pg);
        if (g.texts.empty() && g.attrs.empty() && g.events.empty() && g.blocks.empty() && !page) return;
        regs += "__lyn.register(" + jq(name) + ",{";
        if (g.nav || hnav) regs += "nav:true,";
        for (const auto &kv : hctx) g.ctx.insert(kv);
        if (!g.ctx.empty()) { regs += "context:{"; bool f = true; for (const auto &kv : g.ctx) { regs += (f ? "" : ",") + jq(kv.first) + ":" + jq(kv.second); f = false; } regs += "},"; context = true; }
        regs += "texts:{" + g.texts + "},\nattrs:[" + g.attrs + "],\nevents:[" + g.events + "],\nblocks:{" + g.blocks + "}";
        if (page) regs += ",\npage:[" + pg + "]";
        regs += "});\n";
        server = server || g.server || hserver;
        blocks = blocks || !g.blocks.empty();
        live = live || g.is_live || hlive;
    }

    void fn_caps(const Scope *sc) {
        for (; sc; sc = sc->up) {
            Var *v = sc->v;
            if (v->kind != V_FN || !v->done) continue;
            out("{int __b=" + v->name + "__b;(void)__b;");
            cap(v->fn->b, "*", "__b");
            out("}");
        }
    }

    void give(Nd *x, Stmt *st, Flow &fl) {
        Reg g;
        Res r{st->sc, false};
        if (fl.pending || st->depth) { /* the browser chooses among these returns */
            if (!st->nret) st->nret = ++nret;
            root_used = true;
            reg = &g;
            if (x) {
                res(r, x);
                fn_caps(st->sc);
                out("{");
                cap(x, "*", "0");
                out("}");
                if (!passive) {
                    show_whole(x);
                    root += "$d.$r===" + std::to_string(st->nret) + "?" + js_show(x) + ":";
                }
            }
            server = server || g.server; live = live || g.is_live; hnav = hnav || g.nav;
            for (const auto &kv : g.ctx) hctx.insert(kv);
            if (!passive) out("__over=1;");
            if (!fl.reach.empty()) out(fl.reach + "=0;");
            *d += "$d.$r=" + std::to_string(st->nret) + ";return $d;\n";
            reg = nullptr;
            return;
        }
        if (!x) { out("{__rt.nothing();return;}"); *d += "return $d;\n"; return; }
        reg = &g;
        res(r, x);
        int id = ++nret;
        std::string name = id == 1 ? decl->qname : decl->qname + "~" + std::to_string(id);
        bool wrap = x->k != N_JSX || is_comp_tag(x->str);
        if (!wrap) x->mode = M_ROOT;
        fn_caps(st->sc);
        if (page_any[0] || page_any[1] || page_any[2]) out("__rt.mark();");
        if (wrap) out("__rt.open();");
        draw(x, true);
        for (const auto &kv : hctx) g.ctx.insert(kv);
        out("{__rt.finish(\"" + name + "\",\"" + ctx_names(g.ctx) + "\");return;}");
        close_reg(g, name);
        reg = nullptr;
        *d += "return $d;\n";
    }
    void show_whole(Nd *x) { bool was = in_live; in_live = true; draw(x, false); in_live = was; }

    void emit_return(Stmt *x, Flow &fl) {
        if (!x->has_x) { err(x->s, "SYNTAX", "return needs markup here: return <p>...</p>; or return nullptr; for nothing"); return; }
        Nd *n = parse_expr(src, x->xs, x->xe);
        if (n->k == N_NULL || (n->k == N_LIST && n->v.empty())) { give(nullptr, x, fl); return; }
        give(n, x, fl);
    }

    /* C++ as it is, with its returns of markup */
    void emit_raw(Stmt *x, Flow &fl) {
        if (t[x->s] == '#') { out("\n" + t.substr(x->s, x->e - x->s) + "\n"); return; }
        std::string state = follows(x->s, x->e, x->sc);
        if (passive) {
            if (!state.empty()) return;
            if (x->ast && x->ast->k == S_BLOCK && x->ast->v.size() == 1 && x->ast->v[0]->k == S_EXPR) return;
            if (x->loop) return;
        }
        if (!x->loop) { verbatim(x); return; }
        size_t i = x->s, from = x->s;
        while (i < x->e && !failed) {
            size_t j = skip(t, i, x->e);
            if (j != i) { i = j; continue; }
            if (t[i] == '[' && lambda_at(t, i, x->e, x->s)) { /* returns in a lambda are its own */
                size_t cl = i, ob = x->e;
                while (cl < x->e && t[cl] != ']') cl++;
                for (size_t p = cl + 1; p < x->e;) { p = space(t, p, x->e); if (p >= x->e) break; if (t[p] == '{') { ob = p; break; } if (t[p] == '(') { p = match(src, p, x->e) + 1; continue; } p++; }
                i = ob < x->e ? match(src, ob, x->e) + 1 : cl + 1;
                continue;
            }
            if (!word_char(t[i])) { i++; continue; }
            size_t we = word_end(t, i, x->e);
            if (!word_is(t, i, x->e, "return")) { i = we; continue; }
            if (x->depth || fl.pending || !state.empty()) { err(i, "STATE", "A return in a loop or switch can't follow the state. Use if (...) return ...; for it"); return; }
            out(line(from) + text_of(from, i));
            size_t semi = until(we, x->e, ";");
            Stmt *r = new_st(ST_RETURN, i, x->sc);
            r->e = semi + 1; r->xs = we; r->xe = semi;
            trim(t, r->xs, r->xe);
            r->has_x = r->xs < r->xe;
            out("{");
            std::string none, *was = d; /* what is drawn in a loop has no part in D: it is decided on the server */
            d = &none;
            Nd *v = parse_expr(src, r->xs, r->xe);
            if (v->k != N_NULL) { /* it can read names of the loop, which the browser doesn't know: no state, no handlers */
                Scope *sc = x->sc;
                Res q{sc, false};
                res(q, v);
                if (v->fl & (F_STATE | F_EVENT)) { err(r->s, "STATE", "Markup with state or handlers can't be returned from a loop: keep the result and return it after the loop"); d = was; return; }
                out("__o.show(" + value_of(v, nullptr) + ");{__rt.finish(\"" + decl->qname + "\",\"\");return;}");
            } else out("{__rt.nothing();return;}");
            d = was;
            out("}");
            i = from = semi + 1;
        }
        if (from < x->e) out(line(from) + text_of(from, x->e) + "\n");
    }

    void emit_page(Stmt *x) {
        static const char *const K[] = {"title", "head", "redirect"};
        int k = page_kind(x->op);
        if (!page_any[k]) { if (!passive) verbatim(x); return; }
        Nd *n = flow_expr(x->xs, x->xe, x->sc);
        out("{");
        cap(n, "*", "0");
        if (!passive) verbatim(x);
        out("__rt.mark();}");
        *d += std::string("$d.$") + K[k] + (k == 1 ? "+=$c.s(" : "=") + js(n) + (k == 1 ? ");\n" : ";\n");
        uses_d = true;
    }

    void emit_hook(Stmt *x) {
        Var *v = x->vars[0];
        int n = static_cast<int>(x->args.size() / 2);
        const std::string &op = x->op;
        if (x->depth) { err(x->s, "STATE", v->name + " = lyn::" + op + "(...) can't stand under a condition on state"); return; }
        if (passive) { err(x->s, "STATE", "lyn::" + op + "(...) can't stand after a return that follows the state: put it at the top"); return; }
        if (op == "state" ? n > 1 : op == "context" ? n < 1 || n > 2 : n < 2 || n > 4) {
            err(x->s, "STATE", op == "state" ? "lyn::state takes its first value: lyn::state(0), lyn::state(std::string())" : op == "context" ? "lyn::context takes its name and its first value: lyn::context(\"cart\", lyn::Json::object())"
                : "lyn::live takes a channel, the first value, and the function that loads it again: lyn::live(\"tasks\", list, loadTasks)");
            return;
        }
        auto arg = [&](int i) { return line(x->args[static_cast<size_t>(i) * 2]) + text_of(x->args[static_cast<size_t>(i) * 2], x->args[static_cast<size_t>(i) * 2 + 1]); };
        for (int i = 0; i < n; i++) if (!follows(x->args[static_cast<size_t>(i) * 2], x->args[static_cast<size_t>(i) * 2 + 1], x->sc).empty()) { err(x->args[static_cast<size_t>(i) * 2], "STATE", "The first value of " + v->name + " can't come from other state: give both the same value, or work " + v->name + " out in the markup"); return; }
        size_t q = x->xs;
        while (true) { q = word_end(t, q, x->xe); if (q + 1 < x->xe && t[q] == ':' && t[q + 1] == ':') { q += 2; continue; } break; }
        q = space(t, q, x->xe);
        std::string targ = t[q] == '<' ? t.substr(q, angle_end(t, q, x->xe) - q) : "";
        out(line(x->s) + x->type + " " + v->name + "=lyn::rt::" + op + targ + "(__rt,\"" + v->js + "\"");
        if (op == "state") out(n ? "," + arg(0) : "");
        else if (op == "context") out("," + cq(v->key) + (n > 1 ? "," + arg(1) : ""));
        else {
            out("," + arg(0) + "," + arg(1));
            if (n > 2) {
                Nd *k = parse_expr(src, x->args[4], x->args[5]);
                if (k->k != N_STR && k->k != N_ID) { err(k->s, "STATE", "Here stands the function that loads " + v->name + " again: loadTasks"); return; }
                Decl *de = find_decl(m, k->str, ns, k->s, D_FN, !m.pr->alone);
                if (!de && !m.pr->alone) { failed = true; return; }
                if (de && !de->guarded) { err(k->s, "CALL", k->str + " can't be called from the browser. Above it, say who may: // @Public (everybody), // @Auth (who is signed in) or // @Permission(\"...\")"); return; }
                if (de) de->called = true;
                out("," + cq(de ? de->wire : k->str) + (n > 3 ? "," + arg(3) : ""));
            }
        }
        out(");");
        unused(v);
    }

    /* the names of contexts are needed before the lambdas are read */
    void context_keys(Stmt *x) {
        if (!x) return;
        if (x->k == ST_HOOK && x->op == "context" && x->args.size() >= 2) {
            Nd *k = parse_expr(src, x->args[0], x->args[1]);
            if (k->k != N_STR) err(x->args[0], "STATE", "The name of a context is text in quotes: lyn::context(\"cart\", lyn::Json::object())");
            else x->vars[0]->key = k->str;
            if (x->args.size() >= 4) x->vars[0]->first = text_between(x->args[2], x->args[3]);
        }
        context_keys(x->init); context_keys(x->a); context_keys(x->b);
        for (Stmt *y : x->v) context_keys(y);
    }

    bool hangs(const Stmt *x) { /* does a return in it hang on state? */
        if (!x) return false;
        if (x->k == ST_RETURN) return x->depth > 0;
        if (x->k == ST_IF && !x->konst_if && !follows(x->xs, x->xe, x->sc).empty() && (has_return(x->a) || has_return(x->b))) return true;
        if (hangs(x->a) || hangs(x->b)) return true;
        for (const Stmt *y : x->v) if (hangs(y)) return true;
        return false;
    }

    /* variables of outside that a branch changes: their companions are kept for each way and put together after */
    void changed_in(const Stmt *x, int depth, std::vector<Var *> &o) {
        if (!x) return;
        if (x->k == ST_MUT) for (Var *v : x->vars) if (v->kind == V_DERIVED && !v->bad && v->depth <= depth && std::find(o.begin(), o.end(), v) == o.end()) o.push_back(v);
        changed_in(x->init, depth, o); changed_in(x->a, depth, o); changed_in(x->b, depth, o);
        for (const Stmt *y : x->v) changed_in(y, depth, o);
    }
    static bool in_scope(const Scope *sc, const Var *v) { for (; sc; sc = sc->up) if (sc->v == v) return true; return false; }

    std::map<const Stmt *, bool> has_d;   /* did this if write something into D? */

    void emit_if(Stmt *x, Flow &fl, const std::string &reach) {
        out("{");
        if (x->init) emit_list(x->init, 0, Flow());
        Nd *n = parse_expr(src, x->xs, x->xe);
        Res r{x->sc, false};
        if (!x->konst_if) res(r, n);
        std::string da, db, *was = d;
        Flow in = fl;
        in.reach = reach;
        std::string q = newtmp();
        if (x->konst_if || pure(n)) {
            std::string cnd = line(x->xs) + text_of(x->xs, x->xe) + "\n";
            if (x->konst_if) out("constexpr bool " + q + "=(" + cnd + ");if constexpr(" + q + "){");
            else out("const bool " + q + "=lyn::rt::yes(" + cnd + ");if(" + q + "){");
            d = &da;
            emit_list(x->a, 0, in);
            out("}");
            if (x->b) { out("else{"); d = &db; emit_list(x->b, 0, in); out("}"); }
            d = was;
            if (!passive) has_d[x] = !da.empty() || !db.empty();
            if (has_d[x]) {
                std::string k = cond_key(n);
                out("__rt.told(\"" + k + "\"," + q + ");");
                *d += "if($p." + k + "){" + da + "}" + (db.empty() ? "" : "else{" + db + "}") + "\n";
            }
            out("}");
            return;
        }
        if (n->fl & F_AWAIT) throw Cant{n->s, "CALL", "This asks the server, so it can't decide what is drawn: call it in a handler and keep the result in state"};
        std::string bag = newtmp(), on = newtmp(), py = newtmp(), pf = newtmp(), y, f;
        out("int " + bag + "=__rt.bag();(void)" + bag + ";bool " + on + "=0," + py + "," + pf + ";(void)" + on + ";{");
        cap_cond(n, bag, y, f);
        out(py + "=" + y + ";" + pf + "=" + f + ";}");
        if (!passive) out(on + "=lyn::rt::yes(" + value_of(n, nullptr) + ");");
        if (has_return(x->a) || has_return(x->b)) out("__rt.dep(0," + bag + ");");
        std::vector<Var *> ch0, ch;
        changed_in(x->a, x->depth, ch0);
        changed_in(x->b, x->depth, ch0);
        for (Var *v : ch0) if (in_scope(x->sc, v)) ch.push_back(v);
        std::string sv = newtmp();
        auto id = [&](const char *w, size_t i) { return sv + "_" + w + std::to_string(i); };
        for (size_t i = 0; i < ch.size(); i++) {
            const std::string &v = ch[i]->name;
            out("bool " + id("y", i) + "=" + v + "__y," + id("n", i) + "=" + v + "__n," + id("Y", i) + "=0," + id("N", i) + "=0;int " + id("b", i) + "=" + v + "__b," + id("m", i) + "=__rt.bag();__rt.dep(" + id("m", i) + "," + bag + ");");
        }
        std::string r1 = newtmp(), r2 = newtmp();
        out("bool " + r1 + "=1," + r2 + "=1;");
        for (int w = 0; w < 2; w++) {
            in.reach = w ? r2 : r1;
            Stmt *b = w ? x->b : x->a;
            std::string after = "if(" + in.reach + "){";
            for (size_t i = 0; i < ch.size(); i++) { const std::string &v = ch[i]->name; after += id("Y", i) + "|=" + v + "__y;" + id("N", i) + "|=" + v + "__n;__rt.dep(" + id("m", i) + "," + v + "__b);"; }
            after += "}";
            out("if(" + (w ? pf : py) + "){");
            if (b) {
                if (!passive) {
                    out("if(" + std::string(w ? "!" : "") + on + "){");
                    d = w ? &db : &da;
                    emit_list(b, 0, in);
                    d = was;
                    out("}else{");
                }
                { Quiet quiet(*this); emit_list(b, 0, in); }
                if (!passive) out("}");
            }
            out(after + "}else " + in.reach + "=0;");
            if (!w) for (size_t i = 0; i < ch.size(); i++) { const std::string &v = ch[i]->name; out(v + "__y=" + id("y", i) + ";" + v + "__n=" + id("n", i) + ";" + v + "__b=" + id("b", i) + ";"); }
        }
        for (size_t i = 0; i < ch.size(); i++) { const std::string &v = ch[i]->name; out(v + "__y=" + id("Y", i) + ";" + v + "__n=" + id("N", i) + ";" + v + "__b=" + id("m", i) + ";"); }
        if (!reach.empty()) out(reach + "=" + r1 + "||" + r2 + ";"); else out("(void)" + r1 + ";(void)" + r2 + ";");
        if (!passive && (!da.empty() || !db.empty())) *d += "if(" + js_cond(n) + "){" + da + "}" + (db.empty() ? "" : "else{" + db + "}") + "\n";
        out("}");
    }

    void emit_list(Stmt *list, size_t from, Flow fl) {
        if (list->k != ST_BLOCK) { Stmt *l = new_st(ST_BLOCK, list->s, list->sc); l->v.push_back(list); emit_list(l, 0, fl); return; }
        if (list->a) { emit_list(list->a, 0, fl); return; }
        for (size_t i = from; i < list->v.size() && !failed; i++) {
            Stmt *x = list->v[i];
            try {
                switch (x->k) {
                    case ST_RAW: emit_raw(x, fl); break;
                    case ST_DECL: emit_decl(x); break;
                    case ST_MUT: emit_mut(x); break;
                    case ST_HOOK: emit_hook(x); break;
                    case ST_PAGE: emit_page(x); break;
                    case ST_RETURN: emit_return(x, fl); return;
                    case ST_IF: case ST_BLOCK: {
                        bool hang = hangs(x);
                        std::string reach = hang ? newtmp() : "";
                        if (hang) out("bool " + reach + "=1;(void)" + reach + ";");
                        Flow in = fl;
                        in.reach = reach;
                        if (x->k == ST_IF) emit_if(x, fl, reach);
                        else { out("{"); emit_list(x, 0, in); out("}"); }
                        if (!hang) break;
                        /* what follows runs only when it can be reached at all, and draws only when nothing has returned */
                        Flow rest = fl;
                        rest.pending = true;
                        out("if(" + reach + "){");
                        if (!passive) { out("if(!__over){"); emit_list(list, i + 1, rest); out("}else{"); }
                        { Quiet quiet(*this); emit_list(list, i + 1, rest); }
                        if (!passive) out("}");
                        out("}");
                        if (!fl.reach.empty()) out("else " + fl.reach + "=0;");
                        return;
                    }
                }
            } catch (const Cant &why) { if (!failed) err(why); }
        }
    }

    /* ================= One component ================= */

    /* The contexts of the component, for Studio's graph: what is known when the compiler stops */
    bool component(CompOut &o) {
        bool ok = component_body(o);
        for (const Var &v : vars) if (v.ctx && !v.key.empty()) o.contexts.push_back({v.key, v.name, v.first, v.changed});
        return ok;
    }

    std::string text_between(size_t s, size_t e) const { /* on one line, without comments */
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

    bool component_body(CompOut &o) {
        Scope *sc = nullptr;
        std::string head;
        size_t props_n = 0, kids_n = 0, own_n = 0;
        for (const Param &p : decl->proto.params) {
            std::string b = type_base(p.type);
            bool is_props = b == "Props", is_kids = b == "Node";
            Var *v = new_var(p.name, is_props ? V_PROPS : is_kids ? V_CHILDREN : V_SERVER, decl->name_at);
            v->type = p.type; v->kindc = type_kind(p.type); v->node = is_kids;
            sc = bind(sc, v);
            if (is_props) { props_n++; head += "const lyn::Props& " + p.name + "=__props;"; }
            else if (is_kids) { kids_n++; head += "const lyn::Node& " + p.name + "=__children;"; }
            else {
                own_n++;
                std::string ty = p.type;
                while (!ty.empty() && (ty.back() == '&' || ty.back() == ' ')) ty.pop_back();
                if (p.type.find('*') != std::string::npos && type_base(p.type) != "char*") { err(decl->name_at, "SYNTAX", p.name + ": a component can't be given a pointer. Take a value: int, std::string, lyn::Json, a struct with LYN_JSON"); return false; }
                head += ty + " " + p.name + "=lyn::rt::prop<" + ty + ">(__props," + cq(p.name) + (p.def.empty() ? "" : "," + p.def) + ");";
            }
            head += "(void)" + p.name + ";";
        }
        if (props_n > 1 || kids_n > 1 || (props_n && own_n)) { err(decl->name_at, "SYNTAX", "A component takes (const lyn::Props& props), or its values one by one: (const std::string& title, int count, const lyn::Node& children)"); return false; }
        if (kids_n) for (Var &v : vars) if (v.kind == V_CHILDREN) v.node = true;
        size_t i = decl->body + 1;
        Stmt *body = statements(&i, decl->e - 1, &sc);
        if (failed) return false;
        while (spread(body, 0)) { }
        context_keys(body);
        if (failed) return false;
        out("static char __K_" + decl->sym + "[" + "__KN__" + "];\n");
        out("static void __comp_" + decl->sym + "(lyn::rt::Rt& __rt,const lyn::Props& __props,const lyn::Node& __children){(void)__props;(void)__children;bool __over=0;(void)__over;lyn::rt::Out __o(__rt);(void)__o;" + line(decl->name_at) + head);
        try {
            emit_list(body, 0, Flow());
            if (failed) return false;
            if (root_used) {
                Reg g;
                g.blocks = std::string("\"root\":function($s,$p){") + D_VAR + "return " + root + "null}";
                uses_d = true;
                g.nav = hnav;
                std::string name = decl->qname + "~r";
                out("__rt.finish_root(\"" + name + "\",\"" + ctx_names(hctx) + "\");");
                close_reg(g, name);
            } else if (!ends_by_return(body)) out("__rt.nothing();");
            out("}\n");
            for (size_t k = 0; k < fn_order.size(); k++) {
                Var *v = fn_order[k];
                bool h = in_handler, fnw = in_fn;
                in_handler = true; in_fn = true;
                std::string ps = params_js(v->fn);
                fns += std::string(v->async_ ? "async " : "") + "function f$" + v->js + "($s,$p,$d" + (ps.empty() ? "" : "," + ps) + ")" + js(v->fn->b) + "\n";
                in_handler = h; in_fn = fnw;
            }
        } catch (const Cant &why) { if (!failed) err(why); return false; }
        if (!regs.empty()) {
            o.js = "(function(){\"use strict\";var $c=__lc;" + std::string(want.empty() ? "" : "var $t=\"@@K@" + decl->sym + "@@\";") + "\n" + fns;
            if (uses_d || regs.find("D($s") != std::string::npos) o.js += "function D($s,$p){var $d={$title:null,$head:\"\",$redirect:null};\n" + *d + "return $d}\n";
            o.js += regs + "})();\n";
        }
        o.cpp = *c;
        std::string size = std::to_string(std::max<size_t>(want.size(), 1) + 1);
        o.cpp.replace(o.cpp.find("__KN__"), 6, size);
        o.blocks = blocks; o.context = context; o.server = server; o.live = live;
        return !failed;
    }
