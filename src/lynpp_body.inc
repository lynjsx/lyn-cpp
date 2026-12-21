    /* ================= The body as a list of statements ================= */

    /* From i to the first `stop` outside of brackets, strings, markup and <...> of types; e when there is none */
    size_t until(size_t i, size_t e, const char *stop) {
        size_t from = i;
        while (i < e) {
            char ch = t[i];
            if (ch == '<' && starts_markup(t, i, e, from)) {
                size_t after = e;
                if (!parse_markup(src, i, e, &after)) { failed = true; return e; }
                i = after;
                continue;
            }
            size_t j = skip(t, i, e);
            if (j != i) { i = j; continue; }
            if (ch && strchr(stop, ch) && !(ch == ':' && ((i + 1 < e && t[i + 1] == ':') || (i > from && t[i - 1] == ':')))) return i;
            if (ch == '<') { size_t k = angle_end(t, i, e); size_t q = space(t, k, e); if (k != i && q < e && (word_char(t[q]) || strchr("({:&*", t[q]))) { i = k; continue; } }
            if (ch == '(' || ch == '[' || ch == '{') {
                size_t was = lyn_arr_len(src.errors);
                j = match(src, i, e);
                if (j >= e) { if (lyn_arr_len(src.errors) == was) err(i, "SYNTAX", fmt("This %c is never closed", ch)); failed = true; return e; }
                i = j;
            }
            i++;
        }
        return e;
    }

    std::vector<size_t> split_args(size_t s, size_t e) { /* from, to, from, to ... */
        std::vector<size_t> a;
        while (space(t, s, e) < e) {
            size_t q = until(s, e, ","), x = s, y = q;
            trim(t, x, y);
            a.push_back(x); a.push_back(y);
            if (q >= e) break;
            s = q + 1;
        }
        return a;
    }

    size_t skip_statement(size_t i, size_t e) { /* over one whole statement */
        i = space(t, i, e);
        if (i >= e || failed) return e;
        if (t[i] == '{') { size_t j = match(src, i, e); return j < e ? j + 1 : e; }
        if (word_is(t, i, e, "for") || word_is(t, i, e, "while") || word_is(t, i, e, "switch") || word_is(t, i, e, "if")) {
            bool is_if = t[i] == 'i';
            size_t j = space(t, word_end(t, i, e), e);
            if (is_if && word_is(t, j, e, "constexpr")) j = space(t, j + 9, e);
            if (j >= e || t[j] != '(') return e;
            j = match(src, j, e);
            j = skip_statement(j + 1, e);
            size_t k = space(t, j, e);
            return is_if && word_is(t, k, e, "else") ? skip_statement(k + 4, e) : j;
        }
        if (word_is(t, i, e, "do")) { i = skip_statement(i + 2, e); i = until(i, e, ";"); return i < e ? i + 1 : e; }
        if (word_is(t, i, e, "try")) {
            size_t j = skip_statement(i + 3, e);
            for (;;) {
                size_t k = space(t, j, e);
                if (!word_is(t, k, e, "catch")) return j;
                k = space(t, k + 5, e);
                if (k >= e || t[k] != '(') return e;
                j = skip_statement(match(src, k, e) + 1, e);
            }
        }
        i = until(i, e, ";");
        return i < e ? i + 1 : e;
    }

    /* at a name: hook(...) over all of [s, e)? */
    bool is_hook(size_t s, size_t e, std::string &op, std::vector<size_t> &a, std::string &targ) {
        size_t q = s;
        while (true) { q = word_end(t, q, e); if (q + 1 < e && t[q] == ':' && t[q + 1] == ':') { q += 2; continue; } break; }
        std::string n = t.substr(s, q - s);
        op.clear();
        for (const char *h : {"state", "context", "live"}) if (lyn_name(n, h)) op = h;
        if (op.empty()) return false;
        size_t o = space(t, q, e);
        if (o < e && t[o] == '<') { size_t k = angle_end(t, o, e); if (k == o) return false; targ = t.substr(o, k - o); o = space(t, k, e); }
        if (o >= e || t[o] != '(') return false;
        size_t cl = match(src, o, e);
        if (cl >= e || space(t, cl + 1, e) < e) { err(s, "STATE", "lyn::" + op + "(...) stands alone: auto name = lyn::" + op + "(...);"); return false; }
        a = split_args(o + 1, cl);
        return true;
    }

    char evident_text(size_t s, size_t e) { Nd *n = parse_expr(src, s, e); return n->k == N_STR ? 's' : n->k == N_TRUE || n->k == N_FALSE ? 'b' : n->k == N_NUM ? (n->whole ? 'i' : 'd') : n->k == N_CHR ? 'c' : n->k == N_CAST ? type_kind(n->type) : n->k == N_LIST ? type_kind(n->type) : 0; }

    /* type name = value, name2{...};  true when [i, semi) is a declaration */
    bool declaration(size_t i, size_t semi, Stmt *list, Scope **sc) {
        size_t te = type_end(t, i, semi);
        if (te == i) return false;
        std::string type = t.substr(i, te - i);
        size_t nm = space(t, te, semi);
        if (nm >= semi) return false;
        static const char *const NOT[] = {"return", "goto", "throw", "delete", "new", "using", "typedef", "struct", "class", "enum", "else", "case", "co_return", nullptr};
        if (has_word(NOT, t.substr(i, word_end(t, i, semi) - i))) return false;
        if (word_is(t, i, semi, "static") || word_is(t, i, semi, "thread_local")) return false;
        Stmt *st = new_st(ST_DECL, i, *sc);
        st->type = type;
        st->e = semi + 1;
        if (t[nm] == '[' && type.find("auto") != std::string::npos) { /* auto [a, b] = x; */
            size_t cl = match(src, nm, semi);
            if (cl >= semi) return false;
            for (size_t p = nm + 1; p < cl;) {
                p = space(t, p, cl);
                size_t pe = word_end(t, p, cl);
                if (pe == p) break;
                Var *v = new_var(t.substr(p, pe - p), V_SERVER, p);
                v->type = "auto";
                v->byref = type.find('&') != std::string::npos;
                st->vars.push_back(v);
                p = space(t, pe, cl);
                if (p < cl && t[p] == ',') p++;
            }
            size_t q = space(t, cl + 1, semi);
            if (q >= semi || st->vars.empty()) return false;
            st->bind = true;
            size_t a = t[q] == '=' ? q + 1 : q, b = semi;
            trim(t, a, b);
            st->inits = {a, b};
            for (Var *v : st->vars) *sc = bind(*sc, v);
            list->v.push_back(st);
            return true;
        }
        size_t ds = nm;
        std::vector<Var *> made;
        for (;;) {
            size_t q = space(t, ds, semi);
            while (q < semi && (t[q] == '*' || t[q] == '&')) q = space(t, q + 1, semi);
            size_t ne = word_end(t, q, semi);
            if (ne == q || isdigit(static_cast<unsigned char>(t[q]))) return false;
            size_t x = space(t, ne, semi);
            if (x < semi && !strchr("=,({[", t[x])) return false;
            if (x + 1 < semi && t[x] == '=' && t[x + 1] == '=') return false;
            if (x < semi && t[x] == '[') return false; /* int a[3]: as it is */
            size_t comma = until(ne, semi, ",");
            if (failed) return false;
            Var *v = new_var(t.substr(q, ne - q), V_SERVER, q);
            v->type = type;
            v->byref = type.find('&') != std::string::npos;
            v->konst = type.compare(0, 5, "const") == 0 && !v->byref;
            v->kindc = type_kind(type);
            v->node = is_node_type(type);
            size_t a = 0, b = 0;
            if (x < comma) {
                if (t[x] == '=') { a = x + 1; b = comma; }
                else if (t[x] == '{') { a = x; b = comma; }       /* T x{...}: read together with the type */
                else { size_t cl = match(src, x, comma); if (cl >= comma || space(t, cl + 1, comma) < comma) return false; a = x + 1; b = cl; }
                trim(t, a, b);
            }
            st->vars.push_back(v);
            st->inits.push_back(a); st->inits.push_back(b);
            made.push_back(v);
            if (comma >= semi) break;
            ds = comma + 1;
        }
        if (st->vars.size() == 1 && st->inits[1]) {
            size_t a = st->inits[0], b = st->inits[1];
            Var *v = st->vars[0];
            std::string op, targ;
            std::vector<size_t> args;
            if ((word_char(t[a]) || t[a] == ':') && is_hook(a, b, op, args, targ)) {
                st->k = ST_HOOK;
                st->op = op; st->args = args; st->xs = a; st->xe = b;
                v->kind = V_STATE;
                v->ctx = op == "context"; v->live = op == "live"; v->st = st;
                size_t first = op == "state" ? 0 : 2;
                if (!v->kindc && args.size() > first + 1) v->kindc = evident_text(args[first], args[first + 1]);
                if (!targ.empty()) v->kindc = type_kind(targ.substr(1, targ.size() - 2));
                if (v->byref || type.compare(0, 5, "const") == 0) err(st->s, "STATE", v->name + " is state: write auto " + v->name + " = lyn::" + op + "(...);");
            } else if (lambda_at(t, a, b, a)) {
                Nd *f = parse_expr(src, a, b);
                v->kind = V_FN;
                v->fn = f;
            } else if (!v->node && type_base(type) == "auto") {
                Nd *n = parse_expr(src, a, b);
                v->node = n->k == N_JSX || n->k == N_FRAG || (n->k == N_LIST && is_node_type(n->type)) || (n->k == N_COND && (n->b->k == N_JSX || n->b->k == N_FRAG || n->c->k == N_JSX || n->c->k == N_FRAG));
                if (!v->kindc) v->kindc = evident_text(a, b);
            }
            if (failed) return true;
        }
        for (Var *v : made) *sc = bind(*sc, v);
        list->v.push_back(st);
        return true;
    }

    Stmt *one(size_t *ip, size_t e, Scope *sc) { /* the statement of an if, as a block of its own */
        size_t p = *ip;
        Stmt *b = new_st(ST_BLOCK, p, sc), *l = new_st(ST_BLOCK, p, sc);
        Scope *in = sc;
        Stmt *x = statement(&p, e, l, &in);
        if (x && x->k == ST_BLOCK) b = x;
        else { if (x) l->v.push_back(x); b->a = l; b->e = p; }
        *ip = p;
        return b;
    }

    Stmt *statement(size_t *ip, size_t e, Stmt *list, Scope **sc) {
        size_t i = *ip;
        if (t[i] == '{') {
            size_t was = lyn_arr_len(src.errors), close = match(src, i, e);
            if (close >= e) { if (lyn_arr_len(src.errors) == was) err(i, "SYNTAX", "This { is never closed"); failed = true; *ip = e; return nullptr; }
            Stmt *b = new_st(ST_BLOCK, i, *sc);
            Scope *in = *sc;
            size_t p = i + 1;
            b->a = statements(&p, close, &in);
            b->e = *ip = close + 1;
            return b;
        }
        if (t[i] == ';') { *ip = i + 1; return nullptr; }
        if (t[i] == '#') {
            Stmt *r = new_st(ST_RAW, i, *sc);
            while (i < e && t[i] != '\n') i += t[i] == '\\' ? 2 : 1;
            r->e = *ip = i < e ? i + 1 : e;
            return r;
        }
        size_t we = word_end(t, i, e);
        if (word_is(t, i, e, "if")) {
            size_t o = space(t, we, e);
            Stmt *st = new_st(ST_IF, i, *sc);
            if (word_is(t, o, e, "constexpr")) { st->konst_if = true; o = space(t, o + 9, e); }
            if (o >= e || t[o] != '(') { err(i, "SYNTAX", "After if comes a condition in brackets"); *ip = e; return nullptr; }
            size_t was = lyn_arr_len(src.errors), cl = match(src, o, e);
            if (cl >= e) { if (lyn_arr_len(src.errors) == was) err(o, "SYNTAX", "This ( is never closed"); failed = true; *ip = e; return nullptr; }
            Scope *in = *sc;
            size_t semi = until(o + 1, cl, ";");
            st->xs = o + 1; st->xe = cl;
            if (semi < cl) { /* if (auto x = f(); x > 2) */
                st->init = new_st(ST_BLOCK, o + 1, in);
                size_t p = o + 1;
                st->init->a = statements(&p, semi + 1, &in);
                st->xs = semi + 1;
            } else {
                size_t a = o + 1, b = cl;
                trim(t, a, b);
                size_t te = type_end(t, a, b), n1 = space(t, te, b), n2 = word_end(t, n1, b), eq = space(t, n2, b);
                if (te > a && n2 > n1 && eq + 1 < b && t[eq] == '=' && t[eq + 1] != '=') { /* if (auto x = f()) */
                    Stmt *l = new_st(ST_BLOCK, a, in);
                    if (declaration(a, b, l, &in) && !failed) { st->init = new_st(ST_BLOCK, a, *sc); st->init->a = l; st->xs = n1; st->xe = n2; }
                }
            }
            if (failed) { *ip = e; return nullptr; }
            trim(t, st->xs, st->xe);
            st->sc = in;
            size_t p = space(t, cl + 1, e);
            for (int k = 0; k < 2; k++) {
                if (p >= e) { err(i, "SYNTAX", "Here a statement is missing"); *ip = e; return nullptr; }
                Stmt *b = one(&p, e, in);
                if (failed) { *ip = e; return nullptr; }
                if (k) st->b = b; else st->a = b;
                size_t q = space(t, p, e);
                if (k || !word_is(t, q, e, "else")) break;
                p = space(t, q + 4, e);
            }
            st->e = *ip = p;
            return st;
        }
        if (word_is(t, i, e, "return")) {
            size_t semi = until(we, e, ";");
            if (semi >= e && !failed) err(i, "SYNTAX", "After the value of return comes ;");
            Stmt *st = new_st(ST_RETURN, i, *sc);
            st->xs = we; st->xe = semi;
            trim(t, st->xs, st->xe);
            st->has_x = st->xs < st->xe;
            st->e = *ip = semi < e ? semi + 1 : e;
            return st;
        }
        static const char *const LOOPS[] = {"for", "while", "switch", "do", "try", nullptr};
        for (int k = 0; LOOPS[k]; k++) {
            if (!word_is(t, i, e, LOOPS[k])) continue;
            size_t was = lyn_arr_len(src.errors);
            Stmt *r = new_st(ST_RAW, i, *sc);
            r->loop = true;
            r->e = *ip = skip_statement(i, e);
            if (r->e >= e && e > 0 && t[e - 1] != '}' && t[e - 1] != ';' && lyn_arr_len(src.errors) == was && !failed && space(t, r->e, e) >= e && t[space(t, i, e)] != '{') { /* ends with the body */ }
            if (failed) return nullptr;
            changes_of(r);
            return r;
        }
        static const char *const TYPES[] = {"struct", "class", "enum", "union", "using", "typedef", "static", "static_assert", "template", "thread_local", nullptr};
        if (has_word(TYPES, t.substr(i, we - i))) {
            Stmt *r = new_st(ST_RAW, i, *sc);
            size_t semi = until(i, e, ";");
            if (semi >= e && !failed) err(i, "SYNTAX", "This statement has no ; at its end");
            r->e = *ip = semi < e ? semi + 1 : e;
            if (word_is(t, i, e, "static") || word_is(t, i, e, "thread_local")) { /* its names are values of the server */
                size_t a = space(t, we, semi), te = type_end(t, a, semi), n = space(t, te, semi), ne = word_end(t, n, semi);
                if (te > a && ne > n) { Var *v = new_var(t.substr(n, ne - n), V_SERVER, n); v->multi = true; v->type = t.substr(a, te - a); *sc = bind(*sc, v); }
            }
            r->op = "types";
            return r;
        }
        size_t semi = until(i, e, ";");
        if (semi >= e && !failed) { err(i, "SYNTAX", "This statement has no ; at its end"); *ip = e; return nullptr; }
        *ip = semi < e ? semi + 1 : e;
        if (failed) return nullptr;
        for (const char *p : {"Page::title", "Page::head", "Page::redirect"}) {
            size_t q = i;
            while (true) { q = word_end(t, q, semi); if (q + 1 < semi && t[q] == ':' && t[q + 1] == ':') { q += 2; continue; } break; }
            if (!lyn_name(t.substr(i, q - i), p)) continue;
            size_t o = space(t, q, semi);
            if (o >= semi || t[o] != '(') continue;
            size_t cl = match(src, o, semi);
            if (cl >= semi || space(t, cl + 1, semi) < semi) continue;
            std::vector<size_t> a = split_args(o + 1, cl);
            if (a.size() != 2) continue;
            Stmt *st = new_st(ST_PAGE, i, *sc);
            st->op = p + 6; st->xs = a[0]; st->xe = a[1]; st->has_x = true; st->e = semi + 1;
            return st;
        }
        std::string op, targ;
        std::vector<size_t> args;
        if ((word_char(t[i]) || t[i] == ':') && is_hook(i, semi, op, args, targ)) { err(i, "STATE", "lyn::" + op + "(...) gives the value that changes: auto name = lyn::" + op + "(...);"); return nullptr; }
        if (declaration(i, semi, list, sc)) return nullptr;
        if (failed) return nullptr;
        Stmt *r = new_st(ST_RAW, i, *sc);
        r->e = semi + 1;
        changes_of(r);
        return r;
    }

    Stmt *statements(size_t *i, size_t e, Scope **sc) {
        Stmt *list = new_st(ST_BLOCK, *i, *sc);
        for (;;) {
            *i = space(t, *i, e);
            if (*i >= e || failed) break;
            Stmt *x = statement(i, e, list, sc);
            if (x) list->v.push_back(x);
        }
        list->e = e;
        return list;
    }

    /* ---- what a statement changes ---- */

    static Nd *root_of(Nd *n) { while (n && (n->k == N_MEMBER || n->k == N_INDEX || n->k == N_DEREF || (n->k == N_CALL && n->a && n->a->k == N_MEMBER && known(METHODS, n->a->str)))) n = n->a; return n; }

    void each_change(Nd *n, std::map<std::string, std::string> &alias, const std::function<void(const std::string &, size_t)> &cb) {
        if (!n) return;
        auto hit = [&](Nd *x) {
            x = root_of(x);
            if (!x || x->k != N_ID) return;
            std::string name = x->str;
            for (int k = 0; k < 20; k++) { auto it = alias.find(name); if (it == alias.end()) break; if (it->second.empty()) return; name = it->second; }
            cb(name, x->s);
        };
        switch (n->k) {
            case N_ASSIGN: case N_PRE: case N_POST: hit(n->a); break;
            case N_CALL:
                if (n->a && n->a->k == N_MEMBER && known(CHANGES, n->a->str)) hit(n->a->a);
                if (n->a && n->a->k == N_ID && has_word(CHANGING_FUNCS, plain_name(n->a->str))) for (Nd *x : n->v) if (x->k != N_LAMBDA) hit(x);
                break;
            case S_DECL: for (Nd *x : n->v) { Nd *r = n->ref && !n->konst && x->a ? root_of(x->a) : nullptr; each_change(x->a, alias, cb); alias[x->str] = r && r->k == N_ID ? r->str : ""; } return;
            case S_BIND: each_change(n->a, alias, cb); for (Nd *x : n->v) { Nd *r = n->ref && !n->konst ? root_of(n->a) : nullptr; alias[x->str] = r && r->k == N_ID ? r->str : ""; } return;
            case S_RANGE: {
                Nd *r = n->a->ref && !n->a->konst ? root_of(n->b) : nullptr;
                std::string to = r && r->k == N_ID ? r->str : "";
                for (Nd *x : n->a->v) alias[x->str] = to;
                each_change(n->b, alias, cb); each_change(n->c, alias, cb);
                return;
            }
            case N_LAMBDA: {
                std::map<std::string, std::string> in = alias;
                for (Nd *p : n->v) in[p->str] = "";
                each_change(n->b, in, cb);
                return;
            }
            case N_OPAQUE: return;
            default: break;
        }
        each_change(n->d && n->k == S_IF ? n->d : nullptr, alias, cb);
        each_change(n->a, alias, cb); each_change(n->b, alias, cb); each_change(n->c, alias, cb);
        if (n->k != S_IF) each_change(n->d, alias, cb);
        for (Nd *x : n->v) each_change(x, alias, cb);
        for (Nd *x : n->attr) if (!is_event_attr(x)) each_change(x, alias, cb);
    }

    static std::string in_handlers(const Var *v) { return v->name + " is state: give it its first value in lyn::state(...). It changes in handlers: onClick={[&]{ " + v->name + " = ...; }}"; }

    /* The body gives this state a value: it is an ordinary variable then, and what stands in state(...) is its first value */
    bool compute(Var *v) {
        if (v->ctx || v->live || !v->st) return false;
        if (v->st->args.size() > 2) return true; /* emit_hook says so */
        v->kind = V_SERVER; v->computed = v->multi = true;
        v->st->k = ST_DECL;
        v->st->inits = v->st->args.empty() ? std::vector<size_t>{0, 0} : v->st->args;
        size_t o = t.find_first_of("<(", v->st->xs);
        if (t[o] == '<') { v->st->targ = t.substr(o, angle_end(t, o, v->st->xe) - o); if (type_base(v->type) == "auto") v->type = v->st->targ.substr(1, v->st->targ.size() - 2); }
        return true;
    }

    void changes_of(Stmt *r) {
        r->ast = parse_body(src, r->s, r->e);
        auto add = [&](Var *v) {
            if (v->kind == V_LOCAL) return;
            if (std::find(r->vars.begin(), r->vars.end(), v) == r->vars.end()) r->vars.push_back(v);
        };
        if (r->ast->k != N_OPAQUE) {
            std::map<std::string, std::string> alias;
            each_change(r->ast, alias, [&](const std::string &name, size_t at) {
                Var *v = lookup(r->sc, name);
                if (!v) return;
                if (v->kind == V_STATE && !compute(v)) err(at, "STATE", in_handlers(v));
                if (v->kind == V_SERVER) add(v);
            });
        } else each_name(r->s, r->e, r->sc, [&](Var *v, size_t s, size_t e) {
            if (v->kind == V_STATE && text_changes(s, e, true) && !compute(v)) { err(s, "STATE", in_handlers(v)); return; }
            if (v->kind == V_SERVER && text_changes(s, e)) add(v);
        });
        for (Var *v : r->vars) v->multi = true;
        each_name(r->s, r->e, r->sc, [&](Var *v, size_t, size_t) { if (v->kind == V_SERVER && !v->konst) v->multi = true; });
        if (!r->vars.empty()) r->k = ST_MUT;
    }

    bool text_changes(size_t s, size_t e, bool plainly = false) const { /* is the name at [s, e) given a value here? */
        size_t j = e, n = t.size();
        while (j < n && isspace(static_cast<unsigned char>(t[j]))) j++;
        if (j + 1 >= n) return false;
        if (t[j] == '=' && t[j + 1] != '=') return true;
        if (t[j + 1] == '=' && strchr("+-*/%|&^", t[j])) return true;
        if ((t[j] == '+' && t[j + 1] == '+') || (t[j] == '-' && t[j + 1] == '-')) return true;
        if (t[j] == '[' && !plainly) return true;
        if (t[j] == '.') { size_t a = space(t, j + 1, n), b = word_end(t, a, n); if (known(CHANGES, t.substr(a, b - a))) return true; }
        j = s;
        while (j && isspace(static_cast<unsigned char>(t[j - 1]))) j--;
        if (j >= 2 && ((t[j - 1] == '+' && t[j - 2] == '+') || (t[j - 1] == '-' && t[j - 2] == '-'))) return true;
        return !plainly && j >= 1 && t[j - 1] == '&' && (j < 2 || t[j - 2] != '&');
    }
