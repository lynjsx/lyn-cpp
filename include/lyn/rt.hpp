#pragma once
/* What the C++ made from a .lyncpp file calls while it draws. Apps use lyn.hpp, which comes with this. */

#include "lyn/lyn.hpp"
#include "lyn_rt.h"

#include <cstring>
#include <format>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <ranges>
#include <sstream>
#include <tuple>

namespace lyn::rt {

/* ---- values between C++ and the core ---- */
LynVal *to_c(const Json &j);                /* belongs to the request */
LynVal *to_c_own(const Json &j);            /* belongs to the caller */
Json    from_c(const LynVal *v);

template <class T> inline constexpr bool sends = std::is_same_v<T, Json> || detail::text<T> || std::is_pointer_v<T> || std::is_same_v<T, Node> || std::is_same_v<T, std::vector<bool>> || std::is_constructible_v<Json, const T &>;
template <class T> Json json_of(const T &x) {
    if constexpr (std::is_same_v<T, Json>) return x;
    else if constexpr (std::is_convertible_v<const T &, const char *>) return Json(static_cast<const char *>(x));   /* nullptr is null */
    else if constexpr (detail::text<T>) return Json(std::string(std::string_view(x)));
    else if constexpr (std::is_pointer_v<T>) { if (!x) return Json(); return json_of(*x); }
    else if constexpr (std::is_same_v<T, Node>) return Json();
    else if constexpr (std::is_same_v<T, std::vector<bool>>) { Json o = Json::array(); for (bool b : x) o.push(b); return o; }
    else if constexpr (std::is_constructible_v<Json, const T &>) return Json(x);
    else static_assert(detail::never<T>, "lyn: browser code needs this value, and its type can't go there. Below a struct, write LYN_JSON(Name, member, member)");
}
/* auto: so that it is looked at where the app uses it, and the message has that line */
template <class T> auto val(const T &x) {
    if constexpr (sends<T>) return to_c(json_of(x));
    else { static_assert(detail::never<T>, "lyn: browser code needs this value, and its type can't go there. Below a struct, write LYN_JSON(Name, member, member)"); return static_cast<LynVal *>(nullptr); }
}

/* Is it yes? Text and lists are no conditions in C++, and not here */
template <class T> bool yes(const T &x) {
    static_assert(requires { static_cast<bool>(x); }, "lyn: this is no condition. For text and lists write !x.empty()");
    if constexpr (std::is_same_v<T, std::nullptr_t>) return false; else return static_cast<bool>(x);
}

/* ---- the types that browser code asks for ---- */
template <class T> consteval char kind_of() {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::is_same_v<U, bool>) return 'b';
    else if constexpr (std::is_same_v<U, char>) return 'c';
    else if constexpr (std::is_enum_v<U>) return 'i';
    else if constexpr (std::is_floating_point_v<U>) return 'd';
    else if constexpr (std::is_integral_v<U>) return std::is_signed_v<U> ? (sizeof(U) > 4 ? 'l' : 'i') : sizeof(U) > 4 ? 'U' : sizeof(U) == 4 ? 'u' : 'i';
    else if constexpr (std::is_same_v<U, Json>) return 'j';
    else if constexpr (std::is_same_v<U, Node>) return 'n';
    else if constexpr (detail::text<U>) return 's';
    else if constexpr (detail::is_optional<U>::value || std::is_pointer_v<U>) return 'o';
    else if constexpr (detail::is_map<U>::value) return detail::text<typename U::key_type> ? 'm' : 'M';
    else if constexpr (detail::is_set<U>::value) return 'e';
    else if constexpr (detail::is_list<U>::value) return 'a';
    else if constexpr (detail::is_pair<U>::value) return 'p';
    else if constexpr (std::input_iterator<U>) return 't';
    else if constexpr (std::ranges::range<U>) return 'a';
    else return 'v';
}
template <char *K, int N, char C> struct Note { static inline const bool on = (K[N] = C, true); };
template <char *K, int N, class T> decltype(auto) t(T &&x) {
    (void)Note<K, N, kind_of<T>()>::on;
    if constexpr (std::is_lvalue_reference_v<T> || std::is_array_v<std::remove_reference_t<T>>) return static_cast<T &&>(x); else return T(std::move(x));
}

/* ---- one component while it is drawn ---- */
class Rt {
public:
    Rt(LynReqCtx *rc, const char *name) { lyn_rt_begin(&r, rc, name); }
    ~Rt() { lyn_rt_drop(&r); free(html); }
    Rt(const Rt &) = delete;
    Rt &operator=(const Rt &) = delete;

    int  bag() { return lyn_rt_bag(&r); }
    void dep(int to, int from) { lyn_rt_dep(&r, to, from); }
    template <class F> void cap(int bag, const char *key, F &&f, const char *path) { lyn_rt_cap(&r, bag, key, f(), path); }
    void cap_state(int bag, const char *name, const char *path) { lyn_rt_cap_state(&r, bag, name, path); }
    template <class F> bool cond(int bag, const char *key, F &&f) { bool b = f(); lyn_rt_cap(&r, bag, key, lyn_v_bool(b), "*"); return b; }
    void told(const char *key, bool b) { lyn_rt_cap(&r, 0, key, lyn_v_bool(b), "*"); }
    void mark() { lyn_rt_mark(&r); }
    void open() { lyn_rt_open(&r); }
    void finish(const char *reg, const char *contexts) { html = lyn_rt_finish(&r, reg, contexts); }
    void finish_root(const char *reg, const char *contexts) { html = lyn_rt_finish_root(&r, reg, contexts); }
    void nothing() { html = lyn_strdup(""); }
    char *take() { char *h = html; html = nullptr; return h; }

    LynRt r;
private:
    char *html = nullptr;
};

template <class T> using kept = std::conditional_t<std::is_convertible_v<T, const char *> && !std::is_same_v<std::decay_t<T>, std::nullptr_t>, std::string, std::conditional_t<std::is_same_v<std::decay_t<T>, std::nullptr_t>, Json, std::decay_t<T>>>;
/* Text that isn't there starts as "": std::string(nullptr) would end the server */
template <class X, class U> X first_of(U &&u) {
    if constexpr (std::is_same_v<X, std::string> && std::is_convertible_v<U, const char *>) { const char *t = u; return t ? t : ""; }
    else return X(std::forward<U>(u));
}
template <class T = void, class U> auto state(Rt &rt, const char *name, U &&first) {
    using X = std::conditional_t<std::is_void_v<T>, kept<U>, T>;
    X x = first_of<X>(std::forward<U>(first));
    lyn_rt_state(&rt.r, name, val(x));
    return x;
}
template <class T> T state(Rt &rt, const char *name) { return state<T>(rt, name, T{}); }
template <class T = void, class U> auto context(Rt &rt, const char *name, const char *key, U &&first) {
    using X = std::conditional_t<std::is_void_v<T>, kept<U>, T>;
    return fromJson<X>(from_c(lyn_rt_context(&rt.r, name, key, val(first_of<X>(std::forward<U>(first))))));
}
inline Json context(Rt &rt, const char *name, const char *key) { return context<Json>(rt, name, key, Json()); }
template <class T = void, class U> auto live(Rt &rt, const char *name, const std::string &channel, U &&first, const char *wire = nullptr, const Json &args = Json()) {
    using X = std::conditional_t<std::is_void_v<T>, kept<U>, T>;
    X x = first_of<X>(std::forward<U>(first));
    lyn_rt_live(&rt.r, name, channel.c_str(), val(x), wire, args.isNull() ? nullptr : to_c(args));
    return x;
}

/* One value that <Card title="..."> gives to Card(const std::string& title) */
template <class C, class T = std::remove_cv_t<C>> T prop(const Props &p, const char *name) {
    try { return fromJson<T>(p.get(name)); } catch (const std::invalid_argument &e) { throw std::invalid_argument(std::string(name) + "=: " + e.what()); }
}
template <class C, class D, class T = std::remove_cv_t<C>> T prop(const Props &p, const char *name, D &&def) { if (!p.has(name)) return T(std::forward<D>(def)); return prop<T>(p, name); }

/* ---- HTML ---- */
class Out {
public:
    explicit Out(Rt &rt) : b(&rt.r.b), rt_(&rt), rc_(rt.r.rc) {}
    Out(LynBuf *buf, LynReqCtx *rc) : b(buf), rt_(nullptr), rc_(rc) {}

    void raw(std::string_view s) { lynbuf_append(b, s.data(), s.size()); }
    void text(std::string_view s) { lyn_html_escape_into(s.data(), s.size(), b); }
    void number(double d);
    template <class T> void show(const T &x) {
        if constexpr (std::is_same_v<T, Node>) raw(x.html());
        else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::nullptr_t>) { }
        else if constexpr (std::is_same_v<T, char>) text(std::string_view(&x, 1));
        else if constexpr (std::is_convertible_v<const T &, const char *>) { if (const char *t = x) text(std::string_view(t)); }
        else if constexpr (detail::text<T>) text(std::string_view(x));
        else if constexpr (std::is_enum_v<T>) raw(std::to_string(static_cast<int64_t>(x)));
        else if constexpr (std::is_integral_v<T>) raw(std::to_string(x));
        else if constexpr (std::is_floating_point_v<T>) number(static_cast<double>(x));
        else if constexpr (std::is_same_v<T, Json>) lyn_draw_text(b, to_c(x));
        else if constexpr (detail::is_optional<T>::value) { if (x) show(*x); }
        else if constexpr (std::ranges::range<T> && !detail::is_map<T>::value) { for (const auto &i : x) show(i); }
        else static_assert(detail::never<T>, "lyn: markup can't show this value. It can show text, numbers, lyn::Json, lyn::Node, and lists of those");
    }
    template <class T> void attr(const char *name, const T &x) {
        if constexpr (std::is_same_v<T, Node>) static_assert(detail::never<T>, "lyn: markup can't be the value of an attribute");
        else lyn_draw_attr(b, name, val(x));
    }
    template <class T> void html(const T &x) { if constexpr (std::is_same_v<T, Node>) raw(x.html()); else lynbuf_puts(b, lyn_js_html(val(x))); }
    template <class T> void textarea(const T &x) { lyn_draw_textarea(b, val(x)); }
    size_t at() const { return b->len; }
    template <class T> void select(size_t from, const T &x) { lyn_draw_select(b, from, val(x)); }
    void root() { if (rt_) lyn_rt_root(&rt_->r, b); }
    LynReqCtx *rc() const { return rc_; }

    LynBuf *b;
private:
    Rt        *rt_;
    LynReqCtx *rc_;
};

struct Buf { LynBuf b; Buf() { lynbuf_init(&b); lynbuf_puts(&b, ""); } ~Buf() { lynbuf_free(&b); } Buf(const Buf &) = delete; Buf &operator=(const Buf &) = delete; };
template <class F> Node el(F &&f) { Buf b; Out o(&b.b, lyn_cur_rc()); f(o); return Node::raw(std::string(b.b.data, b.b.len)); }

/* condition && <p/>: the markup is drawn only when the condition is yes */
template <class F> struct Lazy { F f; };
template <class F> Lazy<F> lazy(F f) { return {std::move(f)}; }
template <class T, class F> auto operator&&(const T &c, const Lazy<F> &l) {
    if constexpr (std::is_same_v<decltype(l.f()), bool>) return yes(c) && l.f(); else return yes(c) ? Node(l.f()) : Node();
}

/* items.map(...) for the lists of the standard library. lyn::Json and types of the app have their own. */
template <class L> struct List {
    L l;
    using X = std::decay_t<decltype(*std::begin(l))>;
    template <class F> auto map(F &&f) const { return lyn::map(l, f); }
    template <class F> auto filter(F &&f) const { return lyn::filter(l, f); }
    template <class F> int64_t findIndex(F &&f) const { int64_t i = 0; for (const auto &x : l) { if (f(x)) return i; i++; } return -1; }
    template <class F> bool some(F &&f) const { return findIndex(f) >= 0; }
    template <class F> bool every(F &&f) const { for (const auto &x : l) if (!f(x)) return false; return true; }
    template <class F, class T> auto reduce(F &&f, T first) const { kept<T> o(first); for (const auto &x : l) o = f(o, x); return o; }
    template <class F> auto sorted(F &&f) const { return lyn::sorted(l, f); }
    auto sorted() const { return lyn::sorted(l); }
    auto reversed() const { return lyn::reversed(l); }
    auto slice(int64_t from, int64_t to = INT64_MAX) const { return lyn::slice(std::vector<X>(std::begin(l), std::end(l)), from, to); }
    std::string join(const std::string &between = ", ") const { std::string o; size_t i = 0; for (const auto &x : l) { if (i++) o += between; o += json_of<X>(x).asStr(); } return o; }
    int64_t indexOf(const X &y) const { return findIndex([&](const auto &x) { return x == y; }); }
    auto sum() const { X n{}; for (const auto &x : l) n += x; return n; }
    template <class F> auto sum(F &&f) const { return lyn::sum(l, f); }
};
template <class T> decltype(auto) list(T &&x) {
    using U = std::remove_cvref_t<T>;
    if constexpr (detail::is_list<U>::value || detail::is_set<U>::value || detail::is_map<U>::value || (std::ranges::range<U> && !requires { x.size(); } && !std::is_same_v<U, Json>)) return List<T>{std::forward<T>(x)};
    else if constexpr (std::is_lvalue_reference_v<T>) return static_cast<T &&>(x);
    else return U(std::move(x));
}

void comp_html(Out &o, const char *name, const Props &p, const std::string &kids);
template <class P> void comp(Out &o, const char *name, P &&give, std::nullptr_t) { Props p; give(p); comp_html(o, name, p, ""); }
template <class P, class K> void comp(Out &o, const char *name, P &&give, K &&kids) {
    Props p;
    give(p);
    Buf b;
    Out in(&b.b, o.rc());
    kids(in);
    comp_html(o, name, p, std::string(b.b.data, b.b.len));
}

/* A handler runs in the browser. Here the C++ compiler only checks it. */
template <class F> void handler(const F &f) {
    if constexpr (std::is_invocable_v<F &>) (void)sizeof(f);
    else if constexpr (std::is_invocable_v<F &, const Event &>) (void)sizeof(f);
    else if constexpr (std::is_invocable_v<F &, Event &>) (void)sizeof(f);
    else if constexpr (std::is_invocable_v<F &, Event>) (void)sizeof(f);
    else if constexpr (requires { &F::operator(); }) static_assert(detail::never<F>, "lyn: a handler takes nothing or the event: [&](const lyn::Event& e){ ... }");
}

/* ---- what the core calls ---- */
char *run(LynReqCtx *rc, const char *name, const LynVal *props, const char *children, void (*draw)(Rt &, const Props &, const Node &));

struct Args {
    const LynVal *list;
    Request       req;
    size_t        n;
    size_t count() const { return n; }
    template <class T> auto at(size_t i, const char *name) const {
        using U = std::remove_cvref_t<T>;
        if constexpr (std::is_same_v<U, std::string_view> || std::is_pointer_v<U>) { static_assert(detail::never<U>, "lyn: what the browser calls takes std::string, not a view or a pointer"); }
        else {
            try { return fromJson<U>(from_c(lyn_arr_get(list, i))); }
            catch (const std::invalid_argument &e) { throw RpcError(std::string(name) + " has to be " + e.what(), 422); }
        }
    }
    /* what the function says itself, when the Admin Console sends no value for this one */
    template <class T, class D> auto at_or(size_t i, const char *name, D &&def) const { if (!lyn_arr_get(list, i)) return def(); return at<T>(i, name); }
    Json all() const { return from_c(list); }               /* {"name": value} of a form */
};
void answer(LynReqCtx *rc, const Response &r);
void failed(LynReqCtx *rc, const char *what);       /* in a catch block */

template <class F> LynVal *result(LynReqCtx *rc, F &&f) {
    using R = std::remove_cvref_t<decltype(f())>;
    if constexpr (std::is_void_v<R>) { f(); return nullptr; }
    else if constexpr (std::is_same_v<R, Response>) { answer(rc, f()); return nullptr; }
    else if constexpr (std::is_same_v<R, Node>) static_assert(detail::never<R>, "lyn: markup can't be sent. Return the data, and draw it in the component");
    else return to_c_own(json_of<R>(f()));
}
template <class F> LynVal *rpc(LynReqCtx *rc, const LynVal *args, F &&f) {
    try { Args a{args, Request(rc ? rc->req : nullptr), lyn_arr_len(args)}; return result(rc, [&] { return f(a); }); }
    catch (...) { failed(rc, "a function that the browser calls"); return nullptr; }
}
template <class F> LynVal *endpoint(LynReqCtx *rc, F &&f) {
    try { Args a{nullptr, Request(rc ? rc->req : nullptr), 0}; return result(rc, [&] { return f(a); }); }
    catch (...) { failed(rc, "an endpoint"); return nullptr; }
}
template <class F> LynVal *job(LynReqCtx *rc, const LynVal *payload, int64_t id, const char *lease, F &&f) {
    try { Job j{id, from_c(payload), lease ? lease : ""}; return result(rc, [&] { return f(j); }); }
    catch (...) { failed(rc, "a job"); return nullptr; }
}
template <class F> void init(LynApp *app, F &&f) {
    try { App a{app}; f(a); } catch (...) { failed(lyn_cur_rc(), "@Init"); }
}

} // namespace lyn::rt
