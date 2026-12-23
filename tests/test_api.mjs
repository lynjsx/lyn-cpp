// The parts of lyn.hpp that need an app: database, queue, files, mail, cache, session, roles, requests and answers.
// node tests/test_api.mjs
import fs from 'node:fs';
import path from 'node:path';
import { app, ask, check, done, rpc, same, serve, PORT } from './lib.mjs';

const dir = app('api', {
  'lyn.json': '{"name":"api","database":"data/api.sqlite"}',
  '.env': 'MAIL_DRIVER=fake\n',
  'app/boot.cpp': `#include <lyn/lyn.hpp>
void lyn_app_bootstrap() {
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS items (id INTEGER PRIMARY KEY, name TEXT UNIQUE, price REAL, sold INTEGER DEFAULT 0)");
    lyn::Live::allow("news", "public");
    lyn::Perms::defineRole("staff", "Staff");
    lyn::Perms::grantRole("staff", {"items.see", "items.edit"});
    lyn::Perms::assignRole("7", "staff");
    lyn::Perms::denyUser("7", "items.edit");
}
`,
  'ui/pages/Index.lyncpp': `#include <lyn/lyn.hpp>
// Only what browser code calls can be called from outside
lyn::Node Index() {
    return <button onClick={[&]{ job_of(1); tokens(""); database(); models(); queue(); payloads(); keeping(); rights(); unchanged(); sign_in(); see(); }}>x</button>;
}
`,
  'ui/Api.lyncpp': `#include <lyn/lyn.hpp>
#include <stdexcept>
struct Item { int64_t id = 0; std::string name; double price = 0; bool sold = false; };
LYN_JSON(Item, id, name, price, sold);
namespace Db = lyn::Db;

// @Public
lyn::Json database() {
    Db::exec("DELETE FROM items");
    Db::exec("INSERT INTO items (name, price, sold) VALUES (?, ?, ?)", {"Tea's", 5, true});
    const int64_t id = Db::lastId();
    const auto changed = Db::exec("UPDATE items SET price = price + 1 WHERE id = ?", {id});
    std::string failed, undone;
    try { Db::exec("INSERT INTO nowhere VALUES (1)"); } catch (const std::runtime_error& e) { failed = e.what(); }
    try {
        Db::transaction([] { Db::exec("INSERT INTO items (name) VALUES ('half')"); throw std::runtime_error("stop"); });
    } catch (const std::runtime_error& e) { undone = e.what(); }
    const int64_t two = Db::transaction([] { Db::exec("INSERT INTO items (name, price) VALUES ('Cup', 8)"); return Db::lastId(); });
    return lyn::Json::object({
        {"changed", changed}, {"rows", Db::query<Item>("SELECT * FROM items ORDER BY id")}, {"none", Db::one("SELECT * FROM items WHERE id = -1").isNull()},
        {"typed", Db::one<Item>("SELECT * FROM items WHERE id = ?", {two})->name}, {"nothing", !Db::one<Item>("SELECT * FROM items WHERE id = -1")},
        {"count", Db::scalarInt("SELECT COUNT(*) FROM items")}, {"failed", failed}, {"undone", undone}, {"csv", Db::csvFromQuery("SELECT name FROM items ORDER BY id")}});
}

// @Public
lyn::Json unchanged() {
    Db::execScript("CREATE TRIGGER no_more BEFORE INSERT ON lyn_user_roles BEGIN SELECT RAISE(FAIL, 'kept'); END; CREATE TRIGGER no_less BEFORE DELETE ON lyn_user_roles BEGIN SELECT RAISE(FAIL, 'kept'); END");
    std::string said;
    try { lyn::Perms::assignRole("8", "staff"); } catch (const std::runtime_error& e) { said += e.what(); }
    try { lyn::Perms::unassignRole("7", "staff"); } catch (const std::runtime_error& e) { said += std::string(", ") + e.what(); }
    Db::execScript("DROP TRIGGER no_more; DROP TRIGGER no_less");
    return lyn::Json::object({{"said", said}, {"roles", lyn::Json::array({lyn::Perms::roles("7"), lyn::Perms::roles("8")})}});
}

// @Public
lyn::Json models() {
    const lyn::ModelSchema open{"items", "id", {"name", "price"}}, shut{"items", "id", {}};
    const int64_t id = lyn::Model::create(open, lyn::Json::object({{"name", "Pot"}, {"price", 20}, {"sold", 1}}));
    const auto pot = lyn::Model::find(open, id);
    lyn::Model::update(open, id, lyn::Json::object({{"price", 21}}));
    const double now = lyn::Model::find(open, id).num("price");
    int64_t refused = 0;
    try { refused = lyn::Model::create(shut, lyn::Json::object({{"name", "x"}})); } catch (const std::exception&) { refused = -1; }
    return lyn::Json::object({{"sold", pot.integer("sold")}, {"price", now}, {"refused", refused <= 0}, {"removed", lyn::Model::remove(open, id)}});
}

// @Job("shout")
std::string shout(const lyn::Job& job) {
    if (job.payload.str("text").empty()) throw std::runtime_error("nothing to shout");
    job.progress(50, "half");
    return lyn::upper(job.payload.str("text"));
}
static std::string got;
// @Job("what")
void what(const lyn::Json& payload) { got += payload.stringify() + ";"; }
// @Public
lyn::Json payloads() {
    for (const lyn::Json& p : {lyn::Json("hi"), lyn::Json(5), lyn::Json(), lyn::Json::array({1, "2"}), lyn::Json(std::string(1200000, 'x'))}) lyn::Queue::push("what", p, {.priority = 20});
    Db::exec("INSERT INTO lyn_jobs (type, payload, priority, max_attempts, available_at, created_at, updated_at) VALUES ('what', '{\\\"cut', 19, 1, 0, 0, 0)");
    const int ran = lyn::Queue::work(6);
    const auto broken = Db::one("SELECT status, last_error, failure FROM lyn_jobs WHERE payload = '{\\\"cut'");
    return lyn::Json::object({{"ran", ran}, {"got", got.substr(0, 30)}, {"length", static_cast<int64_t>(got.size())}, {"broken", broken}});
}
// @Public
lyn::Json queue() {
    const int64_t good = lyn::Queue::push("shout", lyn::Json::object({{"text", "hi"}}), {.priority = 10, .owner = "7"});
    const int64_t bad = lyn::Queue::push("shout", lyn::Json::object(), {.priority = 9, .attempts = 1, .owner = "7"});
    const int64_t once = lyn::Queue::push("shout", lyn::Json::object({{"text", "a"}}), {.delay = 600, .unique = "one"});
    const int64_t again = lyn::Queue::push("shout", lyn::Json::object({{"text", "b"}}), {.delay = 600, .unique = "one"});
    const int ran = lyn::Queue::work(5);
    return lyn::Json::object({{"ran", ran}, {"good", Db::one("SELECT status, result FROM lyn_jobs WHERE id = ?", {good})}, {"bad", Db::one("SELECT status, last_error FROM lyn_jobs WHERE id = ?", {bad})}, {"same", once == again}, {"badId", bad}, {"notMine", lyn::Queue::get(good).isNull()}});
}

// @Public
lyn::Json keeping() {
    lyn::Cache::set("k", lyn::Json::array({1, 2}), 60);
    const auto cached = lyn::Cache::get("k");
    lyn::Cache::del("k");
    const std::string bytes("a\\0b", 3);
    lyn::Storage::put("notes/a.txt", bytes);
    const bool same = lyn::Storage::get("notes/a.txt") == bytes, escapes = lyn::Storage::put("../../out.txt", "x");
    const auto url = lyn::Storage::url("notes/a.txt");
    const bool gone = lyn::Storage::del("notes/a.txt") && !lyn::Storage::exists("notes/a.txt") && !lyn::Storage::get("notes/a.txt");
    lyn::Mailer::send("ann@example.org", "Hello", "Text", false, "shop@example.org");
    const bool odd = lyn::Mailer::send("ann@example.org\\r\\nBcc: x@example.org", "Hello", "Text");
    lyn::Session::set("seen", lyn::Session::get("seen", 0).asInt() + 1);
    return lyn::Json::object({{"cached", cached}, {"left", lyn::Cache::get("k").isNull()}, {"same", same}, {"escapes", escapes}, {"url", url.rfind("/", 0) == 0}, {"gone", gone}, {"mails", lyn::Mailer::sent()}, {"odd", odd}, {"seen", lyn::Session::get("seen")}});
}

// @Public
lyn::Json rights() {
    return lyn::Json::object({{"see", lyn::Perms::userCan("7", "items.see")}, {"edit", lyn::Perms::userCan("7", "items.edit")}, {"other", lyn::Perms::userCan("8", "items.see")}, {"visitor", lyn::can("items.see")},
        {"inside", lyn::Outbound::allowed("http://169.254.169.254/")}, {"wrong", lyn::Validator::check(lyn::Json::object({{"mail", "x"}}), lyn::Json::object({{"mail", "required|email"}}))}});
}
// @Public
bool sign_in() { return lyn::Auth::login(lyn::Json::object({{"id", 7}, {"role", "staff"}})); }
// @Permission("items.see")
std::string see() { return "seen by " + lyn::Auth::id(); }

// @Public
lyn::Json job_of(int64_t id) { return lyn::Queue::get(id); }

// A new token for "", else what the token says
// @Public
lyn::Json tokens(const std::string& token) {
    if (token.empty()) return lyn::Token::sign("invite", "shop", lyn::Json::object({{"id", 7}}), 60);
    std::string why;
    const auto claims = lyn::Token::verify(token, "invite", "shop", &why);
    return lyn::Json::object({{"id", claims ? claims->integer("id") : 0}, {"why", why}});
}

// @Endpoint("GET", "/api/item/{id}")
lyn::Json item(const lyn::Request& r) { return lyn::Json::object({{"id", r.param("id")}, {"q", r.query("q", "none")}, {"agent", r.header("X-Test")}, {"method", r.method()}}); }
// @Endpoint("POST", "/api/echo")
lyn::Response echo(const lyn::Request& r) { return lyn::Response::json(r.body(), 201); }
// @Endpoint("GET", "/api/items.csv")
lyn::Response csv() { return lyn::Response::csv("items.csv", Db::query("SELECT name FROM items ORDER BY id")); }
// @Endpoint("GET", "/api/away")
lyn::Response away(const lyn::Request& r) { return lyn::Response::redirect(r.query("to", "/")); }
`,
});
const s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
try {
  const call = async (fn, args = [], cookie) => { const r = await rpc(s, fn, args, cookie); check(r.status === 200, `${fn} answers`, r.text + s.log.slice(-400)); return r.json?.result ?? {}; };
  const d = await call('database');
  same([d.changed, d.none, d.nothing, d.typed, d.count, d.undone], [1, true, true, 'Cup', 2, 'stop'], 'rows, typed rows and transactions');
  same(d.rows?.map(r => [r.name, r.price, r.sold]), [["Tea's", 6, true], ['Cup', 8, false]], 'structs are filled from rows');
  check(/nowhere/.test(d.failed), 'a statement that fails throws what SQLite says', d.failed);
  check(/Tea's/.test(d.csv) && /Cup/.test(d.csv), 'CSV of a query', d.csv);
  same(await call('models'), { sold: 0, price: 21, refused: true, removed: true }, 'models take only what is fillable');
  const q = await call('queue');
  same([q.ran, q.good?.status, q.same, q.notMine], [2, 'completed', true, true], 'jobs run in the request, once per unique key, and belong to somebody');
  check(String(q.good?.result).includes('HI') && q.bad?.status === 'dead', 'what a job gives, and one that failed', q);
  same((await rpc(s, 'payloads')).json?.result, { ran: 6, got: '"hi";5;null;[1,"2"];"xxxxxxxxx', length: 1200023, broken: { status: 'dead', last_error: 'The job failed', failure: "std::exception: The payload can't be read as JSON, so this wasn't run: what" } }, 'a job gets what was pushed, whatever it is; one that can\'t be read doesn\'t run with nothing');
  check(q.bad?.last_error === 'The job failed' && /nothing to shout/.test(s.log), 'why it failed is in the log of the server only', q.bad?.last_error + s.log);
  const k = await call('keeping');
  same([k.cached, k.left, k.same, k.escapes, k.url, k.gone, k.odd, k.seen], [[1, 2], true, true, false, true, true, false, 1], 'cache, files, session; no way out of the storage folder, no second header in a mail');
  check(JSON.stringify(k.mails).includes('shop@example.org') && k.mails.length === 1, 'mail with its sender', k.mails);
  /* A token counts until its id is in the list of those that don't: storage/, or data/ of an app from before */
  const [mine, other, third] = [await call('tokens', ['']), await call('tokens', ['']), await call('tokens', [''])], id = t => JSON.parse(Buffer.from(t.split('.')[1], 'base64url')).jti;
  same([(await call('tokens', [mine])).id, (await call('tokens', [mine.slice(0, -2)])).id], [7, 0], 'a signed token, and one that was changed');
  fs.mkdirSync(path.join(dir, 'storage'), { recursive: true });
  fs.writeFileSync(path.join(dir, 'storage/revoked-tokens.txt'), JSON.stringify({ [id(mine)]: 4102444800 }));
  same([await call('tokens', [mine]), (await call('tokens', [other])).id], [{ id: 0, why: 'token revoked' }, 7], 'one that counts no more');
  fs.writeFileSync(path.join(dir, 'data/revoked-tokens.txt'), JSON.stringify({ [id(third)]: 4102444800 }));
  same((await call('tokens', [third])).why, 'token revoked', 'the list of an app from before');
  fs.rmSync(path.join(dir, 'data/revoked-tokens.txt'));
  const r = await call('rights');
  same([r.see, r.edit, r.other, r.visitor, r.inside, Object.keys(r.wrong ?? {})], [true, false, false, false, false, ['mail']], 'roles, rules for input, addresses of the network');
  same(await call('unchanged'), { said: 'Perms::assignRole failed, Perms::unassignRole failed', roles: [['staff'], []] }, 'a role that the database doesn\'t give or take is no success');
  check([401, 403].includes((await rpc(s, 'see')).status), 'a visitor is refused');
  const inn = await rpc(s, 'sign_in');
  const cookie = [inn.headers['set-cookie']].flat().map(c => c.split(';')[0]).join('; ');
  same((await rpc(s, 'see', [], cookie)).json?.result, 'seen by 7', 'who is signed in and may, is let in');
  const told = await call('job_of', [q.badId], cookie);
  check(told.status === 'dead' && !JSON.stringify(told).includes('nothing to shout') && !('failure' in told), 'who queued a job sees that it failed, not why', told);
  same((await ask(s, '/api/item/a%20b?q=%C3%A9', { headers: { 'X-Test': 'yes' } })).json, { id: 'a b', q: 'é', agent: 'yes', method: 'GET' }, 'an endpoint reads its request');
  check((await ask(s, '/api/items.csv')).text.includes('Cup'), 'a CSV answer');
  const out = await ask(s, '/api/away?to=https://evil.example/');
  check(!String(out.headers.location ?? '').includes('evil'), 'no redirect to another site', out.headers.location);
} finally { await s.stop(); }
done('API in an app');
