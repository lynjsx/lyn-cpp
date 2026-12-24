// Studio's and the Admin Console's pages, used as a person does: the cases are in tests/pages, which run the pages with what
// this port really answers about an app that has something in every section. All of them run in the small DOM of dom.js, those of
// activity.js once more in jsdom (`npm ci --ignore-scripts` in tests/pages), which reads and writes HTML as browsers do.
//   node tests/test_pages.mjs
import fs from 'node:fs';
import path from 'node:path';
import { PORT, ROOT, TMP, app, ask, check, done, hub, rpc, run, same, serve } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n', COMMIT = 'a1b2c3d4'.repeat(5), LIBRARY = 'components/Feedback/StatusBadge/', REPO = 'lynjsx/cpp-components';
const RAW = `https://raw.githubusercontent.com/${REPO}/${COMMIT}/`;
const github = hub('pages');
github.tell({
  [`https://api.github.com/repos/${REPO}/commits/main`]: [200, JSON.stringify({ sha: COMMIT })],
  [`${RAW}registry.json`]: [200, JSON.stringify({ components: [{ name: 'StatusBadge', version: '1.1.0', category: 'Feedback', author: 'Jane Dev', website: 'https://janedev.example', contributedAt: '2026-12-10', description: 'A small pill', tags: ['badge', 'status'],
    file: `${LIBRARY}component/StatusBadge.lyncpp`, demo: `${LIBRARY}demo/Demo.lyncpp`, docs: `${LIBRARY}docs/README.md`, faq: `${LIBRARY}faq/FAQ.md`, image: `${LIBRARY}preview.png` }] })],
  [`${RAW}${LIBRARY}component/StatusBadge.lyncpp`]: [200, `${H}lyn::Node StatusBadge(const std::string& label) { return <span>{label}</span>; }\n`],
  [`${RAW}${LIBRARY}demo/Demo.lyncpp`]: [200, `${H}lyn::Node Demo() { return <StatusBadge label="Online" />; }\n`],
  [`${RAW}${LIBRARY}docs/README.md`]: [200, '# StatusBadge\n\nA **pill**.\n'],
  [`${RAW}${LIBRARY}faq/FAQ.md`]: [200, '## Why?\n\nBecause.\n'],
});
const dir = app('pages', {
  '.env': 'APP_NAME=Shop\nAPP_KEY=0123456789abcdef0123456789abcdef\nCACHE_DRIVER=file\n',
  'app/boot.cpp': `${H}#include "lyn_eval.h"
void lyn_app_bootstrap(lyn::App& app) {
    lyn::Db::exec("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password TEXT)");
    if (!lyn::Db::scalarInt("SELECT COUNT(*) FROM users")) {
        lyn::Db::exec("INSERT INTO users VALUES (1,'Ada','ada@example.com','admin','x'), (2,'Bob','bob@example.com','editor','x'), (3,'Cy','cy@example.com','viewer','x')");
        lyn::Perms::grantRole("editors", "cards.view");
    }
    lyn::Admin::group("Cards", "tasks", 1, "Every card");
    lyn::Admin::add({.id = "rebuild", .title = "Rebuild the index", .group = "Maintenance", .run = [](const lyn::Json&) { return lyn::Json::object({{"ok", true}}); }});
    lyn_schedule_add(&app.raw->schedule, "odd", "not a cron");
}
`,
  'ui/pages/Layout.lyncpp': `${H}namespace shop::pages {\nlyn::Node Layout(const lyn::Node& children) {\n    auto cart = lyn::context("cart", 0);\n    return <main><span>{cart}</span>{children}</main>;\n}\n}\n`,
  'ui/pages/Index.lyncpp': `${H}using namespace shop::components;
namespace shop::pages {
// @Public
// @Admin(title="Save a card", type="action", group="Cards", confirm="Sure?", danger=true)
std::string save_card(const std::string& title, int copies = 1) { (void)copies; return title; }
lyn::Node Index() {
    auto cart = lyn::context("cart", 0);
    auto left = lyn::state(1);
    auto saved = lyn::state("");
    return <section><Card title="Cart"><button onClick={[&] { cart++; saved = save_card("x", 1); left--; }}>Add {left}{saved}</button></Card></section>;
}
}
`,
  'ui/components/Card.lyncpp': `${H}namespace shop::components {\nlyn::Node Card(const std::string& title, const lyn::Node& children) {\n    return <div permission="cards.view"><h2>{title}</h2>{children}</div>;\n}\n}\n`,
  'ui/api/Cards.lyncpp': `${H}namespace shop::api {
// @Endpoint("GET", "/api/cards")
// @Auth
// @Admin(title="All cards", type="table", group="Cards", columns="title, n", fields='{"status": {"label": "Status", "input": "select", "options": {"open": "Open", "done": "Done"}, "help": "Which ones", "placeholder": "any"}}')
lyn::Json cards() { return *lyn::Json::parse(R"({"items": [{"id": 1, "title": "One", "n": 5}, {"id": 2, "title": "Two", "n": 7}]})"); }
// @Admin(title="Import cards", type="import", group="Cards", columns="title, n")
lyn::Json import_cards(const lyn::Json& rows) { return lyn::Json::object({{"imported", rows.size()}}); }
// @Admin(title="Numbers", type="stats", group="Reports", icon="chart", groupOrder=3)
lyn::Json card_numbers() { return lyn::Json::object({{"cards", 2}, {"open", true}}); }
// @Service("billing")
int charge(int amount) { return amount; }
}
`,
  'ui/Work.lyncpp': `${H}#include "lyn_eval.h"
namespace shop {
// @Init
void channels() { lyn::Live::allow("orders", "public"); lyn::Live::allow("orders:*", "public"); }
// @Scheduled("0 3 * * *")
void clean_up() {}
// @Scheduled("0 0 31 2 *")
void report() { throw std::runtime_error("No space left"); }
// @Job("fails")
void fails() { throw std::runtime_error("No paper"); }
// @Job("counts")
void counts(const lyn::Job& job) { job.progress(50, "Half"); }
// @Endpoint("POST", "/api/start")
void start() {
    lyn::Queue::push("fails", lyn::Json::object({{"n", 1}}), {.attempts = 1});
    lyn::Queue::push("counts", lyn::Json::object({{"n", 2}}), {.attempts = 1});
    lyn::Queue::push("waits", lyn::Json::object({{"n", 3}}), {.delay = 3600, .attempts = 1});
    lyn::Cache::set("cards.all", lyn::Json::array({1, 2}), 60);
    lyn::Cache::set("cards.kept", lyn::Json::array({1}), 0);
}
// @Endpoint("POST", "/api/tell")
void tell() {
    lyn::Live::emit("orders", lyn::Json::object({{"id", 1}, {"note", "</script>"}}));
    lyn::Live::emit("job:17");
    lyn::Mailer::send("Ann <ann@example.com>", "Your order", "<h1>Hello</h1><p><a href=\\"https://shop.example/reset?token=abc\\">Choose a new password</a></p>", true, "Shop <shop@example.com>");
    LynMailer none{};
    lyn_mailer_init_none(&none);
    none.note = lyn_cur_rc()->app->mailer.note;
    none.note_ctx = lyn_cur_rc()->app->mailer.note_ctx;
    lyn_mailer_send(&none, "shop@example.com", "eve@example.com", "", "Hi", false);
    lyn_mailer_free(&none);
}
}
`,
  'database/migrations/2026_01_01_000001_create_notes.sql': 'CREATE TABLE notes (id INTEGER PRIMARY KEY, body TEXT);\n-- down\nDROP TABLE notes;\n',
}, { name: 'Shop', auth: { table: 'users' } });

const preview = async read => { for (const f of ['component/StatusBadge.lyncpp', 'demo/Demo.lyncpp', 'docs/README.md', 'faq/FAQ.md']) await read(`ui/remote/preview?file=${LIBRARY}${f}&repo=${REPO}&branch=${COMMIT}`); };

/** Every answer the pages read, by the address they ask (without the API's prefix) */
async function answers(restart) {
  const headers = { 'X-Lyn-Studio': '1', 'X-Lyn-Admin': '1', 'Content-Type': 'application/json', 'Sec-Fetch-Site': 'same-origin' };
  const send = async (url, body, cookie = '') => {
    const r = await ask(s, encodeURI(url), { headers: { ...headers, ...(cookie ? { Cookie: cookie } : {}) }, ...(body ? { method: 'POST', body: JSON.stringify(body) } : {}) });
    check(r.status === 200, `${url} answers`, `${r.status} ${r.text.slice(0, 300)}`);
    return r;
  };
  const studio = {}, admin = {}, read = async a => { studio[a] = (await send(`/_lyn/studio/api/${a}`)).json; };
  await send('/api/start', {});
  await send('/_lyn/studio/api/queue/work', {});
  const role = (await send('/_lyn/admin/api/dev-login', { id: 1 })).cookie;
  await send('/_lyn/admin/api/rbac/permissions', { key: 'cards.print', label: 'Print cards', group: 'Cards', description: 'On paper' }, role);
  const [{ id }] = (await send('/_lyn/admin/api/rbac', undefined, role)).json.roles;
  const editors = (await send('/_lyn/admin/api/rbac/roles', { id, name: 'Editors', description: 'Who edit', permissions: ['cards.view', 'cards.print'] }, role)).json.role;
  await send('/_lyn/admin/api/rbac/groups', { name: 'Desk', description: 'The desk', roleIds: [editors.id], memberIds: ['2'] }, role);
  await restart(); // the events of all this are gone
  await send('/api/tell', {});
  for (const id of ['0:shop.clean_up', '1:shop.report']) await send('/_lyn/studio/api/schedules/run', { id });
  await ask(s, '/?q=1');
  await rpc(s, 'shop.pages.save_card', ['x', 1]);
  await ask(s, '/api/cards');
  for (const a of ['overview', 'routes', 'services', 'middlewares', 'impersonation', 'db/tables', 'db/rows?table=users&page=1', 'migrations', 'queue', 'live', 'schedules', 'mail', 'cache', 'ui/catalog', `ui/remote?repo=${REPO}&branch=main`]) await read(a);
  for (const m of studio.mail.messages) await read(`mail/message?id=${m.id}`);
  await preview(read);
  await read('profiler');
  const signed = await send('/_lyn/admin/api/dev-login', { id: 1 });
  admin['dev-login'] = signed.json;
  for (const a of ['schema', 'docs', 'rbac', 'rbac/inspect?userId=2&check=cards.view']) admin[a] = (await send(`/_lyn/admin/api/${a}`, undefined, signed.cookie)).json;
  // With a file that doesn't compile and one that uses a component there isn't; the server goes on with the app it has
  fs.writeFileSync(path.join(dir, 'ui/components/Broken.lyncpp'), `${H}namespace shop::components {\nlyn::Node Broken() {\n    return <div>;\n}\n}\n`);
  fs.writeFileSync(path.join(dir, 'ui/components/Lost.lyncpp'), `${H}namespace shop::components {\nlyn::Node Lost() { return <Missing title="x" />; }\n}\n`);
  for (const a of ['graph', 'diagnostics']) for (let i = 0; i < 50; i++) { try { await read(a); break; } catch { await new Promise(r => setTimeout(r, 100)); } }
  return { studio, admin };
}

let s;
const start = async () => { s = await serve(dir, PORT, { env: { ...github.env, LYN_JOBS: 'off' } }); };
await start();
const file = path.join(TMP, 'pages-answers.json');
try { fs.writeFileSync(file, JSON.stringify(await answers(async () => { await s.stop(); await start(); }))); } finally { await s.stop(); }

// Each view that the features allow, opened with the answers: of the app above, and of one that has nothing
async function smoke(what, answersFile, least) {
  const r = await run([path.join(ROOT, 'tests/pages/smoke.js'), answersFile, path.join(ROOT, 'runtime/ui')], { bin: process.execPath, timeout: 300000 });
  const views = Number(/^(\d+) views, nothing wrong$/m.exec(r.out)?.[1]);
  check(r.code === 0 && views >= least, `${what}: every view opens, and nothing is wrong in it`, r.out.slice(0, 3000));
}
await smoke('an app with something everywhere', file, 80);
const bare = app('pages-nothing', { 'ui/pages/Index.lyncpp': `${H}lyn::Node Index() { return <p>Hello</p>; }\n` });
s = await serve(bare, PORT, { env: { ...github.env, LYN_JOBS: 'off' } });
try {
  const headers = { 'X-Lyn-Studio': '1', 'X-Lyn-Admin': '1', 'Sec-Fetch-Site': 'same-origin' }, nothing = { studio: {}, admin: {} };
  const tables = async () => (await run(['-batch', path.join(bare, 'database/app.sqlite'), "SELECT type, name, sql FROM sqlite_master; SELECT 'roles', COUNT(*) FROM lyn_roles"], { bin: 'sqlite3' })).out;
  const before = await tables();
  for (const a of ['overview', 'routes', 'services', 'middlewares', 'impersonation', 'graph', 'db/tables', 'migrations', 'queue', 'live', 'schedules', 'mail', 'cache', 'ui/catalog', `ui/remote?repo=${REPO}&branch=main`, 'diagnostics', 'profiler']) nothing.studio[a] = (await ask(s, `/_lyn/studio/api/${a}`, { headers })).json;
  await preview(async a => { nothing.studio[a] = (await ask(s, encodeURI(`/_lyn/studio/api/${a}`), { headers })).json; });
  for (const t of nothing.studio['db/tables'].tables.filter(t => t.name !== 'lyn_sessions')) nothing.studio[`db/rows?table=${t.name}&page=1`] = (await ask(s, `/_lyn/studio/api/db/rows?table=${t.name}&page=1`, { headers })).json;
  for (const a of ['schema', 'docs', 'rbac']) nothing.admin[a] = (await ask(s, `/_lyn/admin/api/${a}`, { headers })).json;
  same(await tables(), before, 'reading makes no table and no role');
  const nothingFile = path.join(TMP, 'pages-nothing.json');
  fs.writeFileSync(nothingFile, JSON.stringify(nothing));
  await smoke('an app with nothing', nothingFile, 30);
} finally { await s.stop(); }

const casesOf = (...files) => files.flatMap(f => [...fs.readFileSync(path.join(ROOT, 'tests/pages', f), 'utf8').matchAll(/^ {2,4}async (\w+)\(\) \{$/gm)].map(m => m[1])).sort();
async function pages(cases, dom, ...only) {
  const r = await run([path.join(ROOT, 'tests/pages/pages.js'), path.join(ROOT, 'runtime/ui'), file, ...only], { bin: process.execPath, env: { LYN_TEST_DOM: dom }, timeout: 300000 });
  const seen = [];
  for (const line of r.out.split('\n').filter(Boolean)) {
    let c; try { c = JSON.parse(line); } catch { check(false, `${dom}: a case per line`, line.slice(0, 1000)); continue; }
    seen.push(c.name);
    check(c.ok, `${dom}: ${c.name}`, String(c.message).slice(0, 1500));
  }
  same(seen.sort(), cases, `${dom}: every case ran`);
}
const activity = casesOf('activity.js');
check(activity.length > 10, 'the cases are found');
await pages([...casesOf('pages.js', 'access.js'), ...activity].sort(), './dom.js');
if (fs.existsSync(path.join(ROOT, 'tests/pages/node_modules/jsdom'))) await pages(activity, './jsdom.js', 'activity');
else if (process.env.CI) check(false, 'CI has jsdom: npm ci --ignore-scripts in tests/pages');
else console.log('  no jsdom here (npm ci --ignore-scripts in tests/pages): the cases of activity.js ran in dom.js only');
done('The shared pages in use');
