// A project of v0.3.1 and its database go on: tests/from-0.3.1.sql is what that release left behind, with accounts, sessions,
// roles, a group, jobs of every kind and a migration in it.   node tests/test_upgrade.mjs
import { createHmac } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, app, ask, check, done, rpc, run, same, serve, sleep, PORT } from './lib.mjs';

const files = {
  '.env': 'APP_KEY=0123456789abcdef0123456789abcdef\nAPP_ENV=development\n',
  'bootstrap.cpp': `#include <lyn/lyn.hpp>
void lyn_app_bootstrap(lyn::App&) {
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password_hash TEXT)");
    lyn::Perms::define("notes.read", "Notes", "Read notes");
    lyn::Perms::define("notes.write", "Notes", "Write notes");
    lyn::Perms::defineRole("editor", "Writes notes");
    lyn::Perms::defineRole("reader", "Reads notes");
    lyn::Perms::grantRole("editor", "notes.*");
    lyn::Perms::grantRole("reader", "notes.read");
    lyn::Live::allow("notes", "public");
}
`,
  'migrations/2026_01_01_000001_create_notes.sql': 'CREATE TABLE notes (id INTEGER PRIMARY KEY AUTOINCREMENT, title TEXT NOT NULL);\n-- down\nDROP TABLE notes;\n',
  'ui/Api.lyncpp': `#include <lyn/lyn.hpp>
// @Public
lyn::Json sign_in(const std::string& email) {
    const auto u = lyn::Db::one("SELECT * FROM users WHERE email = ?", {email});
    if (u.isNull()) throw lyn::RpcError("No such account", 401);
    lyn::Auth::login(u);
    return u["id"];
}
// @Public
lyn::Json me() { return lyn::Json::object({{"id", lyn::Auth::id()}, {"read", lyn::can("notes.read")}, {"write", lyn::can("notes.write")}}); }
// @Permission("notes.write")
int64_t add_note(const std::string& title) { lyn::Db::exec("INSERT INTO notes (title) VALUES (?)", {title}); lyn::Live::emit("notes", lyn::Json::object({{"title", title}})); return lyn::Db::scalarInt("SELECT COUNT(*) FROM notes"); }
// @Public
int64_t push(const std::string& type, const std::string& text) { return lyn::Queue::push(type, lyn::Json::object({{"text", text}}), {.attempts = 1, .owner = "2"}); }
// @Public
int work() { return lyn::Queue::work(9); }
// @Auth
lyn::Json job(int64_t id) { return lyn::Queue::get(id); }
// @Job("note")
std::string note(const lyn::Job& j) { lyn::Db::exec("INSERT INTO notes (title) VALUES (?)", {j.payload.str("text")}); return "done"; }
// @Job("breaks")
std::string breaks(const lyn::Job& j) { if (j.payload.str("text") == "told") throw lyn::RpcError("The month is closed", 409); throw std::runtime_error("ink at /srv/secret"); }
`,
  'ui/pages/Index.lyncpp': `#include <lyn/lyn.hpp>
lyn::Node Index() {
    return <ul onClick={[&]{ sign_in(""); me(); add_note(""); push("", ""); work(); job(1); }}>{lyn::Db::query("SELECT title FROM notes ORDER BY id").map([&](const lyn::Json& n) { return <li>{n.str("title")}</li>; })}</ul>;
}
`,
};
const dir = app('from-0.3.1', files, { database: 'data/app.sqlite', auth: { table: 'users' } }), db = path.join(dir, 'data/app.sqlite');
const sql = async q => (await run(['-batch', db, '.timeout 5000', q], { bin: 'sqlite3' })).out.trim();
fs.mkdirSync(path.dirname(db));
same(await sql(`.read "${path.join(ROOT, 'tests/from-0.3.1.sql')}"`), '', 'the database of v0.3.1');
const now = Math.floor(Date.now() / 1000);
await sql(`UPDATE lyn_sessions SET born = ${now}, seen = ${now}, data = json_set(data, '$._born', ${now})`); // (they last a week)
const cookie = async id => {
  const said = Buffer.from(JSON.stringify({ _sid: await sql(`SELECT data->>'$._sid' FROM lyn_sessions WHERE user_id = '${id}'`), _exp: now + 3600 })).toString('base64url');
  return `lyn_session=${said}.${createHmac('sha256', '0123456789abcdef0123456789abcdef').update(`lyn-session:lyn_session:${said}`).digest('base64url')}`;
};
const ben = await cookie(2), cy = await cookie(3);

const checked = await run(['check', dir]);
same(checked.code, 0, 'the project as it is', checked.out);
same((await run(['migrate', dir])).out.includes('create_notes'), false, 'a migration that ran doesn\'t run again');
fs.writeFileSync(path.join(dir, 'migrations/2026_02_01_000001_add_colour.sql'), "ALTER TABLE notes ADD COLUMN colour TEXT NOT NULL DEFAULT 'blue';\n-- down\nALTER TABLE notes DROP COLUMN colour;\n");
check((await run(['migrate', dir])).out.includes('add_colour'), 'and a new one does');
same(await sql("SELECT group_concat(title || ':' || colour) FROM notes"), 'from Ben:blue,first:blue', 'over the old rows');

const roles = () => sql("SELECT group_concat(rowid || ' ' || name, ', ') FROM (SELECT rowid, name FROM lyn_roles ORDER BY rowid)");
const X = { 'Content-Type': 'application/json', 'X-Lyn-Admin': '1', 'X-Lyn-Studio': '1' };
let s = await serve(dir, PORT);
try {
  /* ---------------- accounts, sessions, rights ---------------- */
  same([(await rpc(s, 'me', [], ben)).json?.result, (await rpc(s, 'me', [], cy)).json?.result], [{ id: '2', read: true, write: true }, { id: '3', read: false, write: true }], 'who was signed in still is, with the same rights: of a role, of the account, of a group, and one denied');
  same((await rpc(s, 'me')).json?.result, { id: '', read: false, write: false }, 'nobody else has any');
  same([(await rpc(s, 'add_note', ['after'], cy)).status, (await rpc(s, 'add_note', ['after'])).status], [200, 401], 'a function with @Permission');

  /* ---------------- jobs ---------------- */
  for (let i = 0; i < 100 && await sql('SELECT status FROM lyn_jobs WHERE id = 5') !== 'completed'; i++) await sleep(100);
  check((await ask(s, '/')).text.includes('waits since 0.3.1'), 'the job that waited is done');
  const told = async id => { const j = (await rpc(s, 'job', [id], ben)).json?.result; return [j?.status, j?.last_error, j?.error]; };
  same([await told(1), await told(2), await told(3), await told(4)], [['completed', '', undefined], ['dead', 'The month is closed', 'The month is closed'], ['dead', 'The job failed', 'The job failed'], ['dead', 'The job failed', 'The job failed']], 'what a page reads of the old ones: only an error that was meant for visitors');
  const studio = (a, body) => ask(s, `/_lyn/studio/api/${a}`, body === undefined ? { headers: X } : { method: 'POST', headers: X, body: JSON.stringify(body) });
  const failed = (await studio('queue')).json.failed;
  same(failed.map(f => [f.id, f.error_message]).sort(), [[2, 'The month is closed'], [3, 'Server error'], [4, 'No @Job handler for nobody']], 'Studio says what v0.3.1 knew');
  await studio('queue/retry', { id: 3 });
  for (let i = 0; i < 100 && await sql('SELECT status FROM lyn_jobs WHERE id = 3') !== 'dead'; i++) await sleep(100);
  same((await studio('queue')).json.failed.find(f => f.id === 3)?.error_message, 'ink at /srv/secret', 'and the reason once it failed again');
  same((await told(3))[1], 'The job failed', 'which pages don\'t read');
  await studio('queue/retry', { id: 2 });
  for (let i = 0; i < 100 && await sql("SELECT attempts || status FROM lyn_jobs WHERE id = 2") !== '1dead'; i++) await sleep(100);
  same((await told(2)).slice(1), ['The month is closed', 'The month is closed'], 'an error that is written for visitors they do read');

  /* ---------------- the Admin Console on the old tables ---------------- */
  const admin = async (method, action, body, c) => { const r = await ask(s, `/_lyn/admin/api/${action}`, { method, headers: { ...X, ...(c ? { Cookie: c } : {}) }, ...(body ? { body: JSON.stringify(body) } : {}) }); return r; };
  same((await admin('GET', 'rbac', null, ben)).status, 403, 'a member doesn\'t get in');
  const ada = (await admin('POST', 'dev-login', { id: 1 })).cookie;
  const rbac = (await admin('GET', 'rbac', null, ada)).json, before = await roles();
  same(rbac.roles.map(r => [r.slug, r.isSystem, r.permissions]).sort(), [['editor', true, ['notes.*']], ['own', false, []], ['reader', true, ['notes.read']]], 'the roles');
  same(rbac.groups.map(g => [g.id, g.name, g.roleIds, g.memberIds]), [[1, 'Desk', [rbac.roles.find(r => r.slug === 'editor').id], ['3']]], 'the group');
  const role = async name => (await admin('POST', 'rbac/roles', { name, permissions: ['notes.read'] }, ada)).json?.role?.id;
  const one = await role('One');
  same([one, (await admin('DELETE', 'rbac/roles', { id: one }, ada)).status, await role('Two')], [4, 200, 5], 'a new role, and the number of a deleted one isn\'t used again');
  const own = rbac.roles.find(r => r.slug === 'own').id;
  same((await admin('DELETE', 'rbac/roles', { id: own }, ada)).status, 200, 'the last role of the old table can go');
  same((await admin('POST', 'rbac/groups', { id: 1, name: 'Desk', roleIds: [], memberIds: ['3'] }, ada)).status, 200, 'the group changes');
  same((await rpc(s, 'me', [], cy)).json?.result, { id: '3', read: false, write: false }, 'and its members lose the right at once');
  same(before, '1 editor, 2 reader, 3 own', 'the numbers stayed');
} finally { await s.stop(); }

/* ---------------- a second start ---------------- */
s = await serve(dir, PORT);
try {
  same(await roles(), '1 editor, 2 reader, 5 two', 'nothing is there twice');
  same([(await rpc(s, 'me', [], ben)).json?.result, await sql('SELECT COUNT(*) FROM lyn_jobs')], [{ id: '2', read: true, write: true }, '5'], 'and all goes on');
} finally { await s.stop(); }

/* ---------------- APP_ENV with a name of one's own ---------------- */
for (const [name, studio] of [['staging', 404], ['docker\x1b[2J', 404], ['Dev', 200], ['testing', 200]]) {
  s = await serve(dir, PORT, { env: { APP_ENV: name, LYN_JOBS: 'off' } });
  try {
    const said = s.log.split('\n').filter(l => l.includes('counts as production'));
    same([(await ask(s, '/_lyn/studio')).status, said], [studio, studio === 200 ? [] : [`[lyn] APP_ENV is "${name.replace('\x1b', ' ')}", a name Lyn doesn't know: this counts as production. For development write "local"`]], `APP_ENV=${JSON.stringify(name)}`);
  } finally { await s.stop(); }
}
const short = await run(['serve', dir, '--port', String(PORT)], { env: { LYN_ENV: 'staging', APP_KEY: 'short' } });
check(short.code !== 0 && short.out.includes('LYN_ENV is "staging"') && short.out.includes('APP_KEY'), 'it wants a key then, and says why', short.out);
done('upgrade');
