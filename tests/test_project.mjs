// The project layout and lyn.json that every Lyn port has: what `lync new` writes, every key, and the names of older
// apps, which go on working with one line that says the new name. Also where the cache is, in files and in Redis.
// node tests/test_project.mjs
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import { ask, app, check, done, PORT, ROOT, run, same, serve, TMP } from './lib.mjs';

const H = '#include "lyn.h"\n';
const studio = { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' };
const there = (dir, f) => fs.existsSync(path.join(dir, f));
const notices = text => text.split('\n').filter(l => l.startsWith('[lyn] ') && / is now /.test(l));

// ---------------------------------------------------------------------------------------------------------------------
// lync new
// ---------------------------------------------------------------------------------------------------------------------
const fresh = path.join(TMP, 'my-tea_shop');
fs.rmSync(fresh, { recursive: true, force: true });
const made = await run(['new', fresh]);
check(made.code === 0, 'lync new', made.out);
same(fs.readdirSync(fresh, { recursive: true }).filter(f => fs.statSync(path.join(fresh, f)).isFile()).sort(), [
  '.env', '.gitignore', 'app/boot.c', 'database/migrations/.gitkeep', 'lyn.json', 'public/style.css',
  'ui/components/tickets.lync', 'ui/pages/index.lync', 'ui/pages/layout.lync',
], 'a new app has the standard layout and nothing else');
const written = JSON.parse(fs.readFileSync(path.join(fresh, 'lyn.json'), 'utf8'));
same(written, {
  name: 'My Tea Shop', sources: ['ui'], pages: 'ui/pages', components: 'ui/components', public: 'public', cache: '.lyn-cache',
  navigation: 'spa', bootstrap: 'app/boot.c', database: 'database/app.sqlite', migrations: 'database/migrations', port: 8080,
}, 'its lyn.json has every standard key');
const documented = JSON.parse(fs.readFileSync(path.join(ROOT, 'docs/project-structure.md'), 'utf8').match(/```json\n([^]*?)```/)[1]);
same({ ...documented, name: '' }, { ...written, name: '' }, 'docs/project-structure.md shows the same');
const env = fs.readFileSync(path.join(fresh, '.env'), 'utf8');
check(/^APP_KEY=[0-9a-f]{64}$/m.test(env) && /^APP_NAME="My Tea Shop"$/m.test(env) && /^APP_ENV=development$/m.test(env), 'its .env has a random key, the name and the environment', env.replace(/APP_KEY=.*/, 'APP_KEY=...'));
check((fs.statSync(path.join(fresh, '.env')).mode & 0o077) === 0, 'nobody else on the computer reads .env');
const ignored = fs.readFileSync(path.join(fresh, '.gitignore'), 'utf8').split('\n');
check(['.env', '.lyn-cache/', 'storage/', 'database/*.sqlite'].every(l => ignored.includes(l)), 'git leaves secrets, the cache, uploads and the database out', ignored);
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
  'web/screens/index.lync': `${H}LynNode Index(void) { return <p>own {lyn_str(context_get_val("x", NULL) ? "a" : "b")}</p>; }\n`,
  'web/api.lync': `${H}#include "answer.h"\n// @Endpoint("GET", "/api/answer")\nLynVal *answer(void) { return lyn_int(boot_answer()); }\n`,
  'other/not-a-source.lync': 'this is no .lync file at all <',
  'start/main.c': `${H}static int n;\nint boot_answer(void) { return n; }\nvoid lyn_app_bootstrap(LynApp *app) { (void)app; n = 42; }\n`,
  'app/answer.h': 'int boot_answer(void);\n',
  'assets/a.txt': 'asset', 'changes/001_a.sql': 'CREATE TABLE a (x TEXT);\n-- down\nDROP TABLE a;\n',
}, {
  name: 'Own', sources: { web: 'App\\Ui' }, pages: './web/screens', components: 'web/parts', public: 'assets', cache: path.join(outside, 'cache'),
  navigation: 'spa', bootstrap: 'start/main.c', database: path.join(outside, 'own.sqlite'), migrations: 'changes/', port: PORT + 1,
});
const moved = await run(['migrate', own]);
check(moved.code === 0 && moved.out.includes('001_a.sql'), 'migrations: from the folder of lyn.json', moved.out);
const added = await run(['ui:add', 'Card', own]);
check(added.code === 0 && there(own, 'web/parts/Card.lync'), 'components: ui:add writes there', added.out);
s = await serve(own, PORT);
check((await ask(s, '/')).text.includes('own'), 'pages: another folder');
same((await ask(s, '/api/answer')).json, 42, 'bootstrap: another file ran, and only the sources are compiled');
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

const none = app('project-no-pages', { 'ui/pages/index.lync': `${H}// @Route("/only")\nLynNode Index(void) { return <p>only by its route</p>; }\n` }, { pages: false, navigation: 'ssr' });
s = await serve(none, PORT);
same([(await ask(s, '/only')).status, (await ask(s, '/')).status, (await ask(s, '/index')).status], [200, 404, 404], 'pages: false leaves only @Route');
same((await ask(s, '/_lyn/studio/api/overview')).json.navigation, 'mpa', 'navigation: "ssr" is another name for "mpa"');
await s.stop();
const strange = await run(['check', app('project-navigation', { 'ui/pages/index.lync': `${H}LynNode Index(void) { return <p>x</p>; }\n` }, { navigation: 'sap' })]);
check(strange.code === 1 && /lyn\.json:1: "navigation" has to be "spa" or "mpa"/.test(strange.out), 'navigation: a misspelled one is named', strange.out);

const wrong = app('project-wrong-types', { 'ui/pages/index.lync': `${H}LynNode Index(void) { return <p>still here</p>; }\n` },
  { name: 5, pages: 7, components: [], public: {}, cache: null, navigation: [], migrations: false, port: 'x', auth: 'users', admin: [1], cc: 'x' });
s = await serve(wrong, PORT);
check((await ask(s, '/')).text.includes('still here') && there(wrong, 'database/app.sqlite') && (await ask(s, '/_lyn/admin')).status === 200, 'keys with a value of the wrong kind: the default, and the other keys count');
await s.stop();

// ---------------------------------------------------------------------------------------------------------------------
// An app from before
// ---------------------------------------------------------------------------------------------------------------------
const PAGE = `${H}LynNode Index(void) { return <p>old</p>; }\n`;
const API = `${H}
// @Endpoint("GET", "/api/kept")
LynVal *kept(void) {
    const char *text = storage_get("note.txt", NULL);
    LynVal *v = cache_get("seen");
    cache_set("seen", lyn_int(lyn_as_int(v, 0) + 1), 600);
    storage_put("new.txt", "new", 3);
    mail_send("a@example.com", "Hi", "text");
    LynVal *out = lyn_obj();
    lyn_obj_set_str(out, "note", text ? text : "");
    lyn_obj_set(out, "seen", v ? v : lyn_null());
    lyn_obj_set(out, "row", db_query_one("SELECT x FROM old", NULL));
    lyn_obj_set_int(out, "helper", helper());
    return out;
}
`;
const old = app('project-old', {
  'ui/pages/index.lync': PAGE, 'ui/api.lync': API.replace(H, `${H}#include "helper.h"\n`),
  'bootstrap.c': `${H}#include "helper.h"\nvoid lyn_app_bootstrap(LynApp *app) { (void)app; db_exec("INSERT INTO old SELECT 'from bootstrap' WHERE NOT EXISTS (SELECT 1 FROM old)", NULL); }\n`,
  'helper.h': 'int helper(void);\n', 'src/helper.c': '#include "helper.h"\nint helper(void) { return 7; }\n',
  'database/migrations/001_old.sql': 'CREATE TABLE old (x TEXT);\n-- down\nDROP TABLE old;\n',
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
    '[lyn] bootstrap.c is now app/boot.c: move the file, or say "bootstrap": "bootstrap.c" in lyn.json',
    '[lyn] data/ is now storage/ (uploaded files) and .lyn-cache/ (cache, mail.log): move what is in it; data/ is used while it is there',
  ], `it says each new name once (start ${round})`);
  await s.stop();
}
check(there(old, 'data/storage/new.txt') && !there(old, 'storage'), 'uploaded files stay together in data/storage');
check(there(old, '.lyn-cache/data') && there(old, '.lyn-cache/mail.log'), 'the cache and the mail log are in .lyn-cache', fs.readdirSync(path.join(old, '.lyn-cache')));
check(there(old, 'data/old.sqlite') && !there(old, 'database'), 'the database stays where lyn.json says');

const all = app('project-old-all', { 'ui/pages/index.lync': PAGE, 'ui/api.lync': API.replace(', helper()', ', 7').replace(/ {4}lyn_obj_set\(out, "row".*\n/, ''), 'data/cache/.keep': '', 'data/mail.log': 'before\n', '.env': 'CACHE_DRIVER=file\n' }, { database: undefined, db: 'data/all.sqlite' });
s = await serve(all, PORT);
await ask(s, '/api/kept');
same((await ask(s, '/api/kept')).json?.seen, 1, 'data/cache is used while it is there');
same(notices(s.log).map(l => l.slice(6, 30)), ['lyn.json: "db" is now "d', 'data/ is now storage/ (u'], '"db" in lyn.json, and data/, once each');
await s.stop();
check(fs.readFileSync(path.join(all, 'data/mail.log'), 'utf8').startsWith('before\n') && fs.readFileSync(path.join(all, 'data/mail.log'), 'utf8').includes('a@example.com') && !there(all, '.lyn-cache/mail.log'), 'and data/mail.log is written further');
check(there(all, 'data/all.sqlite') && there(all, 'storage/new.txt'), 'the database of "db"; what has no old folder is in the new one');

const kept = app('project-old-kept', { 'ui/pages/index.lync': PAGE, 'bootstrap.c': `${H}void lyn_app_bootstrap(LynApp *app) { (void)app; }\n`, 'database/migrations/001_a.sql': 'CREATE TABLE a (x TEXT);\n' }, { bootstrap: 'bootstrap.c', migrations: 'migrations' });
const quiet = await run(['migrate', kept]);
check(quiet.code === 0 && quiet.out.includes('001_a.sql') && !notices(quiet.out).length, 'who names the old places in lyn.json keeps them, without a word', quiet.out);
const both = app('project-both', { 'ui/pages/index.lync': PAGE, 'database/migrations/001_old.sql': 'SELECT 1;\n', 'database/migrations/001_new.sql': 'CREATE TABLE a (x TEXT);\n' });
const newer = await run(['migrate', both]);
check(newer.out.includes('001_new.sql') && !newer.out.includes('001_old.sql') && !notices(newer.out).length, 'with both, the new folder counts', newer.out);

// ---------------------------------------------------------------------------------------------------------------------
// The cache in Redis: a small one of our own, which also holds what other programs keep there
// ---------------------------------------------------------------------------------------------------------------------
const store = new Map([['session:of-another-program', 'x'], ['lyn:cachet', 'x']]), log = [];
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
      else if (cmd === 'SCAN') { // in two parts, as a large one answers
        const like = new RegExp(`^${args[3].replace(/[.+^${}()|[\]\\]/g, '\\$&').replace(/\*/g, '.*')}$`);
        const keys = [...store.keys()].filter(k => like.test(k)), half = Math.ceil(keys.length / 2);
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
  'ui/pages/index.lync': PAGE,
  'ui/api.lync': `${H}
// @Endpoint("GET", "/api/set/{k}")
LynVal *set_it(void) { cache_set(req_param("k"), lyn_str("value"), 600); return cache_get(req_param("k")); }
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
check(!log.some(a => /^(FLUSH|KEYS)/i.test(a[0])), 'without FLUSHDB or KEYS', log.map(a => a[0]));
await new Promise(r => { redis.close(r); redis.closeAllConnections?.(); });
list = (await ask(s, '/_lyn/studio/api/cache')).json;
check(list.entries.length === 0 && typeof list.error === 'string' && list.error, 'when Redis is away, Studio says so', list);
await s.stop();

done('Project layout');
