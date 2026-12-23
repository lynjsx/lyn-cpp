    /* ================= Drawing ================= */

    size_t raw_at = 0;
    std::string *raw_in = nullptr;
    void raw(const std::string &s) { /* HTML as it is; pieces that follow each other become one */
        if (s.empty()) return;
        std::string q = cq(s);
        if (raw_in == c && raw_at == c->size() && raw_at) { c->resize(c->size() - 3); *c += q.substr(1) + ");"; }
        else *c += "__o.raw(" + q + ");";
        raw_in = c; raw_at = c->size();
    }
    void text(const std::string &s) { raw(html(s)); }

    Decl *comp_of(Nd *n) {
        if (!n->var) {
            Decl *de = find_decl(m, n->str, ns, n->s, D_COMP, !m.pr->alone);
            if (!de) { if (!m.pr->alone) failed = true; return nullptr; }
            n->var = de;
            check_props(n, de);
        }
        return static_cast<Decl *>(n->var);
    }

    void draw_component(Nd *n, bool places) {
        Decl *de = comp_of(n);
        if (failed) return;
        if (de && de->reactive && places)
            for (Nd *x : n->v) if (x->fl & (F_STATE | F_EVENT))
                throw Cant{x->s, "BROWSER", "What stands between <" + n->str + "> and </" + n->str + "> can't have state or handlers of its own here, because " + n->str + " has state too. Make a component of it"};
        out("lyn::rt::comp(__o," + cq(de ? de->qname : n->str) + ",[&](lyn::Props& __p){(void)__p;");
        for (Nd *a : n->attr) {
            if (a->str == "key") continue;
            if (is_event_attr(a)) throw Cant{a->s, "EVENT", a->str + ": a component can't be given a function. Put the handler inside <" + n->str + ">"};
            if (a->a && a->a->fl & F_STATE)
                throw Cant{a->s, "BROWSER", "<" + n->str + "> is drawn once, on the server: " + a->str + " follows the state here, and <" + n->str + "> would keep the first value. Share it with lyn::context(\"...\"), or put the markup here"};
            out("__p.give(" + cq(a->str) + "," + (a->a ? value_of(a->a, nullptr) : "true") + ");");
        }
        out("},");
        if (n->v.empty()) { out("nullptr);"); return; }
        out("[&](lyn::rt::Out& __o){");
        for (Nd *x : n->v) draw(x, places);
        out("});");
    }

    void draw_element(Nd *n, bool places) {
        int at = 0;
        Nd *value = nullptr, *inner = nullptr;
        bool select = n->str == "select", area = n->str == "textarea";
        raw("<" + n->str);
        if (n->mode == M_ROOT) out("__o.root();");
        for (Nd *a : n->attr) if (places && (is_event_attr(a) || (a->a && a->a->fl & F_STATE))) at = -1;
        if (at) { at = ++el; raw(" data-pe-e=\"" + std::to_string(at) + "\""); out("__rt.mark();"); }
        for (Nd *a : n->attr) {
            if (a->str == "key") { if (a->a && a->a->k != N_STR) out("(void)(" + value_of(a->a, nullptr) + ");"); continue; }
            if (is_event_attr(a)) {
                if (plain) throw Cant{a->s, "EVENT", "Handlers work in components only: functions with a name in capitals that give lyn::Node"};
                if (a->a) out("lyn::rt::handler(" + value_of(a->a, nullptr) + ");");
                if (!places) { if (!in_live) throw Cant{a->s, "EVENT", "A handler can't stand here, because this part is made on the server only. Put the markup into the return of the component"}; continue; }
                out("{");
                cap_handler(a->a, "0");
                out("}");
                reg->events += (reg->events.empty() ? "" : ",\n") + std::string("{el:") + std::to_string(at) + ",event:\"" + event_name(a->str) + "\",fn:" + js_event(a->a) + "}";
                continue;
            }
            if (places && a->a && a->a->fl & F_STATE) {
                out("{");
                cap(a->a, "*", "0");
                out("}");
                reg->attrs += (reg->attrs.empty() ? "" : ",\n") + std::string("{el:") + std::to_string(at) + ",attr:" + jq(a->str) + ",fn:" + place_fn(a->a, 'a') + "}";
            }
            if (a->str == "html" && a->a) { inner = a->a; raw(" data-pe-html=\"\""); continue; }
            if ((select || area) && a->str == "value" && a->a) { value = a->a; continue; }
            bool yes = lyn_html_is_bool_attr(a->str.c_str());
            if (!a->a) { raw(" " + a->str + (yes ? "" : "=\"\"")); continue; }
            if (a->a->k == N_STR && !yes) { raw(" " + a->str + "=\"" + html(a->a->str) + "\""); continue; }
            out("__o.attr(" + cq(a->str) + "," + value_of(a->a, nullptr) + ");");
        }
        if (lyn_is_void_element(n->str.c_str())) { raw(" />"); return; }
        raw(">");
        if (inner) out("__o.html(" + value_of(inner, nullptr) + ");");
        else if (area && value) out("__o.textarea(" + value_of(value, nullptr) + ");");
        else if (n->str == "script" || n->str == "style") {
            for (Nd *x0 : n->v) { Nd *x = x0->k == N_HOLE ? x0->a : x0; if (x->str.find("</") != std::string::npos) throw Cant{x->s, "SYNTAX", "</ can't stand in <" + n->str + ">"}; raw(x->str); }
        } else {
            std::string from;
            if (select && value) { from = newtmp(); out("{size_t " + from + "=__o.at();"); }
            const Nd *first = n->v.empty() ? nullptr : n->v[0]->k == N_HOLE ? n->v[0]->a : n->v[0];
            if (area && first && first->str.compare(0, 1, "\n") == 0) raw("\n"); /* the parser drops one */
            for (Nd *x : n->v) draw(x, places);
            if (!from.empty()) out("__o.select(" + from + "," + value_of(value, nullptr) + ");}");
        }
        raw("</" + n->str + ">");
    }

    /* Something between tags. places: the browser keeps single places of it up to date; otherwise it is part of a
     * piece that the browser draws as a whole, or it never changes. */
    void draw(Nd *n, bool places) {
        if (!n || failed) return;
        if (n->k == N_HOLE) n = n->a;
        if (n->k == N_TEXT || n->k == N_STR) { text(n->str); return; }
        if (n->k == N_FRAG) { for (Nd *x : n->v) draw(x, places); return; }
        if (n->k == N_JSX) { if (is_comp_tag(n->str)) draw_component(n, places); else draw_element(n, places); return; }
        if (n->k == N_COND && n->mode == M_PERM) { out("if(" + n->a->str + "){"); draw(n->b, places); out("}"); return; }
        bool live_ = places && n->fl & (F_STATE | F_EVENT);
        bool by_server = (n->k == N_COND || n->k == N_AND) && !(n->a->fl & F_STATE);
        if (live_ && !by_server) {
            int id = ++place;
            bool is_text = !(n->fl & (F_MARK | F_EVENT));
            out("{__rt.mark();");
            cap(n, "*", "0");
            out("}");
            raw("<!--pe:" + std::string(is_text ? "t" : "b") + ":" + std::to_string(id) + "-->");
            std::string &b = is_text ? reg->texts : reg->blocks;
            b += (b.empty() ? "" : ",\n") + std::string("\"") + std::to_string(id) + "\":" + place_fn(n, is_text ? 'x' : 'v');
            show(n);
            raw(is_text ? "<!--/pe:t-->" : "<!--/pe:b:" + std::to_string(id) + "-->");
            return;
        }
        if (live_) {
            out("if(lyn::rt::yes(" + value_of(n->a, nullptr) + ")){");
            draw(n->b, places);
            out("}");
            if (n->k == N_COND) { out("else{"); draw(n->c, places); out("}"); }
            return;
        }
        show(n);
    }
    bool in_live = false;
    void show(Nd *n) {
        bool was = in_live;
        in_live = in_live || n->fl & (F_STATE | F_EVENT | F_MARK);
        out("__o.show(" + value_of(n, nullptr) + ");");
        in_live = was;
    }

    /* C++ text as it was written, with markup turned into drawing and the types that the browser needs noted */
    /* items.map(...), where items may be a std::vector: lyn::rt::list(items).map(...). Finds where items begins and ends. */
    void find_lists(size_t s, size_t e, std::vector<Span> &to) {
        static const char *const OF_LISTS[] = {"map", "filter", "findIndex", "some", "every", "reduce", "sorted", "reversed", "slice", "join", "indexOf", "sum", nullptr};
        struct Open { size_t at, start; };
        std::vector<Open> open;
        const size_t NO = std::string::npos;
        size_t start = NO, i = s;          /* where the expression that ends here begins */
        bool member = false;               /* after . -> :: */
        while (i < e) {
            if (t[i] == '<' && starts_markup(t, i, e, s)) { size_t after = e; if (!parse_markup(src, i, e, &after)) return; i = after; start = NO; member = false; continue; }
            size_t j = skip(t, i, e);
            if (j != i) { bool note = t[i] == '/'; if (!note) { start = i; member = false; } i = j; continue; }
            char ch = t[i];
            if (isspace(static_cast<unsigned char>(ch))) { i++; continue; }
            if (word_char(ch)) {
                j = word_end(t, i, e);
                if (!member) start = word_is(t, i, e, "return") || word_is(t, i, e, "case") || word_is(t, i, e, "co_return") ? NO : i;
                member = false;
                i = j;
                continue;
            }
            if (ch == '(' || ch == '[' || ch == '{') { open.push_back({i, start == NO ? i : start}); start = NO; member = false; i++; continue; }
            if (ch == ')' || ch == ']' || ch == '}') { if (open.empty()) return; start = open.back().start; open.pop_back(); member = false; i++; continue; }
            bool arrow = ch == '-' && i + 1 < e && t[i + 1] == '>';
            if (ch == '.' || arrow) {
                size_t n = space(t, i + (arrow ? 2 : 1), e), ne = word_end(t, n, e), b = space(t, ne, e);
                if (!arrow && start != NO && b < e && t[b] == '(' && t[start] != '{' && t[start] != '[' && has_word(OF_LISTS, t.substr(n, ne - n))) to.push_back({start, i, -1});
                member = true;
                i += arrow ? 2 : 1;
                continue;
            }
            if (ch == ':' && i + 1 < e && t[i + 1] == ':') { if (start == NO) start = i; member = true; i += 2; continue; }
            start = NO; member = false;
            i++;
        }
    }

    /* the ) of the ( at i, or e */
    size_t match_in(size_t i, size_t e) {
        for (int deep = 0; i < e;) {
            if (t[i] == '<' && starts_markup(t, i, e, i)) { size_t after = e; if (!parse_markup(src, i, e, &after)) return e; i = after; continue; }
            size_t j = skip(t, i, e);
            if (j != i) { i = j; continue; }
            if (strchr("([{", t[i])) deep++;
            if (strchr(")]}", t[i]) && --deep == 0) return i;
            i++;
        }
        return e;
    }
    bool has_markup(size_t s, size_t e) {
        for (size_t i = s; i < e;) { if (t[i] == '<' && starts_markup(t, i, e, s)) return true; size_t j = skip(t, i, e); i = j != i ? j : i + 1; }
        return false;
    }
    std::string text_of(size_t s, size_t e) {
        std::string o;
        std::vector<Span> lists;
        find_lists(s, e, lists);
        std::vector<const Span *> in;
        for (const Span &x : spans) if (x.s >= s && x.e <= e) in.push_back(&x);
        for (const Span &x : lists) in.push_back(&x);
        size_t from = s, i = s, amp = std::string::npos;
        auto marks = [&](size_t at) {
            for (const Span *x : in) if (x->e == at) o += ')';
            std::vector<const Span *> open;
            for (const Span *x : in) if (x->s == at) open.push_back(x);
            std::sort(open.begin(), open.end(), [](const Span *a, const Span *b) { return a->e > b->e; });
            for (const Span *x : open) if (x->id < 0) o += "lyn::rt::list("; else o += "lyn::rt::t<__K_" + decl->sym + "," + std::to_string(x->id) + ">(";
        };
        std::vector<size_t> shut; /* where a group in brackets behind && ends that has markup in it */
        while (i < e) {
            if (!shut.empty() && i == shut.back()) { o += ";})"; shut.pop_back(); }
            marks(i);
            if (t[i] == '(' && amp != std::string::npos && space(t, amp, i) >= i) {
                size_t z = match_in(i, e);
                if (z < e && has_markup(i + 1, z)) { o += "lyn::rt::lazy([&]{return "; shut.push_back(z + 1); }
            }
            if (t[i] == '<' && starts_markup(t, i, e, from)) {
                size_t after = e;
                Nd *n = parse_markup(src, i, e, &after);
                if (!n) { failed = true; return ""; }
                std::string b, *was = c;
                c = &b;
                try { draw(n, false); } catch (...) { c = was; throw; }
                c = was;
                bool lazy = amp != std::string::npos && space(t, amp, i) >= i;
                o += (lazy ? "lyn::rt::lazy([&]{return " : "") + std::string("lyn::rt::el([&](lyn::rt::Out& __o){") + b + "})" + (lazy ? ";})" : "") + line(after);
                for (size_t k = after; k-- > 0 && t[k] != '\n';) o += ' ';
                i = after;
                continue;
            }
            size_t j = skip(t, i, e);
            if (j != i) { o.append(t, i, j - i); i = j; continue; }
            if (word_char(t[i])) { j = word_end(t, i, e); o.append(t, i, j - i); i = j; continue; }
            if (t[i] == '&' && i + 1 < e && t[i + 1] == '&') amp = i + 2;
            o += t[i++];
        }
        if (!shut.empty()) o += ";})";
        for (const Span *x : in) if (x->e == e) o += ')';
        return o;
    }
