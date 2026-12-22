// The Admin Console: the shared pages and every action of their API, as docs/studio-api.md in lyn-php says (the shape
// of each answer, who may ask, and what an account may hand out).   node tests/test_admin.mjs
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, app, ask, check, done, page, rpc, run, same, scripts, serve, shape, PORT } from './lib.mjs';

const files = {
  'app/shop.h': `#include "lyn.h"
#include <stdarg.h>
static inline LynVal *obj_(const char *key, ...) {
    LynVal *o = lyn_obj();
    va_list ap;
    va_start(ap, key);
    for (; key; key = va_arg(ap, const char *)) lyn_obj_set(o, key, va_arg(ap, LynVal *));
    va_end(ap);
    return o;
}
#define obj(...) obj_(__VA_ARGS__, (char *)NULL)
`,
  'app/boot.c': `#include "shop.h"
static LynVal *empty_the_cache(const LynVal *args) {
    if (strcmp(lyn_obj_get_str(args, "tag", ""), "bad") == 0) { lyn_throw_invalid(lyn_json("{\\"tag\\": \\"No such tag\\"}")); return NULL; }
    if (strcmp(lyn_obj_get_str(args, "tag", ""), "worse") == 0) { lyn_throw(409, "It is in use"); return NULL; }
    return obj("got", lyn_clone(args), "password_hash", lyn_str("not to be seen"));
}
void lyn_app_bootstrap(LynApp *app) {
    db_exec("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, username TEXT, role TEXT, password_hash TEXT)", NULL);
    db_exec("CREATE TABLE IF NOT EXISTS teas (sku TEXT PRIMARY KEY, name TEXT, stock INTEGER)", NULL);
    db_exec("INSERT OR IGNORE INTO teas VALUES ('assam','Assam',10), ('sencha','Sencha',8)", NULL);
    static const char *const WHO[][4] = {{"Ada", "ada@example.com", "ada", "admin"}, {"Mia", "mia@example.com", "mia", "member"}, {"Olga", "olga@example.com", "olga", "Owner"}, {"Ops", "ops@example.com", "ops", "operator"}};
    for (int i = 0; i < 4; i++) {
        if (db_query_one("SELECT id FROM users WHERE id = ?", lyn_arr1(lyn_int(i + 1)))) continue;
        LynVal *row = lyn_arr1(lyn_int(i + 1));
        for (int k = 0; k < 4; k++) lyn_arr_push(row, lyn_str(WHO[i][k]));
        lyn_arr_push(row, lyn_str(auth_hash("the right one")));
        db_exec("INSERT INTO users VALUES (?,?,?,?,?,?)", row);
    }
    lyn_perms_define_perm(app->perms, "teas.view", "Shop", "May see the teas");
    lyn_perms_grant_role(app->perms, "keeper", "teas.view");
    lyn_perms_grant_role(app->perms, "keeper", "admin.access");
    lyn_perms_grant_role(app->perms, "keeper", "admin.rbac");
    lyn_perms_grant_role(app->perms, "big", "teas.edit");
    lyn_perms_deny_role(app->perms, "big", "teas.burn");
    lyn_perms_assign_user_role(app->perms, "4", "keeper");
    lyn_perms_grant_user(app->perms, "1", "billing.refund");
    admin_group("Shop", "box", 1, "What is sold");
    admin_register((LynAdminItem){.id = "cache.clear", .title = "Empty the cache", .group = "System", .type = "action", .params = "tag, limit:int, dry_run:bool",
        .fields = "{\\"limit\\": {\\"default\\": 5}, \\"tag\\": {\\"placeholder\\": \\"all\\"}}", .danger = true, .confirm = "Really?", .run = empty_the_cache});
}
`,
  'ui/pages/index.lync': '// @Namespace("shop")\n#include "lyn.h"\n' + page('Index', '    return <main><button permission="teas.edit">Edit</button>{is_allowed("teas.view") ? <b>1</b> : null}</main>;'),
  'ui/admin/actions.lync': `// @Namespace("shop.admin.billing")
#include "shop.h"
// Every tea of the shop
// @Endpoint("GET", "/api/admin/teas")
// @Admin(title="Teas", type="table", group="Shop", icon="box", order=1, columns="sku, name", fields='{"q": {"label": "Search"}, "sort": {"options": {"name": "Name", "stock": "In stock"}}}')
LynVal *api_teas(void) { return db_query("SELECT * FROM teas WHERE name LIKE ? ORDER BY sku", lyn_arr1(lyn_str(lyn_fmt("%%%s%%", req_query("q"))))); }
// @Endpoint("POST", "/api/admin/teas/{sku}")
// @Admin(title="Change a tea", group="Shop", fields='{"stock": {"type": "number", "min": 0}, "note": {"type": "textarea", "required": false}, "active": {"type": "checkbox"}}')
LynVal *api_change(void) {
    const LynVal *b = req_body();
    if (lyn_obj_get_int(b, "stock", 0) > 100) { lyn_throw_invalid(lyn_validate(b, lyn_json("{\\"stock\\": \\"max:100\\"}"))); return NULL; }
    return obj("sku", lyn_str(req_param("sku")), "stock", lyn_int(lyn_obj_get_int(b, "stock", -1)), "active", lyn_bool(lyn_obj_get_bool(b, "active", false)));
}
// @Endpoint("POST", "/api/admin/teas-csv")
// @Admin(group="Shop", type="import", fields='{"file": {"type": "file"}}')
LynVal *api_import(void) { return lyn_int(1); }
// @Endpoint("DELETE", "/admin/orders/:id")
// @Auth("admin")
LynVal *delete_order(void) { return obj("gone", lyn_str(req_param("id"))); }
// @Endpoint("POST", "/api/admin/check")
// @Admin(title="Check", type="form", group="Shop", fields='{"name": {"required": false}}')
LynVal *api_check(void) {
    if (strcmp(lyn_obj_get_str(req_body(), "name", ""), "taken") == 0) { Page_status(409); return obj("error", lyn_str("It is taken")); }
    Page_status(422);
    return lyn_obj_get(lyn_validate(req_body(), lyn_json("{\\"name\\": \\"required\\"}")), "errors");
}
// @Endpoint("GET", "/api/admin/export")
// @Admin(title="Export", type="custom", group="Shop")
LynVal *api_export(void) { Page_csv("teas.csv", lyn_json("[[\\"a\\", 1]]")); return NULL; }

// @Admin(title="Refund", type="form", group="Billing", ability="billing.refund", confirm="Refund it?", submitLabel="Refund")
LynVal *refund(int64_t invoice_id, double amount, const char *reason, bool notify, const LynVal *meta) {
    return obj("invoice_id", lyn_int(invoice_id), "amount", lyn_double(amount), "reason", lyn_str(reason), "notify", lyn_bool(notify), "meta", lyn_clone(meta));
}
// @Admin(type="stats", group="Billing", autoLoad=false)
// @Auth("admin")
LynVal *invoice_stats(void) { return obj("open", lyn_int(3)); }
// @Admin(title="Anything", group="Billing", type="form", fields='{"what": {"required": true}}')
LynVal *anything(const LynVal *args) { return lyn_clone(args); }
// @Admin(hidden=true)
LynVal *not_shown(void) { return lyn_int(1); }
// @Admin(title="For keepers", group="Shop")
// @Permission("teas.view")
LynVal *for_keepers(void) { return lyn_int(7); }
// @Admin(title="Slowly", group="Shop", type="action")
// @RateLimit(2, 60)
LynVal *slowly(void) { return lyn_int(1); }
LynVal *no_annotation(void) { return lyn_int(1); }
`,
  'ui/api.lync': '// @Namespace("shop")\n#include "lyn.h"\n// @Endpoint("GET", "/api/teas")\nLynVal *api_public(void) { return lyn_arr(); }\n',
  // what a page calls is callable from the browser: the console calls it as the page does
  'ui/pages/ops.lync': `// @Namespace("shop")
#include "lyn.h"
// @Auth("admin")
LynNode Ops(void) {
    LynVal *n = state(0);
    return <button onClick={async () => { n = await restock("assam", 2); await admin_ping(); await plain_one(); }}>{n}</button>;
}
// @Auth("admin")
// @Admin(title="Restock", group="Shop", type="form")
LynVal *restock(const char *sku, int count) { return lyn_str(lyn_fmt("%s +%d", sku, count)); }
// @Auth("admin")
LynVal *admin_ping(void) { return lyn_str("pong"); }
// @Public
LynVal *plain_one(void) { return lyn_int(1); }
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
  for (const host of ['localhost', 'LOCALHOST:8080', 'app.localhost', '127.0.0.1:1', '[::1]:80', '192.168.1.9', 'admin.test:99', 'other.test']) same((await get('schema', ada, { Host: host })).status, 200, `Host: ${host}`);
  for (const host of ['evil.test', 'localhost.evil.test', 'admin.test.evil.test']) { const r = await get('schema', ada, { Host: host }); same([r.status, r.json?.ok, typeof r.json?.error], [403, false, 'string'], `Host: ${host} is refused`); }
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
  same(schema.items.map(i => i.id).sort(), ['admin_rpc:shop.admin.billing.anything', 'admin_rpc:shop.admin.billing.invoice_stats', 'admin_rpc:shop.admin.billing.refund', 'admin_rpc:shop.admin.billing.slowly',
    'endpoint:DELETE:/admin/orders/{id}', 'endpoint:GET:/api/admin/export', 'endpoint:GET:/api/admin/teas', 'endpoint:POST:/api/admin/check', 'endpoint:POST:/api/admin/teas-csv', 'endpoint:POST:/api/admin/teas/{sku}',
    'registered:cache.clear', 'rpc:shop.admin_ping', 'rpc:shop.restock'], 'what is shown: @Admin, the names and addresses of administrators, admin_register(); nothing hidden or public');
  same(schema.counts, { total: 13, groups: schema.groups.length, endpoints: 6, rpcs: 2, adminRpcs: 5, byType: schema.counts.byType }, 'the counts');
  same(Object.values(schema.counts.byType).reduce((a, b) => a + b, 0), 13, 'by type');
  same([schema.groups[0].name, schema.groups[0].slug, schema.groups[0].icon, schema.groups[0].order, schema.groups[0].description], ['Shop', 'shop', 'box', 1, 'What is sold'], 'admin_group() comes first');
  const teas = item('Teas');
  same([teas.kind, teas.type, teas.method, teas.path, teas.columns, teas.autoLoad, teas.submitLabel, teas.discovery, teas.description, teas.source, teas.icon], ['endpoint', 'table', 'GET', '/api/admin/teas', ['sku', 'name'], true, 'Load', 'attribute', 'Every tea of the shop', 'ui/admin/actions.lync:6', 'box'], 'an endpoint with @Admin');
  same(param('Teas', 'sort'), { name: 'sort', label: 'Sort', valueType: 'string', input: 'select', source: 'query', required: false, nullable: false, default: '', placeholder: '', help: '',
    options: [{ value: 'name', label: 'Name' }, { value: 'stock', label: 'In stock' }], min: null, max: null, step: null, rows: 3 }, 'a field with a choice');
  same(item('Change a tea').params.map(p => [p.name, p.valueType, p.input, p.source, p.required, p.default]), [['sku', 'string', 'text', 'path', true, null], ['stock', 'int', 'number', 'body', true, null], ['note', 'string', 'textarea', 'body', false, ''], ['active', 'bool', 'checkbox', 'body', false, false]], 'its fields');
  same([item('Change a tea').placeholders, param('Change a tea', 'stock').min, param('Change a tea', 'stock').step], [['sku'], 0, '1'], 'the placeholders and limits');
  same([schema.items.find(i => i.id.endsWith('teas-csv')).hasUpload, schema.items.find(i => i.id.endsWith('teas-csv')).params[0].source, schema.items.find(i => i.id.endsWith('teas-csv')).submitLabel], [true, 'file', 'Import CSV'], 'an upload');
  same(item('Refund').params.map(p => [p.name, p.valueType, p.input, p.source, p.required, p.step]), [['invoice_id', 'int', 'number', 'arg', true, '1'], ['amount', 'float', 'number', 'arg', true, 'any'], ['reason', 'string', 'textarea', 'arg', true, null], ['notify', 'bool', 'checkbox', 'arg', false, null], ['meta', 'array', 'json', 'arg', true, null]], 'the parameters of a function');
  same([item('Refund').confirm, item('Refund').submitLabel, item('Refund').ability, item('Refund').danger], ['Refund it?', 'Refund', 'billing.refund', false], 'what @Admin says');
  const order = schema.items.find(i => i.method === 'DELETE');
  same([order.discovery, order.type, order.danger, order.group, order.ability, order.confirm, order.attributes.includes('// @Auth("admin")')], ['convention', 'action', true, 'Orders', 'admin', 'Are you sure you want to run Delete Order?', true], 'one without @Admin gets what its name and address say');
  same([item('Empty the cache').discovery, item('Empty the cache').params.map(p => [p.name, p.valueType, p.default, p.placeholder])], ['registered', [['tag', 'string', null, 'all'], ['limit', 'int', 5, ''], ['dry_run', 'bool', false, '']]], 'admin_register()');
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
  same([tooMany.status, Object.keys(tooMany.json.errors ?? {})], [422, ['stock']], 'what lyn_validate finds stands beside its field');
  const mine = [await invoke(item('Check').id, {}, ada), await invoke(item('Check').id, { name: 'taken' }, ada)];
  same(mine.map(r => [r.status, r.json.ok, r.json.error, r.json.errors, 'result' in r.json]), [[422, false, 'This field is required.', { name: ['This field is required.'] }, false], [409, false, 'It is taken', undefined, false]], 'an endpoint that answers with a status of its own');
  same((await invoke(order.id, { id: '12' }, ada)).json.result, { gone: '12' }, 'an address with :id');
  const csv = await invoke(item('Export').id, {}, ada);
  same([csv.status, /^text\/csv/.test(csv.headers['content-type']), csv.headers['content-disposition'], typeof csv.json?.result], [200, false, undefined, 'string'], 'a file stays an answer of the console');
  same((await invoke(item('Anything').id, { what: 'x', more: 1 }, ada)).json.result, { what: 'x', more: 1 }, 'const LynVal *args gets everything');
  const reg = await invoke('registered:cache.clear', { tag: 'pages' }, ada);
  same([reg.json.result, reg.text.includes('not to be seen')], [{ got: { tag: 'pages', limit: 5, dry_run: false } }, false], 'a registered function, without what looks like a password');
  same([(await invoke('registered:cache.clear', { tag: 'bad' }, ada)).json.errors, (await invoke('registered:cache.clear', { tag: 'worse' }, ada)).status], [{ tag: ['No such tag'] }, 409], 'and its errors');
  same([(await invoke(item('Restock').id, { sku: 'assam', count: 3 }, ada)).json.result, (await rpc(s, 'shop.restock', { sku: 'assam', count: 4 }, ada)).json?.result], ['assam +3', 'assam +4'], 'a function of the browser, here and at /_lyn/rpc with names');
  same((await rpc(s, 'shop.plain_one', { a: 1 }, ada)).status, 422, 'names only where the function has them');
  same([(await post('invoke', {}, ada)).status, (await invoke('rpc:shop.plain_one', {}, ada)).status, (await invoke('admin_rpc:shop.admin.billing.not_shown', {}, ada)).status], [400, 404, 404], 'only what is shown can be run');
  same((await post('invoke', { fn: 'shop.plain_one', args: {} }, ada)).status, 400, 'and never by the name of a function');
  const slow = []; for (let i = 0; i < 3; i++) slow.push(await invoke(item('Slowly').id, {}, ada));
  same([slow.map(r => r.status), Number(slow[2].headers['retry-after']) > 0], [[200, 200, 429], true], '@RateLimit counts here too');

  /* ---------------- an account that isn't an administrator's ---------------- */
  const ops = await enter('ops@example.com'), KEEPERS = 'admin_rpc:shop.admin.billing.for_keepers';
  const his = (await get('schema', ops)).json;
  same([his.items.some(i => i.title === 'For keepers'), his.items.some(i => i.title === 'Refund'), his.items.some(i => i.title === 'Restock'), his.items.some(i => i.title === 'Teas')], [true, false, false, true], 'with admin.access an account sees what it may use');
  same([(await invoke(KEEPERS, {}, ops)).json.result, (await invoke(item('Refund').id, {}, ops)).status, (await invoke(item('Restock').id, {}, ops)).status], [7, 403, 403], 'and runs only that');
  same((await invoke(KEEPERS, {}, ada)).status, 403, 'an administrator without the permission of a function neither sees it nor gets past it');

  /* ---------------- Access Control ---------------- */
  const { json: rbac } = await get('rbac', ada);
  shape(rbac, { ok: 'boolean', dbAvailable: 'boolean', permissions: [{ key: 'string', label: 'string', category: 'string', description: 'string', isCustom: 'boolean', sources: 'object' }],
    roles: [{ id: 'number', name: 'string', slug: 'string', description: 'string', permissions: 'object', permissionCount: 'number', groupIds: 'object', groupCount: 'number' }], groups: 'object', users: [{ id: 'string', name: 'string', email: 'string', role: 'string' }] }, 'rbac');
  same(Object.keys(rbac.users[0]), ['id', 'name', 'email', 'role'], 'accounts without anything else of their row');
  const perm = key => rbac.permissions.find(p => p.key === key);
  same([perm('teas.view').category, perm('teas.view').description, perm('teas.view').sources.map(x => [x.kind, x.component, x.file, typeof x.line]).sort()],
    ['Shop', 'May see the teas', [['function_attr', 'for_keepers', 'ui/admin/actions.lync', 'number'], ['jsx_flow', 'Index', 'ui/pages/index.lync', 'number']]], 'where a permission is asked for');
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
  shape(seen, { ok: 'boolean', user: { id: 'string', name: 'string', email: 'string', role: 'string' }, roles: [{ id: 'number', slug: 'string', name: 'string', sources: ['string'], permissions: ['string'] }], groups: [{ id: 'number', slug: 'string', name: 'string' }], effectivePermissions: ['string'], check: { key: 'string', allowed: 'boolean' } }, 'rbac/inspect');
  same([seen.user, seen.roles[0].sources, seen.check, seen.effectivePermissions.includes('teas.view')], [{ id: '2', name: 'Mia', email: 'mia@example.com', role: 'member' }, ['group: Night Shift'], { key: 'reports.sales|nothing', allowed: true }, true], 'what Mia may do');
  same([(await get('rbac/inspect', ada)).status, (await inspect(1)).check], [400, undefined], 'whom?');
  const moved = await role({ id: rid, name: 'Auditor', slug: 'auditor', permissions: ['teas.view'] });
  same([moved.json.role.id, moved.json.role.slug, (await inspect(2)).roles.map(r => r.slug)], [rid, 'auditor', ['auditor']], 'a role with another slug stays with its groups');
  const big = rbac.roles.find(r => r.slug === 'big');
  await role({ id: big.id, name: 'Big', permissions: ['teas.edit', 'teas.*'] });
  await group({ id: g1.json.group.id, name: 'Night Shift', roleIds: [big.id], memberIds: ['2'] });
  same([(await inspect(2, 'teas.pour')).check.allowed, (await inspect(2, 'teas.burn')).check.allowed], [true, false], 'what code denies to a role stays denied after it is saved here');
  same([(await group({ id: g1.json.group.id, name: 'N', roleIds: [12345] })).status, (await group({ name: 'night shift' })).status, (await group({ id: 77, name: 'x' })).status], [422, 422, 422], 'what can\'t be a group');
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
  await sql("DELETE FROM lyn_role_permissions WHERE role_name = 'keeper' AND permission_name = 'admin.rbac'");
  for (const [m, a] of ALL.filter(x => x[1].startsWith('rbac'))) same((await send(m, a, {}, ops)).json?.error, "Access Control is for administrators and accounts with the 'admin.rbac' permission.", `${m} ${a} without admin.rbac`);
  same([(await send('DELETE', 'rbac/groups', { id: g1.json.group.id }, ada)).json, (await send('DELETE', 'rbac/groups', { id: g1.json.group.id }, ada)).json, (await send('DELETE', 'rbac/roles', { id: rid }, ada)).json, (await send('DELETE', `rbac/roles?id=${big.id}`, {}, ada)).json,
    (await send('DELETE', 'rbac/roles', {}, ada)).status, (await send('DELETE', 'rbac/groups', {}, ada)).status], [{ ok: true, deleted: true }, { ok: true, deleted: false }, { ok: true, deleted: true }, { ok: true, deleted: true }, 400, 400], 'deleting');
  same((await inspect(2)).roles, [], 'and nobody has the role any more');
  check((await sql("SELECT actor || ' ' || action || ' ' || target FROM lyn_permission_audit")).out.includes('ada@example.com delete_role auditor'), 'who changed what is written down');

  /* ---------------- docs ---------------- */
  const { json: docs } = await get('docs', ada);
  same(docs.sections.map(x => x.id), ['quickstart', 'discovery', 'attributes', 'groups', 'types', 'fields', 'csv', 'rbac', 'security'], 'the Docs tab has its nine sections');
  shape(docs, { ok: 'boolean', sections: [{ id: 'string', label: 'string', icon: 'string', keywords: 'any', html: 'string' }] }, 'docs');
  const known = /^(icon:[\w-]+:\d+|copy|prefix|rpcPath|mode|count:(total|endpoints|groups|rpcsAll)|widget:discoveryRows)$/;
  for (const x of docs.sections) {
    const odd = [...x.html.matchAll(/\{\{([^{}]*)\}\}/g)].map(m => m[1]).filter(t => !known.test(t));
    check(!odd.length && !/<\?php|#\[|\$this|-&gt;query\(|\bfunc \w+\(ctx/.test(x.html), `${x.id} is about C, with the page's own tokens`, odd);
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
    if (file) samples[file] = (samples[file] ?? '#include "lyn.h"\n') + text;
  }
same(Object.keys(samples).length, 12, 'the files in the Docs tab');
const compiled = await run(['check', app('admin-docs', { 'ui/pages/index.lync': '#include "lyn.h"\n' + page('Index', '    return <p>x</p>;'), ...samples,
  // the role that gives what the sample page asks for
  'app/roles.c': '#include "lyn.h"\nvoid sample_roles(LynApp *app);\nvoid sample_roles(LynApp *app) { lyn_perms_grant_role(app->perms, "lead", "*"); }\n' }, CONFIG)]);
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
dir = app('admin-bare', { 'ui/pages/index.lync': '#include "lyn.h"\n' + page('Index', '    return <p>x</p>;'), 'ui/actions.lync': '#include "lyn.h"\n// @Admin(title="One")\nLynVal *one(void) { return lyn_int(1); }\n' }, { sources: ['ui'], database: 'database/app.sqlite', admin: { title: 'My <Console>' } });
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
done('Admin Console');
