// The answers of Studio's and the Admin Console's API have the fields and types that every Lyn port's have: the `shapes`
// blocks of studio-api.md, which is lyn-php's docs/studio-api.md as it is (never edited here).   node tests/test_contract.mjs
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, app, ask, check, done, hub, rpc, run, same, serve, sleep, PORT } from './lib.mjs';

const DOC = fs.readFileSync(path.join(ROOT, 'tests/studio-api.md'), 'utf8');

/* `{name: string, tags?: [string]}|null` as data; "How to read them" in the document says what it means */
function parse(text) {
  const tokens = text.match(/"[^"]*"|<\w+>|\w+\??|[{}[\]|:,]|\S/g) ?? [];
  let at = 0;
  const expect = t => { if (tokens[at] !== t) throw new Error(`Expected ${t} before: ${tokens.slice(at, at + 8).join(' ')}`); at++; };
  const union = () => {
    const any = [];
    do {
      const t = tokens[at++] ?? 'the end';
      if (t === '[') { any.push({ list: union() }); expect(']'); } else if (t === '{') {
        const object = {};
        while ((tokens[at] ?? '}') !== '}') {
          const name = tokens[at++];
          if (!/^(<\w+>|\w+\??)$/.test(name) || name in object) throw new Error(`Not a field's name, or one that is there twice: ${name}`);
          expect(':');
          object[name] = union();
          if (tokens[at] !== '}') expect(',');
        }
        expect('}');
        any.push({ object });
      } else if (t[0] === '"' || ['string', 'number', 'bool', 'null', 'any', 'true'].includes(t)) any.push(t);
      else throw new Error(`Not a type: ${t}`);
    } while (tokens[at] === '|' && ++at);
    return any;
  };
  const shape = union();
  if (at < tokens.length) throw new Error(`Left over: ${tokens.slice(at, at + 8).join(' ')}`);
  return shape;
}

/* What is different between a shape and an answer; null: nothing. seen: the fields an answer had */
function problem(any, value, where, seen) {
  const found = [];
  for (const shape of any) {
    const here = new Set(), p = problemWith(shape, value, where, here);
    if (p === null) { here.forEach(x => seen.add(x)); return null; }
    found.push(p);
  }
  return found.sort((a, b) => b.split(' ')[0].length - a.split(' ')[0].length)[0];
}
function problemWith(shape, value, where, seen) {
  const is = `${where} is ${(JSON.stringify(value) ?? 'missing').slice(0, 80)}`;
  if (typeof shape === 'string') {
    const fits = { string: () => typeof value === 'string', number: () => typeof value === 'number', bool: () => typeof value === 'boolean', null: () => value === null, true: () => value === true, any: () => value !== undefined };
    return (fits[shape] ?? (() => value === shape.slice(1, -1)))() ? null : `${is}, not ${shape}`;
  }
  if (shape.list) {
    if (!Array.isArray(value)) return `${is}, not a list`;
    for (const [i, x] of value.entries()) { const p = problem(shape.list, x, `${where}[${i}]`, seen); if (p) return p; }
    return null;
  }
  const other = Object.entries(shape.object).find(([k]) => k[0] === '<')?.[1];
  if (typeof value !== 'object' || value === null || Array.isArray(value)) return `${is}, not an object`;
  for (const [name, types] of Object.entries(shape.object)) {
    const plain = name.replace(/\?$/, '');
    if (name[0] === '<') continue;
    if (!(plain in value)) { if (plain === name) return `${where}.${plain} is documented but isn't there`; continue; }
    seen.add(`${where}.${plain}`.replace(/\[\d+\]/g, '[]'));
    const p = problem(types, value[plain], `${where}.${plain}`, seen);
    if (p) return p;
  }
  for (const [name, x] of Object.entries(value)) {
    if (name in shape.object || `${name}?` in shape.object) continue;
    if (!other) return `${where}.${name} isn't in the document`;
    const p = problem(other, x, `${where}.${name}`, seen);
    if (p) return p;
  }
  return null;
}
const fields = (any, where) => any.flatMap(s => s.list ? fields(s.list, `${where}[]`) : Object.entries(s.object ?? {}).filter(([k]) => k[0] !== '<')
  .flatMap(([k, t]) => [`${where}.${k.replace(/\?$/, '')}`, ...fields(t, `${where}.${k.replace(/\?$/, '')}`)]));

/* The test itself: a wrong document or answer is noticed */
for (const [wrong, why] of Object.entries({ '{a: string': 'Expected ,', '{a string}': 'Expected :', '{a: text}': 'Not a type: text', '[string': 'Expected ]', '{a: string} b': 'Left over: b', '{a: string, a: bool}': "Not a field's name", '': 'Not a type' })) {
  let said = '';
  try { parse(wrong); } catch (e) { said = e.message; }
  check(said.includes(why), `the notation is read strictly: ${wrong}`, said);
}
{
  const shape = parse('{id: number|string, kind: "a"|"b", tags?: [{n: number}], map: {<name>: bool}, ok: true}');
  same(problem(shape, { id: 1, kind: 'a', map: { any: true }, ok: true }, 'x', new Set()), null, 'an answer that fits');
  for (const [v, why] of [[{ id: '1', kind: 'c', map: {}, ok: true }, 'x.kind is "c"'], [{ id: null, kind: 'a', map: {}, ok: true }, 'x.id is null'], [{ id: 1, kind: 'a', map: { a: 1 }, ok: true }, 'x.map.a is 1, not bool'],
    [{ id: 1, kind: 'a', map: {}, ok: true, more: 1 }, "x.more isn't in the document"], [{ id: 1, kind: 'a', map: {} }, "x.ok is documented but isn't there"], [{ id: 1, kind: 'a', map: {}, ok: true, tags: [{ n: '5' }] }, 'x.tags[0].n is "5", not number'], [[], 'not an object']])
    check(String(problem(shape, v, 'x', new Set())).includes(why), `and one that doesn't: ${why}`);
}

const shapes = {};
for (const [, block] of DOC.matchAll(/^```shapes\n([^]*?)^```$/gm))
  for (const entry of block.split(/^(?=[a-z][\w/-]* = )/m).filter(Boolean)) {
    const [, action, text] = /^(\S+) = ([^]*)$/.exec(entry);
    check(!shapes[action], `${action} is described once`);
    shapes[action] = parse(text);
  }
check(Object.keys(shapes).length > 30, 'the document has its shapes', Object.keys(shapes).length);

const seen = new Set();
const matches = (action, answer) => same(problem(shapes[action], answer, action, seen), null, `the answer of ${action} is what the document says`);
/* Not in the document, and said on purpose: the generator also tells which migration it wrote */
const withoutMore = (action, v) => { if (action === 'ui/crud' && v) delete v.migration; return v; };

/* ---------------- an app that has something of everything ---------------- */
const H = '#include <lyn/lyn.hpp>\n', SHA = 'c'.repeat(40);
const CARD = `${H}namespace their::place {\n// A pill\nlyn::Node Pill(const std::string& label) { return <b>{label}</b>; }\n}\n`;
const github = hub('contract');
const RAW = `https://raw.githubusercontent.com/lynjsx/cpp-components/${SHA}/`;
const LIBRARY = {
  'https://api.github.com/repos/lynjsx/cpp-components/commits/main': [200, JSON.stringify({ sha: SHA })],
  [`${RAW}registry.json`]: [200, JSON.stringify({ components: [{ name: 'Pill', file: 'pill/Pill.lyncpp', demo: 'pill/Demo.lyncpp', docs: 'pill/README.md', faq: 'pill/FAQ.md', image: 'pill/pill.png', description: 'A pill', category: 'Display', version: '1.2.0', tags: ['round'],
    contributor: { name: 'Ada', website: 'https://ada.example', date: '2026-12-01' } }] })],
  [`${RAW}pill/Pill.lyncpp`]: [200, CARD], [`${RAW}pill/README.md`]: [200, '# Pill\n'],
  [`${RAW}pill/Round.lyn-ui.json`]: [200, JSON.stringify({ schema: 'lyn-ui/v1', name: 'Pill', source: CARD })],
};
github.tell(LIBRARY);
const dir = app('contract', {
  '.env': 'APP_KEY=0123456789abcdef0123456789abcdef\nAPP_NAME="Contract"\n',
  'app/boot.cpp': `${H}
void lyn_app_bootstrap(lyn::App&) {
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT NOT NULL DEFAULT 'x', email TEXT, role TEXT, password_hash TEXT);"
                        "CREATE TABLE IF NOT EXISTS books (id INTEGER PRIMARY KEY, title TEXT);");
    if (lyn::Db::scalarInt("SELECT COUNT(*) FROM users") == 0) {
        lyn::Db::exec("INSERT INTO users VALUES (1,'Ada','ada@example.com','admin',?), (2,'Ben','ben@example.com','member','')", {lyn::Auth::hash("the right one")});
        lyn::Db::exec("INSERT INTO books (title) VALUES ('Emma')");
    }
    lyn::Perms::define("books.read", "Books", "May read");
    lyn::Perms::grantRole("reader", "books.read");
    lyn::Perms::assignRole("1", "reader");
    lyn::Admin::add({.id = "rebuild", .title = "Rebuild", .params = "deep:bool", .run = [](const lyn::Json& args) { return args; }});
}
`,
  'ui/pages/Layout.lyncpp': `${H}namespace shop {\nlyn::Node Layout(const lyn::Node& children) { return <main>{children}</main>; }\n}\n`,
  'ui/pages/Index.lyncpp': `${H}namespace shop {
// @Public
std::string order(int quantity, const std::string& note = "") { (void)note; return std::to_string(quantity); }
lyn::Node Index() {
    auto n = lyn::context("basket", 1);
    auto answer = lyn::state("");
    return <section permission="books.read"><Price amount={3} /><b>{n}</b><button onClick={[&]{ n++; answer = order(n); }}>{answer}</button></section>;
}
}
`,
  'ui/components/Price.lyncpp': `${H}namespace shop {\nlyn::Node Price(int amount, const std::string& sign = "$") { return <b>{sign}{amount}</b>; }\n}\n`,
  'ui/pages/Staff.lyncpp': `${H}namespace shop {\n// @Permission("books.read")\n// @NoLayout\nlyn::Node Staff() { return <p>staff</p>; }\n}\n`,
  'ui/Api.lyncpp': `${H}namespace shop {
// @Init
void rules() { lyn::Live::allow("orders", "public"); }
// @Scheduled("0 3 * * *")
void nightly() { lyn::Live::emit("orders"); }
// @Scheduled("0 0 31 2 *")
void fails() { throw std::runtime_error("No"); }
// @Endpoint("POST", "/api/keep/{shelf}")
lyn::Json api_keep(const lyn::Request& r) {
    lyn::Cache::set("report", "slow", 600);
    lyn::Cache::set("forever", 1, 0);
    lyn::Queue::push("letter", r.body(), {.unique = "one"});
    lyn::Queue::push("broken", lyn::Json::object(), {.priority = 0, .attempts = 1});
    lyn::Mailer::send("Ben <ben@example.com>", "Hello", "Welcome");
    return lyn::Db::query("SELECT id, title FROM books WHERE id = ?", {1});
}
// @Endpoint("GET", "/api/admin/books")
// @Admin(title="Books", type="table", group="Shop", icon="box", order=1, groupOrder=3, ability="books.read", columns="id, title", confirm="Sure?", fields='{"q": {"label": "Search", "help": "By title"}, "sort": {"options": ["title"]}}')
lyn::Json api_books() { return lyn::Db::query("SELECT * FROM books"); }
// @Endpoint("POST", "/api/admin/books/{id}")
// @Admin(title="Change", group="Shop", fields='{"cover": {"type": "file"}, "pages": {"type": "number", "min": 1, "max": 9, "step": 1}}')
lyn::Json api_book() { return 1; }
// @Admin(title="Refund", type="form", group="Shop")
int refund(int64_t id, double amount, std::optional<std::string> note, bool notify = true) { (void)note; (void)notify; return static_cast<int>(id + static_cast<int64_t>(amount)); }
// @Job("letter")
lyn::Json letter(const lyn::Json& payload, const lyn::Job& job) { job.progress(40, "Writing"); return payload; }
// @Job("broken")
void broken() { throw std::runtime_error("No ink"); }
}
`,
  'database/migrations/001_origin.sql': "ALTER TABLE books ADD COLUMN origin TEXT DEFAULT '';\n-- down\nALTER TABLE books DROP COLUMN origin;\n",
}, { sources: ['ui'], auth: { table: 'users' }, navigation: 'spa' });

let s = await serve(dir, PORT, { env: { ...github.env, LYN_JOBS: 'off' } });
const X = { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' };
let cookie = '';
const studio = async (action, body, extra = {}) => {
  const r = await ask(s, `/_lyn/studio/api/${action}`, body === undefined ? { headers: { ...X, Cookie: cookie, ...extra } } : { method: 'POST', headers: { ...X, Cookie: cookie, ...extra }, body: JSON.stringify(body) });
  const name = action.split('?')[0];
  check(r.status === 200, `${action} answers`, `${r.status} ${r.text.slice(0, 300)}`);
  if (r.cookie) cookie = r.cookie;
  matches(name, withoutMore(name, r.json));
  return r.json;
};
const settle = async () => { for (let i = 0; i < 300; i++) { await sleep(100); try { if ((await ask(s, '/api/admin/books')).status === 200) return; } catch { /* starting again */ } } };
try {
  await ask(s, '/api/keep/a?x=1', { method: 'POST', headers: { 'Content-Type': 'application/json', Authorization: 'Bearer x' }, body: '{"to":"Ben"}' });
  await rpc(s, 'shop.order', [2, 'x']);
  await ask(s, '/');
  await ask(s, '/nothing-here');
  for (const a of ['overview', 'routes', 'graph', 'services', 'middlewares', 'impersonation', 'db/tables', 'db/rows?table=users', 'migrations', 'queue', 'cache', 'profiler', 'ui/catalog', 'ui/remote', 'ui/remote/preview?file=pill/Pill.lyncpp', 'ui/remote/preview?file=pill/README.md', 'ui/remote/preview?file=pill/Round.lyn-ui.json', 'diagnostics']) await studio(a);
  await studio('impersonation/start', { id: 2 });
  await studio('impersonation');
  await ask(s, '/', { headers: { Cookie: cookie } });
  await studio('profiler');
  await studio('impersonation/stop', {});
  await studio('env/reveal', { key: 'APP_NAME' });
  await studio('db/query', { sql: 'SELECT * FROM users' });
  await studio('db/query', { sql: 'CREATE TABLE "order-items" (id INTEGER PRIMARY KEY, "naïve ""x""" TEXT)', allowWrite: true });
  await studio('db/tables');
  same((await studio('db/rows?table=order-items')).columns.map(c => c.name), ['id', 'naïve "x"'], 'a table with an odd name');
  await studio('migrations/run', {});
  await studio('migrations');
  await studio('migrations/rollback', {});
  await studio('queue/work', {});
  const failed = (await studio('queue')).failed;
  same(failed.map(j => j.error_message), ['No ink'], 'a job failed');
  await studio('queue/retry', { id: failed[0].id });
  await studio('queue/work', {});
  await studio('queue/retry', { all: true });
  await studio('queue/work', {});
  await studio('queue');
  await studio('queue/forget', { id: String((await studio('queue')).failed[0].id) });
  await studio('queue/forget', { all: true });
  // What the app does when nobody looks at it
  await studio('schedules');
  await studio('schedules/run', { id: '0:shop.nightly' });
  same((await studio('schedules/run', { id: '1:shop.fails' })).status, 'failed', 'a task that fails');
  await studio('schedules');
  await studio('live/send', { channel: 'orders', payload: '{"a":1}' });
  await studio('live');
  const [sent] = (await studio('mail')).messages;
  await studio(`mail/message?id=${sent.id}`);
  await studio('mail/clear', {});
  await studio('cache/forget', { key: 'report' });
  await studio('cache/flush', {});
  await studio('ui/remote/install', { file: 'pill/Pill.lyncpp' });
  await studio('ui/add', { name: 'Card' });
  await studio('ui/export', { file: 'ui/components/Card.lyncpp' });
  await studio('ui/install', { bundle: JSON.stringify({ schema: 'lyn-ui/v1', name: 'Added', source: CARD.replaceAll('Pill', 'Added') }) });
  fs.writeFileSync(path.join(dir, 'ui/components/Uses.lyncpp'), `${H}namespace app::components {\nlyn::Node Uses() { return <Card title="x"><Added label="y" /></Card>; }\n}\n`);
  same((await studio('ui/export', { file: 'ui/components/Uses.lyncpp' })).bundle.requires, ['app.components.Added', 'app.components.Card'], 'what an exported component needs');
  await studio('ui/crud', { model: 'Book' });
  // A library whose list has the wrong types, one without a list, and none at all
  const sha = [200, JSON.stringify({ sha: SHA, tree: [{ type: 'blob', path: 'Loose.lyncpp' }, { type: 'blob', path: 'components/2026/Pill/component/Pill.lyncpp' }, 7] })];
  const junk = { components: [{ file: 'A.lyncpp', name: ['x'], version: 2, description: { a: 1 }, category: 2026, author: null, tags: ['ok', ['no'], null, 5], website: ['https://x.example'], contributor: { name: ['x'], website: 'javascript:alert(1)', date: 20261210 }, demo: 1, docs: '../../etc/passwd' }, { file: ['B.lyncpp'] }, 'C.lyncpp', null] };
  for (const [names, world] of [
    ['A', { ...LIBRARY, [`${RAW}registry.json`]: [200, JSON.stringify(junk)] }],
    ['Loose,Pill', { 'https://api.github.com/repos/lynjsx/cpp-components/commits/main': sha, [`https://api.github.com/repos/lynjsx/cpp-components/git/trees/${SHA}?recursive=1`]: sha }],
    ['', {}]]) {
    github.tell(world);
    const list = await studio('ui/remote?refresh=1');
    same(list.items.map(i => i.name).sort().join(), names, `a library with ${names || 'nothing'}`);
    same(list.commit === null, names === '', 'its commit');
    if (names === 'A') same([list.items[0].version, list.items[0].description, list.items[0].category, list.items[0].website, list.items[0].contributedAt, list.items[0].tags, list.items[0].demo, list.items[0].docs], ['2', '', '2026', null, '20261210', ['ok', '5'], null, null], 'odd values in a list');
  }
  await settle();
  // A table that can't be read: its module isn't there
  await s.stop();
  await run(['-batch', path.join(dir, 'database/app.sqlite'), '.dbconfig defensive off', "PRAGMA writable_schema = ON; INSERT INTO sqlite_master (type, name, tbl_name, rootpage, sql) VALUES ('table', 'broken', 'broken', 0, 'CREATE VIRTUAL TABLE broken USING nosuchmodule(id)');"], { bin: 'sqlite3' });
  s = await serve(dir, PORT, { env: { ...github.env, LYN_JOBS: 'off' } });
  const tables = (await studio('db/tables')).tables;
  same([tables.find(t => t.name === 'broken').rows, tables.find(t => t.name === 'broken').columns, tables.find(t => t.name === 'users').rows], [null, [], 2], 'a table that can\'t be read, beside one that can');
  // Without mistakes there is nothing to describe one with
  fs.writeFileSync(path.join(dir, 'ui/pages/Bad.lyncpp'), `${H}lyn::Node Bad() {\n    return <p><b>x</p>;\n}\n`);
  for (let i = 0; i < 100; i++) { await sleep(100); if ((await ask(s, '/_lyn/studio/api/diagnostics').catch(() => null))?.json?.problems?.length) break; }
  await studio('diagnostics');
  await studio('graph');
  fs.rmSync(path.join(dir, 'ui/pages/Bad.lyncpp'));
  await settle();

  /* ---------------- the Admin Console ---------------- */
  const A = { 'X-Lyn-Admin': '1', 'Content-Type': 'application/json' };
  const signed = await ask(s, '/_lyn/admin/api/login', { method: 'POST', headers: A, body: '{"email":"ada@example.com","password":"the right one"}' });
  const admin = async (action, body, method = body === undefined ? 'GET' : 'POST') => {
    const r = await ask(s, `/_lyn/admin/api/${action}`, { method, headers: { ...A, Cookie: signed.cookie }, body: body === undefined ? undefined : JSON.stringify(body) });
    check(r.status === 200, `${method} ${action} answers`, `${r.status} ${r.text.slice(0, 300)}`);
    matches(action.split('?')[0], r.json);
    return r.json;
  };
  const schema = await admin('schema'), registered = schema.items.find(i => i.id === 'registered:rebuild');
  same([registered.kind, registered.discovery, registered.icon, registered.description], ['admin_rpc', 'registered', '', ''], 'one registered in code');
  const from = {};
  for (const i of schema.items) for (const p of i.params) (from[i.id.split(':')[0]] ??= new Set()).add(p.source);
  same([[...from.endpoint].sort(), [...from.admin_rpc]], [['body', 'file', 'path', 'query'], ['arg']], 'where the values of an item come from');
  await studio('profiler/clear', {});
  await admin('rbac/permissions', { key: 'cards.burn', label: 'Burn cards' });
  await admin('rbac');
  await admin('rbac/permissions', { key: 'cards.burn' }, 'DELETE');
  const role = (await admin('rbac/roles', { name: 'Night shift', permissions: ['cards.*'] })).role;
  const group = (await admin('rbac/groups', { name: 'Night', roleIds: [role.id], memberIds: ['1', 'someone@else'] })).group;
  await admin('rbac');
  await admin('rbac/inspect?userId=1&check=cards.play');
  await admin('rbac/groups', { id: group.id }, 'DELETE');
  await admin('rbac/roles', { id: String(role.id) }, 'DELETE');
} finally { await s.stop(); }

/* ---------------- an app without anything ---------------- */
s = await serve(app('contract-bare', { 'ui/pages/Index.lyncpp': `${H}lyn::Node Index() { return <p>x</p>; }\n` }, { database: undefined }), PORT, { env: github.env });
cookie = '';
try {
  for (const a of ['overview', 'routes', 'graph', 'services', 'middlewares', 'impersonation', 'db/tables', 'migrations', 'queue', 'cache', 'profiler', 'ui/catalog', 'ui/remote', 'diagnostics']) await studio(a);
} finally { await s.stop(); }

/* Every documented field was in some answer: one that nothing sends is as wrong as one that is missing */
const never = Object.keys(shapes).flatMap(a => fields(shapes[a], a)).filter(f => !seen.has(f));
const PHP = ['overview.phpVersion', 'schema.phpVersion', 'schema.items[].params[].phpType', 'routes.endpoints[].params[].variadic', 'routes.endpoints[].params[].byRef']; // lyn-php's own
/* A lyn-cpp app has no replicas of a service to list, and an endpoint takes the request: it has no parameters of its own */
const NOT_HERE = never.filter(f => /^(services\.services\[\]|routes\.endpoints\[\]\.params\[\])\./.test(f)
  // no durable workflows, no tracing, one database, a check without warnings, migrations that always run; and mail has no other addressees and nothing attached
  || /^(workflows|workflows\/run|traces|traces\/trace|traces\/clear|db\/connections)\./.test(f) || ['diagnostics.problems[].severity', 'migrations.runnable'].includes(f) || f.startsWith('mail/message.attachments[].'));
same(never.filter(f => !PHP.includes(f) && !NOT_HERE.includes(f)), [], 'documented fields that no answer had');
done('The contract of the shared pages');
