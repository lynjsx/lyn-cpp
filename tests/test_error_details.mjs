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
done('Error details');
