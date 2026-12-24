#pragma once
/* What an app uses of Lyn. .lyncpp files have this header by themselves; .cpp and .h files of an app write
 * #include "lyn/lyn.hpp". */

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <exception>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

struct LynVal;
struct LynApp;

namespace lyn {

class Json;

/* ================= Which types go to the browser and back ================= */

namespace detail {
template <class T> inline constexpr bool never = false;
template <class T> struct is_optional : std::false_type {};
template <class T> struct is_optional<std::optional<T>> : std::true_type {};
template <class T> struct is_pair : std::false_type {};
template <class A, class B> struct is_pair<std::pair<A, B>> : std::true_type {};
template <class T> struct is_list : std::false_type {};
template <class T, class A> struct is_list<std::vector<T, A>> : std::true_type {};
template <class T, class A> struct is_list<std::deque<T, A>> : std::true_type {};
template <class T, class A> struct is_list<std::list<T, A>> : std::true_type {};
template <class T, size_t N> struct is_list<std::array<T, N>> : std::true_type {};
template <class T> struct is_set : std::false_type {};
template <class T, class C, class A> struct is_set<std::set<T, C, A>> : std::true_type {};
template <class T, class H, class E, class A> struct is_set<std::unordered_set<T, H, E, A>> : std::true_type {};
template <class T> struct is_map : std::false_type {};
template <class K, class V, class C, class A> struct is_map<std::map<K, V, C, A>> : std::true_type {};
template <class K, class V, class H, class E, class A> struct is_map<std::unordered_map<K, V, H, E, A>> : std::true_type {};
struct Nothing { template <class T> void operator()(const char *, T &&) const {} };
/* a struct with LYN_JSON(Name, member, ...) below it */
template <class T> concept members = requires(T &x) { lyn_members(x, Nothing{}); };
template <class T> concept text = std::is_convertible_v<const T &, std::string_view> && !std::is_same_v<T, std::nullptr_t>;
template <class T> concept number = (std::is_arithmetic_v<T> && !std::is_same_v<T, bool> && !std::is_same_v<T, char>) || std::is_enum_v<T>;
template <class T> concept holds = is_optional<T>::value || is_pair<T>::value || is_list<T>::value || is_set<T>::value || is_map<T>::value || members<T>;
} // namespace detail

/* ================= Json: null, bool, number, text, list or object ================= */

class Json {
public:
    using List = std::vector<Json>;
    using Entries = std::vector<std::pair<std::string, Json>>; /* objects keep the order of their keys */

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : v_(b) {}
    Json(char c) : v_(std::string(1, c)) {}
    template <detail::number T> Json(T n) {
        if constexpr (std::is_enum_v<T>) v_ = static_cast<int64_t>(n);
        else if constexpr (std::is_floating_point_v<T>) v_ = static_cast<double>(n);
        else if constexpr (std::is_unsigned_v<T> && sizeof(T) == 8) { if (n > static_cast<T>(INT64_MAX)) v_ = static_cast<double>(n); else v_ = static_cast<int64_t>(n); }
        else v_ = static_cast<int64_t>(n);
    }
    Json(const char *s) { if (s) v_ = std::string(s); }
    Json(std::string s) : v_(std::move(s)) {}
    Json(std::string_view s) : v_(std::string(s)) {}
    template <detail::holds T> Json(const T &x);

    static Json array(std::initializer_list<Json> items = {}) { Json j; j.v_ = List(items); return j; }
    static Json array(List items) { Json j; j.v_ = std::move(items); return j; }
    static Json object(std::initializer_list<std::pair<std::string, Json>> entries = {}) { Json j; j.v_ = Object(); for (const auto &e : entries) j.set(e.first, e.second); return j; }
    static std::optional<Json> parse(std::string_view text, std::string *why = nullptr);

    bool isNull() const { return v_.index() == 0; }
    bool isBool() const { return v_.index() == 1; }
    bool isInt() const { return v_.index() == 2; }
    bool isDouble() const { return v_.index() == 3; }
    bool isNumber() const { return isInt() || isDouble(); }
    bool isString() const { return v_.index() == 4; }
    bool isArray() const { return v_.index() == 5; }
    bool isObject() const { return v_.index() == 6; }
    /* null, false, 0 and "" are no; everything else is yes */
    explicit operator bool() const;

    /* The value itself. What isn't there or doesn't fit gives def. */
    std::string asStr(const std::string &def = "") const;
    int64_t asInt(int64_t def = 0) const;
    double asDouble(double def = 0) const;
    bool asBool(bool def = false) const;

    /* A value of an object */
    std::string str(std::string_view key, const std::string &def = "") const { return get(key).asStr(def); }
    int64_t integer(std::string_view key, int64_t def = 0) const { return get(key).asInt(def); }
    double num(std::string_view key, double def = 0) const { return get(key).asDouble(def); }
    bool flag(std::string_view key, bool def = false) const { return get(key).asBool(def); }
    bool has(std::string_view key) const { return find_key(key) != nullptr; }
    const Json &get(std::string_view key) const { const Json *x = find_key(key); return x ? *x : none(); }
    const Json &operator[](const char *key) const { return get(key); }
    const Json &operator[](const std::string &key) const { return get(key); }
    Json &operator[](const char *key) { return slot(key); }
    Json &operator[](const std::string &key) { return slot(key); }
    void set(std::string_view key, Json value) { need(true, "set", key); slot(key) = std::move(value); }
    size_t erase(std::string_view key);
    const Entries &entries() const;
    std::vector<std::string> keys() const;
    List values() const;
    Json merged(const Json &other) const;   /* a new object; what other has wins */

    /* Lists */
    size_t size() const;
    bool empty() const { return size() == 0; }
    void push(Json value) { need(false, "push"); list().push_back(std::move(value)); }
    void push_back(Json value) { push(std::move(value)); }
    void pop_back() { if (isArray() && !list().empty()) list().pop_back(); }
    void clear();
    void remove(size_t index) { if (isArray() && index < list().size()) list().erase(list().begin() + static_cast<std::ptrdiff_t>(index)); }
    const List &arr() const;
    List &arr() { return isArray() || isNull() ? list() : spare(); }
    template <std::integral I> requires(!std::is_same_v<I, bool> && !std::is_same_v<I, char>) const Json &operator[](I i) const { const List &l = arr(); return i >= 0 && static_cast<size_t>(i) < l.size() ? l[static_cast<size_t>(i)] : none(); }
    template <std::integral I> requires(!std::is_same_v<I, bool> && !std::is_same_v<I, char>) Json &operator[](I i) { return arr().at(static_cast<size_t>(i)); }
    const Json &at(size_t i) const { return arr().at(i); }
    const Json &front() const { return (*this)[0]; }
    const Json &back() const { return empty() ? none() : (*this)[size() - 1]; }
    List::const_iterator begin() const { return arr().begin(); }
    List::const_iterator end() const { return arr().end(); }
    List::iterator begin() { return isArray() ? list().begin() : spare().begin(); }
    List::iterator end() { return isArray() ? list().end() : spare().end(); }

    template <class F> auto map(F &&f) const;                     /* f(item) or f(item, index) */
    template <class F> Json filter(F &&f) const { Json o = array(); for (const Json &x : arr()) if (f(x)) o.push(x); return o; }
    template <class F> requires std::invocable<F, const Json &> Json find(F &&f) const { for (const Json &x : arr()) if (f(x)) return x; return {}; }
    template <class F> int64_t findIndex(F &&f) const { int64_t i = 0; for (const Json &x : arr()) { if (f(x)) return i; i++; } return -1; }
    template <class F> bool some(F &&f) const { for (const Json &x : arr()) if (f(x)) return true; return false; }
    template <class F> bool every(F &&f) const { for (const Json &x : arr()) if (!f(x)) return false; return true; }
    template <class F, class T> auto reduce(F &&f, T first) const { if constexpr (std::is_convertible_v<T, const char *>) return reduce(f, std::string(first)); else { for (const Json &x : arr()) first = f(first, x); return first; } }
    template <class F> Json sorted(F &&less) const { Json o = array(arr()); std::stable_sort(o.list().begin(), o.list().end(), less); return o; }
    Json sorted() const { return sorted([](const Json &a, const Json &b) { return a < b; }); }
    Json reversed() const { Json o = array(arr()); std::reverse(o.list().begin(), o.list().end()); return o; }
    Json slice(int64_t from, int64_t to = INT64_MAX) const;
    std::string join(const std::string &between = ", ") const;
    int64_t indexOf(const Json &x) const { return findIndex([&](const Json &y) { return x == y; }); }
    double sum() const { double n = 0; for (const Json &x : arr()) n += x.asDouble(); return n; }
    template <class F> requires std::invocable<F, const Json &> double sum(F &&f) const { double n = 0; for (const Json &x : arr()) n += static_cast<double>(f(x)); return n; }

    std::string stringify() const;

    friend bool operator==(const Json &a, const Json &b) { return same(a, b); }
    friend bool operator<(const Json &a, const Json &b) { return before(a, b); }
    friend bool operator>(const Json &a, const Json &b) { return before(b, a); }
    friend bool operator<=(const Json &a, const Json &b) { return !before(b, a); }
    friend bool operator>=(const Json &a, const Json &b) { return !before(a, b); }

private:
    struct Object { Entries e; std::map<std::string, size_t, std::less<>> index; /* of more than 16 keys. No hashes: visitors choose keys */ };
    std::variant<std::monostate, bool, int64_t, double, std::string, List, Object> v_;

    static const Json &none();
    static List &spare();
    static bool same(const Json &a, const Json &b);
    static bool before(const Json &a, const Json &b);
    const Json *find_key(std::string_view key) const;
    void need(bool object, const char *what, std::string_view key = {}) const;
    Json &slot(std::string_view key);
    List &list();
    friend struct JsonVal;
};

/* Json -> a type of C++. What doesn't fit throws std::invalid_argument. */
template <class T> T fromJson(const Json &j);
template <class T> Json toJson(const T &x) { return Json(x); }

namespace detail {
[[noreturn]] void unfit(const char *wanted);
std::string key_text(const std::string &k);
inline std::string key_text(const std::string &k) { return k; }
template <class K> std::string key_of(const K &k) {
    if constexpr (text<K>) return std::string(k);
    else if constexpr (std::is_same_v<K, char>) return std::string(1, k);
    else if constexpr (std::is_enum_v<K>) return std::to_string(static_cast<int64_t>(k));
    else { static_assert(std::is_arithmetic_v<K>, "lyn: the keys of a map that goes to the browser are text or numbers"); return std::to_string(k); }
}
template <class K> K key_from(const std::string &s) {
    if constexpr (std::is_same_v<K, std::string>) return s;
    else if constexpr (std::is_same_v<K, char>) return s.empty() ? '\0' : s[0];
    else if constexpr (std::is_floating_point_v<K>) return static_cast<K>(std::strtod(s.c_str(), nullptr));
    else return static_cast<K>(std::strtoll(s.c_str(), nullptr, 10));
}
} // namespace detail

template <detail::holds T> Json::Json(const T &x) {
    if constexpr (detail::is_optional<T>::value) { if (x) *this = Json(*x); }
    else if constexpr (detail::is_pair<T>::value) { v_ = Object(); set("first", Json(x.first)); set("second", Json(x.second)); }
    else if constexpr (detail::is_map<T>::value) { v_ = Object(); for (const auto &kv : x) set(detail::key_of(kv.first), Json(kv.second)); }
    else if constexpr (detail::members<T>) { v_ = Object(); lyn_members(x, [this](const char *name, const auto &m) { set(name, Json(m)); }); }
    else { List l; l.reserve(x.size()); for (const auto &i : x) l.push_back(Json(i)); v_ = std::move(l); }
}

template <class T> T fromJson(const Json &j) {
    if constexpr (std::is_same_v<T, Json>) return j;
    else if constexpr (std::is_same_v<T, bool>) { if (!j.isBool()) { if (j.isInt()) return j.asInt() != 0; detail::unfit("true or false"); } return j.asBool(); }
    else if constexpr (std::is_same_v<T, char>) { std::string s = j.asStr(); if (s.size() != 1) detail::unfit("one character"); return s[0]; }
    else if constexpr (std::is_enum_v<T>) { if (!j.isInt()) detail::unfit("a whole number"); return static_cast<T>(j.asInt()); }
    else if constexpr (std::is_floating_point_v<T>) { if (!j.isNumber()) detail::unfit("a number"); return static_cast<T>(j.asDouble()); }
    else if constexpr (std::is_integral_v<T>) {
        if (!j.isInt() && !(j.isDouble() && std::floor(j.asDouble()) == j.asDouble() && std::fabs(j.asDouble()) < 9e15)) detail::unfit("a whole number");
        int64_t n = j.asInt();
        if constexpr (std::is_unsigned_v<T>) { if (n < 0 || (sizeof(T) < 8 && static_cast<uint64_t>(n) > static_cast<uint64_t>(static_cast<T>(-1)))) detail::unfit("a whole number that fits"); }
        else if (static_cast<int64_t>(static_cast<T>(n)) != n) detail::unfit("a whole number that fits");
        return static_cast<T>(n);
    }
    else if constexpr (std::is_same_v<T, std::string>) { if (!j.isString()) detail::unfit("text"); return j.asStr(); }
    else if constexpr (detail::is_optional<T>::value) { if (j.isNull()) return std::nullopt; return fromJson<typename T::value_type>(j); }
    else if constexpr (detail::is_pair<T>::value) return T{fromJson<typename T::first_type>(j.get("first")), fromJson<typename T::second_type>(j.get("second"))};
    else if constexpr (detail::is_map<T>::value) { if (!j.isObject()) detail::unfit("an object"); T o; for (const auto &[k, v] : j.entries()) o.insert_or_assign(detail::key_from<typename T::key_type>(k), fromJson<typename T::mapped_type>(v)); return o; }
    else if constexpr (detail::is_set<T>::value) { if (!j.isArray()) detail::unfit("a list"); T o; for (const Json &x : j) o.insert(fromJson<typename T::value_type>(x)); return o; }
    else if constexpr (requires(T t, typename T::value_type x) { t.push_back(x); }) { if (!j.isArray()) detail::unfit("a list"); T o; for (const Json &x : j) o.push_back(fromJson<typename T::value_type>(x)); return o; }
    else if constexpr (detail::is_list<T>::value) { if (!j.isArray() || j.size() != std::tuple_size_v<T>) detail::unfit("a list of the right length"); T o{}; size_t i = 0; for (const Json &x : j) o[i++] = fromJson<typename T::value_type>(x); return o; }
    else if constexpr (detail::members<T>) {
        if (!j.isObject()) detail::unfit("an object");
        T o{};
        lyn_members(o, [&j](const char *name, auto &m) { if (const Json &x = j.get(name); !x.isNull()) m = fromJson<std::remove_cvref_t<decltype(m)>>(x); });
        return o;
    }
    else static_assert(detail::never<T>, "lyn: this type can't come from the browser or the database. Below a struct, write LYN_JSON(Name, member, member)");
}

template <class F> auto Json::map(F &&f) const {
    auto call = [&](const Json &x, size_t i) { if constexpr (std::invocable<F, const Json &, int>) return f(x, static_cast<int>(i)); else { (void)i; return f(x); } };
    std::vector<std::decay_t<decltype(call(*this, size_t{}))>> o;
    size_t i = 0;
    o.reserve(arr().size());
    for (const Json &x : arr()) o.push_back(call(x, i++));
    return o;
}

/* LYN_JSON(Task, id, title, done) below struct Task, in its namespace: the struct can be state, go to the browser, come
 * back as a parameter, and be filled from rows of the database. */
#define LYN_PARENS_ ()
#define LYN_EXPAND_(...) LYN_EXPAND3_(LYN_EXPAND3_(LYN_EXPAND3_(__VA_ARGS__)))
#define LYN_EXPAND3_(...) LYN_EXPAND2_(LYN_EXPAND2_(LYN_EXPAND2_(__VA_ARGS__)))
#define LYN_EXPAND2_(...) LYN_EXPAND1_(LYN_EXPAND1_(LYN_EXPAND1_(__VA_ARGS__)))
#define LYN_EXPAND1_(...) __VA_ARGS__
#define LYN_EACH_(name, ...) f_(#name, o_.name); __VA_OPT__(LYN_AGAIN_ LYN_PARENS_(__VA_ARGS__))
#define LYN_AGAIN_() LYN_EACH_
#define LYN_JSON(Type, ...) \
    template <class F_> inline void lyn_members(Type &o_, F_ &&f_) { (void)o_; (void)f_; __VA_OPT__(LYN_EXPAND_(LYN_EACH_(__VA_ARGS__))) } \
    template <class F_> inline void lyn_members(const Type &o_, F_ &&f_) { (void)o_; (void)f_; __VA_OPT__(LYN_EXPAND_(LYN_EACH_(__VA_ARGS__))) } \
    static_assert(true, "")

/* ================= Markup ================= */

/* What <p>...</p> is in C++. Text becomes safe by itself; Node::raw(html) takes HTML as it is. */
class Node {
public:
    Node() = default;
    Node(std::nullptr_t) {}
    Node(const char *text);
    Node(const std::string &text);
    Node(std::string_view text);
    static Node raw(std::string html) { Node n; n.html_ = std::move(html); return n; }
    const std::string &html() const { return html_; }
    bool empty() const { return html_.empty(); }
    explicit operator bool() const { return !html_.empty(); }
    Node &operator+=(const Node &o) { html_ += o.html_; return *this; }
    /* C++ would make true or false of it, and nothing would be shown */
    template <class T> friend Node operator&&(const T &, const Node &) = delete;
    friend Node operator+(Node a, const Node &b) { a += b; return a; }
private:
    std::string html_;
};

/* lyn::Node Card(const lyn::Props& props): what stands in <Card title="..." />, and between its tags */
class Props {
public:
    Props() : data_(Json::object()) {}
    explicit Props(Json data, Node kids = {}) : data_(std::move(data)), kids_(std::move(kids)) {}
    std::string str(std::string_view k, const std::string &def = "") const { return data_.str(k, def); }
    int64_t integer(std::string_view k, int64_t def = 0) const { return data_.integer(k, def); }
    double num(std::string_view k, double def = 0) const { return data_.num(k, def); }
    bool flag(std::string_view k, bool def = false) const { return data_.flag(k, def); }
    const Json &get(std::string_view k) const { return data_.get(k); }
    const Json &operator[](std::string_view k) const { return data_.get(k); }
    bool has(std::string_view k) const { return data_.has(k); }
    const Json &all() const { return data_; }
    const Node &children() const { return kids_; }
    template <class T> void give(const char *name, const T &value) {
        if constexpr (std::is_convertible_v<const T &, const char *>) data_.set(name, Json(static_cast<const char *>(value)));
        else if constexpr (detail::text<T>) data_.set(name, Json(std::string(std::string_view(value)))); else { static_assert(std::is_constructible_v<Json, const T &>, "lyn: a component can't be given this value. It takes text, numbers, bool, lyn::Json, vectors, maps, and structs with LYN_JSON(Name, member)"); data_.set(name, Json(value)); }
    }
private:
    Json data_;
    Node kids_;
};

/* ================= Handlers: what onClick={[&](const lyn::Event& e) { ... }} gets ================= */

struct File { std::string name, type; int64_t size = 0; };
struct Element {
    std::string value, id, name, className, tagName, textContent, type;
    bool checked = false, disabled = false;
    std::vector<File> files;
    int64_t selectedIndex = 0;
    double scrollTop = 0, scrollHeight = 0, clientHeight = 0;
    std::string getAttribute(const std::string &name) const;
    bool matches(const std::string &selector) const;
    void focus() const;
    void blur() const;
    void select() const;
    void click() const;
    void requestSubmit() const;
};
struct DataTransfer { mutable std::string effectAllowed, dropEffect; std::vector<File> files; std::string getData(const std::string &type) const; void setData(const std::string &type, const std::string &text) const; };
struct Event {
    Element target, currentTarget;
    DataTransfer dataTransfer;
    std::string key, code, type;
    bool ctrlKey = false, shiftKey = false, altKey = false, metaKey = false, repeat = false;
    int button = 0;
    double clientX = 0, clientY = 0, deltaY = 0;
    void preventDefault() const;
    void stopPropagation() const;
};

/* They work in handlers only, in the browser */
void navigate(const std::string &url);
void reload();
bool confirm(const std::string &question);
void alert(const std::string &text);
std::string prompt(const std::string &question, const std::string &first = "");
int  later(int ms, const std::function<void()> &f);      /* once, after so many milliseconds; stop(id) ends it */
int  every(int ms, const std::function<void()> &f);
void stop(int id);
void store(const std::string &key, const Json &value);   /* kept in this browser */
Json stored(const std::string &key, const Json &def = Json());
void copyText(const std::string &text);
void focus(const std::string &selector);
void print();
void debug(const Json &value);
Json upload(const std::string &url, const std::vector<File> &files, const Json &fields = Json());
Json upload(const std::string &url, const File &file, const Json &fields = Json());
void setStyle(const std::string &selector, const std::string &name, const std::string &value);
void setStyle(const std::string &name, const std::string &value);          /* on the whole page */
void setAttribute(const std::string &selector, const std::string &name, const std::string &value);
void removeAttribute(const std::string &selector, const std::string &name);
Json js(const char *code);                               /* JavaScript as it is, when nothing else does it */

/* ================= The request and the answer ================= */

class Request {
public:
    explicit Request(const LynVal *req = nullptr) : req_(req) {}
    std::string method() const;
    std::string path() const;
    std::string ip() const;
    std::string param(const std::string &name, const std::string &def = "") const;    /* {id} of the address */
    std::string query(const std::string &name, const std::string &def = "") const;    /* ?page=2 */
    std::string header(const std::string &name, const std::string &def = "") const;
    std::string cookie(const std::string &name, const std::string &def = "") const;
    Json body() const;                                   /* JSON or a form */
    std::string rawBody() const;
    Json files() const;                                  /* what was uploaded: [{field, filename, mime, safe, size, data}]; safe: its type is one that may be kept */
private:
    const LynVal *req_;
};
Request request();                                       /* the one that is answered now */

struct Response {
    int status = 200;
    std::string type = "text/html; charset=utf-8", body;
    std::vector<std::pair<std::string, std::string>> headers;
    static Response json(const Json &v, int status = 200) { return {status, "application/json", v.stringify(), {}}; }
    static Response text(const std::string &t, int status = 200) { return {status, "text/plain; charset=utf-8", t, {}}; }
    static Response html(const std::string &h, int status = 200) { return {status, "text/html; charset=utf-8", h, {}}; }
    static Response csv(const std::string &filename, const Json &rows);
    static Response file(const std::string &filename, const std::string &type, const std::string &data);
    static Response redirect(const std::string &url, int status = 302);
};

/* Throw it in a function that the browser calls: its text goes to the visitor. Of every other exception only
 * "Server error" does, and the text goes to the log of the server (while developing the browser at this computer gets it
 * too, with the file and the line). */
class __attribute__((visibility("default"))) RpcError : public std::runtime_error {
public:
    explicit RpcError(const std::string &text, int status = 400) : std::runtime_error(text), status_(status) {}
    ~RpcError() override;
    int status() const { return status_; }
private:
    int status_;
};

/* What a form was filled in wrong: the visitor gets 422 and the first message, a form of the Admin Console shows each
 * one beside its field. errors: what lyn::Validator::check gave. */
class __attribute__((visibility("default"))) Invalid : public RpcError {
public:
    explicit Invalid(const Json &errors);
    ~Invalid() override;
    const Json &errors() const { return errors_; }
private:
    Json errors_;
};

struct Job { int64_t id = 0; Json payload; std::string lease; void progress(int percent, const std::string &message = "") const; };
struct App { LynApp *raw = nullptr; std::string folder() const; Json config() const; };

namespace Page {
void title(const std::string &text);
void head(const std::string &html);
void stylesheet(const std::string &href);
void status(int code);
void notFound();
void redirect(const std::string &url);
std::string path();
} // namespace Page

/* ================= Data ================= */

/* Values for the ? of a statement: {id, name} */
class Args {
public:
    Args() : list_(Json::array()) {}
    Args(std::initializer_list<Json> l) : list_(Json::array(l)) {}
    Args(const Json &j) : list_(j.isArray() ? j : Json::array({j})) {}
    const Json &list() const { return list_; }
private:
    Json list_;
};

/* SQLite. A statement that fails throws std::runtime_error with what SQLite says. */
namespace Db {
Json query(const std::string &sql, const Args &args = {});
Json one(const std::string &sql, const Args &args = {});                  /* the first row, or null */
int64_t exec(const std::string &sql, const Args &args = {});              /* how many rows it changed */
void execScript(const std::string &sql);
int64_t scalarInt(const std::string &sql, const Args &args = {});
int64_t lastId();
void begin();
void commit();
void rollback();
std::string csvFromQuery(const std::string &sql, const Args &args = {});
template <class T> std::vector<T> query(const std::string &sql, const Args &args = {});
template <class T> std::optional<T> one(const std::string &sql, const Args &args = {});
/* Everything or nothing: an exception undoes it */
template <class F> auto transaction(F &&f) {
    begin();
    try {
        if constexpr (std::is_void_v<decltype(f())>) { f(); commit(); }
        else { auto r = f(); commit(); return r; }
    } catch (...) { rollback(); throw; }
}
} // namespace Db

namespace detail {
/* SQLite has no bool and gives whole numbers for 5.0: rows are read with that in mind */
template <class T> T from_row(const Json &row) {
    T o{};
    lyn_members(o, [&row](const char *name, auto &m) {
        using M = std::remove_cvref_t<decltype(m)>;
        const Json &x = row.get(name);
        if (x.isNull()) return;
        if constexpr (std::is_same_v<M, bool>) m = x.asBool();
        else if constexpr (std::is_same_v<M, std::string>) m = x.asStr();
        else if constexpr (std::is_arithmetic_v<M>) m = static_cast<M>(std::is_floating_point_v<M> ? x.asDouble() : static_cast<double>(x.asInt()));
        else m = fromJson<M>(x);
    });
    return o;
}
} // namespace detail
namespace Db {
template <class T> std::vector<T> query(const std::string &sql, const Args &args) { static_assert(detail::members<T>, "lyn: below the struct, write LYN_JSON(Name, member, member)"); std::vector<T> o; for (const Json &r : query(sql, args)) o.push_back(detail::from_row<T>(r)); return o; }
template <class T> std::optional<T> one(const std::string &sql, const Args &args) { static_assert(detail::members<T>, "lyn: below the struct, write LYN_JSON(Name, member, member)"); Json r = one(sql, args); if (r.isNull()) return std::nullopt; return detail::from_row<T>(r); }
} // namespace Db

struct ModelSchema { std::string table, primaryKey = "id"; std::vector<std::string> fillable; };  /* fillable empty: takes nothing */
namespace Model {
int64_t create(const ModelSchema &s, const Json &attrs);
bool update(const ModelSchema &s, int64_t id, const Json &attrs);
Json find(const ModelSchema &s, int64_t id);
Json all(const ModelSchema &s);
bool remove(const ModelSchema &s, int64_t id);
} // namespace Model

/* ================= Who is there ================= */

namespace Auth {
Json user();                                             /* null for a visitor */
bool check();
std::string id();
bool login(const Json &user);
void logout();
void endSessions(const std::string &userId);             /* signs an account out everywhere */
std::string hash(const std::string &password);
bool verify(const std::string &password, const std::string &hash);   /* "" for an account that isn't there: takes as long */
bool needsRehash(const std::string &hash);              /* made with fewer rounds than today's: after a good sign-in, store a new one */
} // namespace Auth

bool can(const std::string &permission);                 /* may the account that is signed in do this? */
bool isDev();                                            /* a request from this computer while developing */

namespace Session {
Json get(const std::string &key, const Json &def = Json());
std::string str(const std::string &key, const std::string &def = "");
void set(const std::string &key, const Json &value);
void del(const std::string &key);
std::string csrf();
} // namespace Session

namespace Perms {
void defineRole(const std::string &role, const std::string &description = "");
void define(const std::string &permission, const std::string &group = "", const std::string &description = "");
void grantRole(const std::string &role, const std::string &permission);
void grantRole(const std::string &role, std::initializer_list<const char *> permissions);
void denyRole(const std::string &role, const std::string &permission);
void assignRole(const std::string &userId, const std::string &role);
void unassignRole(const std::string &userId, const std::string &role);
void grantUser(const std::string &userId, const std::string &permission);
void denyUser(const std::string &userId, const std::string &permission);
bool userCan(const std::string &userId, const std::string &permission);
Json roles(const std::string &userId);
Json inspect(const std::string &userId, const std::string &permission);
} // namespace Perms

/* ================= The Admin Console ================= */

/* What the console runs without a function of a .lyncpp file. The browser never reaches it any other way. */
struct AdminItem {
    std::string id, title, description, group, type, icon;
    std::string params;                                  /* what a form asks for: "tag, limit:int, dry_run:bool" */
    Json fields;                                         /* {"tag": {"options": ["all", "routes"]}}, as in @Admin(fields='...') */
    std::vector<std::string> columns;
    std::string ability, confirm, submitLabel;           /* ability: the permission it needs */
    int order = 100;
    bool danger = false;
    std::function<Json(const Json &args)> run;           /* args: {"tag": "all", "limit": 5, "dry_run": true} */
};
/* Both work while the app starts: in lyn_app_bootstrap and in // @Init functions */
namespace Admin {
void group(const std::string &name, const std::string &icon = "", int order = 100, const std::string &description = "");
void add(const AdminItem &item);
} // namespace Admin

/* ================= Live, queue, files, mail ================= */

namespace Live {
void allow(const std::string &channel, const std::string &policy = "auth");
void emit(const std::string &channel, const Json &payload = Json::object());
void prune(size_t keep = 200);                           /* forgets old events */
} // namespace Live

struct QueueOptions { int priority = 5, delay = 0, attempts = 3; std::string unique, owner; };
namespace Queue {
int64_t push(const std::string &type, const Json &payload = Json::object(), const QueueOptions &options = {});
Json get(int64_t id);                                    /* only for who queued it, and for admins */
Json stats();
Json list(int limit = 30);
int work(int most = 1);                                  /* runs waiting jobs here and now; gives how many it ran */
} // namespace Queue

namespace Cache { Json get(const std::string &key); bool set(const std::string &key, const Json &value, int seconds = 60); bool del(const std::string &key); }
namespace Storage {                                      /* files in storage/ */
bool put(const std::string &path, const std::string &data);
std::optional<std::string> get(const std::string &path);
bool exists(const std::string &path);
bool del(const std::string &path);
std::string url(const std::string &path, int seconds = 300);   /* an address that works for so long */
} // namespace Storage
namespace Mailer { bool send(const std::string &to, const std::string &subject, const std::string &text, bool html = false, const std::string &from = ""); Json sent(); }   /* from: else MAIL_FROM. sent: what MAIL_DRIVER=fake kept, for tests */
namespace Validator { Json check(const Json &data, const Json &rules); }   /* {field: [messages]}; empty: all is well */
namespace Env { std::string get(const std::string &key, const std::string &def = ""); bool isProd(); }
namespace Outbound { bool allowed(const std::string &url, std::string *why = nullptr); }  /* false for addresses inside your network */

namespace Crypto {
std::string sha256(std::string_view data);
std::string hmacSha256(std::string_view key, std::string_view data);
std::string randomHex(size_t bytes);
bool same(std::string_view a, std::string_view b);       /* takes as long when they differ */
} // namespace Crypto
namespace Token {
std::string sign(const std::string &type, const std::string &audience, const Json &claims, int seconds = 3600);
std::optional<Json> verify(const std::string &token, const std::string &type, const std::string &audience, std::string *why = nullptr);
} // namespace Token
namespace Service {                                      /* requests between programs that know one secret */
std::string sign(const std::string &secret, const std::string &service, const std::string &method, const std::string &path, const std::string &body, int64_t time, const std::string &nonce);
bool verify(const std::string &secret, const Request &request);   /* by X-Service, X-Time, X-Nonce, X-Signature; a second time it is false */
} // namespace Service
struct PkcePair { std::string verifier, challenge, state; };
namespace Pkce { PkcePair generate(); bool verify(const std::string &verifier, const std::string &challenge); }

/* ================= Small things that markup and handlers know, too ================= */

namespace Date {
int64_t now();                                           /* seconds since 1970 */
int64_t nowMs();
std::string today();                                     /* 2026-12-30 */
std::string iso();                                       /* 2026-12-30T08:15:00Z */
std::string addDays(const std::string &date, int days);
int weekday(const std::string &date);                    /* 0 is Sunday */
std::string monday(const std::string &date = "");        /* of the week of date, or of this week */
} // namespace Date

namespace Fmt {
std::string money(double amount, const std::string &sign = "$");            /* $1,234.50 */
std::string moneyCents(int64_t cents, const std::string &sign = "$");
std::string fixed(double value, int decimals = 2);                          /* 3.10 */
std::string count(int64_t n);                                               /* 1,234,567 */
} // namespace Fmt

struct AmortResult { double processingFee = 0, netProceeds = 0, monthlyPayment = 0, totalInterest = 0, totalPayable = 0; };
struct PayrollResult { double regularPay = 0, overtimePay = 0, totalPay = 0; };
namespace Finance {                                      /* worked out in whole cents */
AmortResult amortCalc(double principal, double yearlyPercent, int months, double feePercent, bool flat);
PayrollResult payrollCalc(double hours, double regularHours, double hourlyRate);
} // namespace Finance
LYN_JSON(AmortResult, processingFee, netProceeds, monthlyPayment, totalInterest, totalPayable);
LYN_JSON(PayrollResult, regularPay, overtimePay, totalPay);

std::string upper(std::string s);
std::string lower(std::string s);
std::string trim(const std::string &s);
std::string replace(std::string s, const std::string &what, const std::string &with);   /* every one */
std::string slice(const std::string &s, int64_t from, int64_t to = INT64_MAX);          /* below 0: from the end */
std::vector<std::string> split(const std::string &s, const std::string &between);
std::string initials(const std::string &name);           /* Ana Cruz -> AC */
std::string urlEncode(const std::string &s);
int64_t toInt(const std::string &s, int64_t def = 0);    /* std::stoi throws; this gives def */
double toDouble(const std::string &s, double def = 0);
int64_t sumValues(const Json &o);

inline std::string join(const std::vector<std::string> &l, const std::string &between = ", ") { std::string o; for (size_t i = 0; i < l.size(); i++) o += (i ? between : "") + l[i]; return o; }
inline std::string join(const Json &l, const std::string &between = ", ") { return l.join(between); }
inline std::vector<int> range(int n) { std::vector<int> o; for (int i = 0; i < n; i++) o.push_back(i); return o; }
inline std::vector<int> range(int from, int to) { std::vector<int> o; for (int i = from; i < to; i++) o.push_back(i); return o; }

template <class L, class F> auto map(const L &list, F &&f) {
    using X = decltype(*std::begin(list));
    auto call = [&](X x, size_t i) { if constexpr (std::invocable<F, X, int>) return f(x, static_cast<int>(i)); else { (void)i; return f(x); } };
    std::vector<std::decay_t<decltype(call(*std::begin(list), size_t{}))>> o;
    size_t i = 0;
    for (const auto &x : list) o.push_back(call(x, i++));
    return o;
}
template <class L, class F> auto filter(const L &list, F &&f) {
    if constexpr (std::is_same_v<L, Json>) return list.filter(f);
    else { std::vector<std::decay_t<decltype(*std::begin(list))>> o; for (const auto &x : list) if (f(x)) o.push_back(x); return o; }
}
template <class L, class F> auto sorted(const L &list, F &&less) {
    if constexpr (std::is_same_v<L, Json>) return list.sorted(less);
    else { std::vector<std::decay_t<decltype(*std::begin(list))>> o(std::begin(list), std::end(list)); std::stable_sort(o.begin(), o.end(), less); return o; }
}
template <class L> auto sorted(const L &list) { return sorted(list, [](const auto &a, const auto &b) { return a < b; }); }
template <class L> auto reversed(const L &list) {
    if constexpr (std::is_same_v<L, Json>) return list.reversed();
    else { std::vector<std::decay_t<decltype(*std::begin(list))>> o(std::begin(list), std::end(list)); std::reverse(o.begin(), o.end()); return o; }
}
template <class T> std::vector<T> slice(const std::vector<T> &l, int64_t from, int64_t to = INT64_MAX) {
    int64_t n = static_cast<int64_t>(l.size());
    from = from < 0 ? std::max<int64_t>(n + from, 0) : std::min(from, n);
    to = to < 0 ? std::max<int64_t>(n + to, 0) : std::min(to, n);
    return from < to ? std::vector<T>(l.begin() + from, l.begin() + to) : std::vector<T>();
}
template <class T> requires std::is_arithmetic_v<T> T sum(const std::vector<T> &l) { T n{}; for (const T &x : l) n += x; return n; }
inline double sum(const Json &l) { return l.sum(); }
template <class L, class F> auto sum(const L &list, F &&f) { std::decay_t<decltype(f(*std::begin(list)))> n{}; for (const auto &x : list) n += f(x); return n; }

} // namespace lyn
