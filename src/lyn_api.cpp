/* lyn.hpp and rt.hpp: the API of C++ over the core, which is C. No exception gets into the core: run(), rpc() and
 * the others in rt.hpp catch them. */
#include "lyn/rt.hpp"
#include "lyn_core.h"
#include "lyn_activity.h"
#include "lyn_crypto.h"
#include "lyn_http.h"
#include "lynpp_where.hpp"

#include <filesystem>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <cxxabi.h>
#include <typeinfo>

namespace lyn {

/* ================= Json ================= */

struct JsonVal { /* Json <-> LynVal */
    static LynVal *to(const Json &j, int deep) {
        if (deep > 200) return lyn_null();
        switch (j.v_.index()) {
            case 1: return lyn_bool(std::get<1>(j.v_));
            case 2: return lyn_int(std::get<2>(j.v_));
            case 3: return lyn_double(std::get<3>(j.v_));
            case 4: { const std::string &s = std::get<4>(j.v_); return lyn_strn(s.data(), s.size()); }
            case 5: { LynVal *a = lyn_arr(); for (const Json &x : std::get<5>(j.v_)) lyn_arr_push(a, to(x, deep + 1)); return a; }
            case 6: { LynVal *o = lyn_obj(); for (const auto &[k, v] : std::get<6>(j.v_).e) lyn_obj_set(o, k.c_str(), to(v, deep + 1)); return o; }
            default: return lyn_null();
        }
    }
    static Json from(const LynVal *v) {
        Json j;
        if (!v) return j;
        switch (v->type) {
            case LYN_BOOL: j.v_ = v->u.b; break;
            case LYN_INT: j.v_ = v->u.i; break;
            case LYN_DOUBLE: j.v_ = v->u.d; break;
            case LYN_STR: j.v_ = std::string(v->u.s.ptr ? v->u.s.ptr : "", v->u.s.len); break;
            case LYN_ARR: { Json::List l; l.reserve(v->u.a.len); for (size_t i = 0; i < v->u.a.len; i++) l.push_back(from(v->u.a.items[i])); j.v_ = std::move(l); break; }
            case LYN_OBJ: j.v_ = Json::Object(); for (size_t i = 0; i < v->u.o.len; i++) j.slot(v->u.o.entries[i].key) = from(v->u.o.entries[i].val); break;
            default: break;
        }
        return j;
    }
};

const Json &Json::none() { static const Json j; return j; }
Json::List &Json::spare() { static thread_local List l; l.clear(); return l; }
const Json::Entries &Json::entries() const { static const Entries no; return isObject() ? std::get<6>(v_).e : no; }
const Json::List &Json::arr() const { static const List no; return isArray() ? std::get<5>(v_) : no; }
Json::List &Json::list() { if (!isArray()) v_ = List(); return std::get<5>(v_); }

Json::operator bool() const {
    switch (v_.index()) {
        case 0: return false;
        case 1: return std::get<1>(v_);
        case 2: return std::get<2>(v_) != 0;
        case 3: return std::get<3>(v_) != 0 && !std::isnan(std::get<3>(v_));
        case 4: return !std::get<4>(v_).empty();
        default: return true;
    }
}
std::string Json::asStr(const std::string &def) const {
    if (isString()) return std::get<4>(v_);
    if (isInt()) return std::to_string(std::get<2>(v_));
    if (isDouble()) { char t[40]; lyn_js_number_text(std::get<3>(v_), t); return t; }
    if (isBool()) return std::get<1>(v_) ? "true" : "false";
    return def;
}
static bool number_in(const std::string &s, double &d) {
    char *e = nullptr;
    if (s.empty() || isspace(static_cast<unsigned char>(s[0])) || s.find_first_of("xXnN") != std::string::npos) return false;
    d = std::strtod(s.c_str(), &e);
    return e && !*e && std::isfinite(d);
}
int64_t Json::asInt(int64_t def) const {
    if (isInt()) return std::get<2>(v_);
    if (isBool()) return std::get<1>(v_);
    double d = 0;
    if (isDouble()) d = std::get<3>(v_); else if (!isString() || !number_in(std::get<4>(v_), d)) return def;
    if (std::isnan(d)) return def;
    return d >= 9223372036854775807.0 ? INT64_MAX : d <= -9223372036854775808.0 ? INT64_MIN : static_cast<int64_t>(d);
}
double Json::asDouble(double def) const {
    if (isDouble()) return std::get<3>(v_);
    if (isInt()) return static_cast<double>(std::get<2>(v_));
    if (isBool()) return std::get<1>(v_);
    double d = 0;
    return isString() && number_in(std::get<4>(v_), d) ? d : def;
}
bool Json::asBool(bool def) const {
    if (isNull()) return def;
    if (isString()) { const std::string &s = std::get<4>(v_); return !s.empty() && s != "0" && s != "false"; }
    return static_cast<bool>(*this);
}
const Json *Json::find_key(std::string_view key) const {
    if (!isObject()) return nullptr;
    const Object &o = std::get<6>(v_);
    if (!o.index.empty()) { auto it = o.index.find(key); return it == o.index.end() ? nullptr : &o.e[it->second].second; }
    for (const auto &kv : o.e) if (kv.first == key) return &kv.second;
    return nullptr;
}
/* Only nothing becomes an object or a list. A value of another kind isn't thrown away for a key or an item. */
static const char *kind(const Json &j) { return j.isArray() ? "a list" : j.isObject() ? "an object" : j.isString() ? "a text" : j.isBool() ? "a bool" : "a number"; }
void Json::need(bool object, const char *what, std::string_view key) const {
    if (isNull() || (object ? isObject() : isArray())) return;
    throw std::logic_error(std::string("lyn::Json: ") + what + "(" + (object ? "\"" + std::string(key) + "\", ...) needs an object" : "...) needs a list") + ", and this is " + kind(*this));
}
Json &Json::slot(std::string_view key) {
    if (const Json *x = find_key(key)) return const_cast<Json &>(*x);
    if (!isObject() && !isNull()) { /* v["key"] may only be read, and then nothing is there */
        std::fprintf(stderr, "[lyn] lyn::Json: %s has no [\"%.*s\"]: nothing is read or set\n", kind(*this), static_cast<int>(std::min<size_t>(key.size(), 80)), key.data());
        static thread_local Json none;
        none = Json();
        return none;
    }
    if (isNull()) v_ = Object();
    Object &o = std::get<6>(v_);
    o.e.emplace_back(std::string(key), Json());
    if (!o.index.empty()) o.index[std::string(key)] = o.e.size() - 1;
    else if (o.e.size() > 16) for (size_t i = 0; i < o.e.size(); i++) o.index[o.e[i].first] = i;
    return o.e.back().second;
}
size_t Json::erase(std::string_view key) {
    if (!isObject()) return 0;
    Object &o = std::get<6>(v_);
    for (size_t i = 0; i < o.e.size(); i++) if (o.e[i].first == key) {
        o.e.erase(o.e.begin() + static_cast<std::ptrdiff_t>(i));
        o.index.clear();
        if (o.e.size() > 16) for (size_t k = 0; k < o.e.size(); k++) o.index[o.e[k].first] = k;
        return 1;
    }
    return 0;
}
void Json::clear() { if (isArray()) v_ = List(); else if (isObject()) v_ = Object(); else v_ = std::monostate(); }
std::vector<std::string> Json::keys() const { std::vector<std::string> o; for (const auto &kv : entries()) o.push_back(kv.first); return o; }
Json::List Json::values() const { if (isArray()) return arr(); List o; for (const auto &kv : entries()) o.push_back(kv.second); return o; }
Json Json::merged(const Json &other) const { Json o = isObject() ? *this : object(); for (const auto &kv : other.entries()) o.set(kv.first, kv.second); return o; }
size_t Json::size() const { return isArray() ? arr().size() : isObject() ? entries().size() : isString() ? std::get<4>(v_).size() : 0; }
Json Json::slice(int64_t from, int64_t to) const { return array(lyn::slice(arr(), from, to)); }
std::string Json::join(const std::string &between) const { std::string o; size_t i = 0; for (const Json &x : arr()) o += (i++ ? between : "") + x.asStr(); return o; }
bool Json::same(const Json &a, const Json &b) {
    if (a.isNumber() && b.isNumber()) return a.isInt() && b.isInt() ? std::get<2>(a.v_) == std::get<2>(b.v_) : a.asDouble() == b.asDouble();
    if (a.v_.index() != b.v_.index()) return false;
    switch (a.v_.index()) {
        case 0: return true;
        case 1: return std::get<1>(a.v_) == std::get<1>(b.v_);
        case 4: return std::get<4>(a.v_) == std::get<4>(b.v_);
        case 5: return std::get<5>(a.v_) == std::get<5>(b.v_);
        default:
            if (a.size() != b.size()) return false;
            for (const auto &kv : a.entries()) { const Json *x = b.find_key(kv.first); if (!x || !same(kv.second, *x)) return false; }
            return true;
    }
}
bool Json::before(const Json &a, const Json &b) { /* numbers, then text; other things are as good as each other */
    if (a.isString() && b.isString()) return std::get<4>(a.v_) < std::get<4>(b.v_);
    if (a.isString() || b.isString()) return !a.isString();
    return a.asDouble() < b.asDouble();
}
std::optional<Json> Json::parse(std::string_view text, std::string *why) {
    char err[200] = "";
    LynVal *v = lyn_json_parse_ex(text.data(), text.size(), LYN_JSON_MAX_SIZE, LYN_JSON_MAX_DEPTH, err, sizeof(err));
    if (!v) { if (why) *why = err; return std::nullopt; }
    Json j = JsonVal::from(v);
    lyn_free(v);
    return j;
}
static std::string owned(char *s) { std::string o = s ? s : ""; free(s); return o; }
std::string Json::stringify() const { LynVal *v = JsonVal::to(*this, 0); std::string s = owned(lyn_json_stringify(v)); lyn_free(v); return s; }
void detail::unfit(const char *wanted) { throw std::invalid_argument(wanted); }

/* ================= Markup ================= */

static std::string escaped(std::string_view s) { LynBuf b; lynbuf_init(&b); lyn_html_escape_into(s.data(), s.size(), &b); std::string o(b.data ? b.data : "", b.len); lynbuf_free(&b); return o; }
Node::Node(const char *text) : html_(text ? escaped(text) : "") {}
Node::Node(const std::string &text) : html_(escaped(text)) {}
Node::Node(std::string_view text) : html_(escaped(text)) {}

/* ================= The request ================= */

RpcError::~RpcError() = default; /* here, so that the app and this program share one type */
static std::string first_message(const Json &errors) {
    if (errors.entries().empty()) return "The values are not valid";
    const auto &[name, said] = errors.entries()[0];
    return name + ": " + (said.isArray() ? said[0] : said).asStr();
}
Invalid::Invalid(const Json &errors) : RpcError(first_message(errors), 422), errors_(errors) {}
Invalid::~Invalid() = default;

static LynReqCtx *rc() { return lyn_cur_rc(); }
static LynApp *app() { LynReqCtx *r = rc(); return r ? r->app : nullptr; }
static LynApp *need() { LynApp *a = app(); if (!a) throw std::logic_error("this works while a request, a job or @Init runs"); return a; }
struct Val { LynVal *v; explicit Val(const Json &j) : v(JsonVal::to(j, 0)) {} ~Val() { lyn_free(v); } Val(const Val &) = delete; Val &operator=(const Val &) = delete; };
static Json taken(LynVal *v) { Json j = JsonVal::from(v); lyn_free(v); return j; }

static std::string field(const LynVal *req, const char *part, const std::string &name, const std::string &def) {
    const LynVal *x = lyn_obj_get(lyn_obj_get(req, part), name.c_str());
    return x ? JsonVal::from(x).asStr(def) : def;
}
std::string Request::method() const { return lyn_obj_get_str(req_, "method", "GET"); }
std::string Request::path() const { return lyn_obj_get_str(req_, "path", "/"); }
std::string Request::ip() const { return lyn_obj_get_str(req_, "ip", ""); }
std::string Request::param(const std::string &n, const std::string &def) const { return field(req_, "params", n, def); }
std::string Request::query(const std::string &n, const std::string &def) const { return field(req_, "query", n, def); }
std::string Request::cookie(const std::string &n, const std::string &def) const { return field(req_, "cookies", n, def); }
std::string Request::header(const std::string &n, const std::string &def) const {
    const LynVal *h = lyn_obj_get(req_, "headers");
    for (size_t i = 0; h && h->type == LYN_OBJ && i < h->u.o.len; i++) if (lyn_strcasecmp(h->u.o.entries[i].key, n.c_str()) == 0) return lyn_as_str(h->u.o.entries[i].val, "");
    return def;
}
Json Request::body() const { return JsonVal::from(lyn_obj_get(req_, "body")); }
std::string Request::rawBody() const { const LynVal *v = lyn_obj_get(req_, "raw_body"); return v && v->type == LYN_STR ? std::string(v->u.s.ptr, v->u.s.len) : std::string(); }
Json Request::files() const { Json f = JsonVal::from(lyn_obj_get(req_, "files")); return f.isArray() ? f : Json::array(f.values()); }
Request request() { LynReqCtx *r = rc(); return Request(r ? r->req : nullptr); }

static std::string file_name(const std::string &n) { std::string o; for (char c : n) if (isalnum(static_cast<unsigned char>(c)) || (c && strchr("._- ", c))) o += c; return o.empty() ? "file" : o; }
Response Response::csv(const std::string &filename, const Json &rows) { Val v(rows); return {200, "text/csv; charset=utf-8", owned(lyn_csv_from_rows(v.v)), {{"Content-Disposition", "attachment; filename=\"" + file_name(filename) + "\""}}}; }
Response Response::file(const std::string &filename, const std::string &type, const std::string &data) { return {200, type, data, {{"Content-Disposition", "attachment; filename=\"" + file_name(filename) + "\""}}}; }
Response Response::redirect(const std::string &url, int status) { return {status, "", "", {{"Location", url}}}; }

void Job::progress(int percent, const std::string &message) const { queue_progress(id, lease.c_str(), percent, message.c_str()); }
std::string App::folder() const { return raw && raw->root_dir ? raw->root_dir : "."; }
Json App::config() const { return raw ? JsonVal::from(raw->config) : Json(); }

namespace Page {
void title(const std::string &t) { Page_title(t.c_str()); }
void head(const std::string &h) { Page_head(h.c_str()); }
void stylesheet(const std::string &h) { Page_stylesheet(h.c_str()); }
void status(int c) { Page_status(c); }
void notFound() { Page_notFound(); }
void redirect(const std::string &u) { Page_redirect(u.c_str()); }
std::string path() { return Page_path(); }
} // namespace Page

/* ================= Data ================= */

static void sql_ok(LynDb *db) { if (db->last_err[0]) throw std::runtime_error(std::string("SQL: ") + db->last_err); }
static LynDb *db() { LynApp *a = need(); if (!a->db) throw std::logic_error("this app has no database"); return a->db; }
namespace Db {
Json query(const std::string &sql, const Args &args) { LynDb *d = db(); Val p(args.list()); Json r = taken(lyn_db_query(d, sql.c_str(), p.v)); sql_ok(d); return r; }
Json one(const std::string &sql, const Args &args) { Json r = query(sql, args); return r.empty() ? Json() : r[0]; }
int64_t exec(const std::string &sql, const Args &args) {
    LynDb *d = db();
    Val p(args.list());
    int64_t n = lyn_db_exec(d, sql.c_str(), args.list().empty() ? nullptr : p.v);
    sql_ok(d);
    if (n < 0) throw std::runtime_error("SQL: the statement failed");
    return n;
}
void execScript(const std::string &sql) { LynDb *d = db(); d->last_err[0] = '\0'; bool ok = lyn_db_exec_script(d, sql.c_str()); sql_ok(d); if (!ok) throw std::runtime_error("SQL: the script failed"); }
int64_t scalarInt(const std::string &sql, const Args &args) { Json r = one(sql, args); return r.entries().empty() ? 0 : r.entries()[0].second.asInt(); }
int64_t lastId() { return lyn_db_last_insert_id(db()); }
void begin() { if (!lyn_db_begin(db())) throw std::runtime_error("SQL: no transaction can start here"); }
void commit() { if (!lyn_db_commit(db())) throw std::runtime_error("SQL: the transaction can't be finished"); }
void rollback() { lyn_db_rollback(db()); }
std::string csvFromQuery(const std::string &sql, const Args &args) { Val v(query(sql, args)); return owned(lyn_csv_from_rows(v.v)); }
} // namespace Db

struct Schema { /* ModelSchema as the core has it */
    std::vector<const char *> fill;
    LynModelSchema s{};
    explicit Schema(const ModelSchema &m) { for (const std::string &f : m.fillable) fill.push_back(f.c_str()); fill.push_back(nullptr); s.table = m.table.c_str(); s.pk = m.primaryKey.c_str(); s.fillable = m.fillable.empty() ? nullptr : fill.data(); }
};
namespace Model {
int64_t create(const ModelSchema &m, const Json &a) { Schema s(m); Val v(a); LynDb *d = db(); d->last_err[0] = '\0'; int64_t id = lyn_model_create(d, &s.s, v.v); sql_ok(d); return id; }
bool update(const ModelSchema &m, int64_t id, const Json &a) { Schema s(m); Val v(a); LynDb *d = db(); d->last_err[0] = '\0'; bool ok = lyn_model_update(d, &s.s, id, v.v); sql_ok(d); return ok; }
Json find(const ModelSchema &m, int64_t id) { Schema s(m); return taken(lyn_model_find(db(), &s.s, id)); }
Json all(const ModelSchema &m) { Schema s(m); return taken(lyn_model_all(db(), &s.s)); }
bool remove(const ModelSchema &m, int64_t id) { Schema s(m); return lyn_model_delete(db(), &s.s, id); }
} // namespace Model

/* ================= Who is there ================= */

namespace Auth {
Json user() { return JsonVal::from(auth_user()); }
bool check() { return auth_user() != nullptr; }
std::string id() { return user().str("id"); }
bool login(const Json &u) { Val v(u); return auth_login(v.v); }
void logout() { auth_logout(); }
void endSessions(const std::string &id) { auth_end_sessions(id.c_str()); }
std::string hash(const std::string &p) { return owned(lyn_password_hash(p.c_str())); }
bool needsRehash(const std::string &h) { return lyn_password_needs_rehash(h.c_str()); }
bool verify(const std::string &p, const std::string &h) { return auth_verify(p.c_str(), h.c_str()); }
} // namespace Auth
bool can(const std::string &p) { return is_allowed(p.c_str()); }
bool isDev() { return is_dev(); }

namespace Session {
Json get(const std::string &k, const Json &def) { const LynVal *v = session_get(k.c_str()); return v ? JsonVal::from(v) : def; }
std::string str(const std::string &k, const std::string &def) { return get(k).asStr(def); }
void set(const std::string &k, const Json &v) { Val x(v); session_set(k.c_str(), x.v); }
void del(const std::string &k) { session_del(k.c_str()); }
std::string csrf() { return csrf_token(); }
} // namespace Session

static void perm_ok(bool ok, const char *what) { if (!ok) throw std::runtime_error(std::string("Perms::") + what + " failed"); }
namespace Perms {
void defineRole(const std::string &r, const std::string &d) { perm_ok(lyn_perms_define_role(need()->perms, r.c_str(), d.c_str()), "defineRole"); }
void define(const std::string &p, const std::string &g, const std::string &d) { perm_ok(lyn_perms_define_perm(need()->perms, p.c_str(), g.c_str(), d.c_str()), "define"); }
void grantRole(const std::string &r, const std::string &p) { perm_ok(lyn_perms_grant_role(need()->perms, r.c_str(), p.c_str()), "grantRole"); }
void grantRole(const std::string &r, std::initializer_list<const char *> l) { for (const char *p : l) grantRole(r, std::string(p)); }
void denyRole(const std::string &r, const std::string &p) { perm_ok(lyn_perms_deny_role(need()->perms, r.c_str(), p.c_str()), "denyRole"); }
void assignRole(const std::string &u, const std::string &r) { perm_ok(lyn_perms_assign_user_role(need()->perms, u.c_str(), r.c_str()), "assignRole"); }
void unassignRole(const std::string &u, const std::string &r) { perm_ok(lyn_perms_unassign_user_role(need()->perms, u.c_str(), r.c_str()), "unassignRole"); }
void grantUser(const std::string &u, const std::string &p) { perm_ok(lyn_perms_grant_user(need()->perms, u.c_str(), p.c_str()), "grantUser"); }
void denyUser(const std::string &u, const std::string &p) { perm_ok(lyn_perms_deny_user(need()->perms, u.c_str(), p.c_str()), "denyUser"); }
bool userCan(const std::string &u, const std::string &p) { return lyn_perms_can(need()->perms, u.c_str(), p.c_str()); }
Json roles(const std::string &u) { return taken(lyn_perms_user_roles(need()->perms, u.c_str())); }
Json inspect(const std::string &u, const std::string &p) { return taken(lyn_perms_inspect(need()->perms, u.c_str(), p.c_str())); }
} // namespace Perms

/* ================= Live, queue, files, mail ================= */

namespace Live {
void allow(const std::string &c, const std::string &p) { live_allow(c.c_str(), p.c_str()); }
void emit(const std::string &c, const Json &p) { Val v(p); live_emit(c.c_str(), v.v); }
void prune(size_t keep) { lyn_live_prune(&need()->live, keep); }
} // namespace Live
namespace Queue {
int64_t push(const std::string &type, const Json &payload, const QueueOptions &o) {
    Val v(payload);
    std::string owner = o.owner.empty() ? Auth::id() : o.owner;
    return lyn_queue_push(&need()->queue, type.c_str(), v.v, o.priority, o.delay, o.unique.empty() ? nullptr : o.unique.c_str(), owner.empty() ? nullptr : owner.c_str(), o.attempts);
}
Json get(int64_t id) { return JsonVal::from(queue_get(id)); }
Json stats() { return taken(lyn_queue_stats(&need()->queue)); }
Json list(int limit) { return taken(lyn_queue_list(&need()->queue, limit)); }
int work(int most) {
    LynApp *a = need();
    int ran = 0;
    for (; ran < most; ran++) {
        LynVal *job = lyn_queue_pop(&a->queue, LYN_QUEUE_LEASE);
        if (!job) break;
        char why[256] = "";
        const int64_t id = lyn_obj_get_int(job, "id", 0);
        const char *lease = lyn_obj_get_str(job, "lease", "");
        LynReqCtx *here = rc();
        LynVal *res = lyn_run_job(here, job, why, sizeof(why));
        here->err_status = 0;
        here->err_msg[0] = '\0';
        if (res) lyn_queue_complete(&a->queue, id, lease, res); else lyn_queue_fail(&a->queue, id, lease, why, here->err_what);
        here->err_what[0] = '\0';
        lyn_free(res);
        lyn_free(job);
    }
    return ran;
}
} // namespace Queue
namespace Cache {
Json get(const std::string &k) { return taken(lyn_cache_get(&need()->cache, k.c_str())); }
bool set(const std::string &k, const Json &v, int s) { Val x(v); return lyn_cache_set(&need()->cache, k.c_str(), x.v, s); }
bool del(const std::string &k) { return lyn_cache_del(&need()->cache, k.c_str()); }
} // namespace Cache
namespace Storage {
bool put(const std::string &p, const std::string &d) { return lyn_disk_put(&need()->disk, p.c_str(), d.data(), d.size()); }
std::optional<std::string> get(const std::string &p) { size_t n = 0; char *d = lyn_disk_get(&need()->disk, p.c_str(), &n); if (!d) return std::nullopt; std::string s(d, n); free(d); return s; }
bool exists(const std::string &p) { return lyn_disk_exists(&need()->disk, p.c_str()); }
bool del(const std::string &p) { return lyn_disk_delete(&need()->disk, p.c_str()); }
std::string url(const std::string &p, int s) { return owned(lyn_disk_signed_url(&need()->disk, p.c_str(), s)); }
} // namespace Storage
namespace Mailer {
bool send(const std::string &to, const std::string &subject, const std::string &text, bool html, const std::string &from) { LynApp *a = need(); return lyn_mailer_send(&a->mailer, from.empty() ? lyn_env_get(&a->env, "MAIL_FROM", "app@localhost") : from.c_str(), to.c_str(), subject.c_str(), text.c_str(), html); }
Json sent() { return taken(lyn_mailer_sent(&need()->mailer)); }
} // namespace Mailer
namespace Admin {
void group(const std::string &name, const std::string &icon, int order, const std::string &description) { need(); admin_group(name.c_str(), icon.c_str(), order, description.c_str()); }
using Run = std::function<Json(const Json &)>;
static LynVal *run(void *with, const LynVal *args) {
    try { return JsonVal::to((*static_cast<Run *>(with))(JsonVal::from(args)), 0); } catch (...) { rt::failed(rc(), "a function of lyn::Admin::add"); return nullptr; }
}
void add(const AdminItem &i) {
    need();
    if (i.id.empty() || !i.run) throw std::invalid_argument("lyn::Admin::add: .id and .run are needed");
    const std::string fields = i.fields.isNull() ? "" : i.fields.stringify(), columns = lyn::join(i.columns, ",");
    LynAdminItem c{};
    c.id = i.id.c_str(); c.title = i.title.c_str(); c.description = i.description.c_str(); c.group = i.group.c_str(); c.type = i.type.c_str(); c.icon = i.icon.c_str();
    c.params = i.params.c_str(); c.fields = fields.empty() ? nullptr : fields.c_str(); c.columns = columns.c_str(); c.ability = i.ability.c_str();
    c.confirm = i.confirm.c_str(); c.submit_label = i.submitLabel.c_str(); c.order = i.order; c.danger = i.danger;
    c.run_with = run; c.with = new Run(i.run); c.drop = [](void *with) { delete static_cast<Run *>(with); };
    admin_register(c);
}
} // namespace Admin
namespace Validator { Json check(const Json &d, const Json &r) { Val a(d), b(r); return taken(lyn_validate(a.v, b.v)).get("errors"); } }
namespace Env {
std::string get(const std::string &k, const std::string &def) { return lyn_env_get(&need()->env, k.c_str(), def.c_str()); }
bool isProd() { return lyn_env_is_prod(&need()->env); }
} // namespace Env
namespace Outbound { bool allowed(const std::string &u, std::string *why) { char e[200] = ""; bool ok = lyn_outbound_url_allowed(u.c_str(), false, e, sizeof(e)); if (why) *why = e; return ok; } }

namespace Crypto {
std::string sha256(std::string_view d) { char h[65]; lyn_sha256_hex(reinterpret_cast<const uint8_t *>(d.data()), d.size(), h); return h; }
std::string hmacSha256(std::string_view k, std::string_view d) { char h[65]; lyn_hmac_sha256_hex(reinterpret_cast<const uint8_t *>(k.data()), k.size(), reinterpret_cast<const uint8_t *>(d.data()), d.size(), h); return h; }
std::string randomHex(size_t n) { std::vector<uint8_t> b(n + 1); lyn_random_bytes(b.data(), n); std::string o; static const char H[] = "0123456789abcdef"; for (size_t i = 0; i < n; i++) { o += H[b[i] >> 4]; o += H[b[i] & 15]; } return o; }
bool same(std::string_view a, std::string_view b) { unsigned d = a.size() != b.size(); for (size_t i = 0; i < a.size(); i++) d |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b.empty() ? 0 : b[i % b.size()]); return d == 0; }
} // namespace Crypto
/* {"<id of a token>": when it ends}: the tokens that count no more */
static std::string revoked() {
    const LynApp *a = need();
    const std::string old = std::string(a->root_dir) + "/data/revoked-tokens.txt"; /* of an app of before storage/ */
    std::error_code none;
    return !a->paths || std::filesystem::exists(old, none) ? old : std::string(a->paths->storage) + "/revoked-tokens.txt";
}
namespace Token {
std::string sign(const std::string &t, const std::string &aud, const Json &c, int s) { Val v(c); return owned(lyn_token_sign(lyn_env_app_key(&need()->env), t.c_str(), aud.c_str(), v.v, s)); }
std::optional<Json> verify(const std::string &tok, const std::string &t, const std::string &aud, std::string *why) {
    char e[200] = "";
    LynVal *v = lyn_token_verify(lyn_env_app_key(&need()->env), tok.c_str(), t.c_str(), aud.c_str(), revoked().c_str(), e, sizeof(e));
    if (!v) { if (why) *why = e; return std::nullopt; }
    return taken(v);
}
} // namespace Token
namespace Service {
std::string sign(const std::string &secret, const std::string &service, const std::string &method, const std::string &path, const std::string &body, int64_t time, const std::string &nonce) {
    if (body.find('\0') != std::string::npos) throw std::invalid_argument("Service::sign: a zero byte in the body"); /* the core would sign the part before it */
    return owned(lyn_service_sign_hmac(secret.c_str(), service.c_str(), method.c_str(), path.c_str(), body.c_str(), time, nonce.c_str()));
}
bool verify(const std::string &secret, const Request &r) {
    if (secret.empty() || r.rawBody().find('\0') != std::string::npos) return false;
    return lyn_service_verify_hmac(secret.c_str(), r.header("X-Service").c_str(), r.method().c_str(), r.path().c_str(), r.rawBody().c_str(), toInt(r.header("X-Time")), r.header("X-Nonce").c_str(), r.header("X-Signature").c_str(), &need()->replay);
}
} // namespace Service
namespace Pkce {
PkcePair generate() { LynPkce p; lyn_pkce_generate(&p); PkcePair o{p.verifier ? p.verifier : "", p.challenge ? p.challenge : "", p.state ? p.state : ""}; lyn_pkce_free(&p); return o; }
bool verify(const std::string &v, const std::string &c) { return lyn_pkce_verify_s256(v.c_str(), c.c_str()); }
} // namespace Pkce

/* ================= Small things ================= */

namespace Date {
int64_t now() { return static_cast<int64_t>(std::time(nullptr)); }
int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
static std::string day_text(std::time_t t) { struct tm tm; localtime_r(&t, &tm); char b[40]; snprintf(b, sizeof(b), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday); return b; }
std::string today() { return day_text(std::time(nullptr)); }
std::string iso() { std::time_t t = std::time(nullptr); struct tm tm; gmtime_r(&t, &tm); char b[60]; snprintf(b, sizeof(b), "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec); return b; }
std::string addDays(const std::string &d, int n) {
    const char *t = date_add(d.c_str(), n);
    std::string s = t;
    if (*t && !lyn_cur_rc()) free(const_cast<char *>(t)); /* (a request frees its own) */
    return s;
}
int weekday(const std::string &d) {
    int y = 0, m = 0, a = 0;
    if (sscanf(d.c_str(), "%4d-%2d-%2d", &y, &m, &a) != 3 || m < 1 || m > 12) return 0;
    static const int T[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    y -= m < 3;
    return (y + y / 4 - y / 100 + y / 400 + T[m - 1] + a) % 7;
}
std::string monday(const std::string &d) { std::string x = d.empty() ? today() : d; return addDays(x, -((weekday(x) + 6) % 7)); }
} // namespace Date

static std::string js_text(LynVal *v) { std::string s = lyn_js_text(v); if (!lyn_cur_rc()) lyn_free(v); return s; } /* (a request frees its own) */
struct OutOfRequest { LynVal *a[2]; ~OutOfRequest() { if (!lyn_cur_rc()) { lyn_free(a[0]); lyn_free(a[1]); } } };
namespace Fmt {
std::string money(double amount, const std::string &sign) { OutOfRequest k{{lyn_v_dbl(amount), lyn_v_str(sign.c_str())}}; return js_text(lyn_js_fn("fmtMoney", 2, k.a)); }
std::string moneyCents(int64_t c, const std::string &sign) { return money(static_cast<double>(c) / 100.0, sign); }
std::string fixed(double v, int d) { OutOfRequest k{{lyn_v_dbl(v), lyn_v_int(d < 0 ? 0 : d > 20 ? 20 : d)}}; return js_text(lyn_js_call(k.a[0], "toFixed", 1, &k.a[1])); }
std::string count(int64_t n) { std::string s = std::to_string(n), o; size_t neg = s[0] == '-'; for (size_t i = 0; i < s.size(); i++) { if (i > neg && (s.size() - i) % 3 == 0) o += ','; o += s[i]; } return o; }
} // namespace Fmt

namespace Finance {
AmortResult amortCalc(double p, double r, int m, double f, bool flat) { LynAmortResult a; lyn_amort_calc(p, r, m, f, flat, &a); return {a.processing_fee, a.net_proceeds, a.monthly_payment, a.total_interest, a.total_payable}; }
PayrollResult payrollCalc(double h, double reg, double rate) { LynPayrollResult a; lyn_payroll_calc(h, reg, rate, &a); return {a.regular_pay, a.overtime_pay, a.total_pay}; }
} // namespace Finance

std::string upper(std::string s) { for (char &c : s) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32); return s; }
std::string lower(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return s; }
std::string trim(const std::string &s) { size_t a = s.find_first_not_of(" \t\r\n\f\v"); return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n\f\v") - a + 1); }
std::string replace(std::string s, const std::string &a, const std::string &b) { if (a.empty()) return s; for (size_t p = 0; (p = s.find(a, p)) != std::string::npos; p += b.size()) s.replace(p, a.size(), b); return s; }
std::string slice(const std::string &s, int64_t from, int64_t to) {
    int64_t n = static_cast<int64_t>(s.size());
    from = from < 0 ? std::max<int64_t>(n + from, 0) : std::min(from, n);
    to = to < 0 ? std::max<int64_t>(n + to, 0) : std::min(to, n);
    return from < to ? s.substr(static_cast<size_t>(from), static_cast<size_t>(to - from)) : "";
}
std::vector<std::string> split(const std::string &s, const std::string &b) {
    std::vector<std::string> o;
    if (b.empty()) { for (char c : s) o.emplace_back(1, c); return o; }
    for (size_t p = 0;;) { size_t q = s.find(b, p); o.push_back(s.substr(p, q == std::string::npos ? q : q - p)); if (q == std::string::npos) return o; p = q + b.size(); }
}
std::string initials(const std::string &name) {
    std::string o;
    int n = 0;
    for (size_t i = 0; i < name.size() && n < 2;) {
        while (i < name.size() && name[i] == ' ') i++;
        if (i >= name.size()) break;
        size_t e = i + 1;
        while (e < name.size() && (static_cast<unsigned char>(name[e]) & 0xC0) == 0x80) e++;
        o += upper(name.substr(i, e - i));
        n++;
        while (i < name.size() && name[i] != ' ') i++;
    }
    return o;
}
std::string urlEncode(const std::string &s) { return owned(lyn_url_encode(s.data(), s.size())); }
int64_t toInt(const std::string &s, int64_t def) { std::string t = trim(s); char *e = nullptr; errno = 0; long long n = std::strtoll(t.c_str(), &e, 10); return t.empty() || e == t.c_str() || errno ? def : n; }
double toDouble(const std::string &s, double def) { std::string t = trim(s); char *e = nullptr; if (t.find_first_of("xXnN") != std::string::npos) return def; double d = std::strtod(t.c_str(), &e); return t.empty() || e == t.c_str() || !std::isfinite(d) ? def : d; }
int64_t sumValues(const Json &o) { int64_t n = 0; for (const Json &x : o.values()) n += x.asInt(); return n; }

/* ================= In the browser only ================= */

[[noreturn]] static void browser(const char *n) { throw std::logic_error(std::string("lyn::") + n + " works in handlers only, in the browser"); }
void navigate(const std::string &) { browser("navigate"); }
void reload() { browser("reload"); }
bool confirm(const std::string &) { browser("confirm"); }
void alert(const std::string &) { browser("alert"); }
std::string prompt(const std::string &, const std::string &) { browser("prompt"); }
int later(int, const std::function<void()> &) { browser("later"); }
int every(int, const std::function<void()> &) { browser("every"); }
void stop(int) { browser("stop"); }
void store(const std::string &, const Json &) { browser("store"); }
Json stored(const std::string &, const Json &) { browser("stored"); }
void copyText(const std::string &) { browser("copyText"); }
void focus(const std::string &) { browser("focus"); }
void print() { browser("print"); }
void debug(const Json &) { browser("debug"); }
Json upload(const std::string &, const std::vector<File> &, const Json &) { browser("upload"); }
Json upload(const std::string &, const File &, const Json &) { browser("upload"); }
void setStyle(const std::string &, const std::string &, const std::string &) { browser("setStyle"); }
void setStyle(const std::string &, const std::string &) { browser("setStyle"); }
void setAttribute(const std::string &, const std::string &, const std::string &) { browser("setAttribute"); }
void removeAttribute(const std::string &, const std::string &) { browser("removeAttribute"); }
Json js(const char *) { browser("js"); }
std::string Element::getAttribute(const std::string &) const { browser("Element"); }
bool Element::matches(const std::string &) const { browser("Element"); }
void Element::focus() const { browser("Element"); }
void Element::blur() const { browser("Element"); }
void Element::select() const { browser("Element"); }
void Element::click() const { browser("Element"); }
void Element::requestSubmit() const { browser("Element"); }
std::string DataTransfer::getData(const std::string &) const { browser("DataTransfer"); }
void DataTransfer::setData(const std::string &, const std::string &) const { browser("DataTransfer"); }
void Event::preventDefault() const { browser("Event"); }
void Event::stopPropagation() const { browser("Event"); }

/* ================= What the compiled files call ================= */

namespace rt {

LynVal *to_c(const Json &j) { return lyn_p(JsonVal::to(j, 0)); }
LynVal *to_c_own(const Json &j) { return JsonVal::to(j, 0); }
Json from_c(const LynVal *v) { return JsonVal::from(v); }
void Out::number(double d) { char t[40]; lyn_js_number_text(d, t); raw(t); }

static thread_local std::exception_ptr pending; /* on its way from a component through the core to the one that draws it */

void comp_html(Out &o, const char *name, const Props &p, const std::string &kids) {
    Val v(p.all());
    char *h = lyn_render_component(o.rc(), name, v.v, kids.c_str());
    if (h) o.raw(h);
    free(h);
    if (pending) { std::exception_ptr e = pending; pending = nullptr; std::rethrow_exception(e); }
}

/* What is caught now: its type and text, for Studio; what isn't meant for visitors goes to the terminal with its place */
static void note(LynReqCtx *c, bool unexpected, const char *who) {
    if (!c) return;
    c->err_unexpected = unexpected;
    c->err_file[0] = '\0';
    c->err_line = 0;
    const std::type_info *t = abi::__cxa_current_exception_type();
    int st = 0;
    char *name = t ? abi::__cxa_demangle(t->name(), nullptr, nullptr, &st) : nullptr;
    std::string said;
    try { throw; } catch (const std::exception &e) { said = e.what(); } catch (...) { said = "no std::exception"; }
    snprintf(c->err_what, sizeof(c->err_what), "%s: %s", name ? name : "exception", said.c_str());
    free(name);
    if (!unexpected) return;
    std::string file, at;
    int line = 0;
    if (c->app && where_thrown(std::current_exception(), c->app->root_dir, &file, &line)) {
        snprintf(c->err_file, sizeof(c->err_file), "%s", file.c_str());
        c->err_line = line;
        at = file + ":" + std::to_string(line) + ": ";
    }
    char *shown = lyn_mask_secrets(c->app ? &c->app->env : nullptr, said.c_str());
    fprintf(stderr, "[lyn] %s%s threw: %s\n", at.c_str(), who, shown);
    free(shown);
}

char *run(LynReqCtx *rc, const char *name, const LynVal *props, const char *children, void (*draw)(Rt &, const Props &, const Node &)) {
    try {
        Rt rt(rc, name);
        Props p(props ? from_c(props) : Json::object(), Node::raw(children ? children : ""));
        draw(rt, p, p.children());
        char *h = rt.take();
        return h ? h : lyn_strdup("");
    } catch (...) {
        if (rc && rc->depth > 1) { pending = std::current_exception(); return lyn_strdup(""); }
        int status = 500;
        bool unexpected = true;
        std::string said;
        try { throw; } catch (const RpcError &e) { status = e.status(); said = e.what(); unexpected = false; } catch (...) {}
        note(rc, unexpected, (std::string("<") + name + ">").c_str());
        if (unexpected) { lyn_http_error_page(rc); return lyn_strdup(""); }
        std::string h = "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\" /><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\" /><title>" + escaped(said) + "</title></head><body style=\"font:16px/1.5 system-ui;margin:15vh auto;max-width:32rem;padding:0 1rem\"><h1>" + escaped(said) + "</h1></body></html>\n";
        Page_raw(status, "text/html; charset=utf-8", h.data(), h.size());
        return lyn_strdup("");
    }
}

void answer(LynReqCtx *rc, const Response &r) {
    if (!rc) return;
    if (r.status >= 300 && r.status < 400) for (const auto &h : r.headers) if (h.first == "Location") { lyn_page_redirect(&rc->page, h.second.c_str(), r.status, false); return; }
    Page_raw(r.status, r.type.c_str(), r.body.data(), r.body.size());
    for (const auto &h : r.headers) lyn_page_set_header(&rc->page, h.first.c_str(), h.second.c_str());
}

void failed(LynReqCtx *, const char *what) {
    if (pending) pending = nullptr;
    LynReqCtx *c = lyn_cur_rc();
    try { throw; }
    catch (const Invalid &e) { note(c, false, what); Val v(e.errors()); lyn_throw_invalid(v.v); }
    catch (const RpcError &e) { note(c, false, what); lyn_throw(e.status(), e.what()); }
    catch (...) { note(c, true, what); lyn_throw(500, "Server error"); }
}

} // namespace rt
} // namespace lyn
