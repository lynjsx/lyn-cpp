// What a stranger, another site, a former member or a colleague in another window may not get.
// node tests/test_security.mjs
import fs from 'node:fs';
import path from 'node:path';
import { app, ask, check, done, rpc, run, same, serve, PORT } from './lib.mjs';

const TOKEN = 'a-long-admin-token-of-more-than-32-characters';
const fn = (name, above, text = `ran ${name}`) => `${above}std::string ${name}() { return "${text}"; }\n`;
const page = (name, above, body = `<p>SECRET-${name}</p>`) => `#include <lyn/lyn.hpp>\n${above}lyn::Node ${name}() {\n    return ${body};\n}\n`;
const endpoint = (name, above) => `${above}lyn::Json ${name}() { return lyn::Json::object({{"ran", "${name}"}}); }\n`;
// The browser code on this page is what makes these functions callable
const CALLED = ['openOne', 'limited', 'forStaff', 'forPermission', 'forAdmin', 'signOut', 'throws', 'watch', 'newPassword'];

// .env secrets: Studio shows them with the middle hidden, and env/reveal gives the full value to Studio's page only
const ENV = { SHORT_TOKEN: 'abc1234', MID_SECRET: 'abcdefghij12', LONG_API_KEY: 'sk_live_0123456789abcdef3f9a', UTF8_PASSWORD: 'äöüß1234567890€€', EMPTY_TOKEN: '', APP_NAME: 'Lyn Test' };
const dir = app('security', {
  '.env': Object.entries(ENV).map(([k, v]) => `${k}=${v}`).join('\n') + '\n',
  'ui/pages/index.lyncpp': `#include <lyn/lyn.hpp>
lyn::Node Index() {
    auto r = lyn::state("");
    return <main>${CALLED.map(f => `<button onClick={[&]{ r = ${f}(); }}>x</button>`).join('')}
        <button onClick={[&]{ r = signInAs(1); }}>a</button><button onClick={[&]{ r = typed(1, "x"); }}>b</button>
        <button onClick={[&]{ r = saveNote("x"); }}>c</button><button onClick={[&]{ r = enter("a", "hunter2"); }}>d</button>
        {r}{"src: hiddenInText"}</main>;
}
`,
  'ui/pages/staff.lyncpp': page('Staff', '// @Auth("staff", "admin")\n'),
  'ui/pages/members.lyncpp': page('Members', '// @Auth\n'),
  'ui/pages/reports.lyncpp': page('Reports', '// @Permission("reports.see")\n'),
  'ui/pages/busy.lyncpp': page('Busy', '// @RateLimit(3, 60)\n'),
  'ui/pages/parts.lyncpp': `${page('Parts', '', '<div><p>for all</p><StaffPart /><LimitPart /></div>')}\n${page('StaffPart', '// @Auth("staff")\n')}\n${page('LimitPart', '// @Permission("reports.see")\n')}`,
  'ui/pages/leak.lyncpp': `#include <lyn/lyn.hpp>
lyn::Node Leak() {
    const auto q = lyn::request().query("q");
    const auto row = lyn::Db::one("SELECT name FROM users WHERE id = 1 AND ? = 'yes'", {"no"});
    const auto name = q == "name" ? "private-name" : row.str("name", "nobody");
    return <p>[{q}] [{name}]</p>;
}
`,
  'ui/actions.lyncpp': `#include <lyn/lyn.hpp>
${[
    fn('openOne', '// @Public\n'), fn('limited', '// @Public\n// @RateLimit(3, 60)\n'), fn('forStaff', '// @Auth("staff")\n'),
    fn('forPermission', '// @Permission("reports.see")\n'), fn('forAdmin', '// @Auth("admin")\n'),
    fn('notCalled', '// @Public\n'), fn('hiddenInText', '// @Public\n'), fn('noAnnotation', ''),
    fn('adminList', '// @Admin(title="People <b>", type="table", group="Staff")\n'), fn('adminOnly', '// @Auth("admin")\n// @Admin(title="Only", type="table", group="Staff")\n'), fn('aTask', '// @Scheduled("0 0 1 1 *")\n'),
  ].join('')}
// @Endpoint("GET", "/api/notes.csv")
void apiNotes(void) { Page_csv("notes.csv", db_query("SELECT * FROM notes ORDER BY id", NULL)); }
// @Job("a_job")
void aJob(const lyn::Json& payload) { (void)payload; }
// @Public
std::string signInAs(int64_t id) { lyn::Auth::login(lyn::Db::one("SELECT * FROM users WHERE id = ?", {id})); return "in"; }
// @Public
std::string enter(const std::string& name, const std::string& password) { return password == name ? "in" : "no"; }
// @Public
std::string signOut() { lyn::Auth::logout(); return "out"; }
// @Public
std::string newPassword() { lyn::Db::exec("UPDATE users SET password_hash = 'HASH-NEW' WHERE id = 3"); return "changed"; }
// @Auth
std::string saveNote(std::string body) { return body.empty() ? "empty" : "saved"; }
// @Public
std::string typed(int amount, const std::string& name) { (void)amount; (void)name; return "typed"; }
// @Public
std::string throws() { throw lyn::RpcError("No more tickets"); }
// @Public
std::string watch() {
    for (const std::string c : {"news", "staff", "board", "unruled"}) lyn::Live::emit(c, lyn::Json::object({{"n", "IN-" + c}}));
    return std::to_string(lyn::Queue::push("a_job", lyn::Json::object(), {.owner = "3"}));
}
${endpoint('apiOpen', '// @Endpoint("GET", "/api/open")\n')}${endpoint('apiSave', '// @Endpoint("POST", "/api/save")\n// @Auth\n')}${endpoint('apiStaff', '// @Endpoint("GET", "/api/staff")\n// @Auth("staff")\n')}${endpoint('apiPerm', '// @Endpoint("GET", "/api/perm")\n// @Permission("reports.see")\n')}${endpoint('apiBusy', '// @Endpoint("GET", "/api/busy")\n// @RateLimit(3, 60)\n')}`,
  'app/boot.cpp': `#include <lyn/lyn.hpp>
void lyn_app_bootstrap(lyn::App&) {
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password_hash TEXT, api_token TEXT);"
            "CREATE TABLE IF NOT EXISTS notes (id INTEGER PRIMARY KEY, body TEXT);");
    if (lyn::Db::scalarInt("SELECT COUNT(*) FROM users") == 0) {
        lyn::Db::exec("INSERT INTO users VALUES (1,'Ann','ann@x.y','admin','HASH-ANN','TOKEN-ANN'),(2,'Sam','sam@x.y','staff','HASH-SAM','TOKEN-SAM'),(3,'Mia','mia@x.y','member','HASH-MIA','TOKEN-MIA'),(4,'Rob','rob@x.y','','HASH-ROB',''),(5,'Max','max@x.y','manager','',''),(6,'Bea','bea@x.y','board','','')");
        lyn::Db::exec("INSERT INTO notes (body) VALUES ('=HYPERLINK(1)'),('+cmd'),('-cmd'),('@SUM(1)'),('fine'),('a \\"quoted\\" one'),('semi; colon')");
        lyn::Db::exec("UPDATE users SET password_hash = ? WHERE id >= 5 OR id = 1", {lyn::Auth::hash("right-password")});
    }
    lyn::Perms::defineRole("staff", "Staff");
    lyn::Perms::grantRole("staff", "reports.see");
    lyn::Perms::assignRole("2", "staff");
    lyn::Live::allow("news", "public");
    lyn::Live::allow("staff", "auth");
    lyn::Live::allow("board", "role:admin");
    lyn::Live::allow("job:*", "owner");
    lyn::Live::allow("user:*", "owner");
}
`,
}, { auth: { table: 'users' } });

const as = async (s, id) => { const r = await rpc(s, 'signInAs', [id]); if (r.status !== 200) throw new Error(`signInAs: ${r.text}`); return r.cookie; };
const CROSS = [['another Origin', { Origin: 'https://evil.example' }], ['Origin null', { Origin: 'null' }], ['Sec-Fetch-Site cross-site', { 'Sec-Fetch-Site': 'cross-site' }], ['Sec-Fetch-Site same-site', { 'Sec-Fetch-Site': 'same-site' }]];
const JSON_ADMIN = { 'X-Lyn-Admin': '1', 'Content-Type': 'application/json' };
const post = (s, url, body, headers) => ask(s, url, { method: 'POST', headers, body: JSON.stringify(body) });

let s = await serve(dir, PORT, { env: { LYN_JOBS: 'off', LYN_ENV: 'development', PROCESS_ONLY_TOKEN: 'from-the-process' } });
try {
  // ---- one visitor's data in another's page ----
  const first = await ask(s, '/leak?q=name');
  check(first.text.includes('[name] [private-name]'), 'the first visitor', first.text);
  const second = await ask(s, '/leak');
  check(second.text.includes('[] [nobody]'), 'nothing of the first visitor is left for the second', second.text.match(/<p>.*<\/p>/)?.[0]);

  // ---- what the browser may call ----
  same((await rpc(s, 'openOne')).json, { ok: true, result: 'ran openOne' }, 'a function that browser code calls answers');
  const unknown = await rpc(s, 'no-such-function');
  check(unknown.status === 404 && !unknown.text.includes('no-such-function'), 'the 404 does not repeat the name', unknown.text);
  const ann = await as(s, 1);
  for (const f of ['notCalled', 'hiddenInText', 'noAnnotation', 'adminList', 'aJob', 'a_job', 'aTask', 'lyn_app_bootstrap', 'Index', 'apiOpen', 'openone', 'OPENONE', 'lyn::Db::exec', '', '__proto__'])
    for (const cookie of ['', ann]) {
      const r = await rpc(s, f, [], cookie);
      same([r.status, r.text], [404, unknown.text], `${f || 'no name'} gets the same 404${cookie ? ', also for an administrator' : ''}`);
    }
  const batch = await post(s, '/_lyn/rpc', { batch: [{ fn: 'adminList', args: [] }, { fn: 'openOne', args: [] }] }, { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' });
  same(batch.json?.results?.map(r => r.ok), [false, true], 'nor in a batch');
  check((await ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{"fn":"openOne","args":[]}' })).status === 403, 'RPC needs its header');
  check((await ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'text/plain', 'X-Lyn-Rpc': '1' }, body: '{"fn":"openOne","args":[]}' })).status === 415, 'and its content type');
  for (const [args, want] of [[[1, 'x'], 200], [['1', 'x'], 422], [[1.5, 'x'], 422], [[2 ** 40, 'x'], 422], [[1], 422], [[1, 'x', 2], 422], [[null, 'x'], 422], [[{}, []], 422]]) same((await rpc(s, 'typed', args)).status, want, `typed(${JSON.stringify(args)})`);
  const thrown = await rpc(s, 'throws');
  same([thrown.status, thrown.json.error], [400, 'No more tickets'], 'what a function throws is what the browser hears');

  // ---- guards, at every door ----
  const sam = await as(s, 2), mia = await as(s, 3), rob = await as(s, 4);
  for (const [f, who] of [['forStaff', { guest: 401, member: 403, norole: 403, admin: 403, staff: 200 }], ['forPermission', { guest: 401, member: 403, norole: 403, staff: 200 }], ['forAdmin', { guest: 401, member: 403, staff: 403, admin: 200 }]])
    for (const [w, want] of Object.entries(who)) same((await rpc(s, f, [], { guest: '', member: mia, norole: rob, staff: sam, admin: ann }[w])).status, want, `${f} for a ${w}`);
  for (const [url, who] of [['/staff', [401, 403, 200]], ['/members', [401, 200, 200]], ['/reports', [401, 403, 200]], ['/api/staff', [401, 403, 200]], ['/api/perm', [401, 403, 200]]])
    for (const [i, cookie] of ['', mia, sam].entries()) {
      const r = await ask(s, url, { headers: cookie ? { Cookie: cookie } : {} });
      same(r.status, who[i], `${url} for ${['a guest', 'a member', 'staff'][i]}`);
      check(r.text.includes('SECRET') || r.text.includes('"ran"') ? who[i] === 200 : who[i] !== 200, `${url} shows ${who[i] === 200 ? 'it' : 'nothing'}`);
    }
  for (const [who, cookie, shown] of [['a guest', '', 0], ['a member', mia, 0], ['staff', sam, 2]]) {
    const r = await ask(s, '/parts', { headers: cookie ? { Cookie: cookie } : {} });
    same([(r.text.match(/SECRET/g) || []).length, r.text.includes('for all')], [shown, true], `guarded components inside a page for ${who}`);
  }
  for (const [what, go] of [['a page', () => ask(s, '/busy')], ['an endpoint', () => ask(s, '/api/busy')], ['a function', () => rpc(s, 'limited')]]) {
    const got = [];
    let last;
    for (let i = 0; i < 4; i++) got.push((last = await go()).status);
    same(got, [200, 200, 200, 429], `@RateLimit on ${what}`);
    check(Number(last.headers['retry-after']) > 0, `${what} says when to come back`, last.headers);
  }
  same((await ask(s, '/busy', { headers: { 'X-Forwarded-For': '9.9.9.9' } })).status, 429, 'a made-up address does not start a new count');

  // ---- live channels ----
  const job = Number((await rpc(s, 'watch')).json.result);
  const live = (channels, cookie = '') => ask(s, `/_lyn/live?channels=${channels}`, { headers: cookie ? { Cookie: cookie } : {} });
  const both = await live('news,staff', mia);
  check(both.status === 200 && both.text.includes('IN-news') && both.text.includes('IN-staff') && !/IN-board|IN-unruled/.test(both.text), 'two channels give the events of those two', both.text);
  for (const [c, cookie, want] of [['news', '', 200], ['staff', '', 403], ['news,staff', '', 403], ['board', mia, 403], ['news,board', mia, 403], ['board', ann, 200], ['unruled', ann, 403], ['*', ann, 403], ['', '', 400], ['news,,', '', 403], [Array(40).fill('news').join(','), '', 400],
    [`job:${job}`, mia, 200], [`job:${job}`, sam, 403], [`job:${job}`, '', 403], ['job:3', mia, job === 3 ? 200 : 403], ['job:999999', mia, 403], ['job:', mia, 403], ['job:*', mia, 403], [`job:${job}x`, mia, 403],
    ['user:3', mia, 200], ['user:2', mia, 403], ['user:', mia, 403], ['user:3', '', 403]])
    same((await live(c, cookie)).status, want, `channels "${c.slice(0, 30)}" for ${cookie === ann ? 'an administrator' : cookie === sam ? 'staff' : cookie ? 'a member' : 'a guest'}`);

  // ---- requests that another site makes ----
  for (const [what, h] of CROSS) {
    same((await ask(s, '/api/save', { method: 'POST', headers: { Cookie: mia, 'Content-Type': 'application/x-www-form-urlencoded', ...h }, body: 'a=1' })).status, 403, `a form on another site, ${what}`);
    same((await rpc(s, 'openOne', [], mia, h)).status, 403, `RPC from another site, ${what}`);
  }
  same((await ask(s, '/api/save', { method: 'POST', headers: { Cookie: mia, Origin: s.base, 'Sec-Fetch-Site': 'same-origin' }, body: 'a=1' })).status, 200, 'our own form works');
  same((await ask(s, '/api/save', { headers: { Cookie: mia } })).status, 405, 'and not with GET');
  const set = (await rpc(s, 'signInAs', [3])).headers['set-cookie']?.join();
  check(/HttpOnly/i.test(set) && /SameSite=Lax/i.test(set), 'the cookie is HttpOnly and SameSite', set);

  // ---- sessions ----
  const canSave = async cookie => (await rpc(s, 'saveNote', ['x'], cookie)).status;
  const one = await as(s, 3), other = await as(s, 3);
  check(one !== other, 'every sign-in has its own session');
  check(!Buffer.from(decodeURIComponent(one), 'utf8').toString().includes('Mia') && !one.split(/[=.]/).some(p => Buffer.from(p, 'base64').toString().includes('Mia')), 'the cookie holds no account');
  same([await canSave(one), await canSave(other)], [200, 200], 'both work');
  await rpc(s, 'signOut', [], one);
  same([await canSave(one), await canSave(other)], [401, 200], 'a copy of the cookie ends with sign-out, the other session does not');
  for (const bad of [other.slice(0, -2) + (other.endsWith('A') ? 'BB' : 'AA'), other.replace(/=.*/, '=x'), other.replace(/=.*/, '=' + 'a'.repeat(5000))]) same(await canSave(bad), 401, 'a changed cookie is nothing');
  await rpc(s, 'newPassword');
  same(await canSave(other), 401, 'a changed password ends the sessions made with the old one');
  const sql = (...q) => run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', ...q], { bin: 'sqlite3' });
  const sam2 = await as(s, 2);
  same((await rpc(s, 'forStaff', [], sam2)).status, 200, 'staff before');
  await sql("UPDATE users SET role='member' WHERE id=2");
  same((await rpc(s, 'forStaff', [], sam2)).status, 403, 'a demoted account loses its role at once');
  await sql('DELETE FROM users WHERE id=2');
  same(await canSave(sam2), 401, 'a deleted account is signed out');
  const late = await as(s, 4);
  await sql(`UPDATE lyn_sessions SET seen=seen-${11 * 3600}`);
  same(await canSave(late), 200, 'eleven hours without a visit is fine');
  await sql(`UPDATE lyn_sessions SET seen=seen-${13 * 3600}`);
  same(await canSave(late), 401, 'twelve hours without a visit ends a session');
  const old = await as(s, 4);
  await sql(`UPDATE lyn_sessions SET born=born-${6 * 86400}`);
  same(await canSave(old), 200, 'six days after signing in is fine');
  await sql(`UPDATE lyn_sessions SET born=born-${86400 + 60}`);
  same(await canSave(old), 401, 'after seven days every session ends');
  const last = await as(s, 4);
  check(!(await sql('SELECT * FROM lyn_sessions')).out.includes(last.split('=')[1].split('.')[0]), 'the database does not hold the cookie itself');

  // ---- the console and Studio, while developing ----
  const admin = (url, headers = {}, more = {}) => ask(s, url, { headers, ...more });
  const closed = await admin('/_lyn/admin', JSON_ADMIN);
  check(closed.status === 200 && /type="password"/.test(closed.text) && !/api\/invoke/.test(closed.text), 'an app with accounts asks who is there, also in development', closed.text.slice(0, 200));
  for (const a of ['schema', 'docs', 'rbac', 'rbac/inspect?userId=1']) same((await admin(`/_lyn/admin/api/${a}`, JSON_ADMIN)).status, 401, `/_lyn/admin/api/${a} without an account`);
  const strangers = [['a foreign Host', { Host: 'evil.example' }], ['a Host that only begins right', { Host: '127.0.0.1.evil.example' }], ...CROSS, ['through a proxy', { 'X-Forwarded-For': '9.9.9.9' }], ['through a tunnel, a local proxy and with a lie', { 'X-Forwarded-For': '127.0.0.1, 9.9.9.9, 127.0.0.1' }]];
  for (const url of ['/_lyn/admin', '/_lyn/admin/login', '/_lyn/admin/api/schema', '/_lyn/admin/api/rbac', '/_lyn/admin/api/rbac/inspect?userId=1', '/_lyn/studio', '/_lyn/studio/api/db?table=users', '/_lyn/studio/api/db/rows?table=users', '/_lyn/studio/api/profiler', '/_lyn/studio/api/impersonation', '/_lyn/studio/api/overview', '/_lyn/studio/api/graph', '/_lyn/hmr'])
    for (const [what, h] of strangers) same((await admin(url, h)).status, 403, `${url} with ${what}`);
  for (const [what, h] of strangers) {
    const r = await post(s, '/_lyn/admin/api/dev-login', { id: '1' }, { ...JSON_ADMIN, ...h });
    check(r.status === 403 && !r.cookie, `dev-login with ${what}`, `${r.status} ${r.cookie}`);
  }
  same((await post(s, '/_lyn/admin/api/dev-login', {}, { 'Content-Type': 'application/json' })).status, 403, 'dev-login needs its header');
  const own = await post(s, '/_lyn/admin/api/dev-login', {}, JSON_ADMIN);
  same([own.status, (await rpc(s, 'forAdmin', [], own.cookie)).status], [422, 401], 'an app with accounts has no made-up administrator');
  const picked = await post(s, '/_lyn/admin/api/dev-login', { id: '1' }, JSON_ADMIN);
  same([picked.status, (await rpc(s, 'forAdmin', [], picked.cookie)).status], [200, 200], 'one of its administrators can be picked');
  for (const id of ['3', '5', '6', '77']) same((await post(s, '/_lyn/admin/api/dev-login', { id }, JSON_ADMIN)).status, 403, `account ${id} is no administrator`);
  const boss = { ...JSON_ADMIN, Cookie: picked.cookie };
  for (const [url, h] of [['/_lyn/studio/api/db/tables', {}], ['/_lyn/studio/api/db/rows?table=users', {}], ['/_lyn/studio/api/impersonation', {}], ['/_lyn/admin/api/rbac', boss], ['/_lyn/admin/api/rbac/inspect?userId=1', boss], ['/_lyn/admin/api/schema', boss]]) {
    const r = await admin(url, h);
    check(r.status === 200 && !/HASH-|TOKEN-|scrypt|pbkdf/.test(r.text) && (/tables$/.test(url) || r.text.includes('Ann')), `${url} without what is in password and token columns`, r.text.slice(0, 300));
  }
  same((await admin('/_lyn/admin/api/export.csv?table=users', boss)).status, 404, 'the console exports only what an item shows');
  const csv = (await admin('/api/notes.csv')).text;
  for (const cell of ["'=HYPERLINK(1)", "'+cmd", "'-cmd", "'@SUM(1)", 'semi; colon']) check(csv.includes(cell), `CSV cell ${cell}`, csv);
  check(csv.includes('"a ""quoted"" one"'), 'quotes in CSV', csv);
  const call = (body, headers = boss) => post(s, '/_lyn/admin/api/invoke', body, headers);
  same([(await call({ id: 'admin_rpc:adminList', args: {} })).json?.result, (await call({ id: 'admin_rpc:adminList', args: {} }, { 'Content-Type': 'application/json', Cookie: picked.cookie })).status, (await call({ id: 'admin_rpc:adminList', args: {} }, JSON_ADMIN)).status], ['ran adminList', 403, 401], 'invoke needs the header and an administrator');
  for (const f of ['openOne', 'noAnnotation', 'apiOpen', 'nothing']) for (const kind of ['', 'rpc:', 'admin_rpc:', 'endpoint:', 'registered:']) same((await call({ id: kind + f, args: {} })).status, 404, `invoke only reaches what the console shows: ${kind}${f}`);
  same([(await call({ fn: 'adminList', args: [] })).status, (await post(s, '/_lyn/admin/api/call', { fn: 'adminList', args: [] }, boss)).status], [400, 404], 'and nothing by the name of a function');

  // ---- roles and groups ----
  const roles = (body, method = 'POST') => ask(s, '/_lyn/admin/api/rbac/roles', { method, headers: boss, body: JSON.stringify(body) });
  const groups = (body, method = 'POST') => ask(s, '/_lyn/admin/api/rbac/groups', { method, headers: boss, body: JSON.stringify(body) });
  const reader = (await roles({ name: 'Reader', permissions: ['reports.see'] })).json.role;
  const rob2 = await as(s, 4);
  const sees = async () => (await rpc(s, 'forPermission', [], rob2)).status;
  same(await sees(), 403, 'Rob may not see the reports');
  const g = (await groups({ name: 'Night', roleIds: [reader.id], memberIds: ['4'] })).json.group;
  same(await sees(), 200, 'in a group with the role he may');
  await groups({ id: g.id, name: 'Night', roleIds: [reader.id], memberIds: [] });
  same(await sees(), 403, 'out of the group he may not');
  await groups({ id: g.id, name: 'Night', roleIds: [reader.id], memberIds: ['4'] });
  await groups({ id: g.id }, 'DELETE');
  same(await sees(), 403, 'nor when the group is gone');
  same((await roles({ id: reader.id, name: 'Staff', slug: 'staff' })).status, 422, 'two roles do not get one name');
  for (const url of ['roles', 'groups', 'permissions']) {
    const at = headers => ask(s, `/_lyn/admin/api/rbac/${url}`, { method: 'POST', headers, body: '{"name":"x","key":"x"}' });
    same([(await at({ 'Content-Type': 'application/json', Cookie: picked.cookie })).status, (await at(JSON_ADMIN)).status, (await at({ ...JSON_ADMIN, Cookie: rob2 })).status], [403, 401, 403], `rbac/${url} needs the header and an administrator`);
  }

  // ---- Studio ----
  const studio = (act, body, cookie) => post(s, `/_lyn/studio/api/${act}`, body, { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json', ...(cookie ? { Cookie: cookie } : {}) });
  const overview = await admin('/_lyn/studio/api/overview');
  same(overview.json?.env, [
    { key: 'SHORT_TOKEN', value: '••••••••', masked: true }, { key: 'MID_SECRET', value: 'ab••••••••12', masked: true },
    { key: 'LONG_API_KEY', value: 'sk_l••••••••3f9a', masked: true }, { key: 'UTF8_PASSWORD', value: 'äöüß••••••••90€€', masked: true },
    { key: 'EMPTY_TOKEN', value: '', masked: false }, { key: 'APP_NAME', value: 'Lyn Test', masked: false },
  ], 'the .env view hides the middle of secrets, by character');
  for (const v of ['abc1234', 'abcdefghij12', 'sk_live_0123456789abcdef3f9a', 'äöüß1234567890€€', 'from-the-process']) check(!overview.text.includes(v), `the overview never carries ${v}`, overview.text.slice(0, 300));
  for (const key of ['SHORT_TOKEN', 'LONG_API_KEY', 'UTF8_PASSWORD', 'APP_NAME']) same((await studio('env/reveal', { key })).json, { key, value: ENV[key] }, `env/reveal gives ${key}`);
  for (const key of ['PROCESS_ONLY_TOKEN', 'PATH', 'NOPE', '']) same((await studio('env/reveal', { key })).status, 404, `env/reveal has no ${key || 'empty key'}`);
  same((await studio('env/reveal', { key: 42 })).status, 404, 'env/reveal wants a string');
  same((await admin('/_lyn/studio/api/env/reveal')).status, 405, 'env/reveal is POST only');
  same((await post(s, '/_lyn/studio/api/env/reveal', { key: 'LONG_API_KEY' }, { 'Content-Type': 'application/json' })).status, 403, 'env/reveal needs its header');
  for (const [what, h] of CROSS) {
    const r = await post(s, '/_lyn/studio/api/env/reveal', { key: 'LONG_API_KEY' }, { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json', ...h });
    check(r.status === 403 && !r.text.includes('0123456789'), `env/reveal with ${what}`, `${r.status} ${r.text}`);
  }
  for (const file of ['.env', 'app/boot.cpp', '../secret.lyncpp', '/etc/passwd', 'lyn.json']) same((await studio('ui/export', { file })).status, file.includes('..') ? 400 : 404, `no export of ${file}`);
  for (const q of ['DELETE FROM notes', 'SELECT 1; DELETE FROM notes', 'WITH a AS (SELECT 1) DELETE FROM notes', 'SELECT * FROM lyn_sessions', 'SELECT * FROM LYN_SESSIONS', "ATTACH 'x' AS y", 'PRAGMA journal_mode=DELETE'])
    same((await studio('db/query', { sql: q })).status, 403, `not run: ${q}`);
  check((await sql('SELECT COUNT(*) FROM notes')).out.trim() === '7', 'the notes are still there');
  const before = await as(s, 1);
  const then = await studio('impersonation/start', { id: 3 }, before);
  same([then.json?.currentUser?.name, (await rpc(s, 'forAdmin', [], then.cookie)).status], ['Mia', 403], 'Studio shows the app as another account sees it');
  const back = await studio('impersonation/stop', {}, then.cookie);
  same([back.json?.currentUser?.name, (await rpc(s, 'forAdmin', [], back.cookie)).status], ['Ann', 200], 'and goes back');
  same((await studio('impersonation/start', { id: 99 }, before)).status, 404, 'there is no account 99');
  await rpc(s, 'enter', ['ann', 'hunter2']);
  await rpc(s, 'nobody-knows-this', ['hunter3']);
  await ask(s, '/?token=hunter4&q=seen', { headers: { Authorization: 'Bearer hunter5', Cookie: 'a=hunter6' } });
  await post(s, '/api/save', { password: 'hunter7', deep: { api_key: 'hunter8' } }, { 'Content-Type': 'application/json' });
  const kept = (await admin('/_lyn/studio/api/profiler')).text;
  check(kept.includes('seen') && kept.includes('"ann"') && !/hunter\d/.test(kept), 'the list of requests keeps no password, token or cookie', kept.match(/.{60}hunter\d.{20}/)?.[0]);
  check(!kept.includes(ann.split('=')[1]), 'nor a session');
} finally { await s.stop(); }

// ---- on a live site ----
const PROD = { LYN_ENV: 'production', LYN_JOBS: 'off' };
const refused = await run(['serve', dir, '--port', String(PORT)], { env: { ...PROD, APP_KEY: '' } });
check(refused.code !== 0 && /APP_KEY/.test(refused.out), 'production does not start without a key', refused.out);
const weak = await run(['serve', dir, '--port', String(PORT)], { env: { ...PROD, APP_KEY: 'dev-secret' } });
check(weak.code !== 0 && /APP_KEY/.test(weak.out), 'nor with a short one', weak.out);
const KEY = { ...PROD, APP_KEY: 'k'.repeat(48) };
s = await serve(dir, PORT, { env: { ...KEY, LYN_ADMIN_TOKEN: TOKEN } });
try {
  for (const [url, want] of [['/_lyn/admin/api/schema', 401], ['/_lyn/admin/api/docs', 401], ['/_lyn/admin/api/rbac', 401], ['/_lyn/studio', 404], ['/_lyn/studio/api/db/rows?table=users', 404], ['/_lyn/studio/api/graph', 404], ['/_lyn/hmr', 403]]) same((await ask(s, url, { headers: JSON_ADMIN })).status, want, `${url} in production`);
  for (const id of [undefined, '1']) { const r = await post(s, '/_lyn/admin/api/dev-login', { id }, JSON_ADMIN); same([r.status, r.cookie], [403, ''], 'dev-login in production'); }
  same((await ask(s, '/_lyn/admin/api/schema', { headers: { ...JSON_ADMIN, 'X-Lyn-Admin-Token': TOKEN } })).status, 200, 'the token opens the console');
  for (const t of ['', TOKEN.slice(0, -1), TOKEN + 'x', TOKEN.toUpperCase()]) same((await ask(s, '/_lyn/admin/api/schema', { headers: { ...JSON_ADMIN, 'X-Lyn-Admin-Token': t } })).status, 401, 'another token does not');
  for (const [id, want] of [[1, 200], [3, 403], [4, 403], [5, 403], [6, 403]]) same((await ask(s, '/_lyn/admin/api/schema', { headers: { ...JSON_ADMIN, Cookie: await as(s, id) } })).status, want, `in production the console is for administrators: account ${id}`);

  // the console's own sign-in page
  const enter = (email, password) => post(s, '/_lyn/admin/api/login', { email, password }, JSON_ADMIN);
  const open = async cookie => (await ask(s, '/_lyn/admin/api/schema', { headers: { ...JSON_ADMIN, Cookie: cookie } })).status;
  const guestPage = await ask(s, '/_lyn/admin'), memberPage = await ask(s, '/_lyn/admin', { headers: { Cookie: await as(s, 3) } });
  check(guestPage.status === 200 && /type="password"/.test(guestPage.text) && !/api\/invoke/.test(guestPage.text), 'a guest gets the sign-in page at the address of the console', guestPage.text.slice(0, 300));
  check(memberPage.status === 403 && /Access Denied/.test(memberPage.text), 'a member is told why not', memberPage.text.slice(0, 300));
  const loginPage = await ask(s, '/_lyn/admin/login');
  check(loginPage.status === 200 && !/Ann|ann@/.test(loginPage.text), 'the sign-in page names no account');
  const a = await enter('ann@x.y', 'right-password');
  same([a.status, await open(a.cookie)], [200, 200], 'an administrator signs in there');
  check(!/password|scrypt|pbkdf|TOKEN-/.test(a.text), 'the answer holds no password', a.text);
  same([(await enter('max@x.y', 'right-password')).status, (await enter('ann@x.y', 'wrong')).status, (await enter('nobody@x.y', 'wrong')).status], [403, 401, 401], 'a manager or a wrong password does not');
  const sqlp = q => run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', q], { bin: 'sqlite3' });
  await sqlp("UPDATE users SET role='member' WHERE id=1");
  same(await open(a.cookie), 403, 'who is no administrator any more is out at once');
  await sqlp("UPDATE users SET role='admin' WHERE id=1");
  const tries = [];
  for (let i = 0; i < 10; i++) tries.push((await enter('ann@x.y', 'guess' + i)).status);
  check(tries.at(-1) === 429, 'guessing passwords is slowed down', tries);

  const r = await rpc(s, 'signInAs', [3]);
  check(/Secure/i.test(r.headers['set-cookie']?.join()), 'the cookie is Secure in production');
  const home = await ask(s, '/');
  check(!/hmr/.test(home.text) && home.headers['strict-transport-security'] && home.headers['x-content-type-options'] === 'nosniff' && home.headers['x-frame-options'] === 'DENY', 'no development code on a page, and the security headers', home.headers);
} finally { await s.stop(); }
let envAdmin;
s = await serve(dir, PORT, { env: { ...KEY, LYN_ADMIN_TOKEN: 'short', LYN_ADMIN_PASSWORD: 'the-operator-password' } });
try {
  same((await ask(s, '/_lyn/admin/api/schema', { headers: { ...JSON_ADMIN, 'X-Lyn-Admin-Token': 'short' } })).status, 401, 'a short token never opens it');
  same((await post(s, '/_lyn/admin/api/login', { email: 'admin', password: 'not-it' }, JSON_ADMIN)).status, 401, 'LYN_ADMIN_PASSWORD: a wrong one');
  envAdmin = await post(s, '/_lyn/admin/api/login', { email: 'admin', password: 'the-operator-password' }, JSON_ADMIN);
  same([envAdmin.status, (await ask(s, '/_lyn/admin/api/schema', { headers: { ...JSON_ADMIN, Cookie: envAdmin.cookie } })).status, (await rpc(s, 'forAdmin', [], envAdmin.cookie)).status], [200, 200, 401], 'the right one opens the console, and no account of the app');
} finally { await s.stop(); }
s = await serve(dir, PORT, { env: { ...KEY, LYN_ADMIN_PASSWORD: 'a-new-operator-password' } });
try { same((await ask(s, '/_lyn/admin/api/schema', { headers: { ...JSON_ADMIN, Cookie: envAdmin.cookie } })).status, 401, 'another LYN_ADMIN_PASSWORD ends the sessions made with the old one'); } finally { await s.stop(); }

// ---- behind a proxy: a visitor is counted by the address that the proxy added, however long the list in front of it is ----
s = await serve(dir, PORT, { env: { LYN_JOBS: 'off', TRUSTED_PROXIES: '127.0.0.1' } });
try {
  const from = list => ask(s, '/busy', { headers: { 'X-Forwarded-For': list } }), got = [];
  for (let i = 1; i <= 4; i++) got.push((await from(`${`198.51.100.${i}, `.repeat(100)}203.0.113.5`)).status);
  same([got, (await from('203.0.113.6')).status], [[200, 200, 200, 429], 200], '@RateLimit behind a proxy');
} finally { await s.stop(); }

// ---- files that may not be served ----
fs.mkdirSync(path.join(dir, 'public'), { recursive: true });
fs.writeFileSync(path.join(dir, '.env'), 'SECRET_IN_ENV=1\n');
fs.writeFileSync(path.join(dir, 'public/.hidden'), 'HIDDEN');
fs.writeFileSync(path.join(dir, 'public/ok.txt'), 'OK');
fs.symlinkSync(path.join(dir, '.env'), path.join(dir, 'public/link.txt'));
s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
try {
  same((await ask(s, '/ok.txt')).text, 'OK', 'a public file');
  for (const u of ['/.env', '/../.env', '/%2e%2e/.env', '/..%2f.env', '/.hidden', '/link.txt', '/%2ehidden', '/ok.txt%00.html', '/lyn.json', '/database/app.sqlite', '/app/boot.cpp', '/ui/actions.lyncpp', '/_lyn/../.env', '/_lyn/assets/../../lyn.json', '/%252e%252e/.env'])
    { const r = await ask(s, u); check(r.status >= 400 && !/SECRET_IN_ENV|HIDDEN|SQLite/.test(r.text), `not served: ${u}`, `${r.status} ${r.text.slice(0, 60)}`); }
} finally { await s.stop(); }

// ---- migrations ----
const mig = app('migrations', {
  'ui/pages/index.lyncpp': page('Index', ''),
  'database/migrations/001_a.sql': "CREATE TABLE a (x TEXT);\nINSERT INTO a VALUES ('one; two');\n-- down\nDROP TABLE a;\n",
  'database/migrations/002_b.sql': 'CREATE TABLE b (x TEXT);\n-- down\nDROP TABLE b;\n',
});
const tables = async () => (await run(['-batch', path.join(mig, 'database/app.sqlite'), "SELECT group_concat(name) FROM (SELECT name FROM sqlite_master WHERE type='table' AND name IN ('a','b','c') ORDER BY name)"], { bin: 'sqlite3' })).out.trim();
same([(await run(['migrate', mig])).code, await tables()], [0, 'a,b'], 'migrate runs what has not run');
check(/Nothing to do/.test((await run(['migrate', mig])).out), 'and not twice');
fs.writeFileSync(path.join(mig, 'database/migrations/003_c.sql'), 'CREATE TABLE c (x TEXT);\nCREATE TABLE a (x TEXT);\n');
const broken = await run(['migrate', mig]);
check(broken.code === 1 && /003_c\.sql.*already exists/.test(broken.out), 'a mistake is named', broken.out);
same(await tables(), 'a,b', 'and leaves nothing half done');
fs.rmSync(path.join(mig, 'database/migrations/003_c.sql'));
same([(await run(['migrate', mig, '--back'])).code, await tables()], [0, ''], 'migrate --back undoes the last batch');

// ---- what isn't understood is refused, not ignored ----
for (const [what, above, message] of [['a permission nobody has', '// @Permission("nobody.has.this")\n', /nobody\.has\.this/], ['an unknown guard', '// @Middleware("admin")\n', /Middleware/]]) {
  const r = await run(['check', app('security-refused', { 'ui/pages/index.lyncpp': page('Index', above) })]);
  check(r.code !== 0 && message.test(r.out), what, r.out);
}
done('Security');
