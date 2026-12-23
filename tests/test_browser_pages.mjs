// Pages in a real browser: going from page to page while developing, the Admin Console and Studio.
// node tests/test_browser_pages.mjs
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import { app, chrome, check, done, same, serve, sleep, PORT } from './lib.mjs';

const PAGES = ['one', 'two', 'three', 'four', 'five', 'six', 'seven', 'eight', 'nine'];
const gives = (name, type, group, json) => `// @Admin(title="${name}", type="${type}", group="${group}")\nlyn::Json a_${name.toLowerCase()}() { return *lyn::Json::parse(${JSON.stringify(json)}); }\n`;
const dir = app('browser-pages', {
  ...Object.fromEntries(PAGES.map(n => [`ui/pages/${n}.lyncpp`, `#include <lyn/lyn.hpp>\nlyn::Node ${n[0].toUpperCase() + n.slice(1)}() {\n    auto a = lyn::state("none");\n    return <main><p>{a}</p><button onClick={[&]{ a = hello(); }}>ask</button></main>;\n}\n`])),
  'ui/api.lyncpp': `#include <lyn/lyn.hpp>
#include <format>
// @Public
std::string hello() { return "hello"; }
// @Endpoint("GET", "/api/open")
lyn::Json open_api() { return lyn::Json::object(); }
// @Service("billing")
lyn::Json charge() { return lyn::Json::object(); }
${gives('Table', 'table', 'One', '[{"name":"<b>Ann</b>","n":1},{"name":"Bob","x":null}]')}${gives('Stats', 'stats', 'One', '{"members":7,"open":0}')}${gives('Kv', 'detail', 'One', '{"street":"Main <i>1</i>"}')}${gives('Chart', 'chart', 'Two', '[{"label":"Mon","value":5},{"label":"Tue","value":10}]')}${gives('Log', 'log', 'Two', '[{"at":"9:00","what":"opened"}]')}${gives('Json', 'json', 'Two', '{"a":[1]}')}${gives('Empty', 'table', 'Two', '[]')}
// @Admin(title="Broken", type="table", group="Two")
lyn::Json a_broken() { throw lyn::RpcError("No access <i>here</i>"); }
// @Admin(title="Sum", type="form", group="Forms", submitLabel="Add up")
std::string a_sum(int64_t first, double second, const std::string& unit, bool twice) { return std::format("{:.1f} {}", (static_cast<double>(first) + second) * (twice ? 2 : 1), unit); }
// @Admin(title="People file", type="import", group="Forms")
std::string a_import(const lyn::Json& rows) { return std::format("{} rows, first {}", rows.size(), rows[0].str("name")); }
// @Admin(title="Wipe", type="action", group="Forms", confirm="Really wipe?", danger=true)
std::string a_wipe() { return "wiped"; }
`,
  'database/migrations/001_first.sql': 'CREATE TABLE first (x TEXT);\n-- down\nDROP TABLE first;\n',
  'app/boot.cpp': '#include <lyn/lyn.hpp>\nvoid lyn_app_bootstrap(lyn::App&) { lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password_hash TEXT); INSERT OR IGNORE INTO users VALUES (1,\'Ann\',\'ann@x.y\',\'admin\',\'SECRET\'),(2,\'Mia\',\'mia@x.y\',\'member\',\'SECRET\');"); }\n',
});

// Stands between the browser and the server and counts the reload streams that are open
const streams = new Set();
const between = net.createServer(c => {
  const to = net.connect(PORT, '127.0.0.1');
  c.on('data', d => { if (String(d).startsWith('GET /_lyn/hmr')) streams.add(c); });
  for (const [a, b] of [[c, to], [to, c]]) { a.on('error', () => {}); a.on('close', () => { streams.delete(c); b.destroy(); }); }
  c.pipe(to); to.pipe(c);
});
const browser = await chrome(PORT + 5);
if (!browser) console.log('  no Chrome on this computer: skipped');
else {
  const s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
  await new Promise(r => between.listen(PORT + 1, '127.0.0.1', r));
  const base = `http://127.0.0.1:${PORT + 1}`;
  try {
    const page = await browser.page();
    // Chrome opens six connections to a site. A page that stays in its memory for "back" must not keep one.
    let most = 0;
    for (const n of PAGES) { await page.go(`${base}/${n}`); await page.until('__lyn.hmrMode() === "push"', 'the page listens for changes'); for (let i = 0; i < 80 && streams.size !== 1; i++) await sleep(25); most = Math.max(most, streams.size); }
    same(most, 1, 'one reload stream is open, however many pages were visited');
    await page.js(`document.querySelector('button').click()`);
    await page.until(`document.querySelector('p').innerText === 'hello'`, 'a server call after nine pages');
    check(true, 'a server call is answered after nine pages');
    await page.js('history.back()');
    await page.until(`location.pathname === '/eight' && document.querySelector('button')`, 'back');
    await page.js(`document.querySelector('button').click()`);
    await page.until(`document.querySelector('p').innerText === 'hello'`, 'and after "back"');
    await page.until('__lyn.hmrMode() === "push"', 'it listens again');
    check(true, '"back" shows the page before, and it listens again');

    // ---- the console ----
    await page.go(`${base}/_lyn/admin`);
    await page.until(`document.querySelectorAll('.dev-acc').length === 1`, 'the sign-in page offers its administrator');
    await page.js(`document.querySelector('.dev-acc').click()`);
    await page.until(`document.getElementById('admin-main')`, 'one click signs in');
    const text = `document.getElementById('admin-main').innerText`;
    const tab = async t => { await page.js(`switchTab('${t}', null)`); await page.until(`!${text}.includes('Loading') && document.querySelectorAll('[id^=card-wrap-]').length > 0`, `the tab ${t}`); await sleep(300); return [await page.js(text), await page.js(`document.getElementById('admin-main').innerHTML`)]; };
    await page.until(`['One', 'Two', 'Forms', 'Table'].every(t => ${text}.includes(t))`, 'the overview');
    const [one, oneHtml] = await tab('one');
    check(one.includes('<b>Ann</b>') && !oneHtml.includes('<b>Ann</b>') && one.includes('Bob'), 'a table, with markup as text', one);
    check(/members/i.test(one) && /\b7\b/.test(one), 'stats', one);
    check(one.includes('Main <i>1</i>'), 'detail', one);
    const [two, twoHtml] = await tab('two');
    check(two.includes('Mon') && two.includes('Tue'), 'a chart', two);
    check(two.includes('9:00') && two.includes('opened'), 'a log', two);
    check(two.includes('No access <i>here</i>') && !twoHtml.includes('No access <i>here</i>'), 'an error, as text', two);
    await tab('forms');
    const wrap = t => `[...document.querySelectorAll('[id^=card-wrap-]')].find(x => x.innerText.includes('${t}'))`;
    const fill = (name, v) => page.js(`{ const e = ${wrap('Sum')}.querySelector('[name=${name}]'); if (e.type === 'checkbox') e.checked = ${v === true}; else e.value = ${JSON.stringify(String(v))}; e.dispatchEvent(new Event('input', {bubbles: true})); e.dispatchEvent(new Event('change', {bubbles: true})); }`);
    const press = (t, b) => page.js(`[...${wrap(t)}.querySelectorAll('button')].find(x => x.innerText.trim() === '${b}').click()`);
    for (const [n, v] of [['first', 2], ['second', 1.5], ['unit', 'kg <b>'], ['twice', true]]) await fill(n, v);
    await press('Sum', 'Add up');
    await page.until(`${wrap('Sum')}.innerText.includes('7.0 kg <b>')`, 'a form calls the function with its values');
    check(true, 'a form: whole number, number, text and yes/no arrive as the C++ function takes them');
    await page.js(`executeItem('admin_rpc:a_wipe', true)`).catch(() => {});
    await press('Wipe', 'Run Action').catch(() => {});
    await page.until(`/Really wipe|wiped/.test(${text})`, 'an action');
    check(true, 'an action');
    await page.js(`loadCsvFile('admin_rpc:a_import', new File(['name,age\\nAnn,3\\nBob,4\\n'], 'p.csv', {type: 'text/csv'}))`);
    await page.until(`/2 rows/.test(${wrap('People file')}.innerText)`, 'the preview of the CSV file');
    await page.js(`executeItem('admin_rpc:a_import', true)`);
    await page.until(`${wrap('People file')}.innerText.includes('2 rows, first Ann')`, 'a CSV file is imported');
    check(true, 'a CSV file is read and its rows arrive');
    for (const sec of ['quickstart', 'discovery', 'attributes', 'groups', 'types', 'fields', 'csv', 'rbac', 'security']) {
      await page.js(`switchTab('docs', '${sec}')`);
      const doc = await page.js(text);
      check(doc.length > 200 && !/PHP|(?<!lyn::)Admin::|\$(?!lyn-)\w|<\?|undefined|\)\]|\{\{\w[\w:-]*\}\}/.test(doc), `the console's page "${sec}"`, doc.slice(0, 400));
    }
    for (const sub of ['roles', 'groups', 'permissions', 'inspect']) { await page.js(`switchTab('rbac', '${sub}')`); await page.until(`!${text}.includes('Loading') && ${text}.length > 100`, `access control: ${sub}`); }
    check((await page.js(text)).length > 100, 'access control');
    same(page.errors, [], 'no errors in the console');

    // ---- Studio ----
    const studio = await browser.page();
    await studio.go(`${base}/_lyn/studio`);
    const main = `document.querySelector('main').innerText`;
    const seen = {};
    for (const [fn, subs] of Object.entries({ renderOverview: ['summary', 'env'], renderRoutes: ['pages', 'endpoints', 'rpc', 'services', 'playground'], renderAuth: ['impersonation', 'matrix', 'global', 'builtin'], renderDb: ['tables', 'sql', 'migrations', 'queue'], renderUi: ['catalog', 'crud', 'export', 'install'], renderProfiler: ['requests'] }))
      for (const sub of subs) { await studio.js(`${fn}('${sub}')`); await sleep(50); seen[sub] = await studio.js(main); check(seen[sub].length > 30 && !/undefined|\bNaN\b|\$\{|PHP|Mesh::|SECRET/.test(seen[sub]), `Studio: ${sub}`, seen[sub].slice(0, 300)); }
    check(seen.pages.includes('/nine') && seen.endpoints.includes('/api/open') && seen.services.includes('No remote microservices') && seen.impersonation.includes('mia@x.y') && seen.migrations.includes('001_first.sql'), 'Studio shows what is in the app');
    await studio.js(`renderDb('migrations')`); await sleep(50);
    await studio.js('runMigrate()');
    await studio.until(`/001_first.sql\\s+ran/i.test(${main})`, 'Studio runs a migration');
    await studio.js('runRollback()');
    await studio.until(`/001_first.sql\\s+pending/i.test(${main})`, 'and undoes it');
    check(true, 'Studio runs a migration and undoes it');
    await studio.js(`renderUi('crud')`); await sleep(100);
    await studio.js(`document.getElementById('crud-model').value = 'users'; generateCrudUi()`);
    await studio.until(`document.getElementById('crud-out').innerText.includes('"/users"')`, 'Studio makes a page for a table');
    const made = fs.readFileSync(path.join(dir, 'ui/pages/Users.lyncpp'), 'utf8');
    check(made.includes('{r.name}') && !/password|\brole\b(?!=)/.test(made.replace(/^\/\/.*$/gm, '')) && made.includes('// Left out, as they hold secrets or rights: role, password_hash.'), 'without its secret columns and those of rights, which its author reads about', made);
    const table = await browser.page();
    for (let i = 0; i < 100; i++) { await table.go(`${base}/users`); if ((await table.js('document.body.innerText')).includes('mia@x.y')) break; await sleep(100); }
    check((await table.js('document.body.innerText')).includes('mia@x.y'), 'which works at once', await table.js('document.body.innerText'));
    same([studio.errors, table.errors.filter(e => !/Failed to load/.test(e))], [[], []], 'no errors in Studio');
  } finally { await browser.close(); between.close(); await s.stop(); }
}
done('Browser pages');
