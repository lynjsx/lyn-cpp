    /* ================= What the browser needs of the values ================= */

    static bool pure(const Nd *n) { return !(n->fl & (F_STATE | F_EVENT | F_MARK | F_COMP | F_HTML | F_BROWSER | F_AWAIT)) && !n->loc; }
    static bool literal(const Nd *n) { return n->k == N_NUM || n->k == N_STR || n->k == N_CHR || n->k == N_TRUE || n->k == N_FALSE || n->k == N_NULL || (n->k == N_ID && n->str[0] == '$'); }
    static bool npos(const Nd *n) { return n->k == N_ID && !n->var && n->str.size() > 6 && n->str.compare(n->str.size() - 6, 6, "::npos") == 0; }
    static bool made_list(const Nd *n) { return n->k == N_LIST; }
    /* The browser gets the result, worked out on the server */
    static bool sent(const Nd *n) {
        if (n->k >= S_BLOCK || n->k == N_LAMBDA || n->k == N_PARAM || n->k == N_FIELD || n->k >= N_JSX || n->k == N_ASSIGN || n->k == N_PRE || n->k == N_POST) return false;
        if (literal(n) || !pure(n) || npos(n) || (n->k == N_CALL && n->mode == M_PATH)) return false;
        if (made_list(n) && (n->type.empty() || n->v.empty())) return false;
        if ((n->k == N_NEG || n->k == N_POS) && literal(n->a)) return false;
        return true;
    }

    std::string key_of(Nd *n) {
        Var *v = n->k == N_ID ? static_cast<Var *>(n->var) : nullptr;
        if (v && !v->multi && (v->kind == V_SERVER || v->kind == V_PROPS)) return v->js;
        auto it = ids.find({n->s, n->e});
        if (it == ids.end()) it = ids.insert({{n->s, n->e}, ++idn}).first;
        return "$k" + std::to_string(it->second);
    }
    std::string cond_key(Nd *n) {
        auto it = conds.find({n->s, n->e});
        if (it == conds.end()) it = conds.insert({{n->s, n->e}, ++idn}).first;
        return "$c" + std::to_string(it->second);
    }

    /* The type of an expression, for browser code: "i" when it is plain to see, else a place in $t */
    std::string kind_js(Nd *n) {
        char k = n->k == N_STR ? 's' : evident(n);
        if (k) return std::string("\"") + k + "\"";
        auto it = kinds.find({n->s, n->e});
        if (it == kinds.end()) {
            int id = static_cast<int>(want.size());
            it = kinds.insert({{n->s, n->e}, id}).first;
            want.push_back({n->s, n->e, id});
        }
        return "$t[" + std::to_string(it->second) + "]";
    }

    static std::string rest_of(const std::string &p) { return p.compare(0, 2, "[]") == 0 ? p.substr(2) : p == "*" || p == "~" ? p : ""; }
    /* "~" at the end of a path: what is read of the state elsewhere. rows = lyn::filter(rows, ...) needs no more of the
     * rows than the markup shows, so that alone sends nothing. */
    static std::string all_of(const std::string &p) { return !p.empty() && p.back() == '~' ? p.substr(0, p.size() - 1) + "*" : p; }
    std::string own_path(const Var *v, const std::string &p) const { return !p.empty() && p.back() == '~' && v == self ? p.substr(0, p.size() - 1) : all_of(p); }

    void cap_out(const std::string &bag, const std::string &key, Nd *n, const std::string &path) {
        out("__rt.cap(" + bag + ",\"" + key + "\",[&]{return lyn::rt::val(" + value_of(n, nullptr) + ");},\"" + all_of(path) + "\");");
    }
    void cap_fn(Var *v, const std::string &bag) { out("__rt.dep(" + bag + "," + v->name + "__b);"); }

    void cap_handler(Nd *f, const std::string &bag) {
        if (!f) return;
        if (f->k == N_ID) { Var *v = static_cast<Var *>(f->var); if (v->kind == V_FN) cap_fn(v, bag); return; }
        cap(f->b, "*", bag);
    }

    static bool leaves(const Nd *n) { return n && (n->k == S_RETURN || n->k == S_THROW || n->k == S_BREAK || n->k == S_CONTINUE || (n->k == S_BLOCK && !n->v.empty() && leaves(n->v.back()))); }

    std::string cap_if(Nd *n, const std::string &bag) {
        std::string y, f;
        cap(n->d, "*", bag);
        cap_cond(n->a, bag, y, f);
        if (y != NO) { out("if(" + y + "){"); cap(n->b, "*", bag); out("}"); }
        if (f != NO && n->c) { out("if(" + f + "){"); cap(n->c, "*", bag); out("}"); }
        return f;
    }

    /* Type{} with the first values of its members: the browser fills what a list leaves out */
    static bool needs_default(const Nd *n) { return n->k == N_LIST && !n->type.empty() && zero_js(n->type).empty(); }
    static std::string zero_js(const std::string &type) { /* "" when only C++ knows */
        std::string b = type_base(type);
        char k = type_kind(type);
        if (b == "Json") return "null";
        if (k) return k == 'b' ? "false" : k == 's' ? "\"\"" : k == 'c' ? "\"\\x00\"" : k == 'n' ? "\"\"" : "0";
        for (const char *p : {"vector<", "deque<", "list<", "set<", "unordered_set<", "multiset<"}) if (b.compare(0, strlen(p), p) == 0) return "[]";
        for (const char *p : {"map<", "unordered_map<"}) if (b.compare(0, strlen(p), p) == 0) return "$c.obj()";
        if (b.compare(0, 9, "optional<") == 0 || (!b.empty() && b.back() == '*')) return "null";
        return "";
    }
    std::string default_key(const std::string &type) {
        std::string b = type_base(type);
        for (size_t i = 0; i < types.size(); i++) if (types[i] == b) return "$z" + std::to_string(i);
        types.push_back(b);
        return "$z" + std::to_string(types.size() - 1);
    }
    std::vector<std::string> types;
    void cap_default(const std::string &type, const std::string &bag) {
        std::string t2 = type;
        for (const char *w : {"const ", "&"}) for (size_t p; (p = t2.find(w)) != std::string::npos;) t2.erase(p, strlen(w));
        out("__rt.cap(" + bag + ",\"" + default_key(type) + "\",[&]{return lyn::rt::val(" + t2 + "{});},\"*\");");
    }

    void cap(Nd *n, const std::string &path, const std::string &bag) {
        if (!n || failed || literal(n) || n->k == N_TEXT || npos(n)) return;
        if (sent(n)) { cap_out(bag, key_of(n), n, path); return; }
        switch (n->k) {
            case N_ID: {
                Var *v = static_cast<Var *>(n->var);
                if (!v) return;
                if (v->kind == V_STATE) out("__rt.cap_state(" + bag + ",\"" + v->js + "\",\"" + own_path(v, path) + "\");");
                else if (v->kind == V_DERIVED) { if (v->bad) throw Cant{v->bad_at, "STATE", v->name + " " + v->bad_why}; out("__rt.dep(" + bag + "," + v->name + "__b);"); }
                else if (v->kind == V_FN) cap_fn(v, bag);
                else if (v->kind == V_LOCAL && v->from) { Nd *from = v->from; v->from = nullptr; cap(from, v->seg + path, bag); v->from = from; }
                return;
            }
            case N_MEMBER:
                if (n->str == "first" || n->str == "second") { cap(n->a, "*", bag); return; }
                cap(n->a, "." + n->str + all_of(path), bag);
                return;
            case N_INDEX:
                if (n->b->k == N_STR && is_ident(n->b->str)) { cap(n->a, "." + n->b->str + all_of(path), bag); return; }
                cap(n->a, "[]" + all_of(path), bag);
                cap(n->b, "*", bag);
                return;
            case N_DEREF: cap(n->a, path, bag); return;
            case N_AND: case N_OR: {
                std::string y, f;
                cap_cond(n->a, bag, y, f);
                const std::string &on = n->k == N_AND ? y : f;
                if (on != NO) { out("if(" + on + "){"); if (n->b->fl & (F_MARK | F_HTML)) cap(n->b, path, bag); else { std::string a, b; cap_cond(n->b, bag, a, b); } out("}"); }
                return;
            }
            case N_COND: {
                std::string y, f;
                cap_cond(n->a, bag, y, f);
                if (y != NO) { out("if(" + y + "){"); cap(n->b, path, bag); out("}"); }
                if (f != NO) { out("if(" + f + "){"); cap(n->c, path, bag); out("}"); }
                return;
            }
            case N_NOT: { std::string y, f; cap_cond(n->a, bag, y, f); return; }
            case N_LIST:
                if (needs_default(n)) cap_default(n->type, bag);
                for (Nd *x : n->v) cap(x->k == N_FIELD ? x->a : x, "*", bag);
                return;
            case N_CALL: {
                if (n->mode == M_OPAQUE) throw Cant{n->s, "CALL", n->why};
                if (n->mode == M_STD) {
                    static const char *const SAME[] = {"sorted", "filter", "reversed", "slice", "move", "forward", "as_const", "begin", "end", "make_optional", nullptr}, *const CHG[] = {"sort", "stable_sort", "reverse", "remove_if", "erase_if", "unique", nullptr};
                    const std::string &f = n->str;
                    for (size_t i = 0; i < n->v.size(); i++) {
                        Nd *x = n->v[i];
                        if (x->k == N_LAMBDA) { cap(x->b, f == "filter" || f == "any_of" || f == "all_of" || f == "none_of" || f == "count_if" ? "" : f == "map" ? rest_of(path) : "*", bag); continue; }
                        if (i == 0 && (f == "size" || f == "ssize" || f == "empty")) cap(x, "@", bag); /* of a map: its keys */
                        cap(x, i == 0 && has_word(SAME, f) ? (path.empty() ? "[]" : path) : i == 0 && f == "map" ? "[]" : i == 0 && (f == "size" || f == "ssize" || f == "empty") ? "#" : has_word(CHG, f) ? "[]" : "*", bag);
                    }
                    return;
                }
                if (n->mode == M_FN) { cap_fn(static_cast<Var *>(n->a->var), bag); for (Nd *x : n->v) cap(x, "*", bag); return; }
                if (n->mode == M_CHILDREN) return;
                if (n->mode == M_NOW) cap(n->a->b, "*", bag);
                if (n->mode == M_METHOD) {
                    Nd *o = n->a->a;
                    const std::string &f = n->a->str;
                    static const char *const FIELD[] = {"str", "integer", "num", "flag", "has", "get", nullptr};
                    static const char *const SAME[] = {"filter", "sorted", "reversed", "slice", "value", "value_or", "asStr", "asInt", "asDouble", "asBool", "arr", nullptr}, *const TEST[] = {"findIndex", "some", "every", nullptr};
                    bool lam = !n->v.empty() && n->v[0]->k == N_LAMBDA, fnarg = lam || (!n->v.empty() && n->v[0]->k == N_ID && n->v[0]->var && static_cast<Var *>(n->v[0]->var)->kind == V_FN);
                    std::string p = "*";
                    if (has_word(FIELD, f) && !n->v.empty()) p = n->v[0]->k == N_STR && is_ident(n->v[0]->str) ? "." + n->v[0]->str + (f == "get" ? all_of(path) : f == "has" ? "" : "*") : "*";
                    else if (n->op == "change") p = f == "erase" || f == "remove" || f == "insert" ? "*" : "";
                    else if (f == "size" || f == "length" || f == "empty") p = "#";
                    else if (f == "map" || (f == "reduce" && lam) || has_word(TEST, f) || (f == "find" && fnarg)) p = f == "find" ? "[]" + path : "[]";
                    else if (has_word(SAME, f)) p = path == "#" ? (fnarg ? "[]" : "#") : path.empty() && f != "value" && f != "value_or" ? "[]" : path;
                    else if (f == "at" || f == "front" || f == "back") p = "[]" + path;
                    else if (f == "keys") p = "@";
                    else if (f == "isNull" || f == "has_value" || f == "isArray" || f == "isObject") p = "";
                    cap(o, p, bag);
                    if (p == "#") cap(o, "@", bag); /* a map's size is that of its keys */
                    for (Nd *x : n->v) {
                        if (x->k != N_LAMBDA) { cap(x, "*", bag); continue; }
                        bool test = f == "filter" || f == "find" || has_word(TEST, f);
                        cap(x->b, test ? "" : f == "map" ? rest_of(path) : "*", bag);
                    }
                    return;
                }
                for (Nd *x : n->v) cap(x, "*", bag);
                return;
            }
            case N_LAMBDA: cap(n->b, "*", bag); return;
            case N_JSX:
                if (n->fl & F_COMP && is_comp_tag(n->str))
                    throw Cant{n->s, "BROWSER", "<" + n->str + "> is a component: it is drawn on the server, and this part is drawn in the browser, because it follows the state or has handlers. Put the markup itself here, or show <" + n->str + "> always and the condition inside it"};
                for (Nd *a : n->attr) { if (is_event_attr(a)) cap_handler(a->a, bag); else cap(a->a, "*", bag); }
                for (Nd *x : n->v) cap(x, "*", bag);
                return;
            case N_FRAG: for (Nd *x : n->v) cap(x, "*", bag); return;
            case N_HOLE: cap(n->a, "*", bag); return;
            case N_ASSIGN: {
                Var *st = n->a->k == N_ID && n->a->var ? static_cast<Var *>(n->a->var) : nullptr;
                if (st && st->kind != V_STATE) st = nullptr;
                if (n->a->k != N_ID) cap(n->a, "", bag);
                if (n->op.size() > 1) cap(n->a, "*", bag);
                if (st && n->op == "=") { Var *was = self; self = st; cap(n->b, "~", bag); self = was; } else cap(n->b, "*", bag);
                if (st) out("__rt.cap_state(" + bag + ",\"" + st->js + "\",\"\");");
                return;
            }
            case S_DECL:
                for (Nd *x : n->v) { if (x->a) cap(x->a, type_kind(n->type) ? "*" : "", bag); else if (zero_js(n->type).empty()) cap_default(n->type, bag); }
                return;
            case S_BIND: cap(n->a, "*", bag); return;
            case S_IF: cap_if(n, bag); return;
            case S_BLOCK: {
                int open = 0;
                for (Nd *x : n->v) {
                    if (x->k != S_IF) { cap(x, "*", bag); continue; }
                    std::string f = cap_if(x, bag);
                    if (f != YES && leaves(x->b) && !x->c) { out("if(" + f + "){"); open++; } /* if (!admin) return; */
                }
                while (open--) out("}");
                return;
            }
            case S_RANGE: cap(n->b, "[]", bag); cap(n->c, "*", bag); return;
            case S_WHILE: case S_DO: { std::string y, f; cap_cond(n->a, bag, y, f); cap(n->b, "*", bag); return; }
            case S_FOR: { cap(n->a, "*", bag); std::string y, f; if (n->b) cap_cond(n->b, bag, y, f); for (Nd *x : n->v) cap(x, "*", bag); cap(n->d, "*", bag); return; }
            case N_OPAQUE: throw Cant{n->why_at ? n->why_at : n->s, "BROWSER", n->why.empty() ? "This can't be repeated in the browser" : n->why};
            default: break;
        }
        if (n->fl & F_HTML && n->k == N_ID) return;
        for (Nd *x : {n->a, n->b, n->c, n->d}) cap(x, "*", bag);
        for (Nd *x : n->v) cap(x, "*", bag);
    }

    static bool is_bool(const Nd *n) { const Var *v = n->k == N_ID ? static_cast<const Var *>(n->var) : nullptr; return v ? v->kindc == 'b' : evident(n) == 'b'; }
    /* A condition: what it needs, and whether it can be so (y) and not so (f) from now on */
    void cap_cond(Nd *n, const std::string &bag, std::string &y, std::string &f) {
        y = f = YES;
        if (!n || failed) return;
        if (n->k == N_TRUE) { f = NO; return; }
        if (n->k == N_FALSE || n->k == N_NULL) { y = NO; return; }
        if (n->k == N_NUM) { (n->num != 0 ? f : y) = NO; return; }
        if (sent(n)) {
            std::string c1 = newtmp();
            out("bool " + c1 + "=__rt.cond(" + bag + ",\"" + cond_key(n) + "\",[&]{return lyn::rt::yes(" + value_of(n, nullptr) + ");});");
            y = c1; f = "!" + c1;
            return;
        }
        std::string y1, f1, y2, f2;
        switch (n->k) {
            case N_NOT: cap_cond(n->a, bag, f, y); return;
            case N_AND: case N_OR: {
                bool both = n->k == N_AND;
                cap_cond(n->a, bag, y1, f1);
                std::string ry = newtmp(), rf = newtmp();
                out("bool " + ry + "=" + (both ? "0" : y1) + "," + rf + "=" + (both ? f1 : "0") + ";(void)" + ry + ";(void)" + rf + ";if(" + (both ? y1 : f1) + "){");
                cap_cond(n->b, bag, y2, f2);
                out("if(" + y2 + ")" + ry + "=1;if(" + f2 + ")" + rf + "=1;}");
                y = ry; f = rf;
                return;
            }
            case N_COND: {
                cap_cond(n->a, bag, y1, f1);
                std::string ry = newtmp(), rf = newtmp();
                out("bool " + ry + "=0," + rf + "=0;(void)" + ry + ";(void)" + rf + ";if(" + y1 + "){");
                cap_cond(n->b, bag, y2, f2);
                out("if(" + y2 + ")" + ry + "=1;if(" + f2 + ")" + rf + "=1;}if(" + f1 + "){");
                cap_cond(n->c, bag, y2, f2);
                out("if(" + y2 + ")" + ry + "=1;if(" + f2 + ")" + rf + "=1;}");
                y = ry; f = rf;
                return;
            }
            case N_BIN: { /* open == true, open != false */
                if (n->op != "==" && n->op != "!=") break;
                bool right = n->b->k == N_TRUE || n->b->k == N_FALSE, left = n->a->k == N_TRUE || n->a->k == N_FALSE;
                if (right == left || !is_bool(right ? n->a : n->b)) break;
                bool same = ((right ? n->b : n->a)->k == N_TRUE) == (n->op == "==");
                cap_cond(right ? n->a : n->b, bag, same ? y : f, same ? f : y);
                return;
            }
            case N_CAST: if (type_kind(n->type) == 'b') { cap_cond(n->a, bag, y, f); return; } break;
            case N_ID: {
                Var *v = static_cast<Var *>(n->var);
                if (v && v->kind == V_DERIVED) { cap(n, "", bag); y = v->name + "__y"; f = v->name + "__n"; return; }
                break;
            }
            default: break;
        }
        cap(n, "", bag);
    }
