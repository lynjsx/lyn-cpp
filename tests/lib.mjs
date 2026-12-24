// What the tests in this folder share: a server on a free port, requests, and a headless Chrome.
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import vm from 'node:vm';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
export const LYNC = process.env.LYNCPP || path.join(ROOT, 'bin/lyncpp');
export const sleep = ms => new Promise(r => setTimeout(r, ms));

/** What the tests write; another LYN_TEST_PORT has a folder of its own, so that two runs don't meet */
export const TMP = path.join(ROOT, 'build/tmp', process.env.LYN_TEST_PORT || '');
fs.mkdirSync(TMP, { recursive: true });

/** Writes an app into build/tmp/<name>: { 'ui/pages/index.lyncpp': '...' } */
export function app(name, files, config = {}) {
  const dir = path.join(TMP, name);
  fs.rmSync(dir, { recursive: true, force: true });
  for (const [file, text] of Object.entries({ 'lyn.json': JSON.stringify({ name, database: 'database/app.sqlite', ...config }), ...files })) {
    fs.mkdirSync(path.dirname(path.join(dir, file)), { recursive: true });
    fs.writeFileSync(path.join(dir, file), text);
  }
  return dir;
}

export function run(args, options = {}) {
  return new Promise(done => {
    const p = spawn(options.bin || LYNC, args, { cwd: options.cwd || ROOT, env: { ...process.env, ...options.env }, stdio: ['ignore', 'pipe', 'pipe'] });
    running.add(p);
    let out = '';
    const late = setTimeout(() => { out += '\n(stopped: it took too long)'; p.kill(); }, options.timeout || 180000);
    p.stdout.on('data', d => out += d);
    p.stderr.on('data', d => out += d);
    p.on('error', e => out += e.message);
    p.on('close', code => { clearTimeout(late); running.delete(p); done({ code, out }); });
  });
}

/** A page: the body of its component, and what stands above it in the file */
export const page = (name, body, above = '', notes = '') => `#include <lyn/lyn.hpp>\n${above}\n${notes}lyn::Node ${name}() {\n${body}\n}\n`;

export const PORT = Number(process.env.LYN_TEST_PORT || 8831);

// A test that stops half-way leaves no server and no Chrome on their ports for the next one
const running = new Set();
process.on('exit', () => running.forEach(p => p.kill()));
for (const sig of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(sig, () => process.exit(1));

export async function serve(dir, port, options = {}) {
  const p = spawn(options.bin || LYNC, ['serve', dir, '--port', String(port), ...(options.args || [])], { cwd: options.cwd || ROOT, env: { ...process.env, ...options.env } });
  running.add(p);
  const s = { port, base: `http://127.0.0.1:${port}`, log: '', process: p, ended: null };
  p.stdout.on('data', d => s.log += d);
  p.stderr.on('data', d => s.log += d);
  const closed = new Promise(r => p.on('close', code => { s.ended = code; running.delete(p); r(); }));
  s.stop = async () => { if (s.ended === null) p.kill('SIGTERM'); await closed; };
  // The first start compiles the app's C++, which takes a slow computer a while.
  const deadline = Date.now() + 180000;
  while (Date.now() < deadline) {
    if (s.ended !== null) throw new Error(`the server of ${dir} ended with ${s.ended}:\n${s.log}`);
    // "Listening" too: the answer could come from another server on that port
    if (s.log.includes('Listening on')) try { await ask(s, '/_lyn/health'); return s; } catch { /* not yet */ }
    await sleep(50);
  }
  await s.stop();
  throw new Error(`the server of ${dir} doesn't answer:\n${s.log}`);
}

/** GitHub as a test says it: a program named curl, in front of the real one, gives the answers of tell({ url: [status, text] });
 *  every other URL is a 404, and status 0 is no answer. env is for the server */
export function hub(name) {
  const bin = path.join(TMP, `${name}-bin`), answers = `${bin}.json`;
  const tell = world => fs.writeFileSync(answers, JSON.stringify(world));
  fs.mkdirSync(bin, { recursive: true });
  tell({});
  fs.writeFileSync(path.join(bin, 'curl'), `#!${process.execPath}
const url = process.argv[process.argv.length - 1], world = JSON.parse(require('fs').readFileSync(${JSON.stringify(answers)}));
const [status, text, ms = 0] = world[url] ?? [404, '{"message":"Not Found"}'];
if (status === 0 || process.argv[2] !== '-q') process.exit(7); // (without -q curl would read ~/.curlrc)
setTimeout(() => process.stdout.write(text + '\\n' + status), ms);
`, { mode: 0o755 });
  return { tell, env: { PATH: `${bin}:${process.env.PATH}` } };
}

/** What is wrong with the scripts of a page, or '' (as node --check says it) */
export function scripts(html) {
  const all = [...html.matchAll(/<script(?![^>]*(?:src=|application\/json))[^>]*>([^]*?)<\/script>/g)].map(m => m[1]);
  if (!all.length) return 'there is no script';
  for (const text of all) try { new vm.Script(text); } catch (e) { return String(e.stack).slice(0, 600); }
  return '';
}

/** A request with any header, also Host, which fetch() doesn't let through; from: the address of this computer that it comes from */
export function ask(s, url, { method = 'GET', headers = {}, body, from = '127.0.0.1', timeout = 30000 } = {}) {
  return new Promise((done, fail) => {
    if (body !== undefined && !Object.keys(headers).some(k => /^(content-length|transfer-encoding)$/i.test(k))) headers = { ...headers, 'Content-Length': Buffer.byteLength(body) };
    const r = http.request({ host: from, port: s.port, path: url, method, headers, agent: false, timeout }, res => {
      if (/event-stream/.test(res.headers['content-type'])) { done({ status: res.statusCode, headers: res.headers, text: '', cookie: '' }); r.destroy(); return; } // it wouldn't end
      const parts = [];
      res.on('data', d => parts.push(d));
      res.on('end', () => {
        const text = Buffer.concat(parts).toString();
        let json; try { json = JSON.parse(text); } catch { /* not JSON */ }
        done({ status: res.statusCode, headers: res.headers, text, json, cookie: (res.headers['set-cookie'] || []).map(c => c.split(';')[0]).join('; ') });
      });
    });
    r.on('error', fail);
    r.on('timeout', () => r.destroy(new Error(`no answer within ${timeout / 1000} s`)));
    r.end(body);
  });
}

export const rpc = (s, fn, args = [], cookie = '', headers = {}) => ask(s, '/_lyn/rpc', {
  method: 'POST', body: JSON.stringify({ fn, args }),
  headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1', ...(cookie ? { Cookie: cookie } : {}), ...headers },
});

// Where no browser may be started: LYN_TEST_NO_BROWSER=1 leaves out what needs one, and with LYN_TEST_NO_BROWSER=jsdom the
// tests that can (test_same_on_both_sides, test_secrets) use the DOM in tests/pages/node_modules
const CHROME = process.env.LYN_TEST_NO_BROWSER ? '' : [process.env.CHROME, '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome', '/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser'].find(f => f && fs.existsSync(f));

/** A headless Chrome, or null when there is none on this computer or none may be started; in CI that is an error, so nothing is left out unseen */
export async function chrome(port, can = '') {
  if (can === 'jsdom' && process.env.LYN_TEST_NO_BROWSER === 'jsdom') return smallBrowser();
  if (!CHROME) {
    if (process.env.CI) throw new Error('There is no Chrome: set CHROME to its path');
    console.log('  no Chrome here: what needs a browser is LEFT OUT');
    return null;
  }
  const dir = fs.mkdtempSync(path.join(TMP, 'chrome-'));
  const p = spawn(CHROME, ['--headless=new', `--remote-debugging-port=${port}`, `--user-data-dir=${dir}`, '--no-first-run', '--disable-gpu', '--disable-background-networking', '--disable-background-timer-throttling', '--disable-renderer-backgrounding', 'about:blank'], { stdio: 'ignore' });
  running.add(p);
  const sockets = [], closed = new Promise(r => p.on('close', () => { running.delete(p); r(); }));
  for (let i = 0; ; i++) {
    try { await fetch(`http://127.0.0.1:${port}/json/version`); break; } catch { if (i > 600) throw new Error('Chrome does not start'); await sleep(100); }
  }
  return {
    async page() {
      const t = await (await fetch(`http://127.0.0.1:${port}/json/new?about:blank`, { method: 'PUT' })).json();
      const ws = new WebSocket(t.webSocketDebuggerUrl);
      sockets.push(ws);
      await new Promise(r => ws.addEventListener('open', r));
      let id = 0;
      const waiting = new Map(), errors = [], loads = [];
      const send = (method, params = {}) => new Promise(r => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
      ws.addEventListener('message', m => {
        const d = JSON.parse(m.data);
        if (d.id) { waiting.get(d.id)?.(d); waiting.delete(d.id); }
        else if (d.method === 'Runtime.exceptionThrown') errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text);
        else if (d.method === 'Runtime.consoleAPICalled' && d.params.type === 'error') errors.push(d.params.args.map(a => a.value ?? a.description).join(' '));
        else if (d.method === 'Page.loadEventFired') loads.splice(0).forEach(r => r());
      });
      await send('Runtime.enable');
      await send('Page.enable');
      if (process.env.SLOW) { // SLOW=10 finds tests that only pass on a fast computer
        await send('Emulation.setCPUThrottlingRate', { rate: Number(process.env.SLOW) });
        await send('Network.enable');
        await send('Network.emulateNetworkConditions', { offline: false, latency: 20 * process.env.SLOW, downloadThroughput: -1, uploadThroughput: -1 });
      }
      // A page that a link brought is there a moment before its buttons work
      await send('Page.addScriptToEvaluateOnNewDocument', { source: `addEventListener('lyn:navigate', e => queueMicrotask(() => { window.onItsWay = !e.defaultPrevented; }), true); addEventListener('lyn:navigated', () => { window.onItsWay = false; }, true);` });
      const js = async e => {
        const { result: r, error } = await send('Runtime.evaluate', { expression: e, awaitPromise: true, returnByValue: true });
        if (!r) throw Object.assign(new Error(error.message), { leaving: true }); // the page went away while it was asked
        if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
        return r.result.value;
      };
      return {
        errors, js, send,
        /** An open page keeps its streams, and a browser opens six connections to a server: close what is done */
        async close() { ws.close(); await fetch(`http://127.0.0.1:${port}/json/close/${t.id}`); },
        async size(width, height) { await send('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 1, mobile: width < 600 }); },
        async picture(file) { fs.writeFileSync(file, Buffer.from((await send('Page.captureScreenshot', { format: 'png', captureBeyondViewport: true })).result.data, 'base64')); },
        async go(url) { let late; const l = new Promise((r, no) => { loads.push(r); late = setTimeout(() => no(new Error(`${url} did not load within 30 s`)), 30000); }); await send('Page.navigate', { url }); await l; clearTimeout(late); },
        /** Waits until the page is loaded, so that its buttons work, and the expression is true */
        async until(e, what = e) {
          for (const since = Date.now(); Date.now() - since < 20000;) {
            try { if (await js(`document.readyState === 'complete' && !window.onItsWay && !!(${e})`)) return; } catch (x) { if (!x.leaving) throw x; }
            await sleep(25);
          }
          throw new Error(`never came true: ${what}`);
        },
      };
    },
    async close() {
      sockets.forEach(ws => ws.close());
      p.kill();
      await closed;
      // Chrome's other processes end a little later and may still write
      for (let i = 0; i < 40; i++) { try { fs.rmSync(dir, { recursive: true, force: true }); return; } catch { await sleep(100); } }
    },
  };
}

/** What chrome() gives, as far as jsdom can: pages that are opened by address, and what their scripts do in them */
function smallBrowser() {
  const { JSDOM, VirtualConsole, CookieJar } = createRequire(import.meta.url)(path.join(ROOT, 'tests/pages/node_modules/jsdom')), jar = new CookieJar(), open = new Set();
  return {
    async page() {
      const errors = [], say = new VirtualConsole();
      for (const type of ['jsdomError', 'error']) say.on(type, e => errors.push(String(e?.stack || e)));
      let w;
      const js = async e => JSON.parse(JSON.stringify(await w.eval(e)) ?? 'null') ?? undefined;
      return {
        errors, js,
        async go(url) {
          if (w) { w.close(); open.delete(w); }
          const r = await fetch(url, { headers: { Cookie: jar.getCookieStringSync(url) } });
          for (const c of r.headers.getSetCookie()) jar.setCookieSync(c, url);
          w = new JSDOM(await r.text(), { url, runScripts: 'dangerously', resources: 'usable', pretendToBeVisual: true, virtualConsole: say, cookieJar: jar, beforeParse(win) {
            Object.assign(win, { matchMedia: () => ({ matches: false, addEventListener() {} }), scrollTo() {}, fetch: (u, o = {}) => fetch(new URL(u, win.location.href), { ...o, signal: undefined, headers: { ...o.headers, Cookie: jar.getCookieStringSync(url) } }) });
          } }).window;
          open.add(w);
          if (w.document.readyState !== 'complete') await new Promise(done => w.addEventListener('load', done));
        },
        async until(e, what = e) { for (let i = 0; i < 400; i++) { if (await js(`!!(${e})`)) return; await sleep(10); } throw new Error(`never came true: ${what}`); },
      };
    },
    async close() { open.forEach(w => w.close()); }, // (its timers would go on)
  };
}

/** A copy of an example with an empty database */
export function example(name) {
  const from = path.join(ROOT, 'examples', name), dir = path.join(TMP, `demo-${name}`);
  fs.rmSync(dir, { recursive: true, force: true });
  fs.cpSync(from, dir, { recursive: true, filter: f => !/\/(data|storage|\.lyn-cache)$|\.sqlite(-wal|-shm)?$/.test(f) });
  return dir;
}

let passed = 0;
const failures = [];
export function check(ok, what, detail = '') {
  if (ok) { passed++; return true; }
  failures.push(what);
  console.log(`  FAIL ${what}${detail === '' ? '' : `\n       ${typeof detail === 'string' ? detail : JSON.stringify(detail)}`}`);
  return false;
}
export const same = (got, want, what) => check(JSON.stringify(got) === JSON.stringify(want), what, `got  ${JSON.stringify(got)}\n       want ${JSON.stringify(want)}`);
/** Has the value this shape? 'string', 'number', 'boolean', 'object' (also a list), 'any'; [x]: a list of x with at least one in it; {k: x}: an object with at least these */
export function shape(value, want, what) {
  const wrong = [];
  const look = (v, w, at) => {
    if (w === 'any') { if (v === undefined) wrong.push(`${at} is missing`); return; }
    if (typeof w === 'string') { if (typeof v !== w || v === null) wrong.push(`${at} is ${v === null ? 'null' : typeof v}, not ${w}`); return; }
    if (Array.isArray(w)) { if (!Array.isArray(v) || !v.length) wrong.push(`${at} is no list with something in it`); else v.forEach((x, i) => look(x, w[0], `${at}[${i}]`)); return; }
    if (typeof v !== 'object' || v === null || Array.isArray(v)) { wrong.push(`${at} is no object`); return; }
    for (const k of Object.keys(w)) look(v[k], w[k], `${at}.${k}`);
  };
  look(value, want, what);
  return check(!wrong.length, `the shape of ${what}`, wrong.slice(0, 8).join('; '));
}
export function done(title) {
  console.log(`${title}: ${passed} passed, ${failures.length} failed`);
  process.exitCode = failures.length ? 1 : 0;
}
