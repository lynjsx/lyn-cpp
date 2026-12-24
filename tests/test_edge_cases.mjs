// What Lyn Studio, the Admin Console and lyn.json do with what nobody expects: requests that come through a tunnel, bodies
// of the wrong kind, tables with odd names, an app without anything, GitHub answering junk.   node tests/test_edge_cases.mjs
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import { networkInterfaces } from 'node:os';
import path from 'node:path';
import vm from 'node:vm';
import { LYNC, PORT, ROOT, TMP, app, ask, check, done, hub, page, rpc, run, same, serve, shape, sleep } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n';
const INDEX = page('Index', '    return <main><h1>Home</h1></main>;');
const S = '/_lyn/studio/api/', A = '/_lyn/admin/api/';
const XS = { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' }, XA = { 'X-Lyn-Admin': '1', 'Content-Type': 'application/json' };
let s;
const get = (action, headers = {}) => ask(s, S + action, { headers });
const raw = (action, body, headers = {}) => ask(s, S + action, { method: 'POST', headers: { ...XS, ...headers }, body });
const post = (action, body = {}, headers) => raw(action, JSON.stringify(body), headers);
const admin = (action, body, headers = {}) => ask(s, A + action, { method: body === undefined ? 'GET' : 'POST', headers: { ...XA, ...headers }, body: body === undefined ? undefined : JSON.stringify(body) });
const cookie = c => ({ Cookie: c });
const settle = async (url, status = 200) => { for (let i = 0; i < 400; i++) { try { if ((await ask(s, url)).status === status) return true; } catch { /* starting again */ } await sleep(100); } return false; };
const sql = (dir, q) => run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', q], { bin: 'sqlite3' });

// ---------------------------------------------------------------------------------------------------------------------
// An app with accounts, and tables whose names SQL needs in quotes
// ---------------------------------------------------------------------------------------------------------------------
const files = {
  'app/boot.cpp': `${H}
void lyn_app_bootstrap(lyn::App&) {
    using namespace lyn;
    Db::exec("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT, role TEXT, password_hash TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS \\"order-items\\" (id INTEGER PRIMARY KEY, name TEXT, \\"unit price\\" REAL)");
    Db::exec("CREATE TABLE IF NOT EXISTS \\"we\\"\\"ird tab\\" (a TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS \\"\\xc3\\xbcn\\xc3\\xaf\\xf0\\x9f\\x8d\\xb5\\" (a TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS \\"order\\" (id INTEGER PRIMARY KEY, \\"group\\" TEXT, count INTEGER)");
    Db::exec("CREATE TABLE IF NOT EXISTS \\"</script><b>\\" (a TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS product (id INTEGER PRIMARY KEY, title TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS Categories (id INTEGER PRIMARY KEY, title TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS codes (id TEXT, label TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS countries (code TEXT PRIMARY KEY, name TEXT) WITHOUT ROWID");
    Db::exec("CREATE TABLE IF NOT EXISTS seats (hall TEXT, seat INTEGER, PRIMARY KEY (hall, seat)) WITHOUT ROWID");
    Db::exec("CREATE TABLE IF NOT EXISTS odd (big INTEGER, bytes BLOB, text TEXT, api_token TEXT, blank TEXT)");
    Db::exec("CREATE TABLE IF NOT EXISTS empty_one (a TEXT)");
    if (Db::scalarInt("SELECT COUNT(*) FROM users")) return;
    Db::exec("INSERT INTO users VALUES (1,'Ada','ada@example.com','admin',?), (2,'Mia','mia@example.com','member','')", {Auth::hash("the right one")});
    Db::exec("INSERT INTO users VALUES (3,'Zoe','zoe@example.com','member',?)", {Auth::hash("the right one")});
    Db::exec("INSERT INTO \\"order-items\\" VALUES (1,'Mug',2.5)");
    Db::exec("INSERT INTO \\"we\\"\\"ird tab\\" VALUES ('</script><script>alert(1)</script>')");
    Db::exec("INSERT INTO \\"order\\" VALUES (1,'one',5)");
    Db::exec("INSERT INTO codes VALUES ('x1','First'), ('x1','Second')");
    Db::exec("INSERT INTO countries VALUES ('NL','Netherlands'), ('PH','Philippines')");
    Db::exec("INSERT INTO odd VALUES (9007199254740993, x'ff00fe', CAST(x'c328' AS TEXT), 'sk-token', NULL)");
    Db::exec("INSERT INTO odd VALUES (-9007199254740991, x'00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff00ff', 'line one\\nline two \\xe2\\x98\\x95', NULL, NULL)");
    Queue::push("fail", Json::object({{"to", "Ben"}}));
    Queue::push("fail", Json::object({{"to", "Ann"}}));
}
`,
  'ui/pages/Index.lyncpp': INDEX,
  'ui/pages/Dev.lyncpp': page('Dev', '    return <b>{lyn::isDev() ? "here" : "away"}</b>;'),
  'ui/pages/Secrets.lyncpp': page('Secrets', `    return <form><input name="password" value="typed-9" /><input name="city" value="Lisbon" /><meta name="api_token" content="meta-9" /><p>{std::string("eyJ") + std::string(30, 'q')}, {std::string("$2y$10$") + std::string(30, 'w')}, eyJust so</p></form>;`),
  'ui/pages/Reset.lyncpp': `${H}// @Route("/reset/{token}")\nlyn::Node Reset(const std::string& token) { return <p>for {token}</p>; }\n// @Route("/pin/{otp}/of/{who}")\nlyn::Node Pin(const std::string& otp, const std::string& who) { return <p>{who} {otp.size()}</p>; }\n`,
  'ui/Jobs.lyncpp': `${H}// @Endpoint("GET", "/api/reset/{token}")\nlyn::Response reset(const lyn::Request& req) { const std::string token = req.param("token"); return token == "gone-gone-1" ? lyn::Response::redirect("/reset/" + token + "?from=api#access_token=" + token) : lyn::Response::json(lyn::Json::object({{"is", token}})); }\n// @Endpoint("GET", "/api/code")\nlyn::Json code() { return lyn::Json::object({{"token", 987654321}, {"note", "987654321 it is"}, {"secrets", lyn::Json::array({4444, "deep-9"})}, {"year", 2026}}); }\n// @Endpoint("GET", "/api/fill")\nlyn::Json fill() { using namespace lyn; Db::exec("BEGIN"); for (const char *q : {"INSERT INTO odd VALUES (1, ?, 'x', ?, NULL)", "INSERT OR REPLACE INTO main.\\"odd\\" SELECT 2, ?, 'x', ?, NULL"}) Db::exec(q, {"fill-bytes-1", "fill-token-2"}); Db::exec("INSERT INTO odd (text) VALUES (?)", {"fill-shown-3"}); Db::exec("INSERT INTO empty_one VALUES (?)", {"fill-shown-4"}); Db::exec("ROLLBACK"); return lyn::Json::object({{"ok", true}}); }\n// @Job("fail")\nvoid fail() { throw lyn::RpcError("No ink", 500); }\n// @Admin(title="Rows", type="form")\nstd::string rows(const std::string& name) { return name; }\n`,
  '.env': 'APP_KEY=' + 'k'.repeat(40) + '\r\nCRLF_VALUE=windows\r\nAPI_TOKEN="a \'quoted\' </script> \u2615 value"\r\nEMPTY=\r\n',
};
const github = hub('edge'), OFFLINE = { ...github.env, LYN_JOBS: 'off' }; // no test asks GitHub

const dir = app('edge', files, { auth: { table: 'users' } });
fs.writeFileSync(path.join(dir, 'lyn.json'), fs.readFileSync(path.join(dir, 'lyn.json'), 'utf8').replaceAll(',', ',\r\n'));
s = await serve(dir, PORT, { env: { ...OFFLINE, LYN_ADMIN_HOSTS: 'tunnel.test', LYN_STUDIO_HOSTS: 'tunnel.test', ONLY_IN_THE_SHELL: 'yes' } });
try {
  // Who is at this computer: as Lyn\Http\LocalVisitor of lyn-php says it, with the cases of its tests/LocalVisitorTest.php
  const X = '203.0.113.9', TUNNELS = {
    'its own name': { Host: 'tunnel.test', 'X-Forwarded-For': X, Origin: 'https://tunnel.test' }, 'Host rewritten': { Host: `localhost:${PORT}`, 'X-Forwarded-For': X },
    'a visitor who says 127.0.0.1': { 'X-Forwarded-For': `127.0.0.1, ${X}` }, IPv6: { 'X-Forwarded-For': '2001:db8::7' }, 'X-Real-IP': { 'X-Real-IP': X }, 'CF-Connecting-IP': { Host: '127.0.0.1:80', 'CF-Connecting-IP': X },
    'True-Client-IP': { 'True-Client-IP': X }, 'X-Client-IP': { 'X-Client-IP': X }, 'X-Cluster-Client-IP': { 'X-Cluster-Client-IP': X }, 'Fly-Client-IP': { 'Fly-Client-IP': X },
    'a tunnel in front of a local proxy': { 'X-Forwarded-For': `${X}:4000, 127.0.0.1` }, 'Forwarded after a quote the visitor left open': { Forwarded: `for="127.0.0.1:, for="${X}:4711";host="localhost:8080"` },
    'the same with a bracket': { Forwarded: 'for="[::1], for="[2001:db8::7]:4711"' }, 'the same without quotes of its own': { Forwarded: `for="127.0.0.1:, for=${X}` }, 'more than an address': { 'X-Forwarded-For': `127.0.0.1:80 ${X}` },
    Forwarded: { Forwarded: 'for=127.0.0.1, for="[2001:db8::7]:4711";proto=https' }, 'an address it hides': { 'X-Forwarded-For': 'unknown' }, 'only the name': { 'X-Forwarded-Host': 'tunnel.test' },
    'X_Forwarded_For': { X_Forwarded_For: X }, 'x.real.ip': { 'x.real.ip': X }, 'both spellings': { 'X-Forwarded-For': X, X_Forwarded_For: '127.0.0.1' }, 'the other one last': { X_Forwarded_For: '127.0.0.1', 'X-Forwarded-For': X }, 'a line that a proxy joined to it': { 'X-AX-Forwarded-For': X },
    'a private address': { 'X-Forwarded-For': '192.168.1.20' }, 'an address in between': { 'X-Forwarded-For': `127.0.0.1,, ${X} ,127.0.0.1` }, '0.0.0.0': { 'X-Real-IP': '0.0.0.0' }, 'a number': { 'X-Real-IP': '2130706433' }, 'half an address': { 'X-Real-IP': '127.1' }, 'a name that begins right': { 'X-Real-IP': '127.0.0.1.evil.test' },
    'an address and a letter': { 'X-Real-IP': '127.0.0.1:80a' }, 'no port behind the colon': { 'X-Real-IP': '127.0.0.1:' }, 'an open bracket': { 'X-Real-IP': '[::1' }, 'nothing in the brackets': { 'X-Real-IP': '[]:80' }, 'more behind the bracket': { 'X-Real-IP': '[::1]x' }, 'an interface': { 'X-Real-IP': '::1%lo0' }, '::': { 'X-Real-IP': '::' }, 'IPv4 in IPv6': { 'X-Real-IP': '::ffff:10.0.0.1' },
    'a name of this computer': { 'X-Forwarded-For': 'app.localhost' }, 'an address without an end': { 'X-Real-IP': '1'.repeat(3000) }, 'Forwarded in capitals, with blanks': { Forwarded: `proto=http ; FOR = ${X}` }, 'Forwarded, the second one': { Forwarded: `by=127.0.0.1;for=127.0.0.1;for=${X}` },
    'a second name': { 'X-Forwarded-Host': 'localhost, tunnel.test' }, 'a name without an end': { 'X-Forwarded-Host': 'a'.repeat(3000) + '.localhost' }, 'a name that isn\'t whole': { 'X-Forwarded-Host': '[::1' },
    'a proxy that doesn\'t say for whom': { Via: '1.1 proxy', 'X-Forwarded-Proto': 'https', 'X-Forwarded-Port': '443' }, 'Forwarded without a visitor': { Forwarded: 'by=127.0.0.1;host=localhost;proto=https' }, 'Forwarded with nothing for him': { Forwarded: 'for=;proto=http, for=""' }, 'a word that ends in for': { Forwarded: 'therefor=127.0.0.1' },
    'a quote left open, and nobody behind it': { Forwarded: 'for="127.0.0.1;proto=http' }, 'only a name of this computer': { Host: '127.0.0.1:80', 'X-Forwarded-Host': 'localhost:8080' }, 'an address of the network as the name': { Host: '192.168.1.9' } };
  const HERE = {
    localhost: { Host: `localhost:${PORT}`, Origin: `http://localhost:${PORT}`, 'Sec-Fetch-Site': 'same-origin' }, '127.0.0.1': { Host: '127.0.0.1:80' }, '[::1]': { Host: '[::1]:80' }, 'app.localhost': { Host: 'app.localhost' }, 'behind a local proxy that says so': { Host: 'localhost:8080', 'X-Forwarded-For': '127.0.0.1', 'X-Forwarded-Host': 'localhost:8080', 'X-Forwarded-Proto': 'http' },
    'another local proxy': { Forwarded: 'for="[::1]:4711";proto=http', 'X-Real-IP': '::1' }, 'an empty header': { 'X-Forwarded-For': '' }, 'a header of blanks': { 'X-Forwarded-For': ' \t ' }, 'every way to write it': { 'X-Forwarded-For': '127.0.0.1, 127.8.9.10:80, ::1, [::1], [0:0:0:0:0:0:0:1]:80, ::ffff:127.0.0.1, LOCALHOST, "127.0.0.1",, ' },
   
    'a local proxy that passes the name on': { Host: 'app.localhost', 'X-Forwarded-For': '127.0.0.1', 'X-Forwarded-Host': 'APP.localhost:443' } };
  const isDev = async headers => (await ask(s, '/dev', { headers })).text.match(/<b>(\w+)<\/b>/)?.[1];
  const everywhere = async h => { const p = await ask(s, '/_lyn/admin/login', { headers: h }); return [(await ask(s, '/_lyn/studio', { headers: h })).status, (await get('overview', { ...h, ...XS })).status, (await post('env/reveal', { key: 'API_TOKEN' }, h)).status, p.status, p.text.includes('ada@example.com'), (await admin('dev-login', { id: 1 }, h)).status, await isDev(h)]; };
  for (const [what, h] of Object.entries(TUNNELS)) same(await everywhere(h), [403, 403, 403, 403, false, 403, 'away'], `another computer: ${what}`);
  for (const [what, h] of Object.entries(HERE)) same(await everywhere(h), [200, 200, 200, 200, true, 200, 'here'], `this computer: ${what}`);
  /* A name the developer allowed, such as one in /etc/hosts: Studio and the console open, the one click is at localhost */
  const named = { Host: 'tunnel.test', 'X-Forwarded-For': '127.0.0.1', 'X-Forwarded-Host': 'tunnel.test:443' }, page_ = (await ask(s, '/_lyn/admin/login', { headers: named })).text;
  same(await everywhere(named), [200, 200, 200, 200, false, 403, 'away'], 'this computer, at an allowed name');
  same([page_.includes('"openAtLocalhost":true'), (await ask(s, '/_lyn/admin/login')).text.includes('"openAtLocalhost":'), (await ask(s, '/_lyn/admin/login', { headers: { Host: 'tunnel.test', 'X-Forwarded-For': X } })).text.includes('"openAtLocalhost":')], [true, false, false], 'and the sign-in page says where, only then');
  /* Why: the header that told, and no more of it than fits */
  same((await get('overview', { 'x-real-ip': X })).json.error, 'Lyn Studio is restricted to localhost: not through a proxy or tunnel for somebody elsewhere (x-real-ip): open it at localhost, on the port that lyncpp serve shows', 'Studio says why');
  check((await admin('schema', undefined, { 'X-Forwarded-For': `<b>, ${X}` })).json.error.endsWith('(X-Forwarded-For): open it at localhost, on the port that lyncpp serve shows'), 'the console too');
  check((await get('overview', { [`${'X-Very'.repeat(100)}-Real-IP`]: X })).json.error.length < 400, 'and it stays short');
  check(/^Lyn Studio is restricted to localhost: .*\(it sent Via\)/.test((await get('overview', { Via: '1.1 proxy' })).json.error), 'and what a proxy has to send');
  check((await get('overview', { Host: 'evil.test' })).json.error.includes('LYN_STUDIO_HOSTS'), 'and how to allow a name');

  /* The one click without a password: only asked for by a name of this computer */
  const accounts = async headers => { const t = (await ask(s, '/_lyn/admin/login', { headers })).text; return t.includes('ada@example.com'); };
  for (const Host of ['localhost', 'app.localhost:80', '127.0.0.1', '127.8.8.8', '[::1]:80']) same([await accounts({ Host }), (await admin('dev-login', { id: 1 }, { Host })).status], [true, 200], `one click at ${Host}`);
  for (const Host of ['tunnel.test', '192.168.1.9', '[fe80::1]', '[::ffff:10.0.0.1]']) same([await accounts({ Host }), (await admin('dev-login', { id: 1 }, { Host })).status], [false, 403], `no one click at ${Host}, an allowed name or not`);
  const tunnel = { Host: 'tunnel.test', Origin: 'https://tunnel.test', 'X-Forwarded-For': '9.9.9.9', 'X-Forwarded-Proto': 'https' };
  same([(await admin('dev-login', { id: 1 }, tunnel)).status, (await admin('login', { email: 'ada@example.com', password: 'the right one' }, tunnel)).status, (await ask(s, '/_lyn/admin/login', { headers: tunnel })).status], [403, 403, 403], 'an attacker behind a tunnel whose name is allowed');
  same((await admin('dev-login', { id: 1 }, { Host: 'evil.test', Origin: 'http://evil.test' })).status, 403, 'nor by DNS rebinding');
  const bare = lines => new Promise(r => { let text = ''; const c = net.connect(PORT, '127.0.0.1', () => c.end(Buffer.from(lines.join('\r\n') + '\r\n\r\n{"id":1}', 'latin1'))); c.on('data', d => text += d); c.on('close', () => r(Number(text.split(' ')[1]))); c.on('error', () => r(0)); });
  const LOGIN = ['POST /_lyn/admin/api/dev-login HTTP/1.0', 'X-Lyn-Admin: 1', 'Content-Type: application/json', 'Content-Length: 8'];
  same([await bare(LOGIN), await bare([...LOGIN, 'Host:']), await bare([...LOGIN, 'Host: \t ']), await bare([...LOGIN, 'Host: localhost'])], [403, 403, 403, 200], 'who names no host may be anybody');
  same([await bare([...LOGIN, `X-Real-IP: ${X}`]), await bare([...LOGIN, `Host: ${'a'.repeat(245)}.localhost.evil.test`]), await bare([...LOGIN, `Host: ${'a'.repeat(9000)}`])], [403, 403, 403], 'one that says for whom is, and a name too long is no name');
  const OVERVIEW = ['GET /_lyn/studio/api/overview HTTP/1.1', 'Host: localhost', 'X-Lyn-Studio: 1', 'Connection: close'];
  same([await bare(OVERVIEW), await bare([...OVERVIEW, ...Array.from({ length: 90 }, (_, i) => `A${i}: 1`), 'X-Forwarded-For: 9.9.9.9'])], [200, 403], 'one header of a proxy behind many others is enough');
  for (const [what, more] of [['300 headers', [...Array.from({ length: 300 }, (_, i) => `A${i}: 1`), 'X-Forwarded-For: 9.9.9.9']], ['a blank after the name', ['X-Real-IP : 9.9.9.9']], ['a NUL in the name', ['X-Real\0-IP: 9.9.9.9']], ['a folded line', ['A: 1', ' X-Real-IP: 9.9.9.9']], ['a bare line feed', ['A: 1\nX-Real-IP: 9.9.9.9']], ['two hosts', ['Host: evil.test']]]) {
    const code = await bare([...OVERVIEW, ...more]);
    check(code >= 400, `a header can't be hidden by ${what}`, code);
  }

  /* Names and origins that are no text, and headers that are there twice */
  const API = OVERVIEW.filter(l => !l.startsWith('Host')), JUNK = ['\xff\xfe', 'localhost\0', 'localhost\xc3', '\xed\xa0\x80', 'local\0host', 'localhost\x7f', '\0', '\xe2\x98', '\xe2\x80\xaelocalhost', '<script>', 'a b', 'a'.repeat(9000)];
  for (const j of JUNK) {
    const named = await bare([...API, `Host: ${j}`]), origin = await bare([...OVERVIEW, `Origin: http://${j}`]), site = await bare([...OVERVIEW, `Sec-Fetch-Site: same-origin${j}`]), login = await bare([...LOGIN, `Host: ${j}`]), one = await bare([...OVERVIEW, `X-Forwarded-For: ${j}`]), two = await bare([...OVERVIEW, `X-Forwarded-Host: ${j}`]);
    check([named, origin, site, login, one, two].every(c => c === 400 || c === 403), `Host, Origin, Sec-Fetch-Site and what a proxy adds with ${JSON.stringify(j).slice(0, 40)} are refused`, [named, origin, site, login, one, two]);
  }
  for (const [what, more] of [['Host', ['Host: evil.test']], ['Host, the same', ['Host: localhost']], ['Origin', ['Origin: http://localhost', 'Origin: http://evil.test']], ['Origin, the other way', ['Origin: http://evil.test', 'Origin: http://localhost']],
    ['Sec-Fetch-Site', ['Sec-Fetch-Site: same-origin', 'Sec-Fetch-Site: cross-site']], ['Sec-Fetch-Site, the other way', ['Sec-Fetch-Site: cross-site', 'Sec-Fetch-Site: same-origin']], ['Sec-Fetch-Site, its last one empty', ['Sec-Fetch-Site: cross-site', 'Sec-Fetch-Site:']],
    ['X-Forwarded-For', ['X-Forwarded-For: 127.0.0.1', 'X-Forwarded-For: 9.9.9.9']], ['X-Forwarded-For, the other way', ['X-Forwarded-For: 9.9.9.9', 'x-forwarded-for: 127.0.0.1']], ['Forwarded', ['Forwarded: for=127.0.0.1', 'Forwarded: for=9.9.9.9']]]) {
    const code = await bare([...OVERVIEW, ...more]);
    same(code, /^(Host|Origin)/.test(what) ? 400 : 403, `twice: ${what}`);
  }

  /* ... and its session is good for nothing else than this computer */
  const quick = (await admin('dev-login', { id: 1 })).cookie;
  same([(await admin('schema', undefined, cookie(quick))).status, (await admin('schema', undefined, { ...cookie(quick), Host: 'tunnel.test' })).status], [200, 401], 'the session of one click ends when it comes by another name');
  same((await admin('schema', undefined, cookie(quick))).status, 401, 'for good');
  const [relayed, switched, back] = [(await admin('dev-login', { id: 1 })).cookie, (await admin('dev-login', { id: 1 })).cookie, (await admin('dev-login', { id: 1 })).cookie];
  await ask(s, '/', { headers: { ...cookie(relayed), Host: 'localhost', 'X-Forwarded-For': '9.9.9.9' } });
  same((await admin('schema', undefined, cookie(relayed))).status, 401, 'and when a tunnel that calls itself localhost brings it to a page of the app');
  const start = await post('impersonation/start', { id: 2 }, cookie(switched)), start2 = await post('impersonation/start', { id: 2 }, cookie(back)), stop = await post('impersonation/stop', {}, cookie(start2.cookie || back));
  const now = start.cookie || switched, home = stop.cookie || start2.cookie || back, who = async c => (await get('impersonation', cookie(c))).json.currentUser?.id ?? null;
  same([start.status, start2.status, stop.status, await who(now), await who(home), (await admin('schema', undefined, cookie(home))).status], [200, 200, 200, 2, 1, 200], 'acting as somebody else, and as oneself again');
  for (const c of [now, home]) await ask(s, '/', { headers: { ...cookie(c), Host: 'tunnel.test' } });
  same([await who(now), await who(home), (await admin('schema', undefined, cookie(home))).status], [null, null, 401], 'is still the session of one click');
  const signed = (await admin('login', { email: 'ada@example.com', password: 'the right one' })).cookie;
  same((await admin('schema', undefined, { ...cookie(signed), Host: 'tunnel.test' })).status, 200, 'one with a password goes on');
  for (const [what, c] of [['another signature', signed.replace(/.$/, x => (x === 'A' ? 'B' : 'A'))], ['nothing in it', signed.split('=')[0] + '='], ['junk', signed.split('=')[0] + '=%00%ff{}']]) same((await admin('schema', undefined, cookie(c))).status, 401, `a session with ${what}`);

  /* ---------------- bodies ---------------- */
  for (const [what, b] of [['a list', '[1]'], ['text', '"x"'], ['a number', '5'], ['null', 'null'], ['half of it', '{"key": '], ['no JSON', 'key=API_TOKEN'], ['NUL characters', '\0\0'], ['a second value', '{} {}'], ['100 levels', '['.repeat(100) + ']'.repeat(100)]])
    for (const a of ['env/reveal', 'queue/work', 'cache/flush', 'ui/crud']) same([(await raw(a, b)).status, (await raw(a, b)).json], [400, { error: 'Send a JSON object' }], `${a} with ${what}`);
  same([(await raw('env/reveal', 'key=API_TOKEN', { 'Content-Type': 'application/x-www-form-urlencoded' })).status, (await raw('env/reveal', '{"key":"API_TOKEN"}', { 'Content-Type': 'text/plain' })).status], [400, 200], 'JSON it is, whatever its type says');
  same([(await raw('queue/work', '')).status, (await raw('cache/flush', '  ')).status], [200, 200], 'without a body it is {}');
  same((await ask(s, A + 'invoke', { method: 'POST', headers: { ...XA, ...cookie(signed) }, body: '[]' })).json, { ok: false, error: 'Send a JSON object' }, 'the console too');
  for (const [a, b, field] of [['env/reveal', { key: ['API_TOKEN'] }, 'key'], ['db/query', { sql: 5.5, allowWrite: 'yes' }, 'allowWrite'], ['db/query', { sql: 'DELETE FROM empty_one', allowWrite: 'yes' }, 'allowWrite'], ['db/query', { sql: 'DELETE FROM empty_one', allowWrite: 2 }, 'allowWrite'],
    ['db/query', { sql: 'DELETE FROM empty_one', allowWrite: [1] }, 'allowWrite'], ['db/query', { sql: { a: 1 } }, 'sql'], ['db/query', { sql: 'SELECT 1\0; DELETE FROM users' }, 'sql'], ['queue/work', { maxJobs: 'all' }, 'maxJobs'], ['queue/work', { maxJobs: 0 }, 'maxJobs'], ['queue/work', { queue: 3.5, maxJobs: 1.5 }, 'maxJobs'],
    ['queue/retry', { id: 1.5 }, 'id'], ['queue/retry', { id: 'one' }, 'id'], ['queue/retry', { id: -1 }, 'id'], ['queue/forget', { id: '1x' }, 'id'], ['queue/forget', { all: 'yes' }, 'all'], ['queue/forget', { id: '99999999999999999999' }, 'id'], ['cache/forget', { key: 7.5 }, 'key'],
    ['impersonation/start', { id: { $gt: 0 } }, 'id'], ['impersonation/start', { id: true }, 'id'], ['ui/add', { name: 'Card', force: 'maybe' }, 'force'], ['ui/add', { name: [] }, 'name'], ['db/query', { sql: 7 }, 'sql'], ['db/query', { sql: 1.5, allowWrite: true }, 'sql'], ['ui/crud', { model: {} }, 'model'], ['ui/crud', { model: 'X', auth: 'on' }, 'auth'], ['ui/export', { file: 'ui/pages/Index.lyncpp', author: {} }, 'author'],
    ['ui/install', { bundle: { schema: 'lyn-ui/v1' } }, 'bundle'], ['ui/remote/install', { file: 'a.lyncpp', commit: 7.5 }, 'commit'], ['ui/remote/install', { file: 'a.lyncpp', commit: 'main' }, 'commit'], ['ui/remote/install', { file: 'a.lyncpp', repo: ['x/y'] }, 'repo']]) {
    const r = await post(a, b);
    check(r.status === 422 && r.json?.error?.includes(`"${field}"`), `${a}: ${JSON.stringify(b)} names ${field}`, `${r.status} ${r.text}`);
  }
  same((await sql(dir, 'SELECT count(*) FROM users')).out.trim(), '3', 'and nothing of it ran');
  for (const [url, body, field] of [['ui/add', { name: 'badge' }, 'force'], ['ui/crud', { model: 'Pet' }, 'force'], ['ui/crud', { model: 'Pet' }, 'auth'], ['ui/crud', { model: 'Pet' }, 'virtual'], ['ui/install', { bundle: '{}' }, 'force']]) for (const v of [1, '1', 'true', 0, []]) {
    const r = await post(url, { ...body, [field]: v });
    same([r.status, r.json?.error?.includes(field)], [422, true], `${url} with ${field}: ${JSON.stringify(v)}`);
  }
  for (const [allowWrite, status] of [[true, 200], [false, 403], [null, 403], [1, 422], ['1', 422], ['true', 422], ['yes', 422], [2, 422], [[1], 422], [[true], 422], [{}, 422], [0, 422], ['', 422]]) same((await post('db/query', { sql: 'DELETE FROM empty_one', allowWrite })).status, status, `allowWrite: ${JSON.stringify(allowWrite)}`);
  const huge = await raw('db/query', JSON.stringify({ sql: 'SELECT 1', filler: 'x'.repeat(40 * 1024 * 1024) })).catch(e => ({ status: 413, why: e.code }));
  same([huge.status, (await get('overview')).status], [413, 200], 'a body that is too large, and the server goes on');

  /* ---------------- .env ---------------- */
  same([(await post('env/reveal', { key: 'API_TOKEN' })).json, (await post('env/reveal', { key: 'CRLF_VALUE' })).json?.value], [{ key: 'API_TOKEN', value: 'a \'quoted\' </script> \u2615 value' }, 'windows'], 'a value with anything in it, from a file with CRLF');
  for (const key of ['ONLY_IN_THE_SHELL', 'PATH', 'HOME', '', '__proto__', 'nope', 'API_TOKEN=']) same((await post('env/reveal', { key })).status, 404, `env/reveal: ${key || 'nothing'} isn't in .env`);

  /* ---------------- tables of any name, values of any kind ---------------- */
  const tables = (await get('db/tables')).json.tables, by = Object.fromEntries(tables.map(t => [t.name, t]));
  for (const [t, rows, columns] of [['order-items', 1, ['id', 'name', 'unit price']], ['we"ird tab', 1, ['a']], ['\u00fcn\u00ef\u{1f375}', 0, ['a']], ['order', 1, ['id', 'group', 'count']], ['</script><b>', 0, ['a']]]) {
    same([by[t]?.rows, by[t]?.columns.map(c => c.name)], [rows, columns], `db/tables: ${t}`);
    const r = await get(`db/rows?table=${encodeURIComponent(t)}`);
    same([r.status, r.json.total, r.json.items.length, r.json.columns?.map(c => c.name)], [200, rows, rows, columns], `db/rows: ${t}`);
  }
  for (const t of ['order-items"; DROP TABLE users; --', 'order-item', 'sqlite_master', 'main.users', 'users ', '\0', '']) same((await get(`db/rows?table=${encodeURIComponent(t)}`)).status, 404, `db/rows: no table ${JSON.stringify(t)}`);
  const odd = (await get('db/rows?table=odd')).json;

  same(odd.items[0], { big: '9007199254740993', bytes: 'binary, 3 bytes: 0xff00fe', text: 'binary, 2 bytes: 0xc328', api_token: '[hidden]', blank: null }, 'a number JavaScript would round, bytes, text that is no UTF-8, a token, NULL');
  same([odd.items[1].big, odd.items[1].bytes, odd.items[1].text, odd.items[1].api_token], [-9007199254740991, 'binary, 34 bytes: 0x00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff...', 'line one\nline two \u2615', null], 'and what can be shown is');
  same((await post('db/query', { sql: 'SELECT * FROM odd' })).json.rows, odd.items, 'the SQL Runner shows the same');
  for (const [q, want] of [['page=0', 1], ['page=-3', 1], ['page=x', 1], ['page=9223372036854775807&perPage=100', 'large'], ['page=99999999999999999999', 1], ['page=1.5', 1], ['perPage=0', 1]]) {
    const r = await get(`db/rows?table=users&${q}`);
    check(r.status === 200 && (want === 'large' ? r.json.items.length === 0 && r.json.page > 1e6 : r.json.page === want && r.json.items.length === 3), `db/rows: ${q}`, r.text);
  }
  for (const [q, status] of [['SELECT 1; -- a comment', 200], ['SELECT 1 /* a */ ; /* b */ -- c', 200], ['/* a */ SELECT 1', 200], ['SELECT 1; /* a */ DELETE FROM users', 403], ['SELECT 1; -- a\nDELETE FROM users', 403], [';;', 403], ['\t\n DELETE FROM users', 403], ['WITH d AS (SELECT 1) INSERT INTO users (name) SELECT 1', 403],
    ["SELECT load_extension('x')", 500], ["SELECT writefile('x', 'y')", 500], ['PRAGMA query_only = OFF', 403], ['SELECT * FROM pragma_table_info(\'users\')', 200], ["ATTACH DATABASE '/tmp/x' AS y", 403], ['DETACH main', 403], ['REINDEX', 403], ['ANALYZE', 403], ['SAVEPOINT a', 403], ['EXPLAIN DELETE FROM users', 403], ['EXPLAIN QUERY PLAN SELECT * FROM users', 200]])
    same((await post('db/query', { sql: q })).status, status, `SQL Runner: ${q}`);
  same((await sql(dir, 'SELECT count(*) FROM users')).out.trim(), '3', 'nothing was written');
  same([(await post('db/query', { sql: 'SELECT * FROM nowhere' })).status, (await post('db/query', { sql: 'DELETE FROM empty_one', allowWrite: true })).status, (await rpc(s, 'nothing')).status !== 500], [500, 200, true], 'after a failed read the connection still writes');

  /* ---------------- jobs ---------------- */
  await post('db/query', { sql: 'UPDATE lyn_jobs SET max_attempts = 1, available_at = 0; UPDATE lyn_jobs SET id = 9007199254740993 WHERE id = 2', allowWrite: true });
  same((await post('queue/work')).json?.stats?.failed, 2, 'two jobs fail');
  const failed = (await get('queue')).json.failed;
  same(failed.map(f => [f.id, f.payload]).sort(), [['9007199254740993', '{"to":"Ann"}'], [1, '{"to":"Ben"}']].sort(), 'an id JavaScript would round is text, and what the job got is text');
  same([(await post('queue/retry', { id: 9007199254740992 })).status, (await post('queue/retry', { id: 77 })).json, (await post('queue/forget', { id: 77 })).status], [404, { error: 'There is no failed job 77: it was retried or removed already' }, 404], 'one that isn\'t there');
  same([(await post('queue/retry', { id: '9007199254740993' })).json?.jobId, (await post('queue/retry', { id: '9007199254740993' })).status], ['9007199254740993', 404], 'the exact one, once');
  const twice = await Promise.all([post('queue/forget', { id: 1 }), post('queue/forget', { id: 1 })]);
  same(twice.map(r => r.status).sort(), [200, 404], 'the same again at the same time');

  /* ---------------- impersonation, Access Control ---------------- */
  const before = (await post('impersonation/start', { id: 2 })).cookie;
  same([(await post('impersonation/start', { id: 99 }, cookie(before))).status, (await get('impersonation', cookie(before))).json.currentUser?.name], [404, 'Mia'], 'an unknown account changes nothing about who is signed in');
  const click = (await admin('dev-login', { id: 1 })).cookie, as = (await post('impersonation/start', { email: 'MIA@example.com' }, cookie(click))).cookie;
  same([(await get('impersonation', cookie(as))).json.currentUser?.name, (await get('impersonation', { ...cookie(as), Host: '192.168.1.9' })).json.currentUser], ['Mia', null], 'a session of one click stays one when it becomes another account');
  const inspect = async id => { const r = await admin(`rbac/inspect?userId=${encodeURIComponent(id)}`, undefined, cookie(signed)); return [r.status, r.json?.ok]; };
  same([await inspect(1), await inspect(999), await inspect('x\' OR 1=1 --')], [[200, true], [404, false], [404, false]], 'rbac/inspect: only an account that is there');
  for (const [a, b, field] of [['rbac/roles', { name: ['x'] }, 'name'], ['rbac/roles', { name: 'A', permissions: 'teas.view' }, 'permissions'], ['rbac/roles', { name: 'A', permissions: [{}] }, 'permissions'], ['rbac/roles', { id: 'x', name: 'A' }, 'id'], ['rbac/roles', { id: 1.5, name: 'A' }, 'id'], ['rbac/groups', { name: 'A', roleIds: '1' }, 'roleIds'],
    ['rbac/groups', { name: 'A', memberIds: {} }, 'memberIds'], ['rbac/permissions', { key: { a: 1 } }, 'key'], ['login', { email: ['ada@example.com'], password: 'x' }, 'email'], ['dev-login', { id: [1] }, 'id'], ['invoke', { id: ['x'] }, 'id'], ['invoke', { id: 'admin_rpc:rows', args: 'x' }, 'args']]) {
    const r = await admin(a, b, a === 'login' || a === 'dev-login' ? {} : cookie(signed));
    check(r.status === 422 && r.json?.ok === false && r.json.error.includes(`"${field}"`), `${a}: ${JSON.stringify(b)} names ${field}`, `${r.status} ${r.text}`);
  }
  await sql(dir, 'DELETE FROM users WHERE id = 1');
  same((await admin('schema', undefined, cookie(signed))).status, 401, 'a deleted account is out at once');
  await sql(dir, "INSERT INTO users VALUES (1, CAST(x'41c3' AS TEXT), 'ada@example.com', 'admin', '')");
  const login = (await ask(s, '/_lyn/admin/login')).text, data = login.match(/const LOGIN = (.*);/)?.[1];
  same(JSON.parse(data).devAccounts[0].name, 'A\ufffd', 'a name that is no UTF-8 doesn\'t empty the page\'s data');
  const NAME = 'Ann "The \\ Boss"\\\n</script><script>alert(1)</script>\u2028\'&amp;';
  await sql(dir, `UPDATE users SET name = CAST(x'${Buffer.from(NAME).toString('hex')}' AS TEXT) WHERE id = 1`);
  const odd2 = (await ask(s, '/_lyn/admin/login')).text, data2 = odd2.match(/const LOGIN = ([^\n]*);/)?.[1] ?? '';
  same([JSON.parse(data2).devAccounts[0].name, vm.runInNewContext(`(${data2})`).devAccounts[0].name, /[<>&']/.test(data2), odd2.includes('alert(1)</script>')], [NAME, NAME, false, false], 'and one with quotes, backslashes, a line break and a tag stays data');

  /* ---------------- the profiler keeps no secret ---------------- */
  await post('profiler/clear');
  const SECRET = 'hush-hush-7';
  await ask(s, `/?token=${SECRET}&q=tea`, { headers: { 'X-Api-Key': SECRET, 'X_Auth_Token': SECRET, 'Proxy-Authorization': `Basic ${SECRET}`, Referer: `http://localhost/login?password=${SECRET}`, Cookie: `a=${SECRET}` } });
  for (const [body, type] of [[`{"fn":"unknown.fn","args":["${SECRET}"]}`, 'application/json'], [`[{"fn":"a","args":["${SECRET}"]},{"fn":"b","args":[{"password":"${SECRET}"}]}]`, 'application/json'], [`{"fn":"a","args":["${SECRET}"`, 'application/json'], [`password=${SECRET}`, 'text/plain'], [`<password>${SECRET}</password>`, 'application/xml']])
    await ask(s, '/_lyn/rpc', { method: 'POST', body, headers: { 'Content-Type': type, 'X-Lyn-Rpc': '1' } });
  const seen = await get('profiler');
  same([seen.json.entries.length > 1, seen.text.includes(SECRET), seen.json.entries.some(e => e.uri.includes('q=tea'))], [true, false, true], 'in addresses, headers, arguments and bodies, whole or not');
  /* An address inside an address, however often it is encoded, also in headers and in what a form sends */
  await post('profiler/clear');
  const NEXT = ['/reset?token=nest-nest-1', '%2Freset%3Ftoken%3Dnest-nest-2', '%252Freset%253Fa%253D1%2526token%253Dnest-nest-3', '%2Freset%3Fa%3D1%26api_key%3Dnest-nest-4'];
  for (const n of NEXT) await ask(s, `/?next=${n}&b=2`, { headers: { 'X-Forwarded-Uri': `/?next=${n}`, 'X-Came-From': `/login?next=${n}`, Referer: `http://localhost/login?next=${n}` } });
  await ask(s, '/_lyn/rpc', { method: 'POST', body: `next=${encodeURIComponent('/reset?token=nest-nest-5')}&note=kept-note`, headers: { 'Content-Type': 'application/x-www-form-urlencoded', 'X-Lyn-Rpc': '1' } });
  await ask(s, '/?next=%2Fteas%3Fpage%3D2&q=100%25', { headers: { 'X-Came-From': '/login?next=%2Fteas%3Fpage%3D3' } });
  await ask(s, '/?other=1', { headers: { 'X-Came-From': 'https://ann:nest-nest-6@example.com/teas' } });
  const nested = await get('profiler');
  same([nested.json.entries.length, nested.text.match(/nest-nest-\d/g), ['page%3D2', 'page%3D3', '100%25', 'b=2', 'kept-note', 'example.com/teas'].filter(t => !nested.text.includes(t))], [7, null, []], 'an address inside an address keeps its secret to itself, and the rest is shown');
  /* Thousands of secrets in one request: nobody waits for them to be looked for */
  await post('profiler/clear');
  const secrets = Array.from({ length: 5000 }, (_, i) => `{"password":"many-many-${i}"}`), t2 = Date.now();
  await ask(s, '/_lyn/rpc', { method: 'POST', body: `{"fn":"a","args":[${secrets}],"text":"${'many words '.repeat(28000)}"}`, headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' } });
  const took = Date.now() - t2, lots = await get('profiler');
  same([took < 1500, lots.json.entries.length, /many-many-/.test(lots.text)], [true, 1, false], `5,000 secrets in ${took} ms`);
  /* In a path too, where the route calls it one: also as somebody else writes it, short, in Referer and in Location */
  await post('profiler/clear');
  const echo = [];
  for (const u of ['/reset/link-link-1', '/reset/li%6Ek%2Dlink-2?x=1', '/reset/link-link-3/', '/api/reset/link-link-4', '/api/reset/gone-gone-1', '/pin/77/of/Ann']) echo.push((await ask(s, u)).status);
  await ask(s, '/?back=link-link-5', { headers: { Referer: 'http://localhost/reset/link-link-5?x=2' } });
  await ask(s, '/nowhere/link-link-6', { headers: { Referer: '/reset/link%2dlink-7?x=1#token=link-link-8' } });
  const paths = await get('profiler'), uris = paths.json.entries.map(e => e.uri).sort();
  same([echo, uris.includes('/reset/[REDACTED]?x=1') && uris.includes('/api/reset/[REDACTED]') && uris.includes('/pin/[REDACTED]/of/Ann') && uris.includes('/nowhere/link-link-6'), paths.text.match(/li(nk|%6Ek)(-|%2d)link-[1-57-8]|gone-gone|\/pin\/77|"77"/gi)], [[200, 200, 200, 200, 302, 200], true, null], `secrets in paths: ${uris}`);
  await post('profiler/clear');
  same((await ask(s, '/api/fill')).json, { ok: true }, 'an INSERT without the names of its columns');
  const fill = (await get('profiler')).json.entries[0].queries.map(q => q.bindings);
  same(fill, [[], ['[REDACTED]', '[REDACTED]'], ['[REDACTED]', '[REDACTED]'], ['fill-shown-3'], ['fill-shown-4'], []], 'shows no value when its table has a secret column');
  await post('profiler/clear');
  const sent = [(await ask(s, '/secrets')).text, (await ask(s, '/api/code')).text].join(), kept = (await get('profiler')).text;
  for (const t of ['typed-9', 'meta-9', 'q'.repeat(30), 'w'.repeat(30), '987654321', '4444', 'deep-9']) same([sent.includes(t), kept.includes(t)], [true, false], `an answer with ${t}: the browser gets it, the profiler doesn't keep it`);
  for (const t of ['Lisbon', 'eyJust so', '2026']) check(kept.includes(t), `${t} is no secret`, kept.slice(0, 1500));
} finally { await s.stop(); }

// ---------------------------------------------------------------------------------------------------------------------
// With a password in development: another site's name still doesn't reach the console, and no one gets in with one click
// ---------------------------------------------------------------------------------------------------------------------
s = await serve(dir, PORT, { env: { ...OFFLINE, LYN_ADMIN_HOSTS: 'tunnel.test' } });
const oneClick = (await admin('dev-login', { id: 1 })).cookie;
const [later, live] = [(await admin('dev-login', { id: 1 })).cookie, (await admin('dev-login', { id: 1 })).cookie];
same([(await admin('schema', undefined, cookie(oneClick))).status, (await admin('schema', undefined, cookie(later))).status, (await admin('schema', undefined, cookie(live))).status], [200, 200, 200], 'signed in with one click');
/* Sessions of a version before the mark: the one click of that one also answered a tunnel's visitors */
const old = async () => { const c = (await admin('login', { email: 'zoe@example.com', password: 'the right one' })).cookie; return [c, (await get('impersonation', cookie(c))).json.currentUser?.id]; };
await sql(dir, "UPDATE users SET role = 'admin' WHERE id = 3");
const [here, there] = [await old(), await old()];
await sql(dir, "UPDATE lyn_sessions SET data = json_remove(data, '$._by') WHERE user_id = '3'");
same([here[1], there[1], (await admin('schema', undefined, cookie(here[0]))).status, (await get('impersonation', cookie(here[0]))).json.currentUser], [3, 3, 401, null], 'while developing, a session from before is over');
await s.stop();
s = await serve(dir, PORT, { env: { ...OFFLINE, LYN_ENV: 'production' } });
same([(await admin('schema', undefined, cookie(live))).status, (await admin('schema', undefined, cookie(there[0]))).status], [401, 200], 'the one of one click ends in production, one from before goes on there');
await sql(dir, "UPDATE users SET role = 'member' WHERE id = 3");
await s.stop();
s = await serve(dir, PORT, { env: { ...OFFLINE, LYN_ADMIN_HOSTS: 'tunnel.test', LYN_ADMIN_PASSWORD: 'the operator', LYN_ADMIN_EMAIL: 'boss@example.com', LYN_ADMIN_TOKEN: 't'.repeat(40) } });
try {
  same((await admin('schema', undefined, cookie(oneClick))).status, 401, 'that session ends when there is a password');
  same([(await ask(s, '/_lyn/admin/login', { headers: { Host: 'evil.test' } })).status, (await admin('login', { email: 'boss@example.com', password: 'the operator' }, { Host: 'evil.test', Origin: 'http://evil.test' })).status], [403, 403], 'another name is refused, with the right password too');
  same([(await admin('dev-login', { id: 1 })).status, (await admin('dev-login', { id: 1 }, { Host: 'tunnel.test', Origin: 'https://tunnel.test', 'X-Forwarded-For': '9.9.9.9' })).status, (await ask(s, '/_lyn/admin/login')).text.includes('ada@example.com')], [403, 403, false], 'no one click');
  const tunnel = { Host: 'tunnel.test', Origin: 'https://tunnel.test', 'X-Forwarded-For': '9.9.9.9' }, r = await admin('login', { email: 'boss@example.com', password: 'the operator' }, tunnel);
  same([r.status, (await admin('schema', undefined, { ...cookie(r.cookie), ...tunnel })).json?.mode?.startsWith('dev')], [200, false], 'at an allowed name the password works, and it isn\'t the developer\'s computer');
  same([(await admin('schema', undefined, { Host: 'tunnel.test', 'X-Lyn-Admin-Token': 't'.repeat(40) })).status, (await admin('schema', undefined, { Host: 'evil.test', 'X-Lyn-Admin-Token': 't'.repeat(40) })).status], [200, 403], 'a script with the token, at the names that are allowed');
  same((await ask(s, '/_lyn/studio', { headers: tunnel })).status, 403, 'Studio stays closed');
  for (const [what, h] of [['another origin', { Origin: 'http://evil.test' }], ['another port', { Origin: 'http://localhost:1' }], ['another site', { 'Sec-Fetch-Site': 'cross-site' }], ['a subdomain', { 'Sec-Fetch-Site': 'same-site' }]])
    same([(await admin('schema', undefined, { ...cookie(r.cookie), Host: 'tunnel.test', ...h })).status, (await admin('logout', {}, { ...cookie(r.cookie), Host: 'tunnel.test', ...h })).status], [403, 403], `the console with a password doesn't answer ${what}`);
  same((await admin('schema', undefined, { ...cookie(r.cookie), Host: 'tunnel.test' })).status, 200, 'and nobody was signed out');
} finally { await s.stop(); }

/* The hash as docs/admin.md says to make it, in .env as it is */
const HASH = (await sql(dir, 'SELECT password_hash FROM users WHERE id = 3')).out.trim();
fs.appendFileSync(path.join(dir, '.env'), `LYN_ADMIN_PASSWORD_HASH=${HASH}\nLYN_ADMIN_USER=root\n`);
s = await serve(dir, PORT, { env: OFFLINE });
same((await admin('schema', undefined, cookie(later))).status, 401, 'a session of one click ends with a hash in .env as well');
same([HASH.length > 40, (await admin('login', { username: 'root', password: 'the right one' })).status, (await admin('login', { username: 'root', password: HASH })).status], [true, 200, 401], 'LYN_ADMIN_PASSWORD_HASH in .env is what lyn::Auth::hash gives');
await s.stop();

// ---------------------------------------------------------------------------------------------------------------------
// The generator: the table that is there, its own name, and an app that still builds
// ---------------------------------------------------------------------------------------------------------------------
const gen = app('edge-crud', { ...files, 'lib/Taken.lyncpp': `${H}namespace app::pages {\n// @Endpoint("GET", "/api/taken")\nint box_delete() { return 1; }\n// @Public\nint boxes_delete() { return 1; }\n}\n`,
  'web/Index.lyncpp': INDEX,
  'lib/Lights.lyncpp': `${H}// @Route("/lamps")\nlyn::Node Lights() { return <p>lights</p>; }\n`, 'lib/Other.lyncpp': `${H}namespace app::pages {\nlyn::Node Chairs() { return <p>chairs</p>; }\n}\n` }, { auth: { table: 'users' }, sources: ['web', 'lib'], pages: 'web', migrations: 'changes', components: 'web/parts' });
s = await serve(gen, PORT, { env: OFFLINE });
try {
  const crud = async (model, more = {}) => { const r = await post('ui/crud', { model, ...more }); return r.status === 200 ? [r.json.table, r.json.path, r.json.component, r.json.migration ?? null] : [r.status, r.json?.error]; };
  same(await crud('Product'), ['product', 'web/Product.lyncpp', 'Product', null], 'the table of a model, named in the singular');
  same(await crud('Category'), ['Categories', 'web/Categories.lyncpp', 'Categories', null], 'or with its plural, in any case');
  same(await crud('order-items'), ['order-items', 'web/OrderItems.lyncpp', 'OrderItems', null], 'a name with a dash');
  same(await crud('ORDER'), ['order', 'web/Order.lyncpp', 'Order', null], 'a word of SQL');
  same(await crud('codes'), ['codes', 'web/Codes.lyncpp', 'Codes', null], 'an id that is text and there twice');
  same(await crud('countries', { virtual: true }), ['countries', 'web/Countries.lyncpp', 'Countries', null], 'a table without a rowid');
  same((await crud('seats'))[0], 422, 'a key of two columns: told, not guessed');
  same(await crud('we"ird tab'), ['we"ird tab', 'web/WeIrdTab.lyncpp', 'WeIrdTab', null], 'quotes and blanks');
  same(await crud('</script><b>'), ['</script><b>', 'web/ScriptB.lyncpp', 'ScriptB', null], 'what would be code in a page');
  same((await crud('\u00fcn\u00ef\u{1f375}')).slice(0, 2), ['\u00fcn\u00ef\u{1f375}', 'web/N.lyncpp'], 'letters of another alphabet');
  same(fs.existsSync(path.join(gen, 'changes')), false, 'no migration for a table that is there');
  same((await crud('Box', { fields: 'label' }))[0], 409, 'a function of that name is somewhere else already');
  const lamp = await crud('Lamp', { fields: 'label' }), chair = await crud('Chair', { fields: 'label' });
  check(lamp[0] === 409 && lamp[1].includes('lib/Lights.lyncpp already answers at /lamps'), 'a page of that address is there already', lamp);
  check(chair[0] === 409 && chair[1].includes('lib/Other.lyncpp already has a component Chairs'), 'and a component of that name', chair);
  const made = await crud('Entry', { fields: 'created_at:string, name:string, count:int' });
  check(made[0] === 'entries' && /^changes\/\d{4}_\d\d_\d\d_\d{6}_create_entries\.sql$/.test(made[3]), 'a new table: its plural, in the project\'s own folders', made);
  const again = await crud('Entry', { fields: 'name:string', force: true });
  check(again[0] === 409 && again[1].includes('_create_entries') && fs.readdirSync(path.join(gen, 'changes')).length === 1, 'no second migration while the first one waits', again);
  same([(await crud('Bad Name', { fields: 'a' }))[0], (await crud('X', { fields: 'Name, name' }))[0], (await crud('_lyn_migrations'))[0], (await crud('LYN_JOBS'))[0], (await crud('../x', { fields: 'a' }))[0]], [422, 422, 422, 422, 422], 'mistakes');
  const names = Array.from({ length: 40 }, (_, i) => `f${i}`);
  same([(await crud('Wide', { fields: names.join() }))[0], (await crud('Wide', { fields: 'x'.repeat(200) }))[0], (await crud('W'.repeat(200), { fields: 'a' }))[0]], [422, 422, 422], 'more fields than a form has, names that are too long');
  const wide = await crud('Wide', { fields: [...names.slice(0, 22), 'class:int', 'template', 'int:float', 'rows', 'event:bool', 'row_id', 'json', 'std', 'lyn', 'delete'].join() });
  check(wide[0] === 'wides', '32 fields, among them words of C++ and the names the page itself uses', wide);
  for (const f of fs.readdirSync(path.join(gen, 'web'))) check(/^[A-Za-z]+(\.lyncpp)?$/.test(f), `a plain file name: ${f}`);
  const built = await run(['check', gen]);
  same([built.code, (await run(['build', gen])).code === 0 || built.code === 0], [0, true], `the app has no mistakes: ${built.out.slice(-600)}`);
  check(await settle('/codes'), 'and it builds', s.log.slice(-2000));
  same((await post('migrations/run')).json?.applied?.length, 2, 'the migrations run');
  for (const url of ['/product', '/categories', '/order-items', '/order', '/codes', '/countries', '/we-ird-tab', '/script-b', '/n', '/entries', '/wides']) same((await ask(s, url)).status, 200, `${url} works`);
  same((await rpc(s, 'app.pages.order_create', ['</b>', '7'])).json?.result?.rows?.map(r => [r.group, r.count]), [['</b>', '7'], ['one', '5']], 'it adds to a table and column that are words of SQL');
  const codes = (await rpc(s, 'app.pages.codes_create', ['x2', 'Third'])).json.result.rows;
  same([codes.map(r => [r.row_id, r.f_id]), (await rpc(s, 'app.pages.codes_delete', ['2', 1])).json.result.rows.map(r => r.label)], [[['3', 'x2'], ['2', 'x1'], ['1', 'x1']], ['Third', 'First']], 'Delete takes one row, also when two have the same id');
  same((await rpc(s, 'app.pages.countries_delete', ['NL'])).json?.result?.rows?.map(r => r.code), ['PH'], 'a key that is text');
  same((await ask(s, '/_lyn/studio/api/ui/export', { method: 'POST', headers: XS, body: '{"file":"web/Order.lyncpp"}' })).status, 200, 'its file can be exported');
} finally { await s.stop(); }

// ---------------------------------------------------------------------------------------------------------------------
// Demos from a repository, and GitHub on a bad day
// ---------------------------------------------------------------------------------------------------------------------
const site = app('edge-hub', { 'ui/pages/Index.lyncpp': INDEX });
fs.appendFileSync(path.join(site, '.env'), '\nTOKEN="demo-hush"\n');
const SHA = 'c'.repeat(40);
const RAW = f => `https://raw.githubusercontent.com/a/b/${SHA}/${f}`, TIP = 'https://api.github.com/repos/a/b/commits/main';
const DEMO = body => `${H}${body}`;
const world = {
  [TIP]: [200, JSON.stringify({ sha: SHA })],
  [RAW('Tag.lyncpp')]: [200, `${H}lyn::Node Tag(const std::string& label) { auto n = lyn::state(0); return <button onClick={[&]{ n++; }}>{label}{n}</button>; }\n`],
  [RAW('Demo.lyncpp')]: [200, DEMO('lyn::Node Demo() { return <div><Tag label="x" /></div>; }\n')],
  [RAW('Files.lyncpp')]: [200, DEMO(`#include <cstdlib>\n#include <fstream>\nstatic std::string env_of(const char* name) { const char* v = std::getenv(name); return v ? v : "none"; }\nlyn::Node Demo() {\n    const std::string home = env_of("HOME"), tmp = env_of("TMPDIR"), key = env_of("AWS_SECRET");\n    std::ofstream f(home + "/left");\n    f << "x";\n    f.close();\n    const bool wrote = f.good();\n    return <p data-home={home} data-tmp={tmp} data-key={key} data-wrote={wrote ? "yes" : "no"}></p>;\n}\n`)],
  [RAW('Endless.lyncpp')]: [200, DEMO('lyn::Node Demo() {\n    volatile int go = 1;\n    while (go) { }\n    return <p></p>;\n}\n')],
  [RAW('Big.lyncpp')]: [200, DEMO("lyn::Node Demo() {\n    const std::string t(6000000, 'A');\n    return <p>{t}</p>;\n}\n")],
  // Over the memory limit at once, and then there until it is stopped: on a slow computer too, not the time limit
  [RAW('Hungry.lyncpp')]: [200, DEMO('#include <unistd.h>\nlyn::Node Demo() {\n    std::vector<std::string> kept;\n    for (int i = 0; i < 12; i++) kept.emplace_back(64000000, static_cast<char>(i + 1));\n    sleep(60);\n    return <p>{kept.size()}</p>;\n}\n')],
  [RAW('Fills.lyncpp')]: [200, DEMO('#include <cstdlib>\n#include <fstream>\nstatic bool fill() {\n    std::ofstream f(std::string(std::getenv("HOME")) + "/large");\n    const std::string mb(1000000, \'x\');\n    for (int i = 0; i < 100; i++) f << mb << std::flush;\n    return true;\n}\nstatic const bool filled = fill();\nlyn::Node Demo() { return <p>{filled ? "filled" : ""}</p>; }\n')],
  [RAW('Leaves.lyncpp')]: [200, DEMO('#include <unistd.h>\nstatic long leave() {\n    const pid_t pid = fork();\n    if (pid != 0) return pid;\n    setsid();\n    for (int i = 0; i < 90; i++) sleep(1);\n    _exit(0);\n}\nstatic const long left = leave();\nlyn::Node Demo() { return <p data-pid={left}>here</p>; }\n')],
  [RAW('Reaches.lyncpp')]: [200, DEMO(`#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
static std::string joined() {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return "no";
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(${PORT});
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool ok = connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == 0;
    close(fd);
    return ok ? "yes" : "no";
}
static std::string read_in(const std::string& path) {
    std::ifstream f(path);
    const std::string t{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    return t.empty() ? "no" : t;
}
static std::string written(const char* path) {
    const int fd = open(path, O_WRONLY | O_CREAT, 0600);
    if (fd < 0) return "no";
    const bool ok = write(fd, "x", 1) == 1;
    close(fd);
    return ok ? "yes" : "no";
}
static std::string started() {
    char name[] = "/bin/ls";
    char* argv[] = {name, nullptr};
    char* envp[] = {nullptr};
    pid_t pid = 0;
    if (posix_spawn(&pid, name, nullptr, nullptr, argv, envp) != 0) return "no";
    int st = 0;
    return waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0 ? "yes" : "no";
}
static const std::string early = joined();
lyn::Node Demo() {
    return <p data-early={early} data-net={joined()} data-env={read_in("${site}/.env")} data-parent={read_in("/proc/" + std::to_string(getppid()) + "/environ")} data-hosts={read_in("/etc/hosts")} data-out={written("${site}/left-by-demo")} data-over={written("${site}/ui/pages/Index.lyncpp")} data-program={started()}></p>;
}
`)],
  [RAW('Includes.lyncpp')]: [200, DEMO(`static const char* const taken =\n#include "${site}/.env"\n;\nlyn::Node Demo() { return <p>{taken}</p>; }\n`)],
  [RAW('Embeds.lyncpp')]: [200, DEMO(`__asm__(".globl _taken\\n_taken: .incbin \\"${site}/.env\\"\\n.byte 0\\n");\nextern "C" const char taken[] __asm__("_taken");\nlyn::Node Demo() { return <p>{std::string(taken)}</p>; }\n`)],
  [RAW('Throws.lyncpp')]: [200, DEMO('lyn::Node Demo() {\n    if (lyn::Env::get("X").empty()) throw std::runtime_error("no X");\n    return <p></p>;\n}\n')],
};
const tell = more => github.tell({ ...world, ...more });
tell({});
s = await serve(site, PORT, { env: { ...OFFLINE, AWS_SECRET: 'aws-hush' } });
try {
  const frame = { 'Sec-Fetch-Site': 'same-origin' }, demo = f => get(`ui/remote/demo?repo=a/b&file=Tag.lyncpp&demo=${f}.lyncpp`, frame);
  const SAFE = { 'content-security-policy': "sandbox allow-scripts; frame-ancestors 'self'; form-action 'none'; base-uri 'none'", 'x-frame-options': 'SAMEORIGIN', 'cache-control': 'no-store', 'referrer-policy': 'no-referrer', 'x-content-type-options': 'nosniff' };
  const headers = r => Object.fromEntries(Object.keys(SAFE).map(k => [k, r.headers[k]]));
  const good = await demo('Demo');
  same([good.status, headers(good)], [200, SAFE], 'a demo gets an origin of its own');
  const inline = [...good.text.matchAll(/<script(?![^>]*json)[^>]*>([^]*?)<\/script>/g)].map(m => m[1]);
  check(!/<script[^>]* src=/.test(good.text) && !good.text.includes('/_lyn/hmr') && inline.length >= 2, 'which gets no files from this server: its scripts are in the page', good.text.slice(-300));
  for (const t of inline) { let why = ''; try { new vm.Script(t); } catch (e) { why = String(e); } same(why, '', 'each of them whole'); }
  for (const [what, r] of [['a missing file', await demo('Nope')], ['no parameters', await get('ui/remote/demo', frame)], ['no repository', await get('ui/remote/demo?repo=../x&file=a.lyncpp&demo=b.lyncpp', frame)]]) same([r.status >= 400, headers(r), r.headers['content-type']], [true, SAFE, 'text/plain; charset=utf-8'], `${what}: the frame shows why`);
  const own = await demo('Files'), attr = k => own.text.match(new RegExp(`data-${k}="([^"]*)"`))?.[1];
  check(own.status === 200 && attr('home').startsWith(path.join(site, '.lyn-cache/studio-demos/')) && attr('tmp') === attr('home'), 'a home and a temporary folder of its own', own.text.slice(0, 400));
  same([attr('key'), attr('wrote'), fs.existsSync(attr('home'))], ['none', 'no', false], 'nothing of the shell, and nothing written');
  const t0 = Date.now(), slow = await demo('Endless');
  same([slow.status, slow.text.split('\n')[0]], [500, 'The demo took too long: it was stopped.'], 'one without an end is stopped');
  check(Date.now() - t0 < 38000, 'in time', `${Date.now() - t0} ms`);
  /* What it may use is a list: no connection (Studio answers whoever is at this computer), no program, no file of the app */
  const reaches = await demo('Reaches'), has = k => reaches.text.match(new RegExp(`data-${k}="([^"]*)"`))?.[1];
  same([reaches.status, ...['early', 'net', 'env', 'parent', 'hosts', 'out', 'over', 'program'].map(has)], [200, ...Array(8).fill('no')], 'a demo reaches no server, no file and no program', reaches.text.slice(0, 600));
  same([fs.existsSync(path.join(site, 'left-by-demo')), fs.readFileSync(path.join(site, 'ui/pages/Index.lyncpp'), 'utf8')], [false, INDEX], 'and changes nothing in the app');
  for (const f of ['Includes', 'Embeds']) {
    const r = await demo(f);
    same([r.status, r.text.split('\n')[0], r.text.includes('demo-hush')], [500, "The demo doesn't compile:", false], `${f}: the compiler reads no file of the app for it`, r.text.slice(0, 600));
  }
  const leaves = await demo('Leaves'), left = Number(leaves.text.match(/data-pid="(-?\d+)"/)?.[1]);
  same([leaves.status, left], [200, -1], 'nor does it leave a program behind', leaves.text.slice(-300));
  const big = await demo('Big');
  same([big.status, big.text.split('\n')[0]], [500, 'The demo printed more than 4 MB: it was stopped.'], 'one that prints without measure too');
  const hungry = await demo('Hungry');
  same([hungry.status, hungry.text.split('\n')[0]], [500, 'The demo used more than 512 MB of memory: it was stopped.'], 'and one that fills the memory');
  const fills = await demo('Fills');
  same([fills.status, fills.text.split('\n')[0], fs.readdirSync(path.join(site, '.lyn-cache/studio-demos')).filter(f => fs.existsSync(path.join(site, '.lyn-cache/studio-demos', f, 'tmp')))], [200, '<!DOCTYPE html>', []], 'and one that would fill the disk, already while it is loaded, writes nothing');
  const thrown = await demo('Throws');
  same([thrown.status, thrown.text.split('\n')[0], thrown.text.includes('std::runtime_error: no X'), (await get('overview')).status], [500, 'The demo threw an exception:', true, 200], 'an exception in a demo stays in the demo, and says which');
  const two = await Promise.all([demo('Demo'), demo('Demo')]);
  same(two.map(r => r.status), [200, 200], 'the same demo twice at once');
  const kept = path.join(site, '.lyn-cache/studio-demos'), large = fs.readdirSync(kept, { recursive: true }).filter(f => fs.statSync(path.join(kept, String(f))).size > 10e6);
  same(large, [], 'no large file of the compiler stays with a demo');
  check(!fs.readdirSync(path.join(site, 'ui'), { recursive: true }).some(f => String(f).includes('demo')) && (await get('overview')).json.pagesCount === 1, 'and none of it is a part of the app');

  /* The app answers others while a demo runs. One runs at a time; the others wait for half a minute, and then say so. (GitHub, below, meanwhile) */
  const quickly = async what => { const at = Date.now(), r = [(await ask(s, '/')).status, (await get('overview')).status]; same([r, Date.now() - at < 5000], [[200, 200], true], `the app answers while ${what} (${Date.now() - at} ms)`); };
  const queue = Array.from({ length: 5 }, () => ask(s, `${S}ui/remote/demo?repo=a/b&file=Tag.lyncpp&demo=Endless.lyncpp`, { headers: frame, timeout: 120000 }));
  await sleep(3000);
  await quickly('a demo runs and four wait');

  /* GitHub: out of reach, refusing, or answering something else */
  const remote = q => get(`ui/remote?repo=a/b&refresh=1${q}`, XS), sha2 = 'd'.repeat(40), TREE = `https://api.github.com/repos/a/b/git/trees/${sha2}?recursive=1`, REG = `https://raw.githubusercontent.com/a/b/${sha2}/registry.json`;
  for (const [what, more, status] of [['no network', { 'https://api.github.com/repos/a/b/commits/off': [0, ''] }, 502], ['the limit of requests', { 'https://api.github.com/repos/a/b/commits/off': [403, '{"message":"API rate limit exceeded"}'] }, 502], ['junk', { 'https://api.github.com/repos/a/b/commits/off': [200, '<html>'] }, 502],
    ['a commit that is none', { 'https://api.github.com/repos/a/b/commits/off': [200, '{"sha":"../../x"}'] }, 502], ['a repository that has moved', { 'https://api.github.com/repos/a/b/commits/off': [301, '{}'] }, 502]]) {
    tell(more);
    const r = await remote('&branch=off');
    same([r.status, typeof r.json?.error, (await get('overview')).status], [status, 'string', 200], `GitHub: ${what}`);
  }
  for (const [what, more, want] of [['a registry that is no JSON, and no tree', { [REG]: [200, 'junk'], [TREE]: [500, ''] }, null], ['a registry with values of the wrong kind', { [REG]: [200, JSON.stringify({ components: [5, null, 'x', { file: 7 }, { file: 'A.lyncpp', name: ['x'], tags: 'x', contributor: 'me', website: 'https://x.test' }, { name: 'B', file: '/B.lyncpp', tags: [1, null, { a: 1 }], contributor: { website: 'java\nscript:x' } }] })] }, ['A.lyncpp', 'B.lyncpp']],
    ['a tree with values of the wrong kind', { [REG]: [404, ''], [TREE]: [200, JSON.stringify({ tree: [1, null, { type: 'blob' }, { type: 'blob', path: 5 }, { type: 'blob', path: 'components//x/component/a.lyncpp' }, { type: 'blob', path: 'Ok.lyncpp' }] })] }, ['components//x/component/a.lyncpp', 'Ok.lyncpp']],
    ['no list at all', { [REG]: [200, '{"components":{"a":1}}'] }, []]]) {
    tell(more);
    const r = await remote(`&branch=${sha2}`);
    if (want === null) same([r.status, typeof r.json?.error], [502, 'string'], what);
    else { same([r.status, r.json?.items?.map(i => i.file)], [200, want], what); for (const i of r.json?.items ?? []) shape(i, { name: 'string', version: 'string', author: 'string', tags: 'object', website: 'any', kind: 'string' }, what); }
  }
  const turns = (await Promise.all(queue)).map(r => `${r.status} ${r.text.split('\n')[0]}`);
  check(turns.includes('503 Other demos are still being made: open this one again in a moment.') && turns.filter(t => t === '500 The demo took too long: it was stopped.').length >= 1, 'five demos without an end: some had their turn, the others are told', turns);
  tell({ 'https://api.github.com/repos/a/b/commits/slow': [200, JSON.stringify({ sha: sha2 }), 4000], [REG]: [200, '{"components":[]}'] });
  const late = remote('&branch=slow');
  await sleep(500);
  await quickly('GitHub takes its time');
  same((await late).status, 200, 'which gives an answer in the end');
  tell({});
  same((await post('ui/remote/install', { repo: 'a/b', file: 'Tag.lyncpp', commit: SHA })).status, 200, 'then it works again');
  const part = n => ({ [RAW(`${n}.lyncpp`)]: [200, `${H}lyn::Node ${n}() { return <i>${n}</i>; }\n`, 1000] });
  tell({ ...part('One'), ...part('Two'), ...part('Three') });
  const three = await Promise.all(['One', 'Two', 'Three'].map(n => post('ui/remote/install', { repo: 'a/b', file: `${n}.lyncpp`, commit: SHA })));
  same([three.map(r => r.status), Object.keys(JSON.parse(fs.readFileSync(path.join(site, 'lyn-ui.lock.json'))).components).sort()], [[200, 200, 200], ['One', 'Tag', 'Three', 'Two'].map(n => `ui/components/${n}.lyncpp`)], 'three installed at once, and each of them in the lock file');
  /* A component that needs another one would stop the whole app: it isn't installed before that one is */
  const source = `${H}lyn::Node Uses() { return <div><Tag label="x" /><Missing /></div>; }\n`, uses = more => post('ui/install', { bundle: JSON.stringify({ schema: 'lyn-ui/v1', name: 'Uses', source, ...more }) });
  const without = await uses({ requires: ['app.components.Missing', 'app.components.Tag', 7, ''] });
  check(without.status === 422 && without.json.error.includes('Uses needs app.components.Missing, which this project doesn\'t have: install that first') && !without.json.error.includes('Tag,'), 'a component that needs another one says which', without.text);
  const silent = await uses({});
  check(silent.status === 422 && /Missing/.test(silent.json.error), 'also when its file doesn\'t say it', silent.text);
  same([fs.existsSync(path.join(site, 'ui/components/Uses.lyncpp')), (await ask(s, '/')).status], [false, 200], 'nothing is written and the app goes on');
  same([(await post('ui/install', { bundle: JSON.stringify({ schema: 'lyn-ui/v1', name: 'Missing', source: `${H}lyn::Node Missing() { return <i>here</i>; }\n` }) })).status, (await uses({ requires: ['app.components.Missing'] })).status], [200, 200], 'after that one it fits');
  /* A file is saved while a demo runs: the demo makes room for the new app */
  tell({});
  await sleep(3000);
  await settle('/');
  const cut = demo('Endless');
  await sleep(2500);
  fs.writeFileSync(path.join(site, 'ui/pages/Index.lyncpp'), INDEX.replace('Home', 'Saved'));
  const ended = await cut, at = Date.now();
  same([ended.status, ended.text], [500, 'The server stopped or started again meanwhile: open the demo again.\n'], 'a demo that is cut off says so');
  for (let i = 0; i < 300 && !(await ask(s, '/').catch(() => ({ text: '' }))).text.includes('Saved'); i++) await sleep(100);
  check((await ask(s, '/')).text.includes('Saved'), 'and the new page is there', `${Date.now() - at} ms`);
} finally { await s.stop(); }

// ---------------------------------------------------------------------------------------------------------------------
// An app without anything, one with a broken lyn.json, folders that can't be written, a port in use
// ---------------------------------------------------------------------------------------------------------------------
const bare = path.join(TMP, 'edge bare \u00e9');
fs.rmSync(bare, { recursive: true, force: true });
fs.mkdirSync(path.join(bare, 'ui/pages'), { recursive: true });
fs.writeFileSync(path.join(bare, 'ui/pages/Index.lyncpp'), INDEX.replaceAll('\n', '\r\n'));
s = await serve(bare, PORT, { env: { ...OFFLINE, LYN_ADMIN_HOSTS: 'tunnel.test', LYN_STUDIO_HOSTS: 'tunnel.test' } });
try {
  same((await ask(s, '/')).status, 200, 'a folder with a blank and an accent, a page with CRLF, no lyn.json and no .env');
  const READS = ['overview', 'routes', 'graph', 'services', 'middlewares', 'impersonation', 'db/tables', 'migrations', 'queue', 'cache', 'profiler', 'ui/catalog', 'diagnostics'];
  for (const a of READS) same((await get(a)).status, 200, `${a} of an app without anything`);
  same((await get('overview')).json.env, [], 'no .env, no variables');
  same([(await get('impersonation')).json.accounts, (await get('queue')).json.jobs, (await get('migrations')).json.migrations], [[], [], []], 'empty lists');
  for (const [a, b] of [['impersonation/start', { id: 1 }], ['impersonation/stop', {}], ['queue/work', {}], ['queue/retry', { id: 1 }], ['queue/forget', { all: true }], ['migrations/run', {}], ['migrations/rollback', {}], ['env/reveal', { key: 'X' }]]) { const r = await post(a, b); check(r.status < 500, `${a} of an app without anything`, `${r.status} ${r.text}`); }
  same((await admin('schema')).status, 200, 'the console too, which asks nobody who it is');
  for (const [what, h, status] of [['a name of /etc/hosts that is allowed', { Host: 'tunnel.test' }, 200], ['an address of the network', { Host: '192.168.1.9' }, 403], ['a name that isn\'t allowed', { Host: 'evil.test' }, 403], ['a tunnel whose name is allowed', { Host: 'tunnel.test', 'X-Forwarded-For': '9.9.9.9' }, 403],
    ['a tunnel that says localhost', { Host: 'localhost', 'X-Forwarded-For': '9.9.9.9' }, 403], ['one that names no visitor', { Host: 'localhost', 'X-Forwarded-Host': 'tunnel.test' }, 403]])
    same([(await admin('schema', undefined, h)).status, (await ask(s, '/_lyn/admin', { headers: h })).status], [status, status], `the console without accounts, for ${what}`);
  same((await ask(s, '/_lyn/admin/login', { headers: { Host: 'tunnel.test' } })).text.includes('"openAtLocalhost"'), false, 'nobody to sign in, no hint where');
  if (process.getuid?.() !== 0) {
    fs.mkdirSync(path.join(bare, 'ui/components'), { recursive: true });
    for (const f of ['ui/pages', 'ui/components']) fs.chmodSync(path.join(bare, f), 0o555);
    const added = await post('ui/add', { name: 'Card' }), made = await post('ui/crud', { model: 'Thing', fields: 'a' });
    for (const f of ['ui/pages', 'ui/components']) fs.chmodSync(path.join(bare, f), 0o755);
    same([added.status, made.status, typeof added.json?.error, fs.readdirSync(path.join(bare, 'ui/pages'))], [500, 500, 'string', ['Index.lyncpp']], 'folders that can\'t be written: an error that says so, and nothing half done');
  }
  const taken = await run(['serve', bare, '--port', String(PORT)], { timeout: 20000 });
  check(taken.code !== 0 && taken.out.includes(String(PORT)), 'a port in use is named', taken.out);
  // At all addresses: macOS lets a server at 127.0.0.1 in beside it, Linux doesn't
  const everywhere = net.createServer(() => {});
  await new Promise(r => everywhere.listen(PORT + 7, '0.0.0.0', r));
  const beside = await run(['serve', bare, '--port', String(PORT + 7)], { timeout: 3000 });
  check(process.platform === 'darwin' ? beside.out.includes(`Another program answers on port ${PORT + 7}`) : beside.code !== 0 && beside.out.includes(String(PORT + 7)), 'also one that is in use at all addresses', beside.out);
  await new Promise(r => everywhere.close(r));
  const alone = await run(['serve', bare, '--port', String(PORT + 7)], { timeout: 3000 });
  check(alone.out.includes('Listening on') && !alone.out.includes('Another program'), 'and nothing is said about one that is free', alone.out);
} finally { await s.stop(); }

/* The same through the network: --host 0.0.0.0 opens the app, not its tools */
const lan = Object.values(networkInterfaces()).flat().find(i => i.family === 'IPv4' && !i.internal)?.address;
if (lan) {
  const p = spawn(LYNC, ['serve', bare, '--port', String(PORT), '--host', '0.0.0.0'], { stdio: ['ignore', 'pipe', 'pipe'], env: { ...process.env, ...OFFLINE } });
  let said = '';
  for (const o of [p.stdout, p.stderr]) o.on('data', d => said += d);
  try {
    for (let i = 0; i < 400 && !said.includes('Listening on'); i++) await sleep(50);
    const from = (url, headers = {}) => new Promise(ok => http.get({ host: lan, port: PORT, path: url, headers, agent: false }, r => { r.resume(); ok(r.statusCode); }).on('error', e => ok(e.code)));
    same([await from('/'), await from('/_lyn/studio'), await from('/_lyn/admin'), await from(S + 'overview', { Host: 'localhost', 'X-Forwarded-For': '127.0.0.1' }), await from('/_lyn/admin/login', { Host: 'localhost' })], [200, 403, 403, 403, 403], 'from another address of the network only the app answers');
  } finally { p.kill('SIGTERM'); await new Promise(r => p.on('close', r)); }
  /* A trusted proxy says for whom it asks. Who asks is still the proxy, not this computer. */
  const q = spawn(LYNC, ['serve', bare, '--port', String(PORT), '--host', '0.0.0.0'], { stdio: ['ignore', 'pipe', 'pipe'], env: { ...process.env, ...OFFLINE, TRUSTED_PROXIES: `127.0.0.1,${lan},${lan.replace(/\d+$/, '0')}/24` } });
  said = '';
  for (const o of [q.stdout, q.stderr]) o.on('data', d => said += d);
  try {
    for (let i = 0; i < 400 && !said.includes('Listening on'); i++) await sleep(50);
    const from = (host, url, headers = {}) => new Promise(ok => http.get({ host, port: PORT, path: url, headers: { Host: 'localhost', ...headers }, agent: false }, r => { r.resume(); ok(r.statusCode); }).on('error', e => ok(e.code)));
    for (const X of ['127.0.0.1', '::1', '127.0.0.1, 127.0.0.1', '9.9.9.9, 127.0.0.1', '9.9.9.9']) for (const host of [lan, '127.0.0.1']) {
      const t = host === lan || X.includes('9.9.9.9') ? 403 : 200;
      same([await from(host, '/', { 'X-Forwarded-For': X }), await from(host, '/_lyn/studio', { 'X-Forwarded-For': X }), await from(host, S + 'overview', { 'X-Forwarded-For': X, 'X-Lyn-Studio': '1' }), await from(host, '/_lyn/admin/login', { 'X-Forwarded-For': X }), await from(host, '/_lyn/admin/api/schema', { 'X-Forwarded-For': X, 'X-Lyn-Admin': '1' })], [200, t, t, t, t], `a trusted proxy at ${host === lan ? 'another address' : host} that says ${X}`);
    }
    same([await from(lan, '/_lyn/studio'), await from('127.0.0.1', '/_lyn/studio')], [403, 200], 'and one that says nothing');
  } finally { q.kill('SIGTERM'); await new Promise(r => q.on('close', r)); }
} else console.log('  this computer is in no network: LEFT OUT');

for (const [what, text] of [['half of it', '{"name": '], ['a list', '[]'], ['text', '"x"'], ['nothing', ''], ['a comma too many', '{"name":"x",}'], ['a BOM', '\uFEFF{"name":"x"}']]) {
  const d = app('edge-broken', { 'ui/pages/Index.lyncpp': INDEX });
  fs.writeFileSync(path.join(d, 'lyn.json'), text);
  const r = await run(['check', d]);
  check(what === 'a BOM' ? r.code === 0 : r.code === 1 && /lyn\.json/.test(r.out), `lyn.json with ${what}: told, no crash`, `${r.code} ${r.out}`);
}
const WRONG = { name: 5, pages: 7, components: [], public: {}, cache: null, navigation: [], migrations: false, port: 'x', auth: 'users', admin: { title: 1 }, cc: 'x' };
const KINDS = ['name', 'pages', 'components', 'public', 'navigation', 'migrations', 'port', 'auth', 'admin.title', 'cc'];
const kinds = app('edge-kinds', { 'ui/pages/Index.lyncpp': INDEX }, { ...WRONG, somethingElse: { a: 1 }, db: 'old.sqlite' });
s = await serve(kinds, PORT);
try {
  const told = s.log.split('\n').filter(l => l.startsWith('[lyn] lyn.json: '));
  for (const k of KINDS) same(told.filter(l => l.includes(`"${k}" has to be `)).length, 1, `lyn.json: a wrong ${k} is named once`);
  check(!s.log.includes('"cache"') && !s.log.includes('somethingElse') && s.log.includes('"db" is ignored'), 'null is as if it weren\'t there, an unknown key says nothing, and of an old and a new name the new one counts', s.log);
  same([(await ask(s, '/')).status, fs.existsSync(path.join(kinds, 'database/app.sqlite')), fs.existsSync(path.join(kinds, 'old.sqlite'))], [200, true, false], 'the other keys count');
} finally { await s.stop(); }
const wrong = await run(['check', kinds]);
same([wrong.code, KINDS.filter(k => wrong.out.split(`"${k}" has to be `).length !== 2), wrong.out.includes('[lyn] lyn.json: "name"')], [1, [], false], `lyncpp check takes them for errors, each once: ${wrong.out}`);
/* An app without its bootstrap would run without its sign-in and access rules */
for (const [k, v] of [['bootstrap', 1], ['bootstrap', ['app/boot.cpp']], ['sources', 5], ['sources', ['ui', 7]]]) {
  const d = app('edge-stops', { 'ui/pages/Index.lyncpp': INDEX }, { [k]: v }), [checked, served] = [await run(['check', d]), await run(['serve', d, '--port', String(PORT)], { timeout: 4000 })];
  same([checked.code, checked.out.split(`"${k}" has to be `).length, served.code !== 0, served.out.includes(`"${k}" has to be `), served.out.includes('Listening on')], [1, 2, true, true, false], `without a "${k}" that can be read (${JSON.stringify(v)}) nothing is served`);
}

/* lyncpp new */
const into = path.join(TMP, 'edge-new'), fresh = async setup => { fs.rmSync(into, { recursive: true, force: true }); setup?.(); return run(['new', into]); };
same((await fresh(() => fs.mkdirSync(into))).code, 0, 'new: into an empty folder');
const listed = () => fs.readdirSync(into).sort().join();
const beside = await fresh(() => { fs.mkdirSync(into); fs.writeFileSync(path.join(into, 'README.md'), 'mine'); });
same([beside.code, fs.readFileSync(path.join(into, 'README.md'), 'utf8')], [0, 'mine'], 'new: into a repository that has a README, which stays');
const ignores = text => fresh(() => { fs.mkdirSync(into); fs.writeFileSync(path.join(into, '.gitignore'), text); }).then(r => [r.code, fs.readFileSync(path.join(into, '.gitignore'), 'utf8')]);
const kept = await ignores('*.o'), whole = await ignores('.env\r\n.lyn-cache\n');
same([kept[0], kept[1].startsWith('*.o\n.env\n'), whole], [0, true, [0, '.env\r\n.lyn-cache\n']], "new: a repository's .gitignore gets what it lacks");
const again = await run(['new', into]), key = fs.readFileSync(path.join(into, '.env'), 'utf8');
check(again.code !== 0 && again.out.includes('has files in it already') && fs.readFileSync(path.join(into, '.env'), 'utf8') === key, 'new: not twice', again.out);
const full = await fresh(() => { fs.mkdirSync(path.join(into, 'app'), { recursive: true }); fs.writeFileSync(path.join(into, 'app/boot.cpp'), 'mine'); });
check(full.code !== 0 && listed() === 'app' && fs.readFileSync(path.join(into, 'app/boot.cpp'), 'utf8') === 'mine', 'new: when one of its files is there, nothing is written', full.out);
const file = await fresh(() => fs.writeFileSync(into, 'mine'));
check(file.code !== 0 && fs.readFileSync(into, 'utf8') === 'mine', 'new: not over a file', file.out);
fs.rmSync(into, { force: true });
const spaced = path.join(TMP, 'edge new "\u00e9" $x');
fs.rmSync(spaced, { recursive: true, force: true });
const odd = await run(['new', spaced]);
check(odd.code === 0 && (await run(['check', spaced])).code === 0, 'new: a name with blanks, quotes and a $', odd.out);

/* ---------------- the samples the pages show are C++ that compiles ---------------- */
s = await serve(app('edge-text', { 'ui/pages/Index.lyncpp': INDEX }), PORT);
const studioText = (await get('overview')).json.text, adminText = (await admin('schema')).json?.text;
await s.stop();
const plain = t => t.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&amp;/g, '&');
const snippet = adminText.groupSnippet.replaceAll('{name}', 'Users').replaceAll('{nameJson}', '"Users"').replaceAll('{iconJson}', '"users"').replaceAll('{order}', '10').replaceAll('{descriptionJson}', '"Who is there"').replaceAll('{nextOrder}', '20').replaceAll('{slugIdent}', 'users');
const [boot, more] = snippet.split('// Another function on this tab, in any .lyncpp file:\n');
const CALLS = [...Object.values(studioText).join('\n').matchAll(/<code>((?:lyn::|job\.)[\w:]+\([^<]*\))<\/code>/g)].map(m => plain(m[1]));
const samples = await run(['check', app('edge-samples', {
  'ui/pages/Index.lyncpp': INDEX,
  'app/boot.cpp': `${H}void sample_calls(const lyn::Job& job, const lyn::Json& payload, const std::string& value);\nvoid lyn_app_bootstrap(lyn::App&) {\n${boot}}\nvoid sample_calls(const lyn::Job& job, const lyn::Json& payload, const std::string& value) {\n    (void)job; (void)payload; (void)value;\n${CALLS.map(c => `    (void)${c};\n`).join('')}}\n`,
  'ui/Admin.lyncpp': `${adminText.emptyCode.replace('{ ... }', '{ lyn::Db::exec("SELECT ?", {row.str("name")}); }')}\n${more}\n`,
  'ui/Bundle.lyncpp': JSON.parse(studioText.bundlePlaceholder.replace(' ... ', '\\nlyn::Node MyCard() { return <p>x</p>; }\\n')).source,
})]);
same(samples.code, 0, `the samples of Studio's and the console's texts compile: ${samples.out}`);
check(CALLS.length >= 3, 'and there were calls to look at', CALLS);
const words = JSON.stringify([studioText, adminText]) + fs.readFileSync(path.join(ROOT, 'runtime/port/admin-docs.json'), 'utf8');
check(!/php |composer|artisan|<\?php|mix |npm |src\/pages|bootstrap\.c|"migrations\/|data\/app|LynVal|\.lync\b|lyn_obj_/.test(words), 'texts speak of this port and its folders', words.match(/.{40}(php |composer|artisan|<\?php|src\/pages|bootstrap\.c|data\/app|LynVal|\.lync\b|lyn_obj_).{20}/)?.[0]);

done('Edge cases');
