// Lyn Studio: the shared page and every action of its API, as docs/studio-api.md in lyn-php says (the shape of each
// answer, and who may ask).   node tests/test_studio.mjs
import { createHash } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, app, ask, check, done, rpc, same, scripts, serve, shape, sleep, PORT } from './lib.mjs';

/* The files every Lyn port serves: copied from lyn-php's src/Dev/ui, never edited here */
const SHARED = {
  'studio.html': '1af507295f019ce5d2013dccbcea52c4df0565350ab44c1b7bfd67b395355c7c',
  'studio-graph.js': '7fa92d536a4584e9d39c6a51505d993c2cf44e47338fc7f1133c532c4e035125',
  'admin.html': 'f9b534977f4673dbffa9e72bfd425f4fba7b3fb0e84acf7d586c30bf368269ec',
  'admin-login.html': '5220f7b6c6574481085bf999c6433bf12d7172de22af5c00d9eecd8f4c4ddc14',
  'admin-forbidden.html': '0bed1b8ecdfe8ff33415ce8d042afc007ca486075eadeed1a5bd02b8ab32e16a',
};
for (const [file, hash] of Object.entries(SHARED))
  same(createHash('sha256').update(fs.readFileSync(path.join(ROOT, 'runtime/ui', file))).digest('hex'), hash, `runtime/ui/${file} is lyn-php's file, byte for byte`);

const files = {
  '.env': 'APP_KEY=0123456789abcdef0123456789abcdef\nPAYMENT_SECRET=sk_live_abcdefghijklmnop\nSHORT_TOKEN=abc\nAPP_COLOUR=blue\n',
  'app/boot.cpp': `#include <lyn/lyn.hpp>
void lyn_app_bootstrap(lyn::App&) {
    lyn::Perms::grantRole("staff", "teas.view");
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password_hash TEXT);"
                        "CREATE TABLE IF NOT EXISTS teas (sku TEXT PRIMARY KEY, name TEXT, price REAL, stock INTEGER)");
    lyn::Db::exec("INSERT OR IGNORE INTO users VALUES (1,'Ada','ada@example.com','admin','hash-of-ada'), (2,'Ben','ben@example.com','member','hash-of-ben')");
    lyn::Db::exec("INSERT OR IGNORE INTO teas VALUES ('assam','Assam',3.9,10), ('sencha','Sencha',4.5,8)");
}
`,
  'ui/pages/Layout.lyncpp': '#include <lyn/lyn.hpp>\nnamespace shop {\nlyn::Node Layout(const lyn::Node& children) { return <main>{children}</main>; }\n}\n',
  'ui/pages/Index.lyncpp': `#include <lyn/lyn.hpp>
namespace shop {
// @Public
// @RateLimit(100, 60)
std::string order_tickets(int quantity, const std::string& note = "") { (void)note; return "Ordered: " + std::to_string(quantity); }

lyn::Node Price(int amount);
lyn::Node Index() {
    auto n = lyn::state(1);
    auto answer = lyn::state("");
    return <section><Price amount={3} /><button onClick={[&]{ answer = order_tickets(n, "x"); }}>{answer}</button></section>;
}

lyn::Node Price(int amount) { return <b>{amount}</b>; }

// @Auth("admin")
int nobody_calls_this() { return 1; }
}
`,
  'ui/pages/Staff.lyncpp': '#include <lyn/lyn.hpp>\nnamespace shop {\n// @Auth("admin")\n// @NoLayout\nlyn::Node Staff() { return <p>staff</p>; }\n}\n',
  'ui/Api.lyncpp': `#include <lyn/lyn.hpp>
namespace shop {
// @Endpoint("GET", "/api/teas/{sku}")
// @Permission("teas.view")
lyn::Json api_tea(const lyn::Request& r) { return lyn::Db::one("SELECT * FROM teas WHERE sku = ?", {r.param("sku")}); }
// @Endpoint("POST", "/api/keep")
lyn::Json api_keep(const lyn::Request& r) {
    lyn::Cache::set("report", "a slow result", 600);
    lyn::Cache::set("forever", 1, 0);
    lyn::Queue::push("letter", r.body(), {.owner = "1"});
    lyn::Queue::push("broken", lyn::Json::object(), {.priority = 0});
    return lyn::Json::object();
}
// @Endpoint("POST", "/api/fail")
lyn::Json api_fail(const lyn::Request& r) { for (int i = r.query("many") == "yes" ? 60 : 0; i > 0; i--) lyn::Db::query("SELECT 1"); if (r.query("vault") == "yes") { lyn::Db::exec("CREATE TABLE IF NOT EXISTS vault (password TEXT)"); lyn::Db::query("SELECT (SELECT * FROM vault) = ? AS it", {"open-sesame"}); lyn::Db::query("SELECT ? AS name", {"no secret"}); } lyn::Db::query("SELECT name FROM users WHERE password_hash = ?", {"hush-hush"}); throw lyn::RpcError("It broke", 500); }
// @Job("letter")
std::string letter(const lyn::Json& payload, const lyn::Job& job) { job.progress(40, "Writing"); return payload.str("to"); }
// @Job("broken")
void broken() { throw std::runtime_error("No ink"); }
}
`,
  'database/migrations/001_origin.sql': "ALTER TABLE teas ADD COLUMN origin TEXT DEFAULT '';\n-- down\nALTER TABLE teas DROP COLUMN origin;\n",
};
const dir = app('studio', files, { sources: ['ui'], database: 'database/app.sqlite', auth: { table: 'users' } });

/* GitHub, as far as the Online Explorer asks it: a program named curl in front of the real one */
const bin = path.join(dir, 'fake-bin'), hub = path.join(dir, 'hub.json'), SHA = 'a'.repeat(40);
const CARD = '#include <lyn/lyn.hpp>\n\nnamespace their::place {\n// A price with its label\nlyn::Node PriceTag(const std::string& label) { return <b class="price-tag">{label}</b>; }\n}\n';
const DEMO = '#include <lyn/lyn.hpp>\n\nnamespace their::demo {\nusing namespace their::place;\nlyn::Node Demo() { return <div><h1>Demo</h1><PriceTag label="42" /></div>; }\n}\n';
fs.mkdirSync(bin, { recursive: true });
fs.writeFileSync(hub, JSON.stringify({
  'https://api.github.com/repos/lynjsx/cpp-components/commits/main': JSON.stringify({ sha: SHA }),
  [`https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/registry.json`]: JSON.stringify({ components: [
    { name: 'PriceTag', file: 'price/PriceTag.lyncpp', demo: 'price/Demo.lyncpp', docs: 'price/README.md', description: 'A price', category: 'Display', version: '1.2.0', tags: ['Money', 'label'], contributor: { name: 'Ada', website: 'javascript:alert(1)' } },
    { name: 'Escape', file: '../../etc/passwd.lyncpp' }] }),
  [`https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/price/PriceTag.lyncpp`]: CARD,
  [`https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/price/Demo.lyncpp`]: DEMO,
  [`https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/price/README.md`]: '# PriceTag\n',
  [`https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/price/Env.lyncpp`]: DEMO.replace('return <div>', 'const char *found = std::getenv("SECRET_OF_THE_SHELL");\n    const std::string secret = found ? found : "none";\n    std::puts("said aloud");\n    return <div data-secret={secret}>'),
  [`https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/price/Crash.lyncpp`]: DEMO.replace('return <div>', 'volatile int *nowhere = nullptr;\n    *nowhere = 1;\n    return <div>'),
  [`https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/price/Wrong.lyncpp`]: DEMO.replace('<h1>', '<h2>'),
  'https://api.github.com/repos/some/tree/commits/dev': JSON.stringify({ sha: 'b'.repeat(40) }),
  [`https://api.github.com/repos/some/tree/git/trees/${'b'.repeat(40)}?recursive=1`]: JSON.stringify({ tree: [
    { type: 'blob', path: 'components/forms/DatePick/component/DatePick.lyncpp' }, { type: 'blob', path: 'components/forms/DatePick/docs/README.md' },
    { type: 'blob', path: 'Loose.lyncpp' }, { type: 'blob', path: 'README.md' }] }),
}));
fs.writeFileSync(path.join(bin, 'curl'), `#!${process.execPath}
const url = process.argv[process.argv.length - 1], hub = JSON.parse(require('fs').readFileSync(${JSON.stringify(hub)}));
require('fs').appendFileSync(${JSON.stringify(path.join(dir, 'asked.txt'))}, url + '\\n');
process.stdout.write((hub[url] ?? '{"message":"Not Found"}') + '\\n' + (url in hub ? 200 : 404));
`, { mode: 0o755 });

const s = await serve(dir, PORT, { env: { PATH: `${bin}:${process.env.PATH}`, LYN_JOBS: 'off', LYN_STUDIO_HOSTS: 'studio.test, other.test', SECRET_OF_THE_SHELL: 'known' } });
const API = '/_lyn/studio/api/', X = { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' };
const get = (action, headers = {}) => ask(s, API + action, { headers });
const post = (action, body = {}, headers = {}) => ask(s, API + action, { method: 'POST', headers: { ...X, ...headers }, body: JSON.stringify(body) });

/* ---------------- the page ---------------- */
const ui = name => fs.readFileSync(path.join(ROOT, 'runtime/ui', name), 'utf8');
const page = await ask(s, '/_lyn/studio');
same(page.text, ui('studio.html').replace('__STUDIO_GRAPH_JS__', () => ui('studio-graph.js')), 'the page is the shared file with the graph script in its place');
same(scripts(page.text), '', 'its scripts are whole');
same(['content-type', 'cache-control', 'x-content-type-options', 'x-frame-options', 'referrer-policy'].map(h => page.headers[h]),
  ['text/html; charset=utf-8', 'no-store', 'nosniff', 'DENY', 'no-referrer'], 'the headers of the page');
same((await ask(s, '/_lyn/studio/')).status, 200, 'the page with a / behind it');
same((await ask(s, '/_lyn/studio/nothing')).status, 404, 'no other pages');
same([(await get('nothing')).status, (await get('nothing')).json], [404, { error: 'Unknown studio endpoint' }], 'no other actions');

/* ---------------- who may ask ---------------- */
for (const host of ['localhost', 'LOCALHOST:8080', 'app.localhost', '127.0.0.1:1', '[::1]:80', 'studio.test:99', 'other.test'])
  same((await ask(s, '/_lyn/studio', { headers: { Host: host } })).status, 200, `Host: ${host}`);
for (const host of ['evil.test', '192.168.1.9', 'localhost.evil.test', 'studio.test.evil.test', '127.0.0.1.evil.test']) {
  const r = await get('overview', { Host: host });
  same([r.status, typeof r.json?.error], [403, 'string'], `Host: ${host} is refused`);
}
for (const [what, headers] of Object.entries({
  'another site': { 'Sec-Fetch-Site': 'cross-site' }, 'the Origin of another site': { Origin: 'https://evil.test' }, 'the Origin of another port': { Host: 'localhost:1', Origin: 'http://localhost:2' },
  'a proxy': { 'X-Forwarded-For': '9.9.9.9' }, 'a proxy with Forwarded': { Forwarded: 'for=9.9.9.9' } })) {
  same((await get('overview', headers)).status, 403, `${what} may not read`);
  same((await ask(s, '/_lyn/studio', { headers })).status, 403, `${what} doesn't get the page`);
}
same((await get('overview', { Host: 'localhost:81', Origin: 'http://localhost:81' })).status, 200, 'the same Origin may');
for (const [what, headers] of [['Origin: null', { Origin: 'null' }], ['a page on another port of this computer', { 'Sec-Fetch-Site': 'same-site' }]]) same((await get('overview', headers)).status, 403, `${what} may not`);

const MUTATIONS = ['impersonation/start', 'impersonation/stop', 'env/reveal', 'db/query', 'migrations/run', 'migrations/rollback', 'queue/work', 'queue/retry', 'queue/forget',
  'cache/forget', 'cache/flush', 'profiler/clear', 'ui/remote/install', 'ui/add', 'ui/crud', 'ui/export', 'ui/install', 'live/send', 'schedules/run', 'mail/clear'];
const READS = ['overview', 'routes', 'graph', 'services', 'middlewares', 'impersonation', 'db/tables', 'migrations', 'queue', 'cache', 'profiler', 'ui/catalog', 'diagnostics', 'live', 'schedules'];
for (const a of MUTATIONS) {
  const g = await get(a, X);
  same([g.status, g.headers.allow], [405, 'POST'], `${a} takes only a POST`);
  same((await ask(s, API + a, { method: 'POST', body: '{}', headers: { 'Content-Type': 'application/json' } })).status, 403, `${a} without X-Lyn-Studio`);
  same((await post(a, {}, { 'Sec-Fetch-Site': 'same-site' })).status, 403, `${a} from the same site, another origin`);
  same((await post(a, {}, { Origin: 'http://localhost:1' })).status, 403, `${a} with another Origin`);
}
for (const a of READS) same((await get(a)).status, 200, `${a} can be read`);
for (const a of ['ui/remote', 'ui/remote/preview?file=price/README.md', 'mail']) {
  same((await get(a)).status, 403, `${a} without X-Lyn-Studio`);
  same((await get(a, { ...X, 'Sec-Fetch-Site': 'same-origin' })).status, 200, `${a} with it`);
}
for (const [what, h] of [['no Sec-Fetch-Site', {}], ['same-site', { 'Sec-Fetch-Site': 'same-site' }], ['none', { 'Sec-Fetch-Site': 'none' }], ['another Origin', { 'Sec-Fetch-Site': 'same-origin', Origin: 'http://localhost:1' }]])
  same((await get('ui/remote/demo?file=a.lyncpp&demo=b.lyncpp', h)).status, 403, `the demo frame with ${what}`);

/* ---------------- overview ---------------- */
const FRAMEWORK = { name: 'string', id: 'string', lang: 'string', version: 'string', fileExt: 'string', runtime: 'string', runtimeVersion: 'string', componentsRepo: 'string', keywords: ['string'] };
const FEATURES = ('overview.summary overview.env overview.cache routes.pages routes.endpoints routes.rpc routes.services routes.playground graph auth.impersonation auth.matrix '
  + 'auth.global auth.builtin db.tables db.sql db.migrations db.queue ui.catalog ui.remote ui.crud ui.export ui.install profiler activity.live activity.schedules activity.mail diagnostics diagnostics.files').split(' ');
const o = (await get('overview')).json;
shape(o, { root: 'string', navigation: 'string', filesCount: 'number', componentsCount: 'number', interactiveComponentsCount: 'number', staticComponentsCount: 'number', pagesCount: 'number',
  endpointsCount: 'number', serverFunctionsCount: 'number', dbConnected: 'boolean', dbDriver: 'string', tablesCount: 'number', recentRequests: 'number', recentErrors: 'number',
  lastCompile: { durationMs: 'number', compiledFiles: 'number', totalFiles: 'number', time: 'string', timestamp: 'number' }, refreshMs: 'number',
  env: [{ key: 'string', value: 'string', masked: 'boolean' }], framework: FRAMEWORK, features: ['string'], text: 'object' }, 'overview');
same([o.framework.id, o.framework.lang, o.framework.fileExt, o.framework.runtime], ['lyn-cpp', 'cpp', '.lyncpp', 'C++'], 'the framework');
check(/^\d+\.\d+\.\d+$/.test(o.framework.version), 'the version', o.framework.version);
check(o.framework.keywords.every(k => /^\w+$/.test(k)), 'keywords are words');
same(o.features, FEATURES, 'every section');
same(Object.keys(o.text).sort(), ['accountsEmpty', 'bundlePlaceholder', 'cacheEmpty', 'crudAuthLabel', 'dbNotConnected', 'envEmpty', 'liveEmpty', 'liveEventsEmpty', 'mailEmpty', 'middlewareEmpty', 'queueEmpty', 'queueProgressEmpty', 'rpcPlaceholder', 'schedulesEmpty', 'schedulesNote', 'servicesEmpty'], 'every text');
check(!/php|\$app|composer|LynVal|void\)/i.test(JSON.stringify([o.text, o.framework])), 'no text of another language', JSON.stringify(o.text));
same([o.pagesCount, o.endpointsCount, o.serverFunctionsCount, o.componentsCount, o.interactiveComponentsCount, o.filesCount], [2, 3, 1, 4, 1, 4], 'what the app has');
const env = Object.fromEntries(o.env.map(e => [e.key, e]));
same([env.PAYMENT_SECRET, env.SHORT_TOKEN, env.APP_COLOUR], [{ key: 'PAYMENT_SECRET', value: 'sk_l••••••••mnop', masked: true }, { key: 'SHORT_TOKEN', value: '••••••••', masked: true }, { key: 'APP_COLOUR', value: 'blue', masked: false }], 'secrets are hidden in the middle');
same((await post('env/reveal', { key: 'PAYMENT_SECRET' })).json, { key: 'PAYMENT_SECRET', value: 'sk_live_abcdefghijklmnop' }, 'and shown on demand');
same([(await post('env/reveal', { key: 'PATH' })).status, (await post('env/reveal', {})).status], [404, 404], 'but only what .env sets');

/* ---------------- routes, graph, services, middlewares ---------------- */
const routes = (await get('routes')).json;
shape(routes, { pages: [{ method: 'string', path: 'string', component: 'string', layouts: 'object', attributes: 'object' }],
  endpoints: [{ method: 'string', path: 'string', function: 'string', params: 'object', attributes: ['string'] }],
  serverFunctions: [{ function: 'string', path: 'string', line: 'number', callers: ['string'], params: [{ name: 'string', type: 'string', optional: 'boolean' }], signature: 'string', attributes: ['string'] }] }, 'routes');
same(routes.pages.map(p => [p.path, p.layouts, p.attributes]), [['/', ['shop.Layout'], []], ['/staff', [], ['// @Auth("admin")', '// @NoLayout']]], 'the pages');
same(routes.serverFunctions, [{ function: 'shop.order_tickets', path: 'ui/pages/Index.lyncpp', line: 5, callers: ['shop.Index'], params: [{ name: 'quantity', type: 'int', optional: false }, { name: 'note', type: 'string', optional: true }],
  signature: 'std::string order_tickets(int quantity, const std::string& note = "")', attributes: ['// @Public', '// @RateLimit(100, 60)'] }], 'the function browser code calls, and not the other one');
same(routes.endpoints[0], { method: 'GET', path: '/api/teas/{sku}', function: 'shop.api_tea', params: [], attributes: ['// @Endpoint("GET", "/api/teas/{sku}")', '// @Permission("teas.view")'] }, 'an endpoint');
const ran = await rpc(s, routes.serverFunctions[0].function, [3, 'x']);
same([ran.status, JSON.stringify(ran.json).includes('Ordered: 3')], [200, true], 'the playground can call a function by that name');
const graph = (await get('graph')).json;
shape(graph, { components: [{ id: 'string', name: 'string', file: 'string', line: 'number', kind: 'string', route: 'any', layouts: 'object', props: 'object', renders: 'object', contexts: 'object' }], contexts: 'object', problems: 'object' }, 'graph');
check(graph.components.find(c => c.id === 'shop.Index')?.renders.some(r => r.component === 'shop.Price'), 'who renders what');
same((await get('services')).json, { self: 'studio', services: [] }, 'no services are made up');
const mw = (await get('middlewares')).json;
shape(mw, { global: 'object', builtin: [{ name: 'string', usage: 'string', description: 'string' }], routes: [{ kind: 'string', method: 'string', target: 'string', symbol: 'string', middlewares: 'object', protected: 'boolean' }] }, 'middlewares');
same(mw.routes.map(r => [r.kind, r.target, r.protected]), [['page', '/', false], ['page', '/staff', true], ['endpoint', '/api/teas/{sku}', true], ['endpoint', '/api/keep', false], ['endpoint', '/api/fail', false], ['rpc', 'shop.order_tickets()', false]], 'who is protected');

/* ---------------- impersonation ---------------- */
const im = (await get('impersonation')).json;
same([im.currentUser, im.isImpersonating, im.impersonatorId, im.accounts.map(a => a.email)], [null, false, null, ['ada@example.com', 'ben@example.com']], 'nobody is signed in');
check(!JSON.stringify(im).includes('hash-of'), 'accounts come without what their password is stored as');
const start = await post('impersonation/start', { email: 'BEN@example.com' });
same([start.json.ok, start.json.currentUser?.name, start.json.isImpersonating], [true, 'Ben', true], 'as another account');
const now = (await get('impersonation', { Cookie: start.cookie })).json;
same([now.currentUser?.name, now.isImpersonating], ['Ben', true], 'and it stays');
same((await ask(s, '/staff', { headers: { Cookie: start.cookie } })).status !== 200, true, 'a member is no admin');
const again = await post('impersonation/start', { id: 1 }, { Cookie: start.cookie });
same((await ask(s, '/staff', { headers: { Cookie: again.cookie } })).status, 200, 'an admin is');
const stop = await post('impersonation/stop', {}, { Cookie: again.cookie });
same([stop.json.ok, stop.json.currentUser, stop.json.isImpersonating, stop.json.impersonatorId], [true, null, false, null], 'back to nobody');
same([(await post('impersonation/start', {})).status, (await post('impersonation/start', { id: 99 })).status], [400, 404], 'which account?');

/* ---------------- database ---------------- */
const tables = (await get('db/tables')).json;
shape(tables, { connected: 'boolean', driver: 'string', tables: [{ name: 'string', rows: 'number', columns: [{ name: 'string', type: 'string' }] }] }, 'db/tables');
same(tables.tables.find(t => t.name === 'teas')?.rows, 2, 'how many rows');
const rows = (await get('db/rows?table=users&perPage=1&page=2')).json;
shape(rows, { items: ['object'], total: 'number', page: 'number', perPage: 'number', lastPage: 'number', columns: ['object'] }, 'db/rows');
same([rows.items.length, rows.items[0].name, rows.total, rows.page, rows.perPage, rows.lastPage, rows.items[0].password_hash], [1, 'Ben', 2, 2, 1, 2, '[hidden]'], 'the second page, without the password');
same((await get('db/rows?table=teas&perPage=5000')).json.perPage, 100, 'at most 100 a page');
same([(await get('db/rows?table=nope')).status, (await get('db/rows?table=lyn_sessions')).status, (await get(`db/rows?table=${encodeURIComponent('teas" --')}`)).status], [404, 403, 404], 'no other table, and nobody\'s session');
const sel = (await post('db/query', { sql: 'SELECT sku, price FROM teas ORDER BY sku' })).json;
same([sel.type, sel.rows, sel.count, typeof sel.durationMs], ['select', [{ sku: 'assam', price: 3.9 }, { sku: 'sencha', price: 4.5 }], 2, 'number'], 'a SELECT');
const many = (await post('db/query', { sql: 'WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 500) SELECT i FROM n' })).json;
same([many.rows.length, many.count], [200, 500], 'the first 200 rows, and how many there are');
const endless = await post('db/query', { sql: 'WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n) SELECT i FROM n' });
same([endless.status, endless.json.error], [500, 'Stopped: it took more than 10 seconds'], 'a query without an end is stopped');
const flood = await post('db/query', { allowWrite: true, sql: "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n) INSERT INTO teas (name) SELECT 'flood' FROM n" });
same([flood.status, flood.json?.error, JSON.stringify((await get('db/rows?table=teas')).json).includes('flood'), (await ask(s, '/')).status], [500, 'Stopped: it took more than 10 seconds', false, 200], 'one that writes, too: nothing of it stays, and the app goes on');
for (const sql of ["DELETE FROM teas", "SELECT 1; DELETE FROM teas", "WITH x AS (SELECT 1) DELETE FROM teas", "PRAGMA user_version = 5", "PRAGMA user_version(5)", "/*xxx table_info(*/PRAGMA writable_schema=1", "PRAGMA journal_mode(DELETE)", "ATTACH 'x.db' AS x", "BEGIN", "VACUUM", "-- SELECT\nDROP TABLE teas", "INSERT INTO teas (sku) VALUES ('x') RETURNING sku"]) {
  const r = await post('db/query', { sql });
  check(r.status === 403 && /^Not run, because .*\. To run it anyway, enable "Allow write queries"$/s.test(r.json?.error), `not run: ${sql}`, `${r.status} ${r.text}`);
}
for (const sql of ['EXPLAIN SELECT * FROM teas', 'PRAGMA table_info(teas)', 'PRAGMA user_version;', 'VALUES (1), (2)', ' select 1 ; ']) same((await post('db/query', { sql })).status, 200, `a read: ${sql}`);
same((await post('db/query', { sql: 'SELECT COUNT(*) AS n FROM teas' })).json.rows, [{ n: 2 }], 'nothing was changed');
const wrote = (await post('db/query', { sql: "UPDATE teas SET stock = 1; UPDATE teas SET stock = 2 WHERE sku = 'assam'", allowWrite: true })).json;
same([wrote.type, wrote.affected, typeof wrote.durationMs], ['statement', 3, 'number'], 'with "Allow write queries" it runs');
for (const [sql, status, says] of [['BEGIN', 422, /rolled back/], ['BEGIN IMMEDIATE; UPDATE teas SET stock = 77', 422, /rolled back/], ['SAVEPOINT s; UPDATE teas SET stock = 77', 422, /rolled back/],
  ['BEGIN; UPDATE teas SET stock = 77; NONSENSE', 500, /syntax error/], ['BEGIN; UPDATE teas SET stock = 77; ROLLBACK', 200, /statement/], ['BEGIN; UPDATE teas SET stock = 3; COMMIT', 200, /statement/]]) {
  const said = await post('db/query', { sql, allowWrite: true });
  same([said.status, says.test(said.text)], [status, true], `a transaction that isn't ended leaves nothing open: ${sql}`, said.text);
  same((await post('db/query', { sql: 'SELECT count(*) AS n FROM teas WHERE stock = 77' })).json.rows, [{ n: 0 }], 'and nothing of it is kept');
}
same([(await post('db/query', { sql: 'SELEC 1' })).status, (await post('db/query', { sql: 'SELECT nope FROM teas' })).status, (await post('db/query', { sql: '' })).status], [403, 500, 400], 'mistakes');
same([(await post('db/query', { sql: 'SELECT * FROM lyn_sessions' })).status, (await post('db/query', { sql: 'DELETE FROM lyn_sessions', allowWrite: true })).status], [403, 403], 'sessions stay closed');
check(!(await post('db/query', { sql: 'SELECT * FROM users' })).text.includes('hash-of'), 'stored passwords stay hidden');

/* ---------------- migrations ---------------- */
const m0 = (await get('migrations')).json;
same([m0.connected, m0.directory?.endsWith('/database/migrations'), m0.migrations], [true, true, [{ migration: '001_origin.sql', status: 'pending', batch: null, ran_at: null }]], 'one hasn\'t run');
const m1 = (await post('migrations/run')).json;
same([m1.ok, m1.applied, m1.migrations[0].status, m1.migrations[0].batch], [true, ['001_origin.sql'], 'ran', 1], 'now it has');
check(m1.migrations[0].ran_at, 'and says when', m1.migrations[0]);
check((await get('db/tables')).json.tables.find(t => t.name === 'teas').columns.some(c => c.name === 'origin'), 'the column is there');
const m2 = (await post('migrations/rollback')).json;
same([m2.ok, m2.rolledBack, m2.migrations[0].status], [true, ['001_origin.sql'], 'pending'], 'and undone');

/* ---------------- queue ---------------- */
await ask(s, '/api/keep', { method: 'POST', body: '{"to":"Ben"}', headers: { 'Content-Type': 'application/json' } });
const STATS = { pending: 'number', delayed: 'number', reserved: 'number', failed: 'number', queues: 'object' };
let q = (await get('queue')).json;
shape(q, { connected: 'boolean', initialized: 'boolean', stats: STATS, jobs: [{ id: 'number', queue: 'string', name: 'string', payload: 'object', attempts: 'number', maxAttempts: 'number', priority: 'number', availableAt: 'number',
  reservedAt: 'any', reservedBy: 'any', uniqueKey: 'any', lastError: 'any', createdAt: 'number' }], failed: 'object', progress: 'object' }, 'queue');
same([q.stats.pending, q.stats.queues, q.jobs.map(j => j.name), q.jobs[0].payload], [2, { default: 2 }, ['letter', 'broken'], { to: 'Ben' }], 'what waits');
let w = (await post('queue/work', { maxJobs: 1 })).json;
same([w.ok, w.processed, w.stats.pending], [true, 1, 1], 'one job is done');
await post('db/query', { sql: "UPDATE lyn_jobs SET max_attempts = 1 WHERE type = 'broken'", allowWrite: true });
w = (await post('queue/work', {})).json;
same([w.processed, w.stats.failed], [1, 1], 'the other one fails for good');
q = (await get('queue')).json;
same([q.failed.length, q.failed[0].name, q.failed[0].error_message, typeof q.failed[0].exception_class], [1, 'broken', 'No ink', 'string'], 'and says why');
shape(q.progress, [{ jobId: 'number', queue: 'string', name: 'string', status: 'string', progress: 'number', message: 'string', error: 'any', updatedAt: 'number' }], 'progress');
same([(await post('queue/retry', {})).status, (await post('queue/forget', {})).status], [400, 400], 'which job?');
const retried = (await post('queue/retry', { id: q.failed[0].id })).json;
same([retried.ok, retried.retried, retried.jobId, retried.stats.pending, retried.stats.failed], [true, 1, q.failed[0].id, 1, 0], 'it runs again');
await post('db/query', { sql: 'UPDATE lyn_jobs SET max_attempts = 1', allowWrite: true });
await post('queue/work');
const forgot = (await post('queue/forget', { all: true })).json;
same([forgot.ok, forgot.removed, forgot.stats.failed], [true, 1, 0], 'or is forgotten');

/* ---------------- cache ---------------- */
const c0 = (await get('cache')).json;
shape(c0, { store: 'string', listed: 'boolean', entries: [{ key: 'string', bytes: 'number', expiresAt: 'any' }], now: 'number', error: 'any' }, 'cache');
same([c0.entries.map(e => e.key).sort(), JSON.stringify(c0).includes('a slow result')], [['forever', 'report'], false], 'the names, never the values');
check(c0.entries.find(e => e.key === 'report').expiresAt > c0.now, 'when it ends');
same([(await post('cache/forget', { key: 'report' })).json, (await post('cache/forget', {})).status, (await get('cache')).json.entries.map(e => e.key)], [{ ok: true }, 422, ['forever']], 'one is forgotten');
same([(await post('cache/flush')).json, (await get('cache')).json.entries], [{ ok: true }, []], 'all are');

/* ---------------- profiler ---------------- */
await post('profiler/clear');
await ask(s, '/api/fail', { method: 'POST', body: '{"password":"hush-hush","name":"Ann"}', headers: { 'Content-Type': 'application/json', Authorization: 'Bearer hush-hush', Cookie: 'x=hush-hush' } });
await rpc(s, 'shop.order_tickets', [2, 'note']);
await ask(s, '/?tab=1');
const prof = (await get('profiler')).json;
shape(prof, { entries: [{ id: 'string', time: 'string', timestamp: 'number', method: 'string', uri: 'string', path: 'string', ip: 'string', status: 'number', durationMs: 'number', memoryMb: 'number',
  route: { kind: 'string', pattern: 'any', handler: 'any', params: 'object' }, params: { query: 'object', route: 'object', body: 'any', rpc: 'any' }, headers: 'object', context: { user: 'any', isImpersonating: 'boolean', values: 'object' },
  response: { status: 'number', size: 'number', headers: 'object', preview: 'any' }, queryCount: 'number', totalSqlMs: 'number', queries: 'object', error: 'any' }] }, 'profiler');
same(prof.entries.map(e => [e.method, e.path, e.status, e.route.kind]), [['GET', '/', 200, 'page'], ['POST', '/_lyn/rpc', 200, 'rpc'], ['POST', '/api/fail', 500, 'endpoint']], 'the newest first, without Studio\'s own requests');
const failed = prof.entries[2];
shape(failed.queries, [{ sql: 'string', bindings: 'object', rows: 'any', durationMs: 'number' }], 'queries');
same([failed.queryCount, failed.queries[0].sql.startsWith('SELECT name FROM users'), typeof failed.error], [1, true, 'string'], 'its query and what went wrong');
check(!JSON.stringify(prof).includes('hush-hush'), 'no secret of a request, a header or a query', JSON.stringify(failed));
await ask(s, '/api/fail?many=yes', { method: 'POST', body: '{}', headers: { 'Content-Type': 'application/json' } });
const long = (await get('profiler')).json.entries[0];
await ask(s, '/api/fail?vault=yes', { method: 'POST', body: '{}', headers: { 'Content-Type': 'application/json' } });
const vault = (await get('profiler')).json.entries[0].queries.filter(q => q.sql.includes('?')).map(q => q.bindings);
await post('db/query', { sql: 'DROP TABLE vault', allowWrite: true });
same([vault[0]?.length, vault[0]?.includes('open-sesame'), vault[1]], [1, false, ['no secret']], 'a value that is compared with a secret column which the statement doesn\'t name');
same([long.queryCount, long.queries.length], [61, 50], 'of many queries the first 50 are kept, and all counted');
same([(await get('overview')).json.recentErrors, (await post('profiler/clear')).json, (await get('profiler')).json.entries], [3, { ok: true }, []], 'cleared');

/* ---------------- the kit and the generator ---------------- */
const cat = (await get('ui/catalog')).json;
shape(cat, { catalog: [{ name: 'string', version: 'string', category: 'string', description: 'string', tags: 'object', installed: 'boolean' }], componentsDir: 'string', componentsNamespace: 'string', tables: ['string'], files: ['string'] }, 'ui/catalog');
same([cat.componentsDir, cat.componentsNamespace, cat.tables, cat.files.includes('ui/pages/Index.lyncpp')], ['ui/components', 'app::components', ['teas', 'users'], true], 'where components go');
same((await post('ui/add', { name: 'card' })).json, { ok: true, path: 'ui/components/Card.lyncpp', namespace: 'app::components' }, 'a component of the kit');
same([(await post('ui/add', { name: 'Card' })).status, (await post('ui/add', { name: 'Card', force: true })).status, (await post('ui/add', { name: 'Nope' })).status, (await post('ui/add', {})).status], [409, 200, 404, 400], 'not twice, unless asked');
const ex = (await post('ui/export', { file: 'ui/components/Card.lyncpp', author: 'Ann', version: '2.0.0' })).json;
shape(ex, { ok: 'boolean', bundle: { schema: 'string', name: 'string', version: 'string', description: 'string', author: 'string', license: 'string', tags: ['string'], components: ['string'], source: 'string' } }, 'ui/export');
same([ex.bundle.schema, ex.bundle.name, ex.bundle.components, ex.bundle.author], ['lyn-ui/v1', 'Card', ['Card'], 'Ann'], 'as a bundle');
for (const file of ['.env', 'lyn.json', '../studio/ui/pages/Index.lyncpp', '/etc/passwd', 'app/boot.cpp', 'ui/nope.lyncpp']) check((await post('ui/export', { file })).status >= 400, `${file} can't be exported`);
const mine = JSON.stringify({ schema: 'lyn-ui/v1', name: 'MyBox', source: CARD.replaceAll('PriceTag', 'MyBox') });
same((await post('ui/install', { bundle: mine })).json, { ok: true, path: 'ui/components/MyBox.lyncpp', namespace: 'app::components' }, 'a bundle is installed');
check(fs.readFileSync(path.join(dir, 'ui/components/MyBox.lyncpp'), 'utf8').includes('namespace app::components {\n'), 'in the namespace of the components');
for (const [what, b] of Object.entries({ 'no JSON': '{', 'another schema': '{"schema":"x","name":"A","source":"x"}', 'a path as its name': JSON.stringify({ schema: 'lyn-ui/v1', name: '../../x', source: CARD }), 'a source that doesn\'t compile': JSON.stringify({ schema: 'lyn-ui/v1', name: 'Bad', source: 'lyn::Node Bad() { return <p>; }' }) }))
  same((await post('ui/install', { bundle: b })).status, 422, `a bundle with ${what}`);
same([(await post('ui/install', {})).status, (await post('ui/install', { bundle: mine })).status], [400, 409], 'nothing, and twice');
same((await get('diagnostics')).json, { files: 6, problems: [], checked: ['ui/Api.lyncpp', 'ui/components/Card.lyncpp', 'ui/components/MyBox.lyncpp', 'ui/pages/Index.lyncpp', 'ui/pages/Layout.lyncpp', 'ui/pages/Staff.lyncpp'].map(file => ({ file, errors: 0, warnings: 0 })) }, 'diagnostics');

const settle = async what => { for (let i = 0; i < 300; i++) { await sleep(100); try { if ((await ask(s, what)).status === 200) return true; } catch { /* starting again */ } } return false; };
const crud = (await post('ui/crud', { model: 'teas' })).json;
same([crud.ok, crud.path, crud.component, crud.table, crud.route, typeof crud.mode], [true, 'ui/pages/Teas.lyncpp', 'Teas', 'teas', '/teas', 'string'], 'a page for a table');
check(await settle('/teas'), 'and the page works', s.log.slice(-1500));
let list = await ask(s, '/teas');
check(list.text.includes('Sencha') && list.text.includes('Assam'), 'with its rows');
let r = await rpc(s, 'app.pages.teas_create', ['mug', 'Mug', '12.5', '3']);
check(r.status === 200 && JSON.stringify(r.json).includes('Mug'), 'it adds one', r.text);
r = await rpc(s, 'app.pages.teas_delete', ['1', 1]);
check(r.status === 200 && !JSON.stringify(r.json).includes('Assam'), 'and deletes one', r.text);
same((await post('ui/crud', { model: 'teas' })).status, 409, 'not twice');
const made = (await post('ui/crud', { model: 'OrderItem', fields: 'title:string, count:int, class:string, paid:bool, requires:string', virtual: true, auth: true })).json;
same([made.ok, made.path, made.component, made.table, made.route], [true, 'ui/pages/OrderItems.lyncpp', 'OrderItems', 'order_items', '/order-items'], 'a page for a table that isn\'t there yet');
check(/^database\/migrations\/.*_create_order_items\.sql$/.test(made.migration) && fs.existsSync(path.join(dir, made.migration)), 'with a migration', made);
check(await settle('/teas'), 'the app goes on');
for (let i = 0; i < 100 && (await ask(s, '/order-items').catch(() => ({ status: 0 }))).status === 404; i++) await sleep(100);
same([(await post('migrations/run')).json.applied.length, (await ask(s, '/order-items')).status], [2, 401], 'for who is signed in');
const ben = await post('impersonation/start', { id: 2 });
same((await ask(s, '/order-items', { headers: { Cookie: ben.cookie } })).status, 200, 'and it works');
r = await rpc(s, 'app.pages.order_items_create', ['A box', '2', 'x', true, 'y'], ben.cookie);
check(r.status === 200 && JSON.stringify(r.json).includes('A box'), 'with a field that is a word of C++', r.text);
same((await rpc(s, 'app.pages.order_items_create', ['A box', 2, 'x', true, 'y'])).status, 401, 'nobody else adds one');
same([(await post('ui/crud', {})).status, (await post('ui/crud', { model: 'a b' })).status, (await post('ui/crud', { model: 'Thing' })).status, (await post('ui/crud', { model: 'Thing', fields: 'x y' })).status, (await post('ui/crud', { model: 'lyn_jobs' })).status], [400, 422, 422, 422, 422], 'mistakes');

/* ---------------- the Online Explorer ---------------- */
const rem = (await get('ui/remote', X)).json;
shape(rem, { repo: 'string', branch: 'string', commit: 'string', source: 'string', empty: 'boolean', cached: 'boolean', categories: ['string'], tags: ['string'],
  items: [{ name: 'string', version: 'string', description: 'string', category: 'string', author: 'string', website: 'any', contributedAt: 'string', tags: ['string'], file: 'string', demo: 'any', docs: 'any', faq: 'any', image: 'any', imageUrl: 'any', kind: 'string', installed: 'boolean' }],
  componentsDir: 'string', componentsNamespace: 'string' }, 'ui/remote');
same([rem.repo, rem.branch, rem.commit, rem.source, rem.items.length, rem.items[0].website, rem.items[0].installed], ['lynjsx/cpp-components', 'main', SHA, 'registry.json', 1, null, false], 'one component, without a path that leaves the repository or a website that is code');
same([(await get('ui/remote', X)).json.cached, (await get('ui/remote?refresh=1', X)).json.cached], [true, false], 'kept for a while, unless asked again');
const tree = (await get('ui/remote?repo=some/tree&branch=dev', X)).json;
same([tree.source, tree.items.map(i => [i.name, i.category, i.docs])], ['github-tree', [['DatePick', 'Forms', 'components/forms/DatePick/docs/README.md'], ['Loose', 'General', null]]], 'without a registry.json: its folders');
const none = (await get('ui/remote?repo=nobody/nothing', X)).json;
same([none.empty, none.commit, none.items], [true, null, []], 'a repository that isn\'t there');
same([(await get('ui/remote?repo=../x', X)).status, (await get('ui/remote?branch=../x', X)).status], [422, 422], 'a repository is owner/name');
const pre = (await get('ui/remote/preview?file=price/PriceTag.lyncpp', X)).json;
same([pre.file, pre.kind, pre.source, pre.bundle], ['price/PriceTag.lyncpp', 'lyn', CARD, null], 'its source');
same([(await get('ui/remote/preview?file=price/README.md', X)).json.kind, (await get('ui/remote/preview', X)).status, (await get('ui/remote/preview?file=../x.lyncpp', X)).status], ['markdown', 400, 502], 'its text');
const demos = path.join(dir, '.lyn-cache/studio-demos'), twoDaysAgo = Date.now() / 1000 - 2 * 86400;
for (const [name, old] of [['studio_demo_old', true], ['studio_demo_new', false], ['mine', true]]) { fs.mkdirSync(path.join(demos, name, 'ui'), { recursive: true }); if (old) fs.utimesSync(path.join(demos, name), twoDaysAgo, twoDaysAgo); }
const demo = await get(`ui/remote/demo?file=price/PriceTag.lyncpp&demo=price/Demo.lyncpp`, { 'Sec-Fetch-Site': 'same-origin' });
same([demo.status, demo.headers['x-frame-options'], demo.text.includes('<b class="price-tag">42</b>')], [200, 'SAMEORIGIN', true], 'its demo, compiled');
const drawn = async f => { const r = await get(`ui/remote/demo?file=price/PriceTag.lyncpp&demo=price/${f}.lyncpp`, { 'Sec-Fetch-Site': 'same-origin' }); return [r.status, r.text]; };
same(fs.readdirSync(demos).filter(n => ['studio_demo_old', 'studio_demo_new', 'mine'].includes(n)).sort(), ['mine', 'studio_demo_new'], 'a demo nobody opened for a day is deleted, and nothing else');
const [es, et] = await drawn('Env');
check(es === 200 && et.includes('data-secret="none"') && !et.includes('said aloud'), "a demo doesn't get the environment of the app, and what it prints isn't in its page", et.slice(0, 400));
const [cs, ct] = await drawn('Crash');
same([cs, ct.split('\n')[0], (await ask(s, '/teas')).status], [500, 'The demo ended before its page was done.', 200], 'one that crashes ends alone');
const [ws, wt] = await drawn('Wrong');
check(ws === 500 && wt.startsWith("The demo doesn't compile:\n") && wt.includes('h2'), "one with a mistake says which", wt);
const inst = (await post('ui/remote/install', { file: 'price/PriceTag.lyncpp', commit: SHA })).json;
same([inst.ok, inst.path, inst.namespace, inst.commit, /^[0-9a-f]{64}$/.test(inst.sha256)], [true, 'ui/components/PriceTag.lyncpp', 'app::components', SHA, true], 'installed');
const lock = JSON.parse(fs.readFileSync(path.join(dir, 'lyn-ui.lock.json')));
same([lock.components['ui/components/PriceTag.lyncpp'].commit, lock.components['ui/components/PriceTag.lyncpp'].sha256], [SHA, inst.sha256], 'and written down in lyn-ui.lock.json');
same([(await post('ui/remote/install', { file: 'price/PriceTag.lyncpp' })).status, (await post('ui/remote/install', { file: 'price/README.md' })).status, (await post('ui/remote/install', {})).status], [409, 422, 400], 'not twice, only components');
fs.writeFileSync(hub, fs.readFileSync(hub, 'utf8').replaceAll('price-tag', 'price-bad'));
same([(await post('ui/remote/install', { file: 'price/PriceTag.lyncpp', force: true })).status, fs.readFileSync(path.join(dir, 'ui/components/PriceTag.lyncpp'), 'utf8').includes('price-bad')], [409, false], 'another text for the same commit is refused');

/* ---------------- with a mistake in the source, Studio still answers ---------------- */
await settle('/teas');
fs.writeFileSync(path.join(dir, 'ui/pages/Bad.lyncpp'), '#include <lyn/lyn.hpp>\nlyn::Node Bad() {\n    return <p><b>x</p>;\n}\n');
let d;
for (let i = 0; i < 100; i++) { await sleep(100); d = await get('diagnostics').catch(() => null); if (d?.json?.problems?.length) break; }
shape(d.json, { files: 'number', problems: [{ message: 'string', file: 'string', line: 'number', column: 'number' }] }, 'diagnostics');
same([d.json.problems[0].file, d.json.problems[0].line], ['ui/pages/Bad.lyncpp', 3], 'where the mistake is');
for (let i = 0; i < 100 && (await ask(s, '/').catch(() => ({ status: 0 }))).status !== 500; i++) await sleep(100);
same([(await ask(s, '/')).status, (await ask(s, '/_lyn/studio')).status, (await get('overview')).status, (await get('diagnostics')).json.problems.length], [500, 200, 200, 1], 'Studio is there while the app isn\'t');
await s.stop();

/* ---------------- on a live site there is no Studio; without a database it says so ---------------- */
const live = await serve(app('studio-live', { '.env': 'APP_ENV=production\nAPP_KEY=0123456789abcdef0123456789abcdef\n', 'ui/pages/Index.lyncpp': files['ui/pages/Staff.lyncpp'].replace('// @Auth("admin")\n', '') }), PORT);
for (const u of ['/_lyn/studio', '/_lyn/studio/api/overview']) same((await ask(live, u)).status, 404, `${u} in production`);
await live.stop();
const bare = await serve(app('studio-bare', { 'ui/pages/Index.lyncpp': files['ui/pages/Staff.lyncpp'].replace('// @Auth("admin")\n', '') }, { database: undefined }), PORT);
const bget = async a => (await ask(bare, API + a)).json, bpost = async (a, body = {}) => (await ask(bare, API + a, { method: 'POST', headers: X, body: JSON.stringify(body) })).status;
const bo = await bget('overview');
same([typeof bo.dbConnected, (await bget('impersonation')).accounts], ['boolean', []], 'an app without "database"');
await bare.stop();
done('Studio');
