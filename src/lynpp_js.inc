    /* ================= Browser code ================= */

    static bool is_text(const Nd *n) { return n->k == N_STR || evident(n) == 's'; }
    /* A value that nobody else holds: no copy needed */
    static bool fresh(const Nd *n) {
        if (literal(n) || evident(n)) return true;
        if (n->k == N_BIN || n->k == N_LIST || n->k == N_NOT || n->k == N_NEG || n->k == N_CAST) return true;
        if (n->k == N_COND) return fresh(n->b) && fresh(n->c);
        if (n->k != N_CALL) return false;
        static const char *const OWN[] = {"find", "front", "back", "at", "get", "value", "value_or", "arr", nullptr};
        if (n->mode == M_METHOD) return !has_word(OWN, n->a->str);
        return n->mode == M_SERVER || n->mode == M_FN || (n->mode == M_STD && n->str != "move" && n->str != "forward" && n->str != "as_const" && n->str != "min" && n->str != "max");
    }

    std::string list_js(Nd *n, const std::string &type) { /* {1, 2}, Task{.id = 1} */
        std::string b = type_base(type);
        bool fields = false;
        for (Nd *x : n->v) fields = fields || x->k == N_FIELD;
        if (n->v.empty()) {
            std::string z = type.empty() ? "" : zero_js(type);
            if (!z.empty()) return z;
            return type.empty() ? "$c.NONE" : "$c.copy($p." + default_key(type) + ")";
        }
        if (type_kind(type) && !fields && n->v.size() == 1) return to_js(n->v[0], type_kind(type), "");
        if (fields) {
            if (b.empty()) throw Cant{n->s, "BROWSER", "Write the type before the {: Task{.title = title}"};
            std::string o = "$c.make($p." + default_key(type) + ",{";
            bool first = true;
            for (Nd *x : n->v) {
                if (x->k != N_FIELD) throw Cant{x->s, "BROWSER", "Give every member its name: " + b + "{.name = value}"};
                o += (first ? "" : ",") + jq(x->str) + ":" + own(x->a);
                first = false;
            }
            return o + "})";
        }
        std::string items = "[";
        for (size_t i = 0; i < n->v.size(); i++) { Nd *x = n->v[i]; items += (i ? "," : "") + (x->k == N_LIST && x->type.empty() ? pairs(x) : own(x)); }
        items += "]";
        if (b.compare(0, 4, "map<") == 0 || b.compare(0, 14, "unordered_map<") == 0) return "$c.f.object(" + items + ")";
        if (b.compare(0, 5, "pair<") == 0 || b == "pair") return "$c.pair(" + items + ")";
        if (b.compare(0, 4, "set<") == 0) return "$c.f.set(" + items + ")";
        if (b.compare(0, 9, "optional<") == 0 && n->v.size() == 1) return own(n->v[0]);
        if (b.empty() || b.compare(0, 6, "vector") == 0 || b.compare(0, 5, "array") == 0 || b.compare(0, 5, "deque") == 0 || b.compare(0, 4, "list") == 0) {
            for (Nd *x : n->v) if (x->k == N_LIST && x->type.empty() && !x->v.empty() && b.find("vector<vector<") == std::string::npos && !b.empty()) throw Cant{x->s, "BROWSER", "Write the type before this {, so that the browser knows what it makes"};
            return items;
        }
        throw Cant{n->s, "BROWSER", "The browser doesn't know the names in " + b + "{...}: write " + b + "{.name = value}"};
    }
    std::string pairs(Nd *n) { /* {"a", 1} inside of another list */
        std::string o = "[";
        for (size_t i = 0; i < n->v.size(); i++) o += (i ? "," : "") + (n->v[i]->k == N_LIST && n->v[i]->type.empty() ? pairs(n->v[i]) : own(n->v[i]));
        return o + "]";
    }

    /* What came with the page is there once: D runs after every change, and a list that it makes longer would stay longer */
    bool mine(Nd *n) { return fresh(n) && (literal(n) || evident(n) || !sent(n)); }
    std::string own(Nd *n) { /* the value itself, not the same thing as elsewhere */
        if (n->k == N_LIST && n->type.empty()) throw Cant{n->s, "BROWSER", "Write the type before the {, so that the browser knows what it makes"};
        std::string v = js(n);
        return mine(n) ? v : "$c.copy(" + v + ")";
    }
    /* n as a value of the type k; from: JavaScript that gives the type when k is not known */
    std::string to_js(Nd *n, char k, const std::string &from) {
        if (n->k == N_LIST && n->type.empty() && (n->v.empty() || k == 'j')) return n->v.empty() ? "$c.to(" + (k ? std::string("\"") + k + "\"" : from) + ",$c.NONE)" : js(n);
        if (n->k == N_LIST && n->type.empty()) throw Cant{n->s, "BROWSER", "Write the type before the {, so that the browser knows what it makes"};
        char h = n->k == N_STR ? 's' : evident(n);
        std::string v = js(n);
        if (k && (k == h || (integral(k) && integral(h)) || (k == 'd' && numeric(h)) || (k == 's' && h == 'c'))) return v;
        if (k == 'j' || (k && !numeric(k) && k != 's' && k != 'b' && k != 'c')) return mine(n) ? v : "$c.copy(" + v + ")";
        if (k) return "$c.to(\"" + std::string(1, k) + "\"," + v + (h ? "" : "," + kind_js(n)) + (h == 'c' ? ",\"c\"" : "") + ")";
        if (from.empty()) return own(n);
        if (h == 's' || h == 'b') return v;
        return "$c.to(" + from + "," + v + (h ? std::string(",\"") + h + "\"" : "") + ")";
    }

    /* the place a name or a member stands for */
    std::string place_js(Nd *n, bool inside = false) {
        switch (n->k) {
            case N_ID: {
                Var *v = static_cast<Var *>(n->var);
                if (!v && !inside && n->str.find(':') == std::string::npos) throw Cant{n->s, "NAME", "There is no " + n->str + " here that the browser could change. A value that changes is state: auto " + n->str + " = lyn::state(...)"};
                if (!v) break;
                if (v->kind == V_STATE) return "$s." + v->js;
                if (v->kind == V_DERIVED) { if (v->bad) throw Cant{v->bad_at, "STATE", v->name + " " + v->bad_why}; uses_d = true; return (in_handler ? "D($s,$p)." : "$d.") + v->js; }
                if (v->kind == V_LOCAL) return v->alias.empty() ? v->js : v->alias;
                break;
            }
            case N_MEMBER: return (n->arrow ? "$c.deref(" + place_js(n->a, true) + ")" : place_js(n->a, true)) + "." + n->str;
            case N_INDEX:
                if (evident(n->a) == 's' && !inside) throw Cant{n->s, "BROWSER", "One character of a text can't change in the browser: make a new text"};
                return inside ? "$c.lv(" + place_js(n->a, true) + "," + js(n->b) + "," + kind_js(n) + ")" : place_js(n->a, true) + "[" + js(n->b) + "]";
            case N_DEREF: { char k = evident(n->a); if (k == 'o') return place_js(n->a, inside); return (inside ? "$c.deref(" : "$c.it(") + place_js(n->a, true) + (inside ? ")" : ").v"); }
            case N_CALL:
                if (n->mode == M_METHOD) {
                    const std::string &f = n->a->str;
                    if (f == "at") return place_js(n->a->a, true) + "[" + js(n->v[0]) + "]";
                    if (f == "front") return place_js(n->a->a, true) + "[0]";
                    if (f == "back") return "$c.last(" + place_js(n->a->a, true) + ")" + (inside ? ".v" : ".v");
                    if (f == "value") return place_js(n->a->a, inside);
                }
                if (inside) return js(n);
                break;
            default: if (inside) return js(n); break;
        }
        if (inside) return js(n);
        throw Cant{n->s, "BROWSER", "The browser can't give this a new value"};
    }

    std::string op_js(const std::string &op, Nd *a, Nd *b, Nd *whole) {
        char ka = a->k == N_STR ? 's' : evident(a), kb = b->k == N_STR ? 's' : evident(b);
        bool ca = ka == 'c', cb = kb == 'c';
        auto num = [&](Nd *n, char k) { return k == 'c' ? "$c.code(" + js(n) + ")" : js(n); };
        if (op == "==" || op == "!=") {
            if (ka && kb && (ka == kb || (numeric(ka) && numeric(kb)) || (ka == 's' && cb) || (kb == 's' && ca))) return "(" + js(a) + (op == "==" ? "===" : "!==") + js(b) + ")";
            if ((ca && numeric(kb)) || (cb && numeric(ka))) return "(" + num(a, ka) + (op == "==" ? "===" : "!==") + num(b, kb) + ")";
            return std::string(op == "==" ? "" : "!") + "$c.eq(" + js(a) + "," + js(b) + ")";
        }
        if (op == "<" || op == ">" || op == "<=" || op == ">=") {
            if ((ca && numeric(kb)) || (cb && numeric(ka))) return "(" + num(a, ka) + op + num(b, kb) + ")";
            bool ua = ka == 'u' || ka == 'U', ub = kb == 'u' || kb == 'U';
            if (integral(ka) && integral(kb) && ua != ub) { /* C++ makes both unsigned: -1 < text.size() is no */
                Nd *sg = ua ? b : a;
                char k = ua ? ka : kb, o = ua ? kb : ka;
                if (!(sg->k == N_NUM && sg->num >= 0) && !(k == 'u' && o == 'l')) {
                    std::string w = "$c.to(\"" + std::string(1, k) + "\"," + js(sg) + ")";
                    return ua ? "(" + js(a) + op + w + ")" : "(" + w + op + js(b) + ")";
                }
            }
            if ((numeric(ka) && numeric(kb)) || (ka && ka == kb)) return "(" + js(a) + op + js(b) + ")";
            return "($c.cmp(" + js(a) + "," + js(b) + ")" + op + "0)";
        }
        if (op == "+" || op == "-") {
            if (op == "-" && integral(ka) && integral(kb) && (ka == 'U' || kb == 'U' || ka == 'u' || kb == 'u')) return "$c.sub(\"" + std::string(ka == 'U' || kb == 'U' ? "U" : ka == 'l' || kb == 'l' ? "l" : "u") + "\"," + js(a) + "," + js(b) + ")";
            if (numeric(ka) && numeric(kb)) return "(" + js(a) + op + js(b) + ")";
            if (op == "+" && (ka == 's' || kb == 's')) return "($c.s(" + js(a) + ")+$c.s(" + js(b) + "))";
            return "$c." + std::string(op == "+" ? "add" : "sub") + "(" + (whole ? kind_js(whole) : "\"\"") + "," + js(a) + "," + js(b) + ")";
        }
        if (op == "*") return "(" + num(a, ka) + "*" + num(b, kb) + ")";
        if (op == "/") {
            if (ka == 'd' || kb == 'd') return "(" + num(a, ka) + "/" + num(b, kb) + ")";
            if (numeric(ka) && numeric(kb)) return "$c.div(" + js(a) + "," + js(b) + ")";
            return "$c.dv(" + (whole ? kind_js(whole) : kind_js(a) + "+" + kind_js(b)) + "," + js(a) + "," + js(b) + ")";
        }
        if (op == "%") return "$c.mod(" + num(a, ka) + "," + num(b, kb) + (whole && evident(whole) != 'i' && !(ka == 'i' && kb == 'i') ? "," + kind_js(whole) : "") + ")";
        if (op == "&" || op == "|" || op == "^" || op == "<<" || op == ">>") return "$c.bit(\"" + op + "\"," + num(a, ka) + "," + num(b, kb) + ")";
        throw Cant{whole ? whole->s : a->s, "BROWSER", "The browser has no " + op};
    }

    std::string params_js(Nd *f) { std::string o; for (size_t i = 0; i < f->v.size(); i++) o += (i ? "," : "") + static_cast<Var *>(f->v[i]->var)->js; return o; }
    std::string lambda_js(Nd *n) {
        bool aw = n->b->fl & F_AWAIT;
        std::string o = std::string(aw ? "async " : "") + "(" + params_js(n) + ")=>";
        if (n->b->v.size() == 1 && n->b->v[0]->k == S_RETURN && n->b->v[0]->a) return o + "(" + (n->b->v[0]->a->fl & F_MARK ? js_show(n->b->v[0]->a) : js(n->b->v[0]->a)) + ")";
        return o + body_js(n->b);
    }
    std::string fn_call(Var *v, const std::string &args) {
        std::string dd = "null";
        if (fn_derived(v)) { uses_d = true; dd = in_fn ? "$d" : in_handler ? "D($s,$p)" : "$d"; }
        return "f$" + v->js + "($s,$p," + dd + (args.empty() ? "" : "," + args) + ")";
    }
    /* does this lambda read what D makes, itself or through another? */
    bool fn_derived(Var *v) {
        if (v->busy) return false;
        v->busy = true;
        bool hit = v->fnfl & F_DERIVED;
        std::function<void(Nd *)> look = [&](Nd *n) {
            if (!n || hit) return;
            if (n->k == N_CALL && n->mode == M_FN && n->a->var != v && fn_derived(static_cast<Var *>(n->a->var))) { hit = true; return; }
            look(n->a); look(n->b); look(n->c); look(n->d);
            for (Nd *x : n->v) look(x);
        };
        look(v->fn->b);
        v->busy = false;
        return hit;
    }

    static std::string event_name(const std::string &a) {
        std::string t2 = a.substr(2);
        for (char &ch : t2) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        return t2 == "doubleclick" ? "dblclick" : t2;
    }

    std::string js_event(Nd *f) {
        bool h = in_handler, fnw = in_fn;
        in_handler = true; in_fn = false;
        std::string o;
        if (f->k == N_ID) {
            Var *v = static_cast<Var *>(f->var);
            Nd *l = v->fn;
            if (l->v.size() > 1) throw Cant{f->s, "EVENT", v->name + " takes more than the event: call it, {[&]{ " + v->name + "(...); }}"};
            std::string e = l->v.empty() ? "" : "$e";
            o = "function($s,$p,$e){return " + (v->kind == V_FN ? fn_call(v, e) : v->js + "(" + e + ")") + "}";
        } else {
            if (f->v.size() > 1) throw Cant{f->s, "EVENT", "A handler takes nothing or the event: [&](const lyn::Event& e){ ... }"};
            o = std::string(f->b->fl & F_AWAIT ? "async " : "") + "function($s,$p" + (f->v.empty() ? "" : "," + params_js(f)) + ")" + body_js(f->b);
        }
        in_handler = h; in_fn = fnw;
        return o;
    }

    std::string js_vnode(Nd *n) {
        std::string o = n->k == N_FRAG ? "__pe.frag(" : "__pe.h(";
        if (n->k != N_FRAG) {
            o += jq(n->str) + ",";
            if (n->attr.empty()) o += "null";
            else {
                o += '{';
                for (size_t i = 0; i < n->attr.size(); i++) {
                    Nd *a = n->attr[i];
                    o += (i ? "," : "") + jq(a->str) + ":";
                    if (is_event_attr(a)) o += js_event(a->a);
                    else if (!a->a) o += "true";
                    else if (a->a->k == N_STR) o += jq(a->a->str);
                    else if (a->str == "key") o += js(a->a);
                    else o += "$c.a(" + js(a->a) + ")";
                }
                o += '}';
            }
        }
        for (size_t i = 0; i < n->v.size(); i++) {
            if (i || n->k != N_FRAG) o += ',';
            Nd *x = n->v[i];
            o += x->k == N_TEXT ? jq(x->str) : js(x);
        }
        return o + ")";
    }

    /* what stands between tags, or is drawn */
    std::string js_show(Nd *n) {
        if (n->k == N_HOLE) n = n->a;
        if (n->fl & (F_MARK | F_HTML)) {
            if (n->k == N_COND) return "(" + js_cond(n->a) + "?" + js_show(n->b) + ":" + js_show(n->c) + ")";
            if (n->k == N_AND) return "(" + js_cond(n->a) + "?" + js_show(n->b) + ":null)";
            return js(n);
        }
        if (n->k == N_STR) return jq(n->str);
        return "$c.x(" + js(n) + ")";
    }

    std::string js_args(Nd *n, bool copies) {
        std::string o;
        for (size_t i = 0; i < n->v.size(); i++) {
            Nd *x = n->v[i];
            if (i) o += ',';
            if (x->k == N_LIST && x->type.empty() && x->v.size()) o += pairs(x);
            else o += copies && x->k != N_LAMBDA ? own(x) : js(x);
        }
        return o;
    }

    std::string js_call(Nd *n) {
        switch (n->mode) {
            case M_OPAQUE: throw Cant{n->s, "CALL", n->why.empty() ? "This can't be repeated in the browser" : n->why};
            case M_PATH: return "location.pathname";
            case M_NOW: { std::string o = "(" + lambda_js(n->a) + ")(" + js_args(n, true) + ")"; return n->a->b->fl & F_AWAIT ? "(await " + o + ")" : o; }
            case M_CHILDREN: throw Cant{n->s, "BROWSER", "The children are drawn on the server, and this part is drawn in the browser, because it follows the state. Put them outside of it"};
            case M_LOCAL: { Var *v = static_cast<Var *>(n->a->var); std::string o = v->js + "(" + js_args(n, false) + ")"; return v->async_ ? "(await " + o + ")" : o; }
            case M_FN: {
                Var *v = static_cast<Var *>(n->a->var);
                std::string a;
                for (size_t i = 0; i < n->v.size(); i++) { char k = type_kind(v->fn->v[i]->type); a += (i ? "," : "") + (n->v[i]->k == N_LAMBDA ? js(n->v[i]) : to_js(n->v[i], k, "")); }
                std::string o = fn_call(v, a);
                return v->async_ ? "(await " + o + ")" : o;
            }
            case M_SERVER: {
                Decl *de = server_args[n];
                std::string a;
                for (size_t i = 0; i < n->v.size(); i++) {
                    Nd *x = n->v[i];
                    if (x->k == N_LAMBDA) throw Cant{x->s, "CALL", "A function can't go to the server"};
                    const std::string ty = de && i < de->proto.params.size() ? de->proto.params[i].type : "";
                    a += (i ? "," : "") + (x->k == N_LIST && x->type.empty() ? list_js(x, ty) : to_js(x, type_kind(ty), ""));
                }
                return "(await __lyn.callServer(" + jq(n->str) + ",[" + a + "]))";
            }
            case M_STD: return std_js(n);
            case M_METHOD: break;
            default: throw Cant{n->s, "CALL", "This call can't be repeated in the browser"};
        }
        Nd *o = n->a->a;
        const std::string &f = n->a->str;
        if (has_word(EVENT_METHODS, f)) return js(o) + "." + f + "(" + js_args(n, false) + ")";
        if (n->op == "change") return "$c.mv(\"" + f + "\"," + place_js(o, true) + (n->v.empty() ? "" : "," + js_args(n, true)) + ")";
        std::string obj = n->a->arrow ? "$c.deref(" + js(o) + ")" : js(o);
        if (f == "size" || f == "length") return "$c.size(" + obj + ")";
        if (f == "str" && evident(n->v[0]) == 0 && n->v[0]->k == N_STR && n->v.size() == 1) return "$c.m.str(" + obj + "," + jq(n->v[0]->str) + ")";
        return "$c.m." + f + "(" + obj + (n->v.empty() ? "" : "," + js_args(n, false)) + ")";
    }

    std::string std_js(Nd *n) {
        const std::string &f = n->str;
        Nd *a = n->v.empty() ? nullptr : n->v[0];
        if (f == "move" || f == "forward" || f == "as_const" || f == "make_optional") return js(a);
        if (f == "js") return "(" + a->str + ")";
        if (f == "to_string" || f == "abs") return "$c.f." + f + "(" + js(a) + "," + kind_js(a) + ")";
        if (f == "string" && n->v.empty()) return "\"\"";
        if (f == "Json" || f == "Json::array") return !a ? (f == "Json" ? "null" : "[]") : a->k == N_LIST && a->type.empty() ? "[" + [&] { std::string o; for (size_t i = 0; i < a->v.size(); i++) o += (i ? "," : "") + (a->v[i]->k == N_LIST && a->v[i]->type.empty() ? pairs(a->v[i]) : own(a->v[i])); return o; }() + "]" : own(a);
        if (f == "Json::object") {
            if (!a) return "$c.obj()";
            if (a->k != N_LIST) throw Cant{a->s, "BROWSER", "Write the entries here: lyn::Json::object({{\"id\", id}, {\"title\", title}})"};
            return "$c.f.object(" + pairs(a) + ")";
        }
        if (f == "Page::title") return "$c.title(" + js(a) + ")";
        if (f == "Page::redirect" || f == "navigate") return f == "navigate" ? "__lyn.navigate(" + js(a) + ")" : "$c.redirect(" + js(a) + ")";
        if (f == "swap") return "$c.swap(" + js(n->v[0]) + "," + js(n->v[1]) + ",($v)=>{" + place_js(n->v[0]) + "=$v},($v)=>{" + place_js(n->v[1]) + "=$v})";
        if (f == "exchange") return "$c.swap(" + js(n->v[0]) + "," + to_js(n->v[1], evident(n->v[0]), kind_js(n->v[0])) + ",($v)=>{" + place_js(n->v[0]) + "=$v})";
        std::string name = f;
        for (size_t p; (p = name.find("::")) != std::string::npos;) name.replace(p, 2, "_");
        std::string args = js_args(n, f == "make_pair" || f == "fill" || f == "replace");
        if (f == "accumulate") args = js(n->v[0]) + "," + (n->v.size() > 1 && !(n->v[1]->k == N_LAMBDA) ? js_args(n, false).substr(js(n->v[0]).size() + 1) : "") + "," + kind_js(n->v[2]);
        if (f == "format") { args = js(a); for (size_t i = 1; i < n->v.size(); i++) args += "," + js(n->v[i]); args += ",["; for (size_t i = 1; i < n->v.size(); i++) args += (i > 1 ? "," : "") + kind_js(n->v[i]); args += "]"; }
        std::string o = "$c.f." + name + "(" + args + ")";
        if (f == "upload") { server = true; return "(await " + o + ")"; }
        return o;
    }

    std::string change_js(Nd *n, bool value) { /* a = b, a += b, ++a, a++ */
        Nd *a = n->a;
        if (n->k == N_ASSIGN && n->op == "=") {
            std::string to = place_js(a);
            char k = evident(a);
            std::string from;
            char h = n->b->k == N_STR ? 's' : evident(n->b);
            if (!k && !h && !(n->b->k == N_CALL && n->b->mode == M_SERVER)) from = kind_js(a);
            else if (!k && numeric(h)) from = kind_js(a);
            return "(" + to + "=" + to_js(n->b, k, from) + ")";
        }
        std::function<bool(Nd *)> changes = [&](Nd *x) -> bool { return x && (x->k == N_ASSIGN || x->k == N_PRE || x->k == N_POST || changes(x->a) || changes(x->b)); };
        if (changes(a)) throw Cant{a->s, "BROWSER", "Do this in two steps: the browser would change it twice"};
        std::string to = place_js(a), now = js(a);
        char k = evident(a);
        if (n->k == N_ASSIGN) {
            std::string op = n->op.substr(0, n->op.size() - 1);
            char kb = n->b->k == N_STR ? 's' : evident(n->b);
            if (op == "+" && (k == 's' || (!k && (kb == 's' || kb == 'c')))) return "(" + to + "=" + now + "+" + (numeric(kb) ? "$c.to(\"c\"," : "$c.sa(") + js(n->b) + "))";
            if (numeric(k) && kb && numeric(kb)) {
                std::string v = op_js(op, a, n->b, nullptr);
                return "(" + to + "=" + (integral(k) && kb == 'd' ? "Math.trunc(" + v + ")" : v) + ")";
            }
            std::string kk = kind_js(a);
            std::string v = op == "/" ? "$c.dv($c.big(" + kk + "," + kind_js(n->b) + ")," + now + "," + js(n->b) + ")" : op == "+" ? "$c.add(" + kk + "," + now + "," + js(n->b) + ")" : op == "-" ? "$c.sub(" + kk + "," + now + "," + js(n->b) + ")" : op_js(op, a, n->b, nullptr);
            return "(" + to + "=$c.to(" + kk + "," + v + "))";
        }
        std::string d1 = n->op == "++" ? "1" : "-1";
        if (numeric(k)) { std::string o = "(" + to + "=" + now + (n->op == "++" ? "+1" : "-1") + ")"; return n->k == N_POST && value ? "(" + o + (n->op == "++" ? "-1" : "+1") + ")" : o; }
        std::string o = "(" + to + "=$c.inc(" + now + "," + d1 + "))";
        return n->k == N_POST && value ? "$c.inc(" + o + "," + (n->op == "++" ? "-1" : "1") + ")" : o;
    }

    /* a call that changes what it is called on, as a statement: text is put back as a new one */
    std::string change_stmt(Nd *n) {
        Nd *o = n->a->a;
        const std::string &f = n->a->str;
        std::string args;
        bool listed = (f == "push_back" || f == "push" || f == "push_front") && n->v[0]->k == N_LIST && n->v[0]->type.empty();
        if (listed) throw Cant{n->v[0]->s, "BROWSER", "Write the type before the {, so that the browser knows what it makes"};
        args = js_args(n, true);
        if (f == "resize" && n->v.size() == 1) args += ",$c.NONE";
        bool state_like = o->k == N_ID || o->k == N_MEMBER || o->k == N_INDEX;
        if (f == "remove") args += "," + kind_js(o);
        if (state_like) return place_js(o) + "=$c.mu(\"" + f + "\"," + js(o) + (args.empty() ? "" : "," + args) + ")";
        return "$c.mu(\"" + f + "\"," + place_js(o, true) + (args.empty() ? "" : "," + args) + ")";
    }

    std::string block_js(Nd *n) { return !n ? "{}" : n->k == S_BLOCK ? js(n) : "{" + js(n) + "}"; }

    std::string decl_js(Nd *n, bool with_end = true) {
        std::string o = "let ";
        bool any = false;
        std::string before;
        for (Nd *x : n->v) {
            Var *v = static_cast<Var *>(x->var);
            if (v->byref && x->a && x->a->k != N_LAMBDA) { /* auto& row = rows[i]; */
                Nd *a = x->a;
                if (a->k == N_ID) { v->alias = place_js(a); continue; }
                if (a->k == N_INDEX || (a->k == N_CALL && a->mode == M_METHOD && a->a->str == "at")) {
                    Nd *lo = a->k == N_INDEX ? a->a : a->a->a, *ix = a->k == N_INDEX ? a->b : a->v[0];
                    before += "const " + v->js + "$o=" + place_js(lo, true) + "," + v->js + "$i=" + js(ix) + ";";
                    v->alias = v->js + "$o[" + v->js + "$i]";
                    if (a->k == N_INDEX) before += "$c.lv(" + v->js + "$o," + v->js + "$i," + kind_js(a) + ");";
                    continue;
                }
                if (a->k == N_MEMBER) { before += "const " + v->js + "$o=" + (a->arrow ? "$c.deref(" + place_js(a->a, true) + ")" : place_js(a->a, true)) + ";"; v->alias = v->js + "$o." + a->str; continue; }
                if (a->k == N_DEREF || (a->k == N_CALL && a->mode == M_METHOD && (a->a->str == "front" || a->a->str == "back"))) { std::string p = place_js(a); before += "const " + v->js + "$o=" + p.substr(0, p.size() - 2) + ";"; v->alias = p.size() > 2 && p.compare(p.size() - 2, 2, ".v") == 0 ? v->js + "$o.v" : p; continue; }
                throw Cant{a->s, "BROWSER", "The browser can't make a reference to this"};
            }
            o += (any ? "," : "") + v->js;
            any = true;
            char k = type_kind(n->type);
            if (x->a && x->a->k == N_LAMBDA) { o += "=" + js(x->a); continue; }
            if (!x->a) {
                std::string z = zero_js(n->type);
                o += "=" + (z.empty() ? "$c.copy($p." + default_key(n->type) + ")" : z);
            } else if (x->a->k == N_LIST && x->a->type.empty()) o += "=" + list_js(x->a, n->type);
            else if (n->konst && n->ref) o += "=" + (x->a->fl & F_MARK ? js_show(x->a) : js(x->a));
            else if (x->a->fl & F_MARK) o += "=" + js_show(x->a);
            else o += "=" + to_js(x->a, k, "");
        }
        return before + (any ? o + (with_end ? ";" : "") : "");
    }

    /* Marks for the source map, see lyn_sourcemap.h. A statement of a handler starts a line of its own in the code for
     * debugging: on a line that also runs when the page loads, a breakpoint would stop there. */
    static std::string mark(size_t pos) { return "\x01" + std::to_string(pos) + "\x02"; }
    static constexpr const char *MARK_END = "\x01\x02";

    std::string body_js(Nd *n) { std::string o = "{"; for (Nd *x : n->v) o += js(x); return o + (in_handler ? MARK_END : "") + "}"; }

    std::string js(Nd *n) {
        if (!n) return "";
        bool one = n->k == S_DECL || n->k == S_BIND || n->k == S_EXPR || n->k == S_IF || n->k == S_FOR || n->k == S_RANGE || n->k == S_WHILE || n->k == S_DO || n->k == S_RETURN
            || n->k == S_BREAK || n->k == S_CONTINUE || n->k == S_THROW || n->k == S_SWITCH || n->k == S_TRY;
        return one && in_handler ? mark(n->s) + js_of(n) : js_of(n);
    }
    std::string js_of(Nd *n) {
        if (sent(n)) return "$p." + key_of(n);
        switch (n->k) {
            case N_NUM: return number_js(n->num);
            case N_STR: case N_CHR: case N_TEXT: return jq(n->str);
            case N_TRUE: return "true";
            case N_FALSE: return "false";
            case N_NULL: return "null";
            case N_ID: {
                Var *v = static_cast<Var *>(n->var);
                if (!v && n->str[0] == '$') return n->str == "$greater" ? "(($a,$b)=>$c.cmp($a,$b)>0)" : "(($a,$b)=>$c.cmp($a,$b)<0)";
                if (!v) { if (npos(n)) return "$c.npos"; throw Cant{n->s, "NAME", n->str + " can't be used in the browser"}; }
                if (v->kind == V_FN) { if (fn_derived(v) && !in_handler && !in_fn) uses_d = true; return "((...$a)=>" + fn_call(v, "...$a") + ")"; }
                if (v->kind == V_CHILDREN || (v->node && v->kind == V_SERVER)) throw Cant{n->s, "BROWSER", "{" + v->name + "} is drawn on the server, and this part is drawn in the browser, because it follows the state. Put {" + v->name + "} outside of it"};
                if (v->kind == V_DERIVED && in_fn) { if (v->bad) throw Cant{v->bad_at, "STATE", v->name + " " + v->bad_why}; return "$d." + v->js; }
                return place_js(n);
            }
            case N_LIST: return n->type.empty() ? (n->v.empty() ? "$c.NONE" : throw Cant{n->s, "BROWSER", "Write the type before the {, so that the browser knows what it makes"}) : list_js(n, n->type);
            case N_MEMBER: return (n->arrow ? "$c.deref(" + js(n->a) + ")" : js(n->a)) + "." + n->str;
            case N_INDEX: return "$c.at(" + js(n->a) + "," + js(n->b) + "," + kind_js(n) + ")";
            case N_DEREF: return "$c.deref(" + js(n->a) + ")";
            case N_NOT: return "!" + js_cond(n->a);
            case N_NEG: return "(-" + (evident(n->a) == 'c' ? "$c.code(" + js(n->a) + ")" : js(n->a)) + ")";
            case N_POS: return "(+" + js(n->a) + ")";
            case N_BITNOT: return "(~" + js(n->a) + ")";
            case N_PRE: case N_POST: return change_js(n, true);
            case N_ASSIGN: return change_js(n, true);
            case N_BIN: return op_js(n->op, n->a, n->b, n);
            case N_AND: return "(" + js_cond(n->a) + "&&" + js_cond(n->b) + ")";
            case N_OR: return "(" + js_cond(n->a) + "||" + js_cond(n->b) + ")";
            case N_COND: return "(" + js_cond(n->a) + "?" + js(n->b) + ":" + js(n->c) + ")";
            case N_CAST: {
                char k = type_kind(n->type);
                if (type_base(n->type) == "void") return js(n->a);
                if (!k) { if (zero_js(n->type).empty()) throw Cant{n->s, "BROWSER", "The browser doesn't know " + n->type}; return own(n->a); }
                return to_js(n->a, k, "");
            }
            case N_LAMBDA: return lambda_js(n);
            case N_CALL: return js_call(n);
            case N_JSX: case N_FRAG: return js_vnode(n);
            case N_HOLE: return js_show(n->a);
            case N_OPAQUE: throw Cant{n->why_at ? n->why_at : n->s, "BROWSER", n->why.empty() ? "This can't be repeated in the browser" : n->why};
            case S_BLOCK: { std::string o = "{"; for (Nd *x : n->v) o += js(x); return o + "}"; }
            case S_DECL: return decl_js(n);
            case S_BIND: {
                std::string o = "let [";
                for (size_t i = 0; i < n->v.size(); i++) o += (i ? "," : "") + static_cast<Var *>(n->v[i]->var)->js;
                if (n->ref && !n->konst) for (Nd *x : n->v) if (static_cast<Var *>(x->var)->multi) throw Cant{x->s, "BROWSER", x->str + " is a reference here: change the member itself"};
                return o + "]=$c.parts(" + js(n->a) + ");";
            }
            case S_IF: {
                std::string o;
                if (n->d) o += "{" + js(n->d);
                o += "if(" + js_cond(n->a) + ")" + block_js(n->b);
                if (n->c) o += "else" + block_js(n->c);
                return o + (n->d ? "}" : "");
            }
            case S_FOR: {
                std::string o = "for(";
                o += !n->a ? ";" : n->a->k == S_DECL ? decl_js(n->a) : js(n->a) + (n->a->k < S_BLOCK ? ";" : "");
                if (n->b) o += js_cond(n->b);
                o += ";";
                for (size_t i = 0; i < n->v.size(); i++) o += (i ? "," : "") + step_js(n->v[i]);
                return o + ")" + block_js(n->d);
            }
            case S_RANGE: return range_js(n);
            case S_WHILE: return "while(" + js_cond(n->a) + ")" + block_js(n->b);
            case S_DO: return "do" + block_js(n->b) + "while(" + js_cond(n->a) + ");";
            case S_RETURN: return n->a ? "return " + (n->a->fl & F_MARK ? js_show(n->a) : own(n->a)) + ";" : "return;";
            case S_BREAK: return "break;";
            case S_CONTINUE: return "continue;";
            case S_EMPTY: return ";";
            case S_EXPR: return step_js(n->a) + ";";
            case S_SWITCH: { std::string o = "switch(" + js(n->a) + "){"; for (Nd *x : n->v) o += js(x); if (n->b) o += js(n->b); return o + "}"; }
            case S_CASE: { std::string o = n->a ? "case " + js(n->a) + ":" : "default:"; for (Nd *x : n->v) o += js(x); return o; }
            case S_THROW: {
                if (!n->a) return "throw " + (rethrow.empty() ? "$c.err(\"\",\"\")" : rethrow) + ";";
                std::vector<Nd *> *a = (n->a->k == N_CALL || n->a->k == N_LIST) ? &n->a->v : nullptr;
                if (!a) return "throw $c.err(\"\"," + js(n->a) + ");";
                std::string o = "throw $c.err(" + jq(plain_name(n->a->k == N_LIST ? n->a->type : n->a->a ? n->a->a->str : n->a->str));
                for (size_t i = 0; i < a->size(); i++) o += "," + js((*a)[i]);
                return o + ");";
            }
            case S_TRY: {
                std::string o = "try" + block_js(n->a) + "catch($x" + std::to_string(level) + "){", x = "$x" + std::to_string(level), was = rethrow;
                rethrow = x;
                bool all = false;
                for (size_t i = 0; i < n->v.size() && !all; i++) {
                    Nd *c2 = n->v[i];
                    std::string b = type_base(c2->type);
                    all = c2->type.empty() || c2->type == "..." || b == "exception" || b == "runtime_error";
                    if (i) o += "else ";
                    if (!all) o += b == "RpcError" ? "if($c.isRpc(" + x + "))" : "if($c.isErr(" + x + "," + jq(b) + "))";
                    o += "{" + (c2->var ? "let " + static_cast<Var *>(c2->var)->js + "=" + x + ";" : "") + js(c2->b) + "}";
                }
                if (!all) o += "else throw " + x + ";";
                rethrow = was;
                return o + "}";
            }
            default: throw Cant{n->s, "BROWSER", "This can't run in the browser"};
        }
    }

    std::string step_js(Nd *n) { /* a value that nobody uses */
        if (n->k == N_PRE || n->k == N_POST || n->k == N_ASSIGN) return change_js(n, false);
        if (n->k == N_CALL && n->mode == M_METHOD && n->op == "change") return change_stmt(n);
        if (n->k == N_CALL && n->mode == M_STD && (n->str == "erase_if" || n->str == "erase")) return js(n);
        return js(n);
    }

    std::string range_js(Nd *n) {
        std::string l = newjs(), o;
        bool bindv = n->a->k == S_BIND, ref = n->a->ref && !n->a->konst;
        std::vector<Var *> vs;
        for (Nd *x : n->a->v) vs.push_back(static_cast<Var *>(x->var));
        if (ref && !bindv && vs.size() == 1) {
            if (evident(n->b) == 's') throw Cant{n->b->s, "BROWSER", "The browser can't change the characters of a text one by one: make a new text, or use lyn::upper, lyn::lower, lyn::replace"};
            o = "{const " + l + "=" + place_js(n->b, true) + ";for(const " + l + "i of $c.idx(" + l + "," + kind_js(n->b) + ")){";
            vs[0]->alias = "$c.spot(" + l + "," + l + "i," + kind_js(n->b) + ").v";
            /* what it holds, when nothing gives the item itself a new value */
            bool whole = false;
            std::function<void(Nd *)> look = [&](Nd *x) {
                if (!x) return;
                if ((x->k == N_ASSIGN || x->k == N_PRE || x->k == N_POST) && x->a->k == N_ID && x->a->var == vs[0]) whole = true;
                if (x->k == N_CALL && x->op == "change" && x->a->a->k == N_ID && x->a->a->var == vs[0]) whole = true;
                if (x->k == N_CALL && x->mode == M_STD && has_word(CHANGING_FUNCS, x->str)) for (Nd *y : x->v) if (y->k == N_ID && y->var == vs[0]) whole = true;
                look(x->a); look(x->b); look(x->c); look(x->d);
                for (Nd *y : x->v) look(y);
            };
            look(n->c);
            if (!whole) { o += "const " + vs[0]->js + "=" + vs[0]->alias + ";"; vs[0]->alias.clear(); }
            return o + js_inner(n->c) + "}}";
        }
        if (ref && bindv && vs.size() == 2) {
            o = "{const " + l + "=" + place_js(n->b, true) + ";for(const " + l + "i of $c.idx(" + l + "," + kind_js(n->b) + ")){const " + l + "e=$c.spot(" + l + "," + l + "i," + kind_js(n->b) + ").v;";
            vs[0]->alias = l + "e.first"; vs[1]->alias = l + "e.second";
            return o + js_inner(n->c) + "}}";
        }
        o = "for(const ";
        if (bindv) { o += "["; for (size_t i = 0; i < vs.size(); i++) o += (i ? "," : "") + vs[i]->js; o += "]"; } else o += (n->a->konst ? "" : "") + vs[0]->js + (n->a->ref ? "" : "$");
        o += " of $c.each(" + js(n->b) + "," + kind_js(n->b) + (bindv ? ",1" : "") + ")){";
        if (!bindv && !n->a->ref) o += "let " + vs[0]->js + "=$c.copy(" + vs[0]->js + "$);";
        return o + js_inner(n->c) + "}";
    }
    int jsn = 0;
    std::string newjs() { return "$l" + std::to_string(++jsn); }
    std::string js_inner(Nd *n) { if (!n) return ""; if (n->k != S_BLOCK) return js(n); std::string o; for (Nd *x : n->v) o += js(x); return o; }

    std::string js_cond(Nd *n) {
        if (sent(n)) return "$p." + cond_key(n);
        if (n->k == N_AND || n->k == N_OR) return "(" + js_cond(n->a) + (n->k == N_AND ? "&&" : "||") + js_cond(n->b) + ")";
        if (n->k == N_NOT) return "!" + js_cond(n->a);
        if (n->k == N_COND) return "(" + js_cond(n->a) + "?" + js_cond(n->b) + ":" + js_cond(n->c) + ")";
        char k = evident(n);
        if (k == 'b') return js(n);
        if (numeric(k)) return "(" + js(n) + "!==0)";
        return "$c.yes(" + js(n) + "," + kind_js(n) + ")";
    }

    static constexpr const char *D_VAR = "var $d=D($s,$p);";

    /* function($s,$p){return ...} of one place; how: x text, a attribute, v markup */
    std::string place_fn(Nd *n, char how) {
        std::string in = how == 'a' ? "$c.a(" + js(n) + ")" : js_show(n);
        bool dd = in.find("$d.") != std::string::npos || in.find("$p,$d") != std::string::npos;
        return std::string("function($s,$p){") + (dd ? D_VAR : "") + "return " + in + "}";
    }
