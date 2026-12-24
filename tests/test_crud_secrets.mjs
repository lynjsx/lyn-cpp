// A page that Studio makes from a table leaves out secrets and what says who may do what: in the list, in the form, in what
// it saves and in what it asks the database for.   node tests/test_crud_secrets.mjs
import fs from 'node:fs';
import path from 'node:path';
import { app, ask, check, done, rpc, run, same, serve, sleep, PORT } from './lib.mjs';

const dir = app('crud-secrets', {
  'app/boot.cpp': `#include <lyn/lyn.hpp>
void lyn_app_bootstrap(lyn::App&) {
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT NOT NULL, password_hash TEXT NOT NULL DEFAULT 'none', remember_token TEXT, apiKey TEXT, pwd TEXT, user_ssn TEXT, joined_by TEXT, role TEXT NOT NULL DEFAULT 'member', isAdmin INTEGER, is_staff INTEGER, permissions TEXT, administrator TEXT, role_since TEXT);"
        "CREATE TABLE IF NOT EXISTS admins (id INTEGER PRIMARY KEY, name TEXT, password TEXT NOT NULL, roles TEXT NOT NULL DEFAULT '', is_superuser INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS keys (id INTEGER PRIMARY KEY, api_key TEXT, client_secret TEXT);"
        "CREATE TABLE IF NOT EXISTS \\"order\\" (id INTEGER PRIMARY KEY, name TEXT, seen INTEGER);"
        "CREATE TRIGGER IF NOT EXISTS keep BEFORE DELETE ON \\"order\\" WHEN OLD.name = 'kept' BEGIN SELECT RAISE(IGNORE); END;"
        "CREATE TRIGGER IF NOT EXISTS refuse BEFORE INSERT ON \\"order\\" WHEN NEW.name = 'refused' BEGIN SELECT RAISE(IGNORE); END;"
        "CREATE TABLE IF NOT EXISTS parcels (id INTEGER PRIMARY KEY, label TEXT, code TEXT UNIQUE, parent INTEGER REFERENCES parcels (id), weight REAL, pieces INTEGER NOT NULL, added REAL NOT NULL DEFAULT 3);"
        "CREATE TABLE IF NOT EXISTS visits (id INTEGER PRIMARY KEY, who TEXT NOT NULL, created_at TEXT NOT NULL, state TEXT NOT NULL DEFAULT 'new');"
        "CREATE TABLE IF NOT EXISTS invites (token TEXT PRIMARY KEY, email TEXT) WITHOUT ROWID");
    lyn::Db::exec("INSERT OR IGNORE INTO users VALUES (1,'Ada','ada@example.com','THEHASH','THETOKEN','THEKEY','THEPWD','THESSN','Olga','THEROLE',1,0,'THEPERMISSION','no','2026')");
    lyn::Db::exec("INSERT OR IGNORE INTO \\"order\\" VALUES (9007199254740992,'even',1), (9007199254740993,'odd',9223372036854775807), (7,'kept',-9007199254740993)");
    lyn::Db::exec("INSERT OR IGNORE INTO invites VALUES ('THEINVITE','ben@example.com')");
}
`,
  'ui/pages/Index.lyncpp': '#include <lyn/lyn.hpp>\nlyn::Node Index() { return <p>home</p>; }\n',
});
const HIDDEN = ['THEHASH', 'THETOKEN', 'THEKEY', 'THEPWD', 'THESSN', 'THEROLE', 'THEPERMISSION'], shown = r => HIDDEN.filter(w => r.text.includes(w));
const sql = async q => (await run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', q], { bin: 'sqlite3' })).out.trim();
const s = await serve(dir, PORT);
const crud = async (model, more = {}) => { const r = await ask(s, '/_lyn/studio/api/ui/crud', { method: 'POST', headers: { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' }, body: JSON.stringify({ model, ...more }) }); return { status: r.status, ...r.json, source: r.status === 200 ? fs.readFileSync(path.join(dir, r.json.path), 'utf8') : '' }; };
const page = async (url, want) => { let r; for (let i = 0; i < 600; i++) { r = await ask(s, url).catch(() => ({})); if (r.status === 200 && want(r.text)) break; await sleep(100); } return r; };
const fields = src => [...src.matchAll(/<input [^>]*name="(\w+)"/g)].map(m => m[1]);
try {
  for (const virtual of [false, true]) {
    const how = virtual ? 'a virtual list' : 'pages of 25', made = await crud('users', { virtual, public: true, force: virtual });
    same([made.status, fields(made.source)], [200, ['name', 'email', 'joined_by', 'administrator', 'role_since']], `${how}: the fields`);
    check(made.source.includes('// Left out, as they hold secrets or rights: password_hash, remember_token, apiKey, pwd, user_ssn, role, isAdmin, is_staff, permissions.\n'), 'its author reads what is left out', made.source.slice(0, 600));
    check(!made.source.includes("can't be empty") && !/SELECT \*/.test(made.source), 'and it asks for its own columns only');
    const list = await page('/users', t => t.includes('ada@example.com') && t.includes('"rows"') && t.includes('LIMIT') === false && (virtual ? t.includes('crud-rows') : t.includes('pager')));
    same([list.status, list.text.includes('ada@example.com'), shown(list)], [200, true, []], 'the page has the row, and no secret or right anywhere in it');
    const more = await rpc(s, 'app.pages.users_create', ['Ben', 'ben@example.com', 'Ada', '', '', 'mine', 'admin', 1]);
    await rpc(s, 'app.pages.users_create', ['Cy', 'cy@example.com', 'Ada', '', '']);
    const after = await rpc(s, 'app.pages.users_delete', [await sql("SELECT MAX(id) FROM users WHERE name = 'Cy'"), ...(virtual ? [] : [1])]);
    same([after.status, after.text.includes('ada@example.com'), shown(more), shown(after)], [200, true, [], []], 'nor has an answer of its functions');
    same(await sql("SELECT DISTINCT password_hash, role, isAdmin, is_staff FROM users WHERE name = 'Ben'"), more.status === 200 ? 'none|member||' : '', 'nobody sets one from there');
    same(await sql('SELECT password_hash, role FROM users WHERE id = 1'), 'THEHASH|THEROLE', 'and those of the old row stay');
  }

  const named = await crud('users', { fields: 'email:string, Remember_Token:string, role', public: true, force: true });
  same([named.status, fields(named.source), named.source.includes('Left out')], [200, ['email', 'remember_token', 'role'], false], 'what the developer names is on the page');
  const admins = await crud('admins');
  same([admins.status, fields(admins.source)], [200, ['name']], 'a table that needs one of them');
  check(admins.source.includes("password (can't be empty), roles, is_superuser (can't be empty).\n") && admins.source.includes('// A row can\'t be added without these, which have no default: password, is_superuser. Set them in admins_create.\n'), 'says so in the page', admins.source.slice(0, 500));
  const keys = await crud('keys');
  same([keys.status, /api_key, client_secret/.test(keys.error), fs.existsSync(path.join(dir, 'ui/pages/Keys.lyncpp'))], [422, true, false], 'a table of secrets only: told, and nothing written');
  same((await crud('keys', { fields: 'client_secret' })).status, 200, 'unless they are named');
  const invites = await crud('invites');
  same([invites.status, /found by token only/.test(invites.error)], [422, true], 'nor is a secret what a row is found by');
  same((await crud('invites', { fields: 'token, email' })).status, 200, 'unless it is named');
  same([(await crud('users', { fields: 'nothing', force: true })).status, (await crud('users', { fields: 'id', force: true })).status], [422, 422], 'a column that isn\'t there, and no column');
  // Numbers that a browser would round are text, by which it is that row and not the one beside it
  same((await crud('order')).status, 200, 'a table whose name is a word of SQL');
  const orders = await page('/order', t => t.includes('odd'));
  check(['"9007199254740993"', '"9007199254740992"', '"9223372036854775807"', '"-9007199254740993"'].every(n => orders.text.replaceAll('&quot;', '"').includes(n)), 'large numbers reach the page as text', orders.text.slice(-3000));
  const gone = await rpc(s, 'app.pages.order_delete', ['9007199254740993', 1]);
  same([gone.status, await sql('SELECT group_concat(name) FROM (SELECT name FROM "order" ORDER BY id)')], [200, 'kept,even'], 'Delete takes the row that was chosen, not its neighbour');
  const again = await rpc(s, 'app.pages.order_delete', ['9007199254740993', 1]);
  same((await rpc(s, 'app.pages.order_create', ['typed', '9007199254740993'])).status, 200, 'a large number that was typed');
  same(await sql(`SELECT seen, typeof(seen) FROM "order" WHERE name = 'typed'`), '9007199254740993|integer', 'is kept as it was typed');
  const kept = await rpc(s, 'app.pages.order_delete', ['7', 1]), refused = await rpc(s, 'app.pages.order_create', ['refused', '1']);
  same([again.status, kept.status, refused.status], [404, 404, 422], 'a row that is gone, one that the table keeps and one that it doesn\'t take: an error each');
  check(/wasn't deleted/.test(kept.text) && /wasn't added/.test(refused.text), 'that says so', kept.text + refused.text);
  // A field left empty has no value where the column may have none, and what is no number isn't a part of one
  const parcels = await crud('parcels'), visits = await crud('visits');
  same([parcels.status, parcels.source.includes('// A row can'), visits.source.split('\n').filter(l => l.startsWith('// A row can'))], [200, false, ["// A row can't be added without these, which have no default: created_at. Set them in visits_create."]], 'a time that each row must have is named');
  await page('/parcels', () => true);
  const add = async (...a) => { const p = (await rpc(s, 'app.pages.parcels_create', a)).json; return p?.ok ? sql('SELECT id, code, parent, weight, pieces, added, typeof(code), typeof(parent), typeof(weight) FROM parcels ORDER BY id DESC LIMIT 1') : p?.error; };
  same([await add('a', '', '', '', '', ''), await add('b', '', '1', '1.5', '2', '-1e3'), await add('c', 'x', '', '', '9223372036854775807', '0')],
    ['1||||0|0.0|null|null|null', '2||1|1.5|2|-1000.0|null|integer|real', '3|x|||9223372036854775807|0.0|text|null|null'], 'empty fields are NULL where the column may be, else 0; two rows without a code');
  same([await add('d', '', 'x', '', '1', ''), await add('d', '', '', '12kg', '1', ''), await add('d', '', '', 'nan', '1', ''), await add('d', '', '', '', '1.5', ''), await add('d', '', '', '', '9223372036854775808', ''), await add('d', 'x', '', '', '1', '')],
    ['Parent has to be a whole number', 'Weight has to be a number', 'Weight has to be a number', 'Pieces has to be a whole number', 'Pieces has to be a whole number', "The row wasn't added"], 'what is no number is refused');
  same((await crud('order', { force: true })).status, 200, 'and it is written again while the app has it loaded');
  check((await page('/admins', () => true)).status === 200, 'all of them compile', s.log.slice(-1500));
} finally { await s.stop(); }
same((await run(['check', dir])).code, 0, 'and lyncpp check finds nothing');
done('crud-secrets');
