// The project layout and lyn.json that every Lyn port has: what `lyncpp new` writes, every key, and the names of older
// apps, which go on working with one line that says the new name. Also where the cache is, in files and in Redis.
// node tests/test_project.mjs
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import { ask, app, check, done, PORT, ROOT, run, same, serve, TMP } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n';
const studio = { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' };
const there = (dir, f) => fs.existsSync(path.join(dir, f));
const notices = text => text.split('\n').filter(l => l.startsWith('[lyn] ') && / is now /.test(l));

// ---------------------------------------------------------------------------------------------------------------------
// lyncpp new
// ---------------------------------------------------------------------------------------------------------------------
const fresh = path.join(TMP, 'my-tea_shop');
fs.rmSync(fresh, { recursive: true, force: true });
const made = await run(['new', fresh]);
check(made.code === 0, 'lyncpp new', made.out);
same(fs.readdirSync(fresh, { recursive: true }).filter(f => fs.statSync(path.join(fresh, f)).isFile()).sort(), [
  '.env', '.gitignore', 'app/boot.cpp', 'database/migrations/.gitkeep', 'database/migrations/2026_01_01_000001_create_users.sql', 'lyn.json', 'public/style.css',
  'ui/Account.lyncpp', 'ui/components/Tickets.lyncpp', 'ui/pages/Dashboard.lyncpp', 'ui/pages/Index.lyncpp', 'ui/pages/Layout.lyncpp', 'ui/pages/Login.lyncpp', 'ui/pages/NotFound.lyncpp', 'ui/pages/Register.lyncpp',
], 'a new app has the standard layout and nothing else');
const written = JSON.parse(fs.readFileSync(path.join(fresh, 'lyn.json'), 'utf8'));
same(written, {
  name: 'My Tea Shop', sources: ['ui'], pages: 'ui/pages', components: 'ui/components', extension: 'lyncpp', public: 'public', cache: '.lyn-cache',
  navigation: 'spa', bootstrap: 'app/boot.cpp', database: 'database/app.sqlite', migrations: 'database/migrations', auth: { table: 'users' }, port: 8080,
}, 'its lyn.json has every standard key');
const documented = JSON.parse(fs.readFileSync(path.join(ROOT, 'docs/project-structure.md'), 'utf8').match(/```json\n([^]*?)```/)[1]);
same({ ...documented, name: '' }, { ...written, name: '' }, 'docs/project-structure.md shows the same');
const env = fs.readFileSync(path.join(fresh, '.env'), 'utf8');
check(/^APP_KEY=[0-9a-f]{64}$/m.test(env) && /^APP_NAME="My Tea Shop"$/m.test(env) && /^APP_ENV=development$/m.test(env), 'its .env has a random key, the name and the environment', env.replace(/APP_KEY=.*/, 'APP_KEY=...'));
check((fs.statSync(path.join(fresh, '.env')).mode & 0o077) === 0, 'nobody else on the computer reads .env');
const ignored = fs.readFileSync(path.join(fresh, '.gitignore'), 'utf8').split('\n');
check(['.env', '.lyn-cache/', '/storage/', '*.sqlite'].every(l => ignored.includes(l)), 'git leaves secrets, the cache, uploads and the database out', ignored);
const second = path.join(TMP, 'my-tea-shop-2');
fs.rmSync(second, { recursive: true, force: true });
await run(['new', second]);
check(fs.readFileSync(path.join(second, '.env'), 'utf8').match(/APP_KEY=.*/)[0] !== env.match(/APP_KEY=.*/)[0], 'the next app has another key');

const checked = await run(['check', fresh]);
check(checked.code === 0 && !notices(checked.out).length, 'a new app has no mistakes and no old names', checked.out);
let s = await serve(fresh, PORT);
let page = await ask(s, '/');
check(page.status === 200 && page.text.includes('My Tea Shop'), 'it runs, with its name', page.text.slice(0, 400));
check((await ask(s, '/style.css')).status === 200, 'public/ is served');
let over = (await ask(s, '/_lyn/studio/api/overview')).json;
same([over.navigation, over.dbConnected, over.dbDriver], ['spa', true, 'sqlite'], 'links load in the background, and there is a database');
check(there(fresh, 'database/app.sqlite') && there(fresh, '.lyn-cache') && !there(fresh, 'data'), 'the database is in database/, nothing in data/');
same(notices(s.log), [], 'it starts without a word about old names');
await s.stop();

// ---------------------------------------------------------------------------------------------------------------------
// Every key can name another place, relative or absolute
// ---------------------------------------------------------------------------------------------------------------------
const outside = path.join(TMP, 'outside');
fs.rmSync(outside, { recursive: true, force: true });
fs.mkdirSync(outside, { recursive: true });
const own = app('project-own', {
  'web/screens/Index.lyncpp': `${H}lyn::Node Index() { return <p>own</p>; }\n`,
  'web/Api.lyncpp': `${H}#include "answer.hpp"\n// @Endpoint("GET", "/api/answer")\nlyn::Json answer() { return boot_answer().value; }\n`,
  // A type of a header in app/ in a function that another file calls: the line that announces it needs the type
  'web/Uses.lyncpp': `${H}#include "answer.hpp"\n// @Endpoint("GET", "/api/doubled")\nlyn::Json doubled() { return twice(boot_answer()).value; }\n`,
  'web/Twice.lyncpp': `${H}#include "answer.hpp"\nAnswer twice(const Answer& a) { return {a.value * 2}; }\n`,
  'other/NotASource.lyncpp': 'this is no .lyncpp file at all <',
  'start/main.cpp': `${H}#include "answer.hpp"\nstatic int n;\nAnswer boot_answer() { return {n}; }\nvoid lyn_app_bootstrap(lyn::App&) { n = 42; }\n`,
  'app/answer.hpp': '#pragma once\nstruct Answer { int value; };\nAnswer boot_answer();\n',
  'assets/a.txt': 'asset', 'changes/001_a.sql': 'CREATE TABLE a (x TEXT);\n-- down\nDROP TABLE a;\n',
}, {
  name: 'Own', sources: { web: 'App\\Ui' }, pages: './web/screens', components: 'web/parts', public: 'assets', cache: path.join(outside, 'cache'),
  navigation: 'spa', bootstrap: 'start/main.cpp', database: path.join(outside, 'own.sqlite'), migrations: 'changes/', port: PORT + 1,
});
const moved = await run(['migrate', own]);
check(moved.code === 0 && moved.out.includes('001_a.sql'), 'migrations: from the folder of lyn.json', moved.out);
const added = await run(['ui:add', 'Card', own]);
check(added.code === 0 && there(own, 'web/parts/Card.lyncpp'), 'components: ui:add writes there', added.out);
s = await serve(own, PORT);
check((await ask(s, '/')).text.includes('own'), 'pages: another folder');
same((await ask(s, '/api/answer')).json, 42, 'bootstrap: another file ran, and only the sources are compiled');
same((await ask(s, '/api/doubled')).json, 84, 'a type of a header in app/ goes from one .lyncpp file to another');
check((await ask(s, '/a.txt')).text === 'asset', 'public: another folder');
check(there(outside, 'cache') && !there(own, '.lyn-cache') && there(outside, 'own.sqlite'), 'cache and database: absolute paths');
same((await ask(s, '/_lyn/studio/api/migrations')).json.migrations.map(m => [m.migration, m.status]), [['001_a.sql', 'ran']], 'Studio reads the same migrations');
same(notices(s.log), [], 'no word about names: they were chosen');
await s.stop();

// port: without --port
const { spawn } = await import('node:child_process');
const { LYNC, sleep } = await import('./lib.mjs');
const child = spawn(LYNC, ['serve', own], { cwd: ROOT, stdio: ['ignore', 'pipe', 'pipe'] });
let said = '';
child.stdout.on('data', d => said += d);
child.stderr.on('data', d => said += d);
for (let i = 0; i < 200 && !said.includes('Listening on'); i++) await sleep(50);
check(said.includes(`:${PORT + 1}`), 'port: serve without --port', said);
const gone = new Promise(r => child.on('close', r));
child.kill('SIGTERM');
await gone;

const none = app('project-no-pages', { 'ui/pages/Index.lyncpp': `${H}// @Route("/only")\nlyn::Node Index() { return <p>only by its route</p>; }\n` }, { pages: false, navigation: 'ssr' });
s = await serve(none, PORT);
same([(await ask(s, '/only')).status, (await ask(s, '/')).status, (await ask(s, '/index')).status], [200, 404, 404], 'pages: false leaves only @Route');
same((await ask(s, '/_lyn/studio/api/overview')).json.navigation, 'mpa', 'navigation: "ssr" is another name for "mpa"');
await s.stop();
const strange = await run(['check', app('project-navigation', { 'ui/pages/Index.lyncpp': `${H}lyn::Node Index() { return <p>x</p>; }\n` }, { navigation: 'sap' })]);
check(strange.code === 1 && /lyn\.json:1: "navigation" has to be "spa" or "mpa"/.test(strange.out), 'navigation: a misspelled one is named', strange.out);

const wrong = app('project-wrong-types', { 'ui/pages/Index.lyncpp': `${H}lyn::Node Index() { return <p>still here</p>; }\n` },
  { name: 5, pages: 7, components: [], public: {}, cache: null, navigation: [], migrations: false, port: 'x', auth: 'users', admin: [1], cc: 'x' });
s = await serve(wrong, PORT);
check((await ask(s, '/')).text.includes('still here') && there(wrong, 'database/app.sqlite') && (await ask(s, '/_lyn/admin')).status === 200, 'keys with a value of the wrong kind: the default, and the other keys count');
await s.stop();

// ---------------------------------------------------------------------------------------------------------------------
// An app from before
// ---------------------------------------------------------------------------------------------------------------------
const PAGE = `${H}lyn::Node Index() { return <p>old</p>; }\n`;
const API = `${H}
// @Endpoint("GET", "/api/kept")
lyn::Json kept() {
    const auto text = lyn::Storage::get("note.txt");
    const auto v = lyn::Cache::get("seen");
    lyn::Cache::set("seen", v.asInt() + 1, 600);
    lyn::Storage::put("new.txt", "new");
    lyn::Mailer::send("a@example.com", "Hi", "text");
    auto out = lyn::Json::object({{"note", text.value_or("")}, {"seen", v}});
    out.set("row", lyn::Db::one("SELECT x FROM old"));
    out.set("helper", helper());
    return out;
}
`;
const old = app('project-old', {
  'ui/pages/Index.lyncpp': PAGE, 'ui/Api.lyncpp': API.replace(H, `${H}#include "helper.hpp"\n`),
  'bootstrap.cpp': `${H}#include "helper.hpp"\nvoid lyn_app_bootstrap(lyn::App&) { lyn::Db::exec("INSERT INTO old SELECT 'from bootstrap' WHERE NOT EXISTS (SELECT 1 FROM old)"); }\n`,
  'helper.hpp': 'int helper();\n', 'src/helper.cpp': '#include "helper.hpp"\nint helper() { return 7; }\n',
  'migrations/001_old.sql': 'CREATE TABLE old (x TEXT);\n-- down\nDROP TABLE old;\n',
  'data/storage/note.txt': 'a note', '.env': 'CACHE_DRIVER=file\n',
}, { database: 'data/old.sqlite' });
const oldRun = await run(['migrate', old]);
check(oldRun.code === 0 && oldRun.out.includes('001_old.sql'), 'an app from before: its migrations run', oldRun.out);
for (let round = 1; round < 3; round++) {
  s = await serve(old, PORT);
  const r = await ask(s, '/api/kept');
  // The cache has no old folder yet, so it begins in the new place
  same(r.json, { note: 'a note', seen: round === 1 ? null : 1, row: { x: 'from bootstrap' }, helper: 7 }, `an app from before works (start ${round})`);
  same(notices(s.log), [
    '[lyn] migrations/ is now database/migrations/: move the folder, or say "migrations": "migrations" in lyn.json',
    '[lyn] bootstrap.cpp is now app/boot.cpp: move the file, or say "bootstrap": "bootstrap.cpp" in lyn.json',
    '[lyn] data/ is now storage/ (uploaded files) and .lyn-cache/ (cache, mail.log): move what is in it; data/ is used while it is there',
  ], `it says each new name once (start ${round})`);
  await s.stop();
}
check(there(old, 'data/storage/new.txt') && !there(old, 'storage'), 'uploaded files stay together in data/storage');
check(there(old, '.lyn-cache/data') && there(old, '.lyn-cache/mail.log'), 'the cache and the mail log are in .lyn-cache', fs.readdirSync(path.join(old, '.lyn-cache')));
check(there(old, 'data/old.sqlite') && !there(old, 'database'), 'the database stays where lyn.json says');

const all = app('project-old-all', { 'ui/pages/Index.lyncpp': PAGE, 'ui/Api.lyncpp': API.replace(', helper()', ', 7').replace(/ {4}out\.set\("row".*\n/, ''), 'data/cache/.keep': '', 'data/mail.log': 'before\n', '.env': 'CACHE_DRIVER=file\n' }, { database: undefined, db: 'data/all.sqlite' });
s = await serve(all, PORT);
await ask(s, '/api/kept');
same((await ask(s, '/api/kept')).json?.seen, 1, 'data/cache is used while it is there');
same(notices(s.log).map(l => l.slice(6, 30)), ['lyn.json: "db" is now "d', 'data/ is now storage/ (u'], '"db" in lyn.json, and data/, once each');
await s.stop();
check(fs.readFileSync(path.join(all, 'data/mail.log'), 'utf8').startsWith('before\n') && fs.readFileSync(path.join(all, 'data/mail.log'), 'utf8').includes('a@example.com') && !there(all, '.lyn-cache/mail.log'), 'and data/mail.log is written further');
check(there(all, 'data/all.sqlite') && there(all, 'storage/new.txt'), 'the database of "db"; what has no old folder is in the new one');

const kept = app('project-old-kept', { 'ui/pages/Index.lyncpp': PAGE, 'bootstrap.cpp': `${H}void lyn_app_bootstrap(lyn::App&) { }\n`, 'migrations/001_a.sql': 'CREATE TABLE a (x TEXT);\n' }, { bootstrap: 'bootstrap.cpp', migrations: 'migrations' });
const quiet = await run(['migrate', kept]);
check(quiet.code === 0 && quiet.out.includes('001_a.sql') && !notices(quiet.out).length, 'who names the old places in lyn.json keeps them, without a word', quiet.out);
const both = app('project-both', { 'ui/pages/Index.lyncpp': PAGE, 'migrations/001_old.sql': 'SELECT 1;\n', 'database/migrations/001_new.sql': 'CREATE TABLE a (x TEXT);\n' });
const newer = await run(['migrate', both]);
check(newer.out.includes('001_new.sql') && !newer.out.includes('001_old.sql') && !notices(newer.out).length, 'with both, the new folder counts', newer.out);

// ---------------------------------------------------------------------------------------------------------------------
// A .env that is there and can't be read: the app would start in development, with other settings
// ---------------------------------------------------------------------------------------------------------------------
const closedEnv = app('project-env', { 'ui/pages/Index.lyncpp': PAGE });
fs.mkdirSync(path.join(closedEnv, '.env'));
for (const [what, args] of [['serve', ['serve', closedEnv, '--port', String(PORT)]], ['migrate', ['migrate', closedEnv]]]) {
  const r = await run(args, { timeout: 60000 });
  same([r.code !== 0, r.out.includes(".env is there and can't be read"), r.out.includes('Listening on')], [true, true, false], `${what} says so and stops: ${r.out}`);
}

// "database" that is an address or a folder: said, and nothing made of that name
for (const [what, database, says] of [['an address', 'file:data/x.sqlite', 'not an address'], ['another', 'sqlite:///x/y.sqlite', 'not an address'], ['a folder', 'public', 'it is a folder']]) {
  const dir = app('project-db', { 'ui/pages/Index.lyncpp': PAGE, 'public/a.txt': 'a' }, { database });
  const before = fs.readdirSync(dir).filter(f => f !== '.lyn-cache').sort(), r = await run(['migrate', dir]);
  same([r.code !== 0, r.out.includes(says), fs.readdirSync(dir).filter(f => f !== '.lyn-cache').sort()], [true, true, before], `"database" is ${what}: ${r.out}`);
}

// ---------------------------------------------------------------------------------------------------------------------
// The cache in Redis: a small one of our own, which also holds what other programs keep there
// ---------------------------------------------------------------------------------------------------------------------
const store = new Map([['session:of-another-program', 'x'], ['lyn:cachet', 'x']]), log = [], asked = [];
const bulk = t => t === null ? '$-1\r\n' : `$${Buffer.byteLength(t)}\r\n${t}\r\n`;
const redis = net.createServer(c => {
  let buf = '';
  c.on('error', () => {});
  c.on('data', d => {
    buf += d.toString('latin1');
    for (;;) {
      const m = buf.match(/^\*(\d+)\r\n/);
      if (!m) return;
      let at = m[0].length;
      const args = [];
      for (let i = 0; i < Number(m[1]); i++) {
        const l = buf.slice(at).match(/^\$(\d+)\r\n/);
        if (!l || buf.length < at + l[0].length + Number(l[1]) + 2) return;
        at += l[0].length;
        args.push(buf.slice(at, at + Number(l[1])));
        at += Number(l[1]) + 2;
      }
      buf = buf.slice(at);
      const cmd = args[0].toUpperCase();
      log.push(args);
      if (cmd === 'SET' || cmd === 'SETEX') { store.set(args[1], cmd === 'SET' ? args[2] : args[3]); c.write('+OK\r\n'); }
      else if (cmd === 'GET') c.write(bulk(store.get(args[1]) ?? null));
      else if (cmd === 'DEL' || cmd === 'UNLINK') c.write(`:${args.slice(1).filter(k => store.delete(k)).length}\r\n`);
      else if (cmd === 'SCAN') { // in two parts, as a large one answers, and all keys: a server between that doesn't know MATCH
        asked.push(args[3]);
        const keys = [...store.keys()], half = Math.ceil(keys.length / 2);
        const part = args[1] === '0' ? keys.slice(0, half) : keys.slice(half);
        c.write(`*2\r\n${bulk(args[1] === '0' ? '7' : '0')}*${part.length}\r\n${part.map(bulk).join('')}`);
      } else if (cmd === 'TTL' || cmd === 'PTTL') c.write(`:${store.has(args[1]) ? cmd === 'TTL' ? 600 : 600000 : -2}\r\n`);
      else if (cmd === 'STRLEN') c.write(`:${(store.get(args[1]) ?? '').length}\r\n`);
      else c.write('-ERR unknown command\r\n');
    }
  });
});
await new Promise(r => redis.listen(PORT + 2, '127.0.0.1', r));
const cached = app('project-redis', {
  'ui/pages/Index.lyncpp': PAGE,
  'ui/Api.lyncpp': `${H}
// @Endpoint("GET", "/api/set/{k}")
lyn::Json set_it(const lyn::Request& r) { lyn::Cache::set(r.param("k"), "value", 600); return lyn::Cache::get(r.param("k")); }
`,
  '.env': `CACHE_DRIVER=redis\nREDIS_HOST=127.0.0.1\nREDIS_PORT=${PORT + 2}\n`,
});
s = await serve(cached, PORT);
for (const k of ['one', 'two', 'three']) same((await ask(s, `/api/set/${k}`)).json, 'value', `Redis keeps ${k}`);
check(['one', 'two', 'three'].every(k => store.has(`lyn:cache:${k}`)) && store.size === 5, 'under names that begin with lyn:cache:', [...store.keys()]);
let list = (await ask(s, '/_lyn/studio/api/cache')).json;
same([list.store.toLowerCase().includes('redis'), list.listed, list.entries.map(e => e.key).sort(), list.error], [true, true, ['one', 'three', 'two'], null], "Studio lists Lyn's keys, and nobody else's");
check(list.entries.every(e => e.expiresAt > list.now && e.bytes > 0) && !JSON.stringify(list).includes('value'), 'with their size and end, never what is in them', list);
same((await ask(s, '/_lyn/studio/api/cache/forget', { method: 'POST', headers: studio, body: '{"key":"one"}' })).json, { ok: true }, 'Studio takes one out');
check(!store.has('lyn:cache:one') && store.has('lyn:cache:two'), 'and only that one');
same((await ask(s, '/_lyn/studio/api/cache/flush', { method: 'POST', headers: studio, body: '{}' })).json, { ok: true }, 'Studio empties the cache');
same([...store.keys()].sort(), ['lyn:cachet', 'session:of-another-program'], 'and leaves what others keep in the same Redis');
same([...new Set(asked)], ['lyn:cache:*'], 'Redis is asked for those only');
same((await ask(s, '/_lyn/studio/api/cache/forget', { method: 'POST', headers: studio, body: '{"key":"one"}' })).json, { ok: false }, 'a key that is gone');
check(!log.some(a => /^(FLUSH|KEYS)/i.test(a[0])), 'without FLUSHDB or KEYS', log.map(a => a[0]));
await new Promise(r => { redis.close(r); redis.closeAllConnections?.(); });
list = (await ask(s, '/_lyn/studio/api/cache')).json;
check(list.entries.length === 0 && typeof list.error === 'string' && list.error, 'when Redis is away, Studio says so', list);
for (const [action, body] of [['flush', '{}'], ['forget', '{"key":"two"}']]) {
  const r = await ask(s, `/_lyn/studio/api/cache/${action}`, { method: 'POST', headers: studio, body });
  same([r.status, /Redis doesn't answer/.test(r.json?.error)], [500, true], `and that nothing was changed: ${action}`);
}
await s.stop();

// ---------------------------------------------------------------------------------------------------------------------
// "cc" of lyn.json, mail through a relay, what an old build left in the cache folder, a context that is used twice
// ---------------------------------------------------------------------------------------------------------------------
const mails = [];
const relay = net.createServer(c => {
  let buf = '', data = false;
  c.on('error', () => {});
  c.write('220-relay\r\n220 ready\r\n');
  c.on('data', d => {
    buf += d;
    for (;;) {
      const end = data ? '\r\n.\r\n' : '\r\n', at = buf.indexOf(end);
      if (at < 0) return;
      const line = buf.slice(0, at);
      buf = buf.slice(at + end.length);
      mails.push(line);
      if (data) { data = false; c.write('250 taken\r\n'); }
      else if (/^RCPT TO:<nobody@/.test(line)) c.write('550 no such person\r\n');
      else if (line === 'DATA') { data = true; c.write('354 go on\r\n'); }
      else c.write(/^EHLO/.test(line) ? '250-hello\r\n250 SIZE 1000000\r\n' : '250 ok\r\n');
    }
  });
});
await new Promise(r => relay.listen(PORT + 3, '127.0.0.1', r));
// ---------------- the headers of Lyn in the cache: another version's stay, and a copy of the cache goes on working ----------------
{
  const home = app('project-headers', { 'ui/pages/Index.lyncpp': `${H}lyn::Node Index() { return <p>one</p>; }\n` }), sdk = path.join(home, '.lyn-cache/sdk');
  const page = async text => { fs.writeFileSync(path.join(home, 'ui/pages/Index.lyncpp'), `${H}lyn::Node Index() { return <p>${text}</p>; }\n`); const r = await run(['check', home]); return [r.code, r.out.slice(0, 300)]; };
  fs.mkdirSync(path.join(sdk, 'lyn'), { recursive: true });
  for (const f of ['lyn/lyn.hpp', 'lyn/rt.hpp', 'lyn_eval.h']) { fs.writeFileSync(path.join(sdk, f), '#error of 0.3.1\n'); fs.utimesSync(path.join(sdk, f), 1e9, 1e9 + 7); }
  same((await page('two'))[0], 0, 'an app beside the headers of the version before');
  same(['lyn/lyn.hpp', 'lyn/rt.hpp', 'lyn_eval.h'].map(f => [fs.readFileSync(path.join(sdk, f), 'utf8'), fs.statSync(path.join(sdk, f)).mtimeMs / 1000 - 1e9]), Array(3).fill(['#error of 0.3.1\n', 7]), 'which stay as they are: that version can take over again');
  const own = fs.readdirSync(sdk).filter(f => /^[0-9a-f]{16}$/.test(f));
  same(own.length, 1, 'its own are in a folder of their own');
  for (const f of ['lyn/lyn.hpp', 'lyn/rt.hpp', 'lyn_eval.h']) fs.utimesSync(path.join(sdk, own[0], f), new Date(), new Date());
  same((await page('three'))[0], 0, 'headers with a later time (a copy, a backup put back)');
  fs.rmSync(path.join(sdk, own[0]), { recursive: true });
  same((await page('four'))[0], 0, 'and without them');
}

const mixed = app('project-more', {
  'ui/pages/Index.lyncpp': `${H}#include "third.hpp"\nlyn::Node Index() { return <main><Twice /><b>{GREETING}{third()}</b></main>; }\n`,
  'ui/Twice.lyncpp': `${H}lyn::Node Twice() {\n    auto seen = lyn::context("basket", 0);\n    auto packs = lyn::context("basket", 0);\n    return <button onClick={[&]{ packs++; }}>{seen}</button>;\n}\n`,
  'third/third.hpp': '#pragma once\ninline int third() { return 33; }\n',
  'ui/Api.lyncpp': `${H}\n// @Endpoint("GET", "/api/mail/{to}")\nlyn::Json mail_it(const lyn::Request& r) { return lyn::Mailer::send(r.param("to"), "Tea", "Hello\\n.\\nBye", false, "Shop <shop@example.com>"); }\n`,
  '.env': `MAIL_DRIVER=smtp\nSMTP_HOST=127.0.0.1\nSMTP_PORT=${PORT + 3}\n`,
}, { cc: ['-DGREETING="hello "', `-I${path.join(TMP, 'project-more/third')}`, '-Wl,-x', 5, ''] });
const bin = path.join(mixed, '.lyn-cache/bin'), ago = new Date(Date.now() - 8 * 86400e3);
fs.mkdirSync(bin, { recursive: true });
for (const [f, old] of [['app_0000000000000001.so', true], ['pre_0000000000000001.hpp', true], ['pre_0000000000000002.hpp', true], ['pre_0000000000000002.hpp.gch', false], ['obj_0000000000000002.o', false], ['mine.txt', true]]) {
  fs.writeFileSync(path.join(bin, f), '');
  if (old) fs.utimesSync(path.join(bin, f), ago, ago);
}
s = await serve(mixed, PORT);
check((await ask(s, '/')).text.replace(/<!--.*?-->/g, '').includes('<b>hello 33</b>'), '"cc" of lyn.json gets to the compiler', (await ask(s, '/')).text.slice(0, 600));
same(['app_0000000000000001.so', 'pre_0000000000000001.hpp', 'pre_0000000000000002.hpp', 'pre_0000000000000002.hpp.gch', 'obj_0000000000000002.o', 'mine.txt'].filter(f => there(bin, f)), ['pre_0000000000000002.hpp', 'pre_0000000000000002.hpp.gch', 'obj_0000000000000002.o', 'mine.txt'], 'old builds go from the cache folder after a week, and nothing that is in use or somebody else\'s');
const graph = (await ask(s, '/_lyn/studio/api/graph')).json, twice = graph.components.find(c => c.name === 'Twice');
same([twice.contexts, graph.contexts.map(c => [c.readers.length, c.writers.length, c.default])], [[{ id: 'client:basket', key: 'basket', kind: 'client', access: 'write', variable: 'seen' }], [[1, 1, '0']]], 'a component that has a context twice, and changes it by one of them');
same([(await ask(s, '/api/mail/ann@example.com')).json, (await ask(s, '/api/mail/nobody@example.com')).json, (await ask(s, '/api/mail/no-address')).json], [true, false, false], 'mail goes to the relay, which may refuse it');
same(mails.filter(m => /^(MAIL|RCPT)/.test(m)), ['MAIL FROM:<shop@example.com>', 'RCPT TO:<ann@example.com>', 'MAIL FROM:<shop@example.com>', 'RCPT TO:<nobody@example.com>'], 'from and to whom it is');
check(/^Subject: Tea\r$/m.test(mails.find(m => m.includes('Subject:')) ?? '') && /Hello\r?\n\.\.\r?\nBye/.test(mails.find(m => m.includes('Subject:')) ?? ''), 'a line with a dot alone doesn\'t end it', mails);
await s.stop();
await new Promise(r => relay.close(r));

done('Project layout');
