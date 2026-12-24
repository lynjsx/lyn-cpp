// What an error tells, and whom: its message, paths and source code are for the developer at this computer. Everybody else
// hears only that something went wrong, and the terminal has it all.   node tests/test_error_details.mjs
import fs from 'node:fs';
import path from 'node:path';
import { app, ask, check, done, rpc, same, serve, sleep, PORT } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n', KEY = 'tok-12345678/x';
const AWAY = { 'behind a proxy': { 'X-Forwarded-For': '192.0.2.7' }, 'at another name': { Host: 'shop.example' } };
const PLAIN = 'Something went wrong';

/* ---------------- an app that doesn't compile any more ---------------- */
const INDEX = `${H}lyn::Node Index() { return <p>fine</p>; }\n`;
let dir = app('error-compile', { '.env': `API_TOKEN=${KEY}\n`, 'ui/pages/Index.lyncpp': INDEX });
let s = await serve(dir, PORT);
try {
  same((await ask(s, '/')).status, 200, 'an app that compiles');
  fs.writeFileSync(path.join(dir, 'ui/pages/Index.lyncpp'), `${H}\nlyn::Node Index() { return <p>{no_such_thing_("${KEY}")}</p>; }\n`);
  let r;
  for (let i = 0; i < 600; i++) { r = await ask(s, '/').catch(() => ({})); if (r.status === 500) break; await sleep(100); }
  const NAMES = ['no_such_thing_', 'Index.lyncpp'], told = t => NAMES.filter(n => t.includes(n));
  same([r.status, told(r.text), /Index\.lyncpp:3:/.test(r.text), r.text.includes(KEY)], [500, NAMES, true, false], 'the developer sees file, line and message, without the secrets of .env', r.text);
  const api = await ask(s, '/api/things'), call = await rpc(s, 'x');
  same([api.status, api.json?.ok, told(api.json?.error || ''), told(call.json?.error || '')], [500, false, NAMES, NAMES], 'code that asks gets the same as JSON');
  for (const [who, headers] of Object.entries(AWAY)) {
    const p = await ask(s, '/', { headers }), j = await ask(s, '/api/things', { headers }), c = await rpc(s, 'x', [], '', headers);
    same([p.status, told(p.text), p.text.includes(PLAIN), p.text.includes(dir), p.text.includes('<script')], [500, [], true, false, false], `${who}: a page that says nothing about it`);
    same([j.status, j.json, c.status, c.json], [500, { ok: false, error: 'Server error' }, 500, { ok: false, error: 'Server error' }], `${who}: nor does the JSON`);
  }
  check(NAMES.every(n => s.log.includes(n)), 'the terminal has it');
  fs.writeFileSync(path.join(dir, 'ui/pages/Index.lyncpp'), INDEX);
  for (let i = 0; i < 600; i++) { r = await ask(s, '/').catch(() => ({})); if (r.status === 200) break; await sleep(100); }
  same(r.status, 200, 'and when it compiles again, it is there');
} finally { await s.stop(); }

/* ---------------- an exception while the app runs ---------------- */
const lineOf = (text, words) => text.split('\n').findIndex(l => l.includes(words)) + 1;
const CARD = `${H}
lyn::Node Card(std::string title, lyn::Node children) {
  if (title == "torn") {
    throw std::runtime_error("the card is torn");
  }
  return <section>
    <h2>{title}</h2>
    {children}
  </section>;
}
`;
const LATE = `${H}
lyn::Node Late() {
  std::vector<int> few = {1};
  return <main>
    <Card title="fine">
      <p>
        one
      </p>
    </Card>
    <p>{few.at(7)}</p>
  </main>;
}
`;
const PAGES = {
  'ui/components/Card.lyncpp': CARD,
  'ui/pages/Late.lyncpp': LATE,
  'ui/pages/Torn.lyncpp': `${H}lyn::Node Torn() {\n  return <main>\n    <Card title="fine"></Card>\n    <Card title="torn"></Card>\n  </main>;\n}\n`,
  'ui/pages/Address.lyncpp': `${H}lyn::Node Address() {\n  throw std::runtime_error("no answer from postgres://app:hunter2secret@db/shop with ${KEY}");\n  return <p></p>;\n}\n`,
  'ui/pages/Odd.lyncpp': `${H}lyn::Node Odd() {\n  throw 7;\n  return <p></p>;\n}\n`,
  'ui/pages/Said.lyncpp': `${H}lyn::Node Said() {\n  throw lyn::RpcError("Somebody else has it", 409);\n  return <p></p>;\n}\n`,
  'ui/pages/Caught.lyncpp': `${H}lyn::Node Caught() {\n  try { throw std::runtime_error("first"); } catch (const std::exception &) {}\n  try { throw std::runtime_error("the one before"); } catch (const std::exception &) {}\n  throw std::logic_error("second");\n  return <p></p>;\n}\n`,
  'ui/pages/Form.lyncpp': `${H}
// @Public
void save(std::string what) {
  lyn::Db::query("SELECT 1");
  if (what == "said") throw lyn::RpcError("Somebody else has it", 409);
  throw std::runtime_error("the disk is full");
}
// @Endpoint("GET", "/api/sql")
lyn::Json failing() {
  try { lyn::Db::query("SELECT 1 FROM nowhere WHERE password = 'hunter2secret'"); } catch (const std::exception &) {}
  try { lyn::Db::query("SELECT 'postgres://app:hunter2secret@db/shop', '${KEY}', 'other-text' FROM nowhere"); } catch (const std::exception &) {}
  return 1;
}
// @Scheduled("* * * * *")
void nightly() { throw std::runtime_error("no answer from redis://app:hunter2secret@cache.example password=hunter2secret, ${KEY}"); }
// @Endpoint("GET", "/api/export")
lyn::Json exportAll() {
  throw std::runtime_error("nothing to export");
}
lyn::Node Form() { return <button onClick={[=] { save("x"); }}>Save</button>; }
`,
};
const at = (file, words) => [file, lineOf(PAGES[file], words)];
const THROWN = {
  late: ['std::out_of_range', 'vector', ...at('ui/pages/Late.lyncpp', 'few.at')],
  torn: ['std::runtime_error', 'the card is torn', ...at('ui/components/Card.lyncpp', 'throw')],
  odd: ['int', 'no std::exception', ...at('ui/pages/Odd.lyncpp', 'throw')],
  caught: ['std::logic_error', 'second', ...at('ui/pages/Caught.lyncpp', 'second')],
};
const [file, line] = at('ui/pages/Form.lyncpp', 'the disk is full');
dir = app('error-thrown', { '.env': `API_TOKEN=${KEY}\n`, ...PAGES });
s = await serve(dir, PORT);
try {
  for (const [url, [type, message, file, line]] of Object.entries(THROWN)) {
    const p = await ask(s, `/${url}`), marked = p.text.match(/^&gt; +(\d+) \| (.*)$|^> +(\d+) \| (.*)$/m);
    same([p.status, p.text.includes(`${file}:${line}\n`), p.text.includes(type), p.text.includes(message), Number(marked?.[1] || marked?.[3])], [500, true, true, true, line], `/${url}: file, line, type, message and the source`, p.text);
    check(s.log.includes(`${file}:${line}: `), `/${url}: the terminal has file and line`, s.log);
    for (const [who, headers] of Object.entries(AWAY)) {
      const r = await ask(s, `/${url}`, { headers });
      same([r.status, r.text.includes(PLAIN), [type, message, file, dir, '<script', 'throw'].filter(w => r.text.includes(w))], [500, true, []], `/${url}, ${who}: nothing of it`);
    }
  }
  const places = [];
  for (let i = 0; i < 4; i++) places.push((await ask(s, '/caught')).text.includes(`${THROWN.caught[2]}:${THROWN.caught[3]}\n`));
  same(places, [true, true, true, true], 'of several exceptions the last one, each time');
  const masked = await ask(s, '/address');
  same([/no answer from postgres:/.test(masked.text), masked.text.includes('hunter2secret'), masked.text.includes(KEY)], [true, false, false], 'passwords are hidden from the developer too, in the message and in the source', masked.text);
  check(/no answer from postgres:/.test(s.log) && !s.log.includes('hunter2secret') && !s.log.includes(KEY), 'and in the terminal', s.log);
  same((await ask(s, '/api/sql')).json, 1, 'statements that fail');
  for (let i = 0; i < 200 && !/@Scheduled nightly: /.test(s.log); i++) await sleep(25);
  const told = [...new Set(s.log.split('\n').filter(l => /SQL: |nightly/.test(l)))]; // (the task runs again when a minute begins meanwhile)
  same([told.length, told.filter(l => l.includes('hunter2secret') || l.includes(KEY)), told.some(l => l.includes('WHERE password = ••')), told.some(l => l.includes("SELECT '...', '...'")), told.some(l => l.includes('no answer from redis:'))], [3, [], true, true, true], 'nor has the terminal those of statements and tasks', s.log);
  const said = await ask(s, '/said'), saidAway = await ask(s, '/said', { headers: AWAY['behind a proxy'] });
  same([said.status, said.text.includes('Somebody else has it'), said.text], [409, true, saidAway.text], 'what the app says to its visitors is the same for all');

  const failed = { error: 'the disk is full', exception: 'std::runtime_error', file, line };
  const call = await rpc(s, 'save', ['x']), batch = await ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: JSON.stringify({ batch: [{ fn: 'save', args: ['said'] }, { fn: 'save', args: ['x'] }] }) });
  same([call.status, call.json], [500, { ok: false, ...failed }], 'a server function: the developer gets all of it');
  same(batch.json?.results, [{ ok: false, status: 409, error: 'Somebody else has it' }, { ok: false, status: 500, ...failed }], 'several in one request');
  const api = await ask(s, '/api/export');
  same([api.status, api.json], [500, { ok: false, error: 'nothing to export', exception: 'std::runtime_error', file, line: at(file, 'nothing to export')[1] }], 'an address of an API');
  for (const [who, headers] of Object.entries(AWAY)) {
    const c = await rpc(s, 'save', ['x'], '', headers), a = await ask(s, '/api/export', { headers });
    same([c.status, c.json, a.status, a.json], [500, { ok: false, error: 'Server error' }, 500, { ok: false, error: 'Server error' }], `${who}: only that it failed`);
  }
} finally { await s.stop(); }

/* ---------------- the app and its cache folder reached through links, as releases of a site are ---------------- */
const link = `${dir}-link`, kept = `${dir}-shared`, config = fs.readFileSync(path.join(dir, 'lyn.json'), 'utf8');
for (const f of [link, kept]) fs.rmSync(f, { recursive: true, force: true });
fs.mkdirSync(kept);
fs.symlinkSync(dir, link);
fs.symlinkSync(kept, path.join(dir, 'var'));
fs.writeFileSync(path.join(dir, 'lyn.json'), JSON.stringify({ ...JSON.parse(config), cache: 'var/cache' }));
s = await serve(link, PORT);
try {
  check(fs.readdirSync(path.join(kept, 'cache')).includes('bin'), 'the cache is behind the link');
  for (const url of ['torn', 'late']) {
    const [type, message, file, line] = THROWN[url], p = await ask(s, `/${url}`);
    same([p.status, p.text.includes(`${file}:${line}\n`), p.text.includes(type), p.text.includes(message)], [500, true, true, true], `/${url} through links: file, line, type and message`);
  }
  const c = await rpc(s, 'save', ['x']);
  same([c.json?.file, c.json?.line], [file, line], 'in JSON too');
  fs.writeFileSync(path.join(dir, 'ui/pages/Odd.lyncpp'), `${H}lyn::Node Odd() {\n  return <p>{nowhere}</p>;\n}\n`);
  let text = '';
  for (let i = 0; i < 400 && !/doesn't compile/.test(text); i++) { await sleep(50); text = (await ask(s, '/odd').catch(() => null))?.text ?? ''; }
  check(/ui\/pages\/Odd\.lyncpp:3: There is no nowhere here/.test(text), 'and a mistake of the compiler', text);
} finally { await s.stop(); }
fs.unlinkSync(link);
fs.unlinkSync(path.join(dir, 'var'));
fs.rmSync(kept, { recursive: true });
fs.writeFileSync(path.join(dir, 'lyn.json'), config);
fs.writeFileSync(path.join(dir, 'ui/pages/Odd.lyncpp'), PAGES['ui/pages/Odd.lyncpp']);

/* ---------------- a live site ---------------- */
fs.writeFileSync(path.join(dir, '.env'), 'APP_ENV=production\nAPP_KEY=0123456789abcdef0123456789abcdef0123456789abcdef\n');
s = await serve(dir, PORT);
try {
  const p = await ask(s, '/torn'), c = await rpc(s, 'save', ['x']);
  same([p.status, /torn|Card|developer/.test(p.text), p.text.includes('Server error')], [500, false, true], 'in production nobody sees it, at this computer neither', p.text);
  same([c.status, c.json], [500, { ok: false, error: 'Server error' }], 'in JSON neither');
  check(/the card is torn/.test(s.log) && /the disk is full/.test(s.log), 'the log has it');
} finally { await s.stop(); }
done('Error details');
