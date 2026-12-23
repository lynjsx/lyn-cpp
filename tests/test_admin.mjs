// The Admin Console: the shared pages and every action of their API, as docs/studio-api.md in lyn-php says (the shape
// of each answer, who may ask, and what an account may hand out).   node tests/test_admin.mjs
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, app, ask, check, done, page, rpc, run, same, scripts, serve, shape, sleep, PORT } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n';
const files = {
  'app/shop.hpp': `#pragma once
${H}
void sell_teas();
`,
  'app/boot.cpp': `#include "shop.hpp"
void sell_teas() {
    using namespace lyn;
    Db::execScript("CREATE TABLE IF NOT EXISTS teas (sku TEXT PRIMARY KEY, name TEXT, stock INTEGER);"
                   "INSERT OR IGNORE INTO teas VALUES ('assam','Assam',10), ('sencha','Sencha',8);");
}
static lyn::Json empty_the_cache(const lyn::Json& args) {
    if (args.str("tag") == "bad") throw lyn::Invalid(lyn::Json::object({{"tag", "No such tag"}}));
    if (args.str("tag") == "worse") throw lyn::RpcError("It is in use", 409);
    return lyn::Json::object({{"got", args}, {"password_hash", "not to be seen"}});
}
void lyn_app_bootstrap(lyn::App&) {
    using namespace lyn;
    Db::exec("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, username TEXT, role TEXT, password_hash TEXT)");
    sell_teas();
    const char *const WHO[][4] = {{"Ada", "ada@example.com", "ada", "admin"}, {"Mia", "mia@example.com", "mia", "member"}, {"Olga", "olga@example.com", "olga", "Owner"}, {"Ops", "ops@example.com", "ops", "operator"}};
    for (int i = 0; i < 4; i++) {
        if (Db::scalarInt("SELECT COUNT(*) FROM users WHERE id = ?", {i + 1})) continue;
        Db::exec("INSERT INTO users VALUES (?,?,?,?,?,?)", {i + 1, WHO[i][0], WHO[i][1], WHO[i][2], WHO[i][3], Auth::hash("the right one")});
    }
    Perms::define("teas.view", "Shop", "May see the teas");
    Perms::defineRole("keeper", "Keeps the shop");
    Perms::grantRole("keeper", {"teas.view", "admin.access", "admin.rbac"});
    Perms::grantRole("big", "teas.edit");
    Perms::denyRole("big", "teas.burn");
    Perms::assignRole("4", "keeper");
    Perms::grantUser("1", "billing.refund");
    Admin::group("Shop", "box", 1, "What is sold");
    Admin::add({.id = "cache.clear", .title = "Empty the cache", .group = "System", .type = "action", .params = "tag, limit:int, dry_run:bool",
                .fields = Json::object({{"limit", Json::object({{"default", 5}})}, {"tag", Json::object({{"placeholder", "all"}})}}), .confirm = "Really?", .danger = true, .run = empty_the_cache});
}
`,
  'ui/pages/Index.lyncpp': `${H}namespace shop {\nlyn::Node Index() {\n    return <main><button permission="teas.edit">Edit</button>{lyn::can("teas.view") ? <b>1</b> : nullptr}</main>;\n}\n}\n`,
  'ui/admin/Actions.lyncpp': `#include "shop.hpp"
#include <map>
namespace shop::admin::billing {
// Every tea of the shop
// @Endpoint("GET", "/api/admin/teas")
// @Admin(title="Teas", type="table", group="Shop", icon="box", order=1, columns="sku, name", fields='{"q": {"label": "Search"}, "sort": {"options": {"name": "Name", "stock": "In stock"}}}')
lyn::Json api_teas(const lyn::Request& r) { return lyn::Db::query("SELECT * FROM teas WHERE name LIKE ? ORDER BY sku", {"%" + r.query("q") + "%"}); }
// @Endpoint("POST", "/api/admin/teas/{sku}")
// @Admin(title="Change a tea", group="Shop", fields='{"stock": {"type": "number", "min": 0}, "note": {"type": "textarea", "required": false}, "active": {"type": "checkbox"}}')
lyn::Json api_change(const lyn::Request& r) {
    const lyn::Json b = r.body();
    lyn::Json errors = lyn::Validator::check(b, lyn::Json::object({{"stock", "max:100"}}));
    if (!errors.empty()) throw lyn::Invalid(errors);
    return lyn::Json::object({{"sku", r.param("sku")}, {"stock", b.integer("stock", -1)}, {"active", b.flag("active")}});
}
// @Endpoint("POST", "/api/admin/teas-csv")
// @Admin(group="Shop", type="import", fields='{"file": {"type": "file"}}')
int api_import() { return 1; }
// @Endpoint("DELETE", "/admin/orders/:id")
// @Auth("admin")
lyn::Json delete_order(const lyn::Request& r) { return lyn::Json::object({{"gone", r.param("id")}}); }
// @Endpoint("POST", "/api/admin/check")
// @Admin(title="Check", type="form", group="Shop", fields='{"name": {"required": false}}')
lyn::Json api_check(const lyn::Request& r) {
    if (r.body().str("name") == "taken") { lyn::Page::status(409); return lyn::Json::object({{"error", "It is taken"}}); }
    lyn::Page::status(422);
    return lyn::Validator::check(r.body(), lyn::Json::object({{"name", "required"}}));
}
// @Endpoint("GET", "/api/admin/export")
// @Admin(title="Export", type="custom", group="Shop")
lyn::Response api_export() { return lyn::Response::csv("teas.csv", lyn::Json::array({lyn::Json::array({"a", 1})})); }

struct Money { double amount; std::string currency; };
LYN_JSON(Money, amount, currency);

// @Admin(title="Refund", type="form", group="Billing", ability="billing.refund", confirm="Refund it?", submitLabel="Refund")
lyn::Json refund(int64_t invoice_id, double amount, const std::string& reason, bool notify, const lyn::Json& meta) {
    return lyn::Json::object({{"invoice_id", invoice_id}, {"amount", amount}, {"reason", reason}, {"notify", notify}, {"meta", meta}});
}
// What C++ says of a parameter: one that may be left out, one with a value of its own, a list and a struct
// @Admin(title="Price it", type="form", group="Billing")
lyn::Json price(const std::vector<std::string>& skus, std::optional<int> discount, const std::string& currency = "EUR", double vat = 21.5, bool round = true, const std::optional<Money>& paid = std::nullopt) {
    return lyn::Json::object({{"skus", skus.size()}, {"discount", discount}, {"currency", currency}, {"vat", vat}, {"round", round}, {"paid", paid ? paid->currency : "nothing"}});
}
// @Admin(type="stats", group="Billing", autoLoad=false)
// @Auth("admin")
std::map<std::string, int> invoice_stats() { return {{"open", 3}}; }
// @Admin(title="Anything", group="Billing", type="form", fields='{"what": {"required": true}}')
lyn::Json anything(const lyn::Json& args) { return args; }
// @Admin(hidden=true)
int not_shown() { return 1; }
// @Admin(title="For keepers", group="Shop")
// @Permission("teas.view")
int for_keepers() { return 7; }
// @Admin(title="Slowly", group="Shop", type="action")
// @RateLimit(2, 60)
int slowly() { return 1; }
// @Admin(title="Breaks", group="Shop", type="action")
int breaks() { throw std::runtime_error("the drawer is stuck"); }
int no_annotation() { return 1; }
}
`,
  'ui/Api.lyncpp': `${H}namespace shop {\n// @Endpoint("GET", "/api/teas")\nlyn::Json api_public() { return lyn::Json::array(); }\n}\n`,
  // what a page calls is callable from the browser: the console calls it as the page does
  'ui/pages/Ops.lyncpp': `${H}namespace shop {
// @Auth("admin")
// @Admin(title="Restock", group="Shop", type="form")
std::string restock(const std::string& sku, int count) { return sku + " +" + std::to_string(count); }
// @Auth("admin")
std::string admin_ping() { return "pong"; }
// @Public
int plain_one() { return 1; }
// @Auth("admin")
lyn::Node Ops() {
    auto n = lyn::state("");
    return <button onClick={[&] { n = restock("assam", 2); admin_ping(); plain_one(); }}>{n}</button>;
}
}
`,
};
const CONFIG = { sources: ['ui'], database: 'database/app.sqlite', auth: { table: 'users' } };
const API = '/_lyn/admin/api/', X = { 'X-Lyn-Admin': '1', 'Content-Type': 'application/json' };
const ui = name => fs.readFileSync(path.join(ROOT, 'runtime/ui', name), 'utf8');
const esc = t => t.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;').replace(/'/g, '&#039;');
const inScript = v => JSON.stringify(v).replace(/[<>&'"]/g, c => (c === '"' ? c : `\\u00${c.charCodeAt(0).toString(16).toUpperCase()}`));
const fill = (file, values) => ui(file).replace(/__[A-Z]+(?:_[A-Z]+)*__/g, k => values[k] ?? k);

let dir = app('admin', files, { ...CONFIG, name: 'Tea & Co' }), s;
const at = (extra = {}) => ({ env: { LYN_JOBS: 'off', ...extra } });
const get = (action, cookie = '', headers = {}) => ask(s, API + action, { headers: { ...X, ...(cookie ? { Cookie: cookie } : {}), ...headers } });
const send = (method, action, body = {}, cookie = '', headers = {}) => ask(s, API + action, { method, headers: { ...X, ...(cookie ? { Cookie: cookie } : {}), ...headers }, body: JSON.stringify(body) });
const post = (action, body, cookie, headers) => send('POST', action, body, cookie, headers);
const invoke = (id, args, cookie) => post('invoke', { id, args }, cookie);
const enter = async (who, password = 'the right one') => (await post('login', { email: who, password })).cookie;
const sql = q => run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', q], { bin: 'sqlite3' });

s = await serve(dir, PORT, at({ LYN_ADMIN_HOSTS: 'admin.test, other.test' }));
try {
  /* ---------------- the pages ---------------- */
  const SAFE = [['cache-control', 'no-store'], ['x-content-type-options', 'nosniff'], ['x-frame-options', 'DENY'], ['content-security-policy', "frame-ancestors 'none'"],
    ['cross-origin-resource-policy', 'same-origin'], ['referrer-policy', 'no-referrer']];
  const values = login => ({ __BASE_JSON__: '"/_lyn/admin"', __ADMIN_TITLE__: esc('Tea & Co Admin'), __ADMIN_PREFIX__: '/_lyn/admin', __LOGIN_JSON__: login });
  const login = await ask(s, '/_lyn/admin/login');
  const LOGIN = JSON.parse(login.text.match(/const LOGIN = (.*);/)?.[1] ?? 'null');
  shape(LOGIN, { studioUrl: 'string', devAccounts: [{ id: 'string', name: 'string', email: 'string', role: 'string' }] }, 'what the sign-in page knows');
  same(LOGIN.devAccounts.map(a => a.name).sort(), ['Ada', 'Olga'], 'one click for administrators, while developing');
  const dataOf = login.text.match(/const LOGIN = (.*);/)?.[1];
  same(login.text, fill('admin-login.html', values(dataOf)), 'the sign-in page is the shared file with its placeholders filled in');
  check(!/[<>&']/.test(dataOf), 'and what it knows is safe in a script', dataOf);
  same((await ask(s, '/_lyn/admin')).text, login.text, 'without a session the console is the sign-in page');
  const head = await ask(s, '/_lyn/admin/login', { method: 'HEAD' });
  same([head.status, head.text], [200, ''], 'HEAD');
  for (const m of ['POST', 'PUT', 'DELETE']) { const r = await ask(s, '/_lyn/admin/login', { method: m }); same([r.status, r.headers.allow], [405, 'GET, HEAD'], `${m} of the sign-in page`); }
  let ada = await enter('ada@example.com');
  const mia = await enter('mia@example.com');
  same(mia, '', 'a member does not sign in to the console');
  const console_ = await ask(s, '/_lyn/admin', { headers: { Cookie: ada } });
  same(console_.text, fill('admin.html', values('')), 'the console is the shared file with its placeholders filled in');
  same([scripts(login.text), scripts(console_.text)], ['', ''], 'the scripts of both are whole');
  for (const [name, r] of [['sign-in', login], ['console', console_], ['API', await get('schema')]]) for (const [h, v] of SAFE) same(r.headers[h], v, `${name}: ${h}`);
  same((await ask(s, '/_lyn/admin/', { headers: { Cookie: ada } })).status, 200, 'with a / behind it');
  same((await ask(s, '/_lyn/admin/nothing', { headers: { Cookie: ada } })).status, 404, 'no other pages');
  same((await ask(s, '/_lyn/admin', { method: 'POST', headers: { Cookie: ada } })).headers.allow, 'GET, HEAD', 'no POST to the page');

  /* ---------------- who may ask ---------------- */
  for (const host of ['localhost', 'LOCALHOST:8080', 'app.localhost', '127.0.0.1:1', '[::1]:80', 'admin.test:99', 'other.test']) same((await get('schema', ada, { Host: host })).status, 200, `Host: ${host}`);
  for (const host of ['evil.test', '192.168.1.9', 'localhost.evil.test', 'admin.test.evil.test']) { const r = await get('schema', ada, { Host: host }); same([r.status, r.json?.ok, typeof r.json?.error], [403, false, 'string'], `Host: ${host} is refused`); }
  const ALL = [['GET', 'schema'], ['GET', 'docs'], ['GET', 'rbac'], ['GET', 'rbac/inspect?userId=1'], ['POST', 'invoke'], ['POST', 'rbac/roles'], ['DELETE', 'rbac/roles'], ['POST', 'rbac/groups'],
    ['DELETE', 'rbac/groups'], ['POST', 'rbac/permissions'], ['DELETE', 'rbac/permissions']];
  for (const [m, a] of ALL) {
    same((await send(m, a, {}, '')).json, { ok: false, error: 'Unauthenticated' }, `${m} ${a} without a session`);
    for (const [what, h] of [['without X-Lyn-Admin', { 'X-Lyn-Admin': '' }], ['from another site', { 'Sec-Fetch-Site': 'cross-site' }], ['from the same site, another origin', { 'Sec-Fetch-Site': 'same-site' }], ['with another Origin', { Origin: 'http://localhost:1' }]]) {
      const r = await send(m, a, {}, ada, h);
      same([r.status, r.json?.ok], [403, false], `${m} ${a} ${what}`);
    }
    same((await send(m, a, {}, ada, { 'X-Forwarded-For': '9.9.9.9' })).status, 403, `${m} ${a} through a proxy while developing`);
  }
  same((await send('GET', 'schema', {}, ada, { 'Sec-Fetch-Site': 'same-origin', Host: 'localhost:9', Origin: 'http://localhost:9' })).status, 200, 'the page itself may');
  for (const [m, a, allow] of [['POST', 'schema', 'GET'], ['GET', 'invoke', 'POST'], ['POST', 'docs', 'GET'], ['GET', 'login', 'POST'], ['GET', 'logout', 'POST'], ['GET', 'dev-login', 'POST'], ['POST', 'rbac', 'GET'],
    ['GET', 'rbac/roles', 'POST, DELETE'], ['PUT', 'rbac/groups', 'POST, DELETE'], ['GET', 'rbac/permissions', 'POST, DELETE'], ['POST', 'rbac/inspect', 'GET']]) {
    const r = await ask(s, API + a, { method: m, headers: { ...X, Cookie: ada } });
    same([r.status, r.headers.allow, r.json?.ok], [405, allow, false], `${m} ${a}`);
  }
  same([(await get('nothing', ada)).status, (await get('nothing', ada)).json], [404, { ok: false, error: 'Unknown admin API endpoint' }], 'no other actions');
  same((await get('rbac/nothing', ada)).status, 404, 'none under rbac either');

  /* ---------------- signing in ---------------- */
  const ok = await post('login', { email: 'ADA@example.com', password: 'the right one' });
  same([ok.status, ok.json], [200, { ok: true, user: { id: 1, name: 'Ada', email: 'ada@example.com', role: 'admin' } }], 'an administrator signs in');
  same((await post('login', { username: 'olga', password: 'the right one' })).json?.user?.name, 'Olga', 'with the user name too, and as an owner');
  same((await rpc(s, 'shop.admin_ping', [], ok.cookie)).json?.result, 'pong', 'and is signed in to the app as well');
  same([(await post('login', { email: 'ada@example.com' })).status, (await post('login', { password: 'x' })).status], [422, 422], 'both fields are needed');
  const wrong = await post('login', { email: 'ada@example.com', password: 'wrong' }), nobody = await post('login', { email: 'nobody@example.com', password: 'wrong' });
  same([wrong.status, wrong.json, nobody.status], [401, nobody.json, 401], 'a wrong password and no such account look the same');
  same((await post('login', { email: 'mia@example.com', password: 'the right one' })).status, 403, 'a member is no administrator');
  for (const a of ['login', 'logout', 'dev-login']) same((await ask(s, API + a, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}' })).status, 403, `${a} needs its header`);
  const off = await post('logout', {}, ok.cookie);
  same([off.status, off.json, (await get('schema', ok.cookie)).status], [200, { ok: true }, 401], 'signing out');
  same([(await post('dev-login', {})).status, (await post('dev-login', { id: 2 })).status, (await post('dev-login', { id: 77 })).status], [422, 403, 403], 'one-click sign-in wants an administrator');
  same((await post('dev-login', { id: '3' })).json, { ok: true, user: { id: 3, name: 'Olga', email: 'olga@example.com', role: 'Owner' } }, 'and gives one');
  const signedIn = await enter('olga@example.com');
  await sql("UPDATE users SET password_hash = password_hash || 'x' WHERE id = 3");
  same((await get('schema', signedIn)).status, 401, 'another password ends the session');
  await sql("UPDATE users SET role = 'member' WHERE id = 1");
  same([(await get('schema', ada)).status, (await get('schema', ada)).json], [403, { ok: false, error: 'Forbidden' }], 'who is no administrator any more is out at once');
  const forbidden = await ask(s, '/_lyn/admin', { headers: { Cookie: ada } });
  const reason = forbidden.text.match(/<p>(.*)<\/p>/)?.[1];
  same([forbidden.status, forbidden.text], [403, fill('admin-forbidden.html', { ...values(''), __REASON__: reason })], 'and is told on the shared page');
  await sql("UPDATE users SET role = 'admin' WHERE id = 1");

  await s.stop(); // (ten sign-ins a minute are the most)
  s = await serve(dir, PORT, at());
  ada = await enter('ada@example.com');

  /* ---------------- schema ---------------- */
  const { json: schema } = await get('schema', ada);
  shape(schema, { ok: 'boolean', title: 'string', prefix: 'string', rpcPath: 'string', studioUrl: 'string', mode: 'string', loggedIn: 'boolean', loginAvailable: 'boolean', user: { id: 'number', name: 'string', email: 'string', role: 'string' },
    framework: { name: 'string', id: 'string', lang: 'string', version: 'string', fileExt: 'string', runtime: 'string', runtimeVersion: 'string', componentsRepo: 'string', keywords: ['string'] },
    features: ['string'], text: 'object', rbacSummary: { permissions: 'number', roles: 'number', groups: 'number' }, counts: { total: 'number', groups: 'number', endpoints: 'number', rpcs: 'number', adminRpcs: 'number', byType: 'object' },
    groups: [{ name: 'string', slug: 'string', icon: 'string', order: 'number', description: 'string', count: 'number', types: 'object' }],
    items: [{ id: 'string', kind: 'string', group: 'string', groupSlug: 'string', groupOrder: 'any', type: 'string', title: 'string', description: 'string', icon: 'string', order: 'number', ability: 'any', method: 'string', path: 'any', fn: 'string',
      placeholders: 'object', hasUpload: 'boolean', columns: 'object', attributes: 'object', source: 'string', confirm: 'any', danger: 'boolean', autoLoad: 'boolean', submitLabel: 'string', discovery: 'string', params: 'object' }] }, 'schema');
  same([schema.title, schema.prefix, schema.rpcPath, schema.mode, schema.loggedIn, schema.loginAvailable], ['Tea & Co Admin', '/_lyn/admin', '/_lyn/rpc', 'dev-loopback', true, true], 'the console itself');
  same(schema.features, ['groups', 'login', 'devLogin', 'rbac', 'rbac.inspect', 'docs', 'csv.import', 'csv.export'], 'every feature');
  const wanted = [...new Set([...ui('admin.html').matchAll(/\bT\('(\w+)'/g)].map(m => m[1]))].sort();
  check(wanted.length > 5 && wanted.every(k => schema.text[k]), 'every text the page asks for', wanted.filter(k => !schema.text[k]));
  const item = title => schema.items.find(i => i.title === title), param = (title, name) => item(title)?.params.find(p => p.name === name);
  same(schema.items.map(i => i.id).sort(), ['admin_rpc:shop.admin.billing.anything', 'admin_rpc:shop.admin.billing.breaks', 'admin_rpc:shop.admin.billing.invoice_stats', 'admin_rpc:shop.admin.billing.price', 'admin_rpc:shop.admin.billing.refund', 'admin_rpc:shop.admin.billing.slowly',
    'endpoint:DELETE:/admin/orders/{id}', 'endpoint:GET:/api/admin/export', 'endpoint:GET:/api/admin/teas', 'endpoint:POST:/api/admin/check', 'endpoint:POST:/api/admin/teas-csv', 'endpoint:POST:/api/admin/teas/{sku}',
    'registered:cache.clear', 'rpc:shop.admin_ping', 'rpc:shop.restock'], 'what is shown: @Admin, the names and addresses of administrators, Admin::add(); nothing hidden or public');
  same(schema.counts, { total: 15, groups: schema.groups.length, endpoints: 6, rpcs: 2, adminRpcs: 7, byType: schema.counts.byType }, 'the counts');
  same(Object.values(schema.counts.byType).reduce((a, b) => a + b, 0), 15, 'by type');
  same([schema.groups[0].name, schema.groups[0].slug, schema.groups[0].icon, schema.groups[0].order, schema.groups[0].description], ['Shop', 'shop', 'box', 1, 'What is sold'], 'Admin::group() comes first');
  const teas = item('Teas');
  same([teas.kind, teas.type, teas.method, teas.path, teas.columns, teas.autoLoad, teas.submitLabel, teas.discovery, teas.description, teas.source, teas.icon], ['endpoint', 'table', 'GET', '/api/admin/teas', ['sku', 'name'], true, 'Load', 'attribute', 'Every tea of the shop', 'ui/admin/Actions.lyncpp:7', 'box'], 'an endpoint with @Admin');
  same(param('Teas', 'sort'), { name: 'sort', label: 'Sort', valueType: 'string', input: 'select', source: 'query', required: false, nullable: false, default: '', placeholder: '', help: '',
    options: [{ value: 'name', label: 'Name' }, { value: 'stock', label: 'In stock' }], min: null, max: null, step: null, rows: 3 }, 'a field with a choice');
  same(item('Change a tea').params.map(p => [p.name, p.valueType, p.input, p.source, p.required, p.default]), [['sku', 'string', 'text', 'path', true, null], ['stock', 'int', 'number', 'body', true, null], ['note', 'string', 'textarea', 'body', false, ''], ['active', 'bool', 'checkbox', 'body', false, false]], 'its fields');
  same([item('Change a tea').placeholders, param('Change a tea', 'stock').min, param('Change a tea', 'stock').step], [['sku'], 0, '1'], 'the placeholders and limits');
  same([schema.items.find(i => i.id.endsWith('teas-csv')).hasUpload, schema.items.find(i => i.id.endsWith('teas-csv')).params[0].source, schema.items.find(i => i.id.endsWith('teas-csv')).submitLabel], [true, 'file', 'Import CSV'], 'an upload');
  same(item('Refund').params.map(p => [p.name, p.valueType, p.input, p.source, p.required, p.step]), [['invoice_id', 'int', 'number', 'arg', true, '1'], ['amount', 'float', 'number', 'arg', true, 'any'], ['reason', 'string', 'textarea', 'arg', true, null], ['notify', 'bool', 'checkbox', 'arg', false, null], ['meta', 'array', 'json', 'arg', true, null]], 'the parameters of a function');
  same([item('Refund').confirm, item('Refund').submitLabel, item('Refund').ability, item('Refund').danger], ['Refund it?', 'Refund', 'billing.refund', false], 'what @Admin says');
  const order = schema.items.find(i => i.method === 'DELETE');
  same([order.discovery, order.type, order.danger, order.group, order.ability, order.confirm, order.attributes.includes('// @Auth("admin")')], ['convention', 'action', true, 'Orders', 'admin', 'Are you sure you want to run Delete Order?', true], 'one without @Admin gets what its name and address say');
  same([item('Empty the cache').discovery, item('Empty the cache').params.map(p => [p.name, p.valueType, p.default, p.placeholder])], ['registered', [['tag', 'string', null, 'all'], ['limit', 'int', 5, ''], ['dry_run', 'bool', false, '']]], 'Admin::add()');
  same([item('Empty the cache').kind, item('Refund').icon, schema.groups.find(g => g.name === 'Billing').icon], ['admin_rpc', '', ''], 'a registered one runs like any function of the console, and what has no icon says so with ""');
  same([item('Invoice Stats').autoLoad, item('Restock').fn, item('Restock').kind], [false, 'shop.restock', 'rpc'], 'autoLoad=false, and the name the page calls');

  /* ---------------- invoke ---------------- */
  const done1 = await invoke(item('Refund').id, { invoice_id: 7, amount: 12.5, reason: 'broken', meta: { a: [1] } }, ada);
  shape(done1.json, { ok: 'boolean', status: 'number', result: 'object', durationMs: 'number' }, 'invoke');
  same([done1.status, done1.json.ok, done1.json.status, done1.json.result], [200, true, 200, { invoice_id: 7, amount: 12.5, reason: 'broken', notify: false, meta: { a: [1] } }], 'a function with named values');
  const missing = await invoke(item('Refund').id, { invoice_id: '', amount: 'much', notify: 'yes' }, ada);
  same([missing.status, missing.json.ok, missing.json.status, Object.keys(missing.json.errors).sort(), missing.json.errors.invoice_id], [422, false, 422, ['amount', 'invoice_id', 'meta', 'notify', 'reason'], ['Invoice Id is required.']], 'what is missing or wrong, by field');
  same((await invoke(teas.id, { q: 'enc' }, ada)).json.result, [{ sku: 'sencha', name: 'Sencha', stock: 8 }], 'a GET endpoint gets its query');
  same((await invoke(item('Change a tea').id, { sku: 'a b/c', stock: 4, active: true }, ada)).json.result, { sku: 'a b/c', stock: 4, active: true }, 'a POST endpoint its address and body');
  const tooMany = await invoke(item('Change a tea').id, { sku: 'x', stock: 400 }, ada);
  same([tooMany.status, Object.keys(tooMany.json.errors ?? {})], [422, ['stock']], 'what lyn::Validator finds stands beside its field');
  const mine = [await invoke(item('Check').id, {}, ada), await invoke(item('Check').id, { name: 'taken' }, ada)];
  same(mine.map(r => [r.status, r.json.ok, r.json.error, r.json.errors, 'result' in r.json]), [[422, false, 'This field is required.', { name: ['This field is required.'] }, false], [409, false, 'It is taken', undefined, false]], 'an endpoint that answers with a status of its own');
  same((await invoke(order.id, { id: '12' }, ada)).json.result, { gone: '12' }, 'an address with :id');
  const csv = await invoke(item('Export').id, {}, ada);
  same([csv.status, /^text\/csv/.test(csv.headers['content-type']), csv.headers['content-disposition'], typeof csv.json?.result], [200, false, undefined, 'string'], 'a file stays an answer of the console');
  same((await invoke(item('Anything').id, { what: 'x', more: 1 }, ada)).json.result, { what: 'x', more: 1 }, 'const lyn::Json& args gets everything');
  const reg = await invoke('registered:cache.clear', { tag: 'pages' }, ada);
  same([reg.json.result, reg.text.includes('not to be seen')], [{ got: { tag: 'pages', limit: 5, dry_run: false } }, false], 'a registered function, without what looks like a password');
  same([(await invoke('registered:cache.clear', { tag: 'bad' }, ada)).json.errors, (await invoke('registered:cache.clear', { tag: 'worse' }, ada)).status], [{ tag: ['No such tag'] }, 409], 'and its errors');
  same([(await invoke(item('Restock').id, { sku: 'assam', count: 3 }, ada)).json.result, (await rpc(s, 'shop.restock', { sku: 'assam', count: 4 }, ada)).json?.result], ['assam +3', 'assam +4'], 'a function of the browser, here and at /_lyn/rpc with names');
  same((await rpc(s, 'shop.plain_one', { a: 1 }, ada)).status, 422, 'names only where the function has them');
  same([(await post('invoke', {}, ada)).status, (await invoke('rpc:shop.plain_one', {}, ada)).status, (await invoke('admin_rpc:shop.admin.billing.not_shown', {}, ada)).status], [400, 404, 404], 'only what is shown can be run');
  same((await post('invoke', { fn: 'shop.plain_one', args: {} }, ada)).status, 400, 'and never by the name of a function');
  const slow = []; for (let i = 0; i < 3; i++) slow.push(await invoke(item('Slowly').id, {}, ada));
  same([slow.map(r => r.status), Number(slow[2].headers['retry-after']) > 0], [[200, 200, 429], true], '@RateLimit counts here too');

  same(item('Price it').params.map(p => [p.name, p.valueType, p.input, p.required, p.nullable, p.default]), [['skus', 'array', 'json', true, false, null], ['discount', 'int', 'number', false, true, null], ['currency', 'string', 'text', false, false, 'EUR'],
    ['vat', 'float', 'number', false, false, 21.5], ['round', 'bool', 'checkbox', false, false, true], ['paid', 'array', 'json', false, true, null]], 'what C++ says of the parameters: their defaults, std::optional, lists and structs');
  same((await invoke(item('Price it').id, { skus: ['a', 'b'] }, ada)).json.result, { skus: 2, discount: null, currency: 'EUR', vat: 21.5, round: true, paid: 'nothing' }, 'what is left out has the value C++ gives it');
  same((await invoke(item('Price it').id, { skus: [], discount: 5, currency: 'PHP', vat: 12, round: false, paid: { amount: 1, currency: 'USD' } }, ada)).json.result, { skus: 0, discount: 5, currency: 'PHP', vat: 12, round: false, paid: 'USD' }, 'and what is there its own');
  const wrongStruct = await invoke(item('Price it').id, { skus: 'one', paid: { amount: 'much' } }, ada);
  same([wrongStruct.status, wrongStruct.json.error?.startsWith('skus has to be ')], [422, true], `a text where a list belongs, and of two mistakes the first: ${wrongStruct.json.error}`);
  const broke = await invoke(item('Breaks').id, {}, ada);
  same([broke.status, broke.json.ok, broke.json.status], [500, false, 500], 'an exception is an answer, not the end of the server');

  /* ---------------- an account that isn't an administrator's ---------------- */
  const ops = await enter('ops@example.com'), KEEPERS = 'admin_rpc:shop.admin.billing.for_keepers';
  const his = (await get('schema', ops)).json;
  same([his.items.some(i => i.title === 'For keepers'), his.items.some(i => i.title === 'Refund'), his.items.some(i => i.title === 'Restock'), his.items.some(i => i.title === 'Teas')], [true, false, false, true], 'with admin.access an account sees what it may use');
  same([(await invoke(KEEPERS, {}, ops)).json.result, (await invoke(item('Refund').id, {}, ops)).status, (await invoke(item('Restock').id, {}, ops)).status], [7, 403, 403], 'and runs only that');
  same((await invoke(KEEPERS, {}, ada)).status, 403, 'an administrator without the permission of a function neither sees it nor gets past it');

  /* ---------------- Access Control ---------------- */
  const { json: rbac } = await get('rbac', ada);
  shape(rbac, { ok: 'boolean', dbAvailable: 'boolean', permissions: [{ key: 'string', label: 'string', category: 'string', description: 'string', isCustom: 'boolean', sources: 'object' }],
    roles: [{ id: 'number', name: 'string', slug: 'string', description: 'string', isSystem: 'boolean', permissions: 'object', permissionCount: 'number', groupIds: 'object', groupCount: 'number' }], groups: 'object', users: [{ id: 'string', name: 'string', email: 'string', role: 'string' }] }, 'rbac');
  same(Object.keys(rbac.users[0]), ['id', 'name', 'email', 'role'], 'accounts without anything else of their row');
  const perm = key => rbac.permissions.find(p => p.key === key);
  same([perm('teas.view').category, perm('teas.view').description, perm('teas.view').sources.map(x => [x.kind, x.component, x.file, typeof x.line]).sort()],
    ['Shop', 'May see the teas', [['function_attr', 'for_keepers', 'ui/admin/Actions.lyncpp', 'number'], ['jsx_flow', 'Index', 'ui/pages/Index.lyncpp', 'number']]], 'where a permission is asked for');
  same([perm('teas.edit').sources[0].kind, perm('teas.edit').sources[0].tag, perm('teas.edit').label, perm('teas.edit').category], ['jsx_tag', '<button permission>', 'Teas — Edit', 'Teas'], 'in a tag');
  const role = body => post('rbac/roles', body, ada), group = body => post('rbac/groups', body, ada);
  const made = await role({ name: 'Sprint Auditor', description: 'Reads', permissions: ['teas.view', 'TEAS.VIEW ', 'reports.*'] });
  same([made.status, made.json.role.slug, made.json.role.name, made.json.role.permissions, made.json.role.permissionCount], [200, 'sprint_auditor', 'Sprint Auditor', ['reports.*', 'teas.view'], 2], 'a new role');
  const rid = made.json.role.id;
  same([(await role({ name: 'Sprint auditor' })).status, (await role({ name: ' ' })).status, (await role({ id: 999, name: 'x' })).status, (await role({ name: 'x', permissions: ['a b'] })).status, (await role({})).status], [422, 422, 422, 422, 400], 'what can\'t be a role');
  const g1 = await group({ name: 'Night Shift', roleIds: [rid], memberIds: ['2'] });
  shape(g1.json, { ok: 'boolean', group: { id: 'number', name: 'string', slug: 'string', description: 'string', roleIds: ['number'], memberIds: ['string'], roles: [{ id: 'number', slug: 'string', name: 'string', permissionCount: 'number' }], effectivePermissions: ['string'], memberCount: 'number' } }, 'rbac/groups');
  const inspect = async (id, check_ = '') => (await get(`rbac/inspect?userId=${id}${check_ ? `&check=${encodeURIComponent(check_)}` : ''}`, ada)).json;
  const seen = await inspect(2, 'reports.sales|nothing');
  shape(seen, { ok: 'boolean', user: { id: 'string', name: 'string', email: 'string', role: 'string' }, roles: [{ id: 'number', slug: 'string', name: 'string', sources: ['string'], permissions: ['string'] }], groups: [{ id: 'number', slug: 'string', name: 'string' }], permissions: ['string'], check: { key: 'string', allowed: 'boolean' } }, 'rbac/inspect');
  same([seen.user, seen.roles[0].sources, seen.check, seen.permissions.includes('teas.view')], [{ id: '2', name: 'Mia', email: 'mia@example.com', role: 'member' }, ['group: Night Shift'], { key: 'reports.sales|nothing', allowed: true }, true], 'what Mia may do');
  same([(await get('rbac/inspect', ada)).status, (await inspect(1)).check], [400, undefined], 'whom?');
  const moved = await role({ id: rid, name: 'Auditor', slug: 'auditor', permissions: ['teas.view'] });
  same([moved.json.role.id, moved.json.role.slug, (await inspect(2)).roles.map(r => r.slug)], [rid, 'auditor', ['auditor']], 'a role with another slug stays with its groups');
  const big = rbac.roles.find(r => r.slug === 'big');
  await role({ id: big.id, name: 'Big', permissions: ['teas.edit', 'teas.*'] });
  await group({ id: g1.json.group.id, name: 'Night Shift', roleIds: [big.id], memberIds: ['2'] });
  same([(await inspect(2, 'teas.pour')).check.allowed, (await inspect(2, 'teas.burn')).check.allowed], [true, false], 'what code denies to a role stays denied after it is saved here');
  same([(await group({ id: g1.json.group.id, name: 'N', roleIds: [12345] })).status, (await group({ name: 'night shift' })).status, (await group({ id: 77, name: 'x' })).status], [422, 422, 422], 'what can\'t be a group');
  const before = (await get('rbac', ada)).json.groups;
  for (const bad of [12345, 0, -1, String(rid) + 'x', ` ${rid}`, `+${rid}`, 'abc', '', '99999999999999999999', 9007199254740993, '__proto__']) {
    const r = await group({ id: g1.json.group.id, name: 'Changed', roleIds: [rid, bad], memberIds: [] }), made = await group({ name: `With ${bad}`, roleIds: [bad] });
    check(r.status === 422 && made.status === 422 && r.json.ok === false && /^Role #.* not found\.$/.test(r.json.error), `a role that isn't there: ${JSON.stringify(bad)}`, `${r.status} ${r.text} ${made.status} ${made.text}`);
  }
  same((await get('rbac', ada)).json.groups, before, 'and no group was changed or made');
  for (const id of [999, '999']) {
    same((await role({ id, name: 'x', permissions: ['teas.view'] })).json, { ok: false, error: 'Role #999 not found.' }, `no role ${JSON.stringify(id)}`);
    same((await group({ id, name: 'x', roleIds: [rid], memberIds: ['2'] })).json, { ok: false, error: 'User group #999 not found.' }, `no group ${JSON.stringify(id)}`);
  }
  same((await get('rbac', ada)).json.groups, before, 'and nothing was changed for these either');
  // Another process takes the role away while this one is about to give it
  const doomed = (await role({ name: 'Doomed' })).json.role.id, other = spawn('sqlite3', ['-batch', path.join(dir, 'database/app.sqlite')], { stdio: ['pipe', 'pipe', 'inherit'] });
  other.stdin.write("BEGIN IMMEDIATE;\nDELETE FROM lyn_roles WHERE name = 'doomed';\nSELECT 'has it';\n");
  await new Promise(r => other.stdout.once('data', r));
  const late = group({ id: g1.json.group.id, name: 'Changed', roleIds: [doomed], memberIds: [] });
  await sleep(700);
  other.stdin.end('COMMIT;\n');
  same([(await late).status, (await late).json?.error, (await get('rbac', ada)).json.groups], [422, `Role #${doomed} not found.`, before], 'a role is looked up and given in one transaction');
  same((await group({ id: g1.json.group.id, name: 'Night Shift', roleIds: [String(big.id)], memberIds: ['2'] })).json?.group?.roleIds, [big.id], 'an id as text is one');
  // Without one of the tables nothing can be said about who may what, and nothing is changed
  for (const table of ['lyn_role_permissions', 'lyn_rbac_group_roles', 'lyn_rbac_groups', 'lyn_rbac_group_members', 'lyn_roles']) {
    const was = (await sql('SELECT * FROM lyn_roles ORDER BY name; SELECT * FROM lyn_rbac_groups')).out;
    await sql(`ALTER TABLE ${table} RENAME TO away`);
    const got = [await get('rbac', ada), await get('rbac/inspect?userId=2', ada), await group({ id: g1.json.group.id, name: 'Changed' }), await send('DELETE', 'rbac/groups', { id: g1.json.group.id }, ada)];
    if (!/group/.test(table) || table === 'lyn_rbac_group_roles') got.push(await role({ id: rid, name: 'Changed' }), await send('DELETE', 'rbac/roles', { id: rid }, ada));
    await sql(`ALTER TABLE away RENAME TO ${table}`);
    same([got.map(r => [r.status, r.json?.ok, typeof r.json?.error]), (await sql('SELECT * FROM lyn_roles ORDER BY name; SELECT * FROM lyn_rbac_groups')).out], [got.map(() => [500, false, 'string']), was], `${table} can't be read`);
  }
  const custom = await post('rbac/permissions', { key: ' Billing.Export_Invoices ', category: 'Money' }, ada);
  same([custom.json.permission.key, custom.json.permission.label, custom.json.permission.category, custom.json.permission.isCustom, custom.json.permission.sources[0].kind], ['billing.export_invoices', 'Billing — Export Invoices', 'Money', true, 'custom'], 'a permission of its own');
  for (const key of ['', 'has space', '*', '.x', 'a|b', '<b>', 'x'.repeat(200)]) same((await post('rbac/permissions', { key }, ada)).status, 422, `no permission: ${key.slice(0, 12) || 'nothing'}`);
  same([(await send('DELETE', 'rbac/permissions', { key: 'billing.export_invoices' }, ada)).json, (await send('DELETE', 'rbac/permissions', { key: 'teas.view' }, ada)).json], [{ ok: true, deleted: true }, { ok: true, deleted: false }], 'only what was made here can be removed');

  // Ops holds admin.rbac, teas.view and admin.access, and no more
  const asOps = (method, action, body) => send(method, action, body, ops);
  const names = async r => { r = await r; return [r.status, /'([^']+)' permission/.exec(r.json?.error)?.[1]]; };
  const keeper = rbac.roles.find(r => r.slug === 'keeper');
  same(await names(asOps('POST', 'rbac/roles', { name: 'Mine', permissions: ['teas.view'] })), [200, undefined], 'with admin.rbac an account hands out what it holds');
  same(await names(asOps('POST', 'rbac/roles', { id: keeper.id, name: 'Keeper', permissions: ['teas.view', 'admin.access', 'admin.rbac', '*'] })), [403, '*'], 'but not everything');
  same(await names(asOps('POST', 'rbac/roles', { name: 'Up', permissions: ['teas.*'] })), [403, 'teas.*'], 'nor a pattern');
  same(await names(asOps('POST', 'rbac/roles', { id: big.id, name: 'Big', permissions: [] })), [403, 'teas.*'], 'nor may it take away what it lacks');
  same(await names(asOps('DELETE', 'rbac/roles', { id: big.id })), [403, 'teas.*'], 'or delete such a role');
  same(await names(asOps('POST', 'rbac/groups', { name: 'Us', roleIds: [big.id], memberIds: ['4'] })), [403, 'teas.*'], 'or join a group with one');
  same(await names(asOps('POST', 'rbac/groups', { id: g1.json.group.id, name: 'N', roleIds: [], memberIds: [] })), [403, 'teas.*'], 'or change a group that has one');
  same(await names(asOps('DELETE', 'rbac/groups', { id: g1.json.group.id })), [403, 'teas.*'], 'or delete it');
  same(await names(asOps('POST', 'rbac/permissions', { key: 'admin.all' })), [403, 'admin.all'], 'or make up a permission');
  await sql("INSERT INTO lyn_role_permissions VALUES ('keeper','teas.*','allow')");
  same(await names(asOps('POST', 'rbac/roles', { name: 'Teas', permissions: ['teas.*'] })), [200, undefined], 'a pattern it holds it can give');
  await sql("INSERT INTO lyn_user_permissions VALUES ('4','teas.burn','deny')");
  same(await names(asOps('POST', 'rbac/roles', { name: 'Teas 2', permissions: ['teas.*'] })), [403, 'teas.*'], 'but not with something in it that it is denied');
  await sql("INSERT INTO lyn_role_permissions VALUES ('keeper','*','allow')");
  same(await names(asOps('POST', 'rbac/roles', { name: 'Teas 3', permissions: ['teas.*'] })), [200, undefined], 'an account that holds everything (*) hands out everything');
  await sql("DELETE FROM lyn_role_permissions WHERE role_name = 'keeper' AND permission_name = '*'");
  await sql("DELETE FROM lyn_role_permissions WHERE role_name = 'keeper' AND permission_name = 'admin.rbac'");
  for (const [m, a] of ALL.filter(x => x[1].startsWith('rbac'))) same((await send(m, a, {}, ops)).json?.error, "Access Control is for administrators and accounts with the 'admin.rbac' permission.", `${m} ${a} without admin.rbac`);
  same([(await send('DELETE', 'rbac/groups', { id: g1.json.group.id }, ada)).json, (await send('DELETE', 'rbac/groups', { id: g1.json.group.id }, ada)).json, (await send('DELETE', 'rbac/roles', { id: rid }, ada)).json, (await send('DELETE', `rbac/roles?id=${big.id}`, {}, ada)).json,
    (await send('DELETE', 'rbac/roles', {}, ada)).status, (await send('DELETE', 'rbac/groups', {}, ada)).status], [{ ok: true, deleted: true }, { ok: true, deleted: false }, { ok: true, deleted: true }, { ok: true, deleted: true }, 400, 400], 'deleting');
  same((await inspect(2)).roles, [], 'and nobody has the role any more');
  // A page that is still open names a role by its id: the next one made gets another
  const first = (await role({ name: 'First' })).json.role.id;
  await send('DELETE', 'rbac/roles', { id: first }, ada);
  // (also when it was made by the app, not here)
  await sql("INSERT INTO lyn_roles (name) VALUES ('by_code'), ('by_code_too')");
  const byCode = Math.max(...(await get('rbac', ada)).json.roles.map(r => r.id));
  for (const r of (await get('rbac', ada)).json.roles.filter(r => r.slug.startsWith('by_code'))) await send('DELETE', 'rbac/roles', { id: r.id }, ada);
  const next = (await role({ name: 'Next' })).json.role.id, all = (await get('rbac', ada)).json.roles;
  same([next > first && next > byCode, (await role({ id: first, name: 'Changed' })).json, all.find(r => r.id === next)?.slug], [true, { ok: false, error: `Role #${first} not found.` }, 'next'], 'the id of a deleted role is not used again');
  check((await sql("SELECT actor || ' ' || action || ' ' || target FROM lyn_permission_audit")).out.includes('ada@example.com delete_role auditor'), 'who changed what is written down');

  /* ---------------- docs ---------------- */
  const { json: docs } = await get('docs', ada);
  same(docs.sections.map(x => x.id), ['quickstart', 'discovery', 'attributes', 'groups', 'types', 'fields', 'csv', 'rbac', 'security'], 'the Docs tab has its nine sections');
  shape(docs, { ok: 'boolean', sections: [{ id: 'string', label: 'string', icon: 'string', keywords: 'any', html: 'string' }] }, 'docs');
  const known = /^(icon:[\w-]+:\d+|copy|prefix|rpcPath|mode|count:(total|endpoints|groups|rpcsAll)|widget:discoveryRows)$/;
  for (const x of docs.sections) {
    const odd = [...x.html.matchAll(/\{\{([^{}]*)\}\}/g)].map(m => m[1]).filter(t => /^[a-z][\w:-]*$/i.test(t) && !known.test(t)) /* {{"ok", true}} is C++ */;
    check(!odd.length && !/<\?php|#\[|\$this|-&gt;query\(|\bfunc \w+\(ctx|LynVal|lyn_obj_|\.lync\b|admin_register/.test(x.html), `${x.id} is about C++, with the page's own tokens`, odd);
  }

  /* ---------------- guessing ---------------- */
  const tries = [];
  for (let i = 0; i < 12; i++) tries.push(await post('login', { email: 'ada@example.com', password: `guess ${i}` }));
  const last = tries.at(-1);
  same([last.status, Number(last.headers['retry-after']) > 0, /^Too many login attempts\. Try again in \d+s\.$/.test(last.json?.error)], [429, true, true], 'guessing passwords is slowed down');
} finally { await s.stop(); }

/* ---------------- the samples of the Docs tab are an app ---------------- */
const samples = {};
for (const { html } of JSON.parse(fs.readFileSync(path.join(ROOT, 'runtime/port/admin-docs.json'), 'utf8')).sections)
  for (const [, code] of html.matchAll(/<pre>([^]*?)<\/pre>/g)) {
    const text = code.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&#x27;/g, "'").replace(/&amp;/g, '&'), file = /^\/\/ ((?:app|ui)\/\S+)\n/.exec(text)?.[1];
    if (file) samples[file] = (samples[file] ?? H) + text;
  }
same(Object.keys(samples).length, 12, 'the files in the Docs tab');
const compiled = await run(['check', app('admin-docs', { 'ui/pages/Index.lyncpp': page('Index', '    return <p>x</p>;'), ...samples,
  // the role that gives what the sample page asks for
  'app/roles.cpp': `${H}void sample_roles();\nvoid sample_roles() { lyn::Perms::grantRole("lead", "*"); }\n` }, CONFIG)]);
same(compiled.code, 0, `they compile: ${compiled.out}`);

/* ---------------- LYN_ADMIN_PASSWORD, and a live site ---------------- */
const KEY = { APP_KEY: 'k'.repeat(48) }, LIVE = { ...KEY, LYN_ENV: 'production' };
const HASH = (await sql('SELECT password_hash FROM users WHERE id = 1')).out.trim();
for (const [what, env, who, password] of [['LYN_ADMIN_PASSWORD', { LYN_ADMIN_PASSWORD: 'the operator', LYN_ADMIN_EMAIL: 'Boss@Example.com' }, 'boss@example.com', 'the operator'], ['LYN_ADMIN_PASSWORD_HASH', { LYN_ADMIN_PASSWORD_HASH: HASH, LYN_ADMIN_USER: 'root' }, 'root', 'the right one'], ['the name when there is none', { LYN_ADMIN_PASSWORD: 'x' }, 'admin', 'x']]) {
  s = await serve(dir, PORT, at({ ...LIVE, ...env, LYN_ADMIN_HOSTS: '' }));
  try {
    const r = await post('login', { email: who, password });
    same([r.status, r.json?.user?.id, r.json?.user?.role, (await get('schema', r.cookie)).json?.mode], [200, 'env-admin', 'admin', 'guarded'], `${what} opens the console`);
    same([(await post('login', { email: who, password: `${password}!` })).status, (await post('login', { email: 'ada@example.com', password: 'the right one' })).status, (await get('schema')).status], [401, 401, 401], 'nothing else signs in there');
    same([(await get('schema', r.cookie)).json?.studioUrl, (await post('dev-login', { id: 1 })).status, (await get('schema', r.cookie, { Host: 'any.example' })).status], [null, 403, 200], 'no Studio, no one-click sign-in, any Host');
    const page_ = await ask(s, '/_lyn/admin/login');
    same(JSON.parse(page_.text.match(/const LOGIN = (.*);/)[1]), { studioUrl: null, devAccounts: [] }, 'and its sign-in page names nobody');
    same((await rpc(s, 'shop.admin_ping', [], r.cookie)).status, 401, 'it is no account of the app');
    const items = (await get('schema', r.cookie)).json.items;
    same([(await invoke(items.find(i => i.title === 'Slowly').id, {}, r.cookie)).status, (await invoke(items.find(i => i.title === 'Restock').id, { sku: 'a', count: 1 }, r.cookie)).status], [200, 401], 'and doesn\'t get past @Auth');
    same((await post('rbac/roles', { name: `Made by ${who}`, permissions: ['*'] }, r.cookie)).status, 200, 'but it hands out everything');
    await post('logout', {}, r.cookie);
    same((await get('schema', r.cookie)).status, 401, 'signed out');
  } finally { await s.stop(); }
}
s = await serve(dir, PORT, at({ ...LIVE, LYN_ADMIN_HOSTS: 'admin.example' }));
try {
  same([(await get('schema', '', { Host: 'www.example' })).status, (await get('schema', '', { Host: 'admin.example' })).status, (await ask(s, '/_lyn/admin', { headers: { Host: 'admin.example' } })).status], [403, 401, 200], 'LYN_ADMIN_HOSTS on a live site');
  const r = await post('login', { email: 'ada@example.com', password: 'the right one' }, '', { Host: 'admin.example' });
  same([r.status, /; Secure/i.test(r.headers['set-cookie']?.join())], [200, true], 'administrators sign in there');
} finally { await s.stop(); }

/* ---------------- an app without accounts ---------------- */
dir = app('admin-bare', { 'ui/pages/Index.lyncpp': page('Index', '    return <p>x</p>;'), 'ui/Actions.lyncpp': `${H}// @Admin(title="One")\nint one() { return 1; }\n` }, { sources: ['ui'], database: 'database/app.sqlite', admin: { title: 'My <Console>' } });
s = await serve(dir, PORT, at());
try {
  const r = (await get('schema')).json;
  same([r?.title, r?.user, r?.loggedIn, r?.loginAvailable, r?.items.map(i => i.title), r?.groups.map(g => g.name)], ['My <Console>', null, false, false, ['One'], ['General']], 'without accounts the console is open to this computer, while developing');
  same((await ask(s, '/_lyn/admin')).text, fill('admin.html', { __BASE_JSON__: '"/_lyn/admin"', __ADMIN_TITLE__: esc('My <Console>'), __ADMIN_PREFIX__: '/_lyn/admin' }), 'with the title of lyn.json');
  same((await invoke(r.items[0].id, {})).json?.result, 1, 'and runs what is in it');
  same((await post('login', { email: 'a', password: 'b' })).status, 400, 'there is nothing to sign in to');
  const { json: b } = await get('rbac');
  same([b.ok, b.dbAvailable, b.roles, b.groups, b.users, (await post('rbac/roles', { name: 'x' })).status], [true, true, [], [], [], 200], 'Access Control works in the database every app has');
} finally { await s.stop(); }
s = await serve(dir, PORT, at(LIVE));
try {
  same([(await ask(s, '/_lyn/admin')).status, (await get('schema')).status, (await ask(s, '/_lyn/admin')).text.includes('LYN_ADMIN_PASSWORD_HASH')], [403, 403, true], 'on a live site it stays shut, and says what it needs');
} finally { await s.stop(); }

/* ---------------- everything the app has, and what its functions say when they fail ---------------- */
const SAYS = 'app:S3cr/et@1@cache.internal is down, password=hunter2, tok-12345678/x', MASKED = '••••••••@cache.internal is down, password=••••••••, ••••••••';
dir = app('admin-all', { 'app/boot.cpp': `${H}void lyn_app_bootstrap(lyn::App&) { lyn::Admin::add({.id = "odd", .title = "Odd", .run = [](const lyn::Json&) -> lyn::Json { throw std::runtime_error("${SAYS}"); }}); }\n`,
  '.env': 'APP_KEY=0123456789abcdef0123456789abcdef\nAPI_TOKEN=tok-12345678/x\n',
  'ui/pages/Index.lyncpp': page('Index', '    auto n = lyn::state(0);\n    return <button onClick={[&] { n = count_one(); n = admin_two(); }}>{n}</button>;', '// @Public\nint count_one() { return 1; }\n// @Public\nint admin_two() { return 2; }'),
  'ui/Actions.lyncpp': `${H}
// @Endpoint("GET", "/plain")
int plain() { return 1; }
// @Endpoint("GET", "/api/admin/down")
int down() { throw lyn::RpcError("${SAYS}", 503); }
// @Admin(title="Refuses")
int refuses() { throw lyn::RpcError("${SAYS}", 409); }
// @Admin(title="Is broken")
int broken() { throw std::runtime_error("${SAYS}"); }
`,
}, { sources: ['ui'], database: 'database/app.sqlite', admin: { includeAll: true } });
s = await serve(dir, PORT, at());
try {
  const { items } = (await get('schema')).json, found = Object.fromEntries(items.map(i => [i.fn || i.title, i.discovery])), id = t => items.find(i => (i.fn || '').endsWith(t))?.id;
  same(Object.entries(found).map(([k, v]) => [k.replace(/.*\./, ''), v]).sort(), [['admin_two', 'convention'], ['broken', 'attribute'], ['count_one', 'all'], ['down', 'convention'], ['odd', 'registered'], ['plain', 'all'], ['refuses', 'attribute']], 'why each is there: "all" is only there because the app asked for everything');
  for (const [fn, status] of [['down', 503], ['refuses', 409], ['broken', 500], ['registered:odd', 500]]) { const r = await invoke(id(fn) ?? fn, {}); same([r.status, r.json.ok, r.json.error], [status, false, MASKED], `what "${fn}" says, without secrets`); }
  same((await invoke('app:S3cr/et@1@host', {})).json.error, "Unknown admin action '••••••••@host'", 'a refusal too');
} finally { await s.stop(); }
/* On a live site what an exception says is only in the server's log; what the app says itself with RpcError is told */
s = await serve(dir, PORT, at({ ...LIVE, LYN_ADMIN_TOKEN: 't'.repeat(40), LYN_ADMIN_HOSTS: '' }));
try {
  const token = { 'X-Lyn-Admin-Token': 't'.repeat(40) }, says = async id => { const r = await post('invoke', { id, args: {} }, '', token); return [r.status, r.json?.error]; };
  const items = (await ask(s, '/_lyn/admin/api/schema', { headers: { ...token, 'X-Lyn-Admin': '1' } })).json.items, id = t => items.find(i => (i.fn || '').endsWith(t))?.id;
  same([await says(id('broken')), await says('registered:odd'), await says(id('refuses'))], [[500, 'Server error'], [500, 'Server error'], [409, MASKED]], 'a live site doesn\'t tell what an exception says');
} finally { await s.stop(); }
/* ---------------- accounts that can't be read: nobody comes in, the developer neither ---------------- */
dir = app('admin-unreadable', { 'app/boot.cpp': `${H}void lyn_app_bootstrap(lyn::App&) { lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password_hash TEXT);"); if (!lyn::Db::scalarInt("SELECT COUNT(*) FROM users")) lyn::Db::exec("INSERT INTO users VALUES (1,'Ada','ada@example.com','admin',?)", {lyn::Auth::hash("the right one")}); }\n`,
  'ui/pages/Index.lyncpp': page('Index', '    return <p>x</p>;') });
const file = path.join(dir, 'database/app.sqlite'), REASON = /The database can't be read/, login = { email: 'ada@example.com', password: 'the right one' };
const closed = async (what, cookie = '') => {
  for (const [name, r] of Object.entries({ schema: await get('schema', cookie), docs: await get('docs', cookie), rbac: await get('rbac', cookie), invoke: await post('invoke', { id: 'x' }, cookie), login: await post('login', login), 'dev-login': await post('dev-login', { id: '1' }) }))
    same([r.status, r.json?.ok, REASON.test(r.json?.error), /not a database|malformed|disk image|sqlite/i.test(r.text)], [503, false, true, false], `${what}: ${name} is closed, and says why without the driver's message`);
  const p = await ask(s, '/_lyn/admin', { headers: { Cookie: cookie } });
  same([p.status, p.text.includes('The database can&#39;t be read') || REASON.test(p.text), /not a database|malformed/.test(p.text)], [403, true, false], `${what}: the page too`);
  same((await ask(s, '/_lyn/admin/login')).status, 200, `${what}: the sign-in page itself`);
};
s = await serve(dir, PORT, at({ LYN_JOBS: 'off' }));
let was;
try {
  same([(await get('schema')).status, (await post('login', login)).status], [401, 200], 'with a healthy database the console asks who is there');
  was = (await post('login', login)).cookie;
  same((await get('schema', was)).status, 200, 'and the administrator is in');
  // the table is there, and its rows can't be read: its root page is overwritten
  const root = Number((await run(['-batch', file, '.timeout 5000', "SELECT rootpage FROM sqlite_master WHERE name = 'users'; PRAGMA wal_checkpoint(TRUNCATE);"], { bin: 'sqlite3' })).out.split('\n')[0]);
  const whole = fs.readFileSync(file), size = whole.readUInt16BE(16) === 1 ? 65536 : whole.readUInt16BE(16), broken = Buffer.from(whole);
  broken.fill(0xff, (root - 1) * size, root * size);
  await s.stop();
  fs.writeFileSync(file, broken);
  s = await serve(dir, PORT, at({ LYN_JOBS: 'off' }));
  await closed('rows that can\'t be read', was);
  await s.stop();
  fs.writeFileSync(file, whole);
  s = await serve(dir, PORT, at({ LYN_JOBS: 'off' }));
  same((await get('schema')).status, 401, 'well again');
  await run(['-batch', file, '.timeout 5000', '.dbconfig defensive off', "PRAGMA writable_schema = ON; INSERT INTO sqlite_master (type, name, tbl_name, rootpage, sql) VALUES ('table', 'half', 'half', 0, 'CREATE TABLE half (');", 'PRAGMA schema_version = 4242;'], { bin: 'sqlite3' });
  await closed('a schema that can\'t be read');
  const crud = await ask(s, '/_lyn/studio/api/ui/crud', { method: 'POST', headers: { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' }, body: '{"model":"Gadget","fields":"name:string"}' });
  same([crud.status, fs.readdirSync(path.join(dir, 'ui/pages')), fs.existsSync(path.join(dir, 'database/migrations'))], [500, ['Index.lyncpp'], false], 'the generator doesn\'t take the table for one that isn\'t there');
  same([(await ask(s, '/')).status, (await ask(s, '/', { headers: { Cookie: was } })).status], [200, 200], 'the app\'s own page is there, for one who was signed in too');
} finally { await s.stop(); }
s = await serve(dir, PORT, at({ LYN_JOBS: 'off', LYN_ADMIN_PASSWORD: 'long-enough-password' }));
try {
  same((await get('schema')).status, 401, 'LYN_ADMIN_PASSWORD needs no accounts: the console asks for it');
  const own = (await post('login', { email: 'admin', password: 'long-enough-password' })).cookie, r = await get('schema', own);
  same([r.status, r.json?.rbacSummary], [200, { permissions: 0, roles: 0, groups: 0 }], 'and opens, with nothing to say about roles');
} finally { await s.stop(); }
/* ---------------- one click for the administrator behind many customers, and Studio's "act as" ---------------- */
dir = app('admin-many', { 'app/boot.cpp': `${H}void lyn_app_bootstrap(lyn::App&) {
    lyn::Db::exec("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT)");
    lyn::Db::exec("WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 1000) INSERT INTO users SELECT i, 'Customer ' || i, 'c' || i || '@example.com', 'member' FROM n WHERE NOT EXISTS (SELECT 1 FROM users)");
    lyn::Db::exec("INSERT OR IGNORE INTO users VALUES (1001, 'Ada', 'Ada@example.com', ' Admin '), (1002, 'Zoe', 'zoe@example.com', 'administrator')");
}
`, 'ui/pages/Index.lyncpp': page('Index', '    return <p>x</p>;') });
s = await serve(dir, PORT, at());
try {
  same(JSON.parse((await ask(s, '/_lyn/admin/login')).text.match(/const LOGIN = (.*);/)[1]).devAccounts.map(a => [a.id, a.name]), [['1001', 'Ada']], 'the only administrator, behind a thousand customers, is offered');
  same([(await post('dev-login', { id: '1001' })).status, (await post('dev-login', { id: '1000' })).status, (await post('dev-login', { id: '1002' })).status], [200, 403, 403], 'and gets in; nobody else does');
  const as = async who => { const r = await ask(s, '/_lyn/studio/api/impersonation/start', { method: 'POST', headers: { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' }, body: JSON.stringify(who) }); return [r.status, r.json.currentUser?.name]; };
  same([await as({ email: 'ADA@EXAMPLE.COM' }), await as({ id: 1001 }), await as({ id: '999' }), await as({ email: 'x@example.com' }), await as({ id: '1001 ' })], [[200, 'Ada'], [200, 'Ada'], [200, 'Customer 999'], [404, undefined], [200, 'Ada']], 'Studio finds each of them by address and by id');
} finally { await s.stop(); }
done('Admin Console');
