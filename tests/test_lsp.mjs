// `lyncpp lsp` shows in the editor what the C++ compiler says about a page, at its line: names that aren't declared
// and code that isn't C++. Names of the other files of the app are known; what Lyn makes itself is never blamed.
// node tests/test_lsp.mjs
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { LYNC, ROOT, TMP, app, check, done, same } from './lib.mjs';

/** A language server: open/change send the text, and give what it publishes next for that file */
function server(env = {}) {
  const p = spawn(LYNC, ['lsp'], { env: { ...process.env, ...env }, stdio: ['pipe', 'pipe', 'pipe'] });
  let buf = Buffer.alloc(0), log = '', id = 0;
  const waiting = new Map(), answers = new Map();
  p.stderr.on('data', d => log += d);
  p.stdout.on('data', d => {
    buf = Buffer.concat([buf, d]);
    for (;;) {
      const h = buf.indexOf('\r\n\r\n');
      if (h < 0) return;
      const n = Number(/Content-Length: (\d+)/i.exec(buf.subarray(0, h).toString())[1]);
      if (buf.length < h + 4 + n) return;
      const m = JSON.parse(buf.subarray(h + 4, h + 4 + n).toString());
      buf = buf.subarray(h + 4 + n);
      const w = m.method === 'textDocument/publishDiagnostics' ? waiting.get(m.params.uri) : m.id !== undefined && answers.get(m.id);
      if (w && m.method) { waiting.delete(m.params.uri); w(m.params.diagnostics); } else if (w) { answers.delete(m.id); w(m); }
    }
  });
  const send = m => { const s = JSON.stringify({ jsonrpc: '2.0', ...m }); p.stdin.write(`Content-Length: ${Buffer.byteLength(s)}\r\n\r\n${s}`); };
  const next = (uri, ms = 30000) => new Promise(r => { waiting.set(uri, r); setTimeout(() => { if (waiting.get(uri) === r) { waiting.delete(uri); r(null); } }, ms); });
  send({ id: ++id, method: 'initialize', params: {} });
  let version = 1;
  return {
    get log() { return log; },
    open(file, text, uri = 'file://' + file, ms = 30000) { const got = next(uri, ms); send({ method: 'textDocument/didOpen', params: { textDocument: { uri, languageId: 'lyncpp', version: 1, text } } }); return got; },
    /** A request: its answer */
    ask(method, params = {}) { const n = ++id; send({ id: n, method, params }); return new Promise(r => { answers.set(n, r); setTimeout(() => { if (answers.get(n) === r) { answers.delete(n); r(null); } }, 30000); }); },
    tell(method, params = {}) { send({ method, params }); },
    change(file, text) { const uri = 'file://' + file, got = next(uri); send({ method: 'textDocument/didChange', params: { textDocument: { uri, version: ++version }, contentChanges: [{ text }] } }); return got; },
    close(file) { const uri = 'file://' + file, got = next(uri); send({ method: 'textDocument/didClose', params: { textDocument: { uri } } }); return got; },
    async stop() { send({ id: ++id, method: 'shutdown' }); send({ method: 'exit' }); await new Promise(r => { p.on('close', r); setTimeout(() => { p.kill(); r(); }, 5000); }); },
    async kill() { await new Promise(r => { p.on('close', r); p.kill('SIGTERM'); }); },
  };
}
const lines = d => d === null ? 'no answer' : d.map(x => `${x.range.start.line + 1}: ${x.message}`);

// Line 5 changes; the page calls a function and a server function of another file (as the coop example's
// Appliances page does, which once got "is no function that the browser has")
const PAGE = line5 => `#include <lyn/lyn.hpp>
// @Route("/")
lyn::Node Index() {
    auto n = lyn::state(twice(2));
${line5}
    auto more = [&]{ n = bump(n); };
    return <p onClick={more}>{n} {k}</p>;
}
`;
const CLEAN = PAGE('    int k = twice(3);');
const MATHS = more => `#include <lyn/lyn.hpp>
int twice(int n) { return n * 2; }
${more}
// @Public
int bump(int n) { return n + 1; }
`;
const dir = app('lsp', { 'ui/pages/Index.lyncpp': CLEAN, 'ui/actions/Maths.lyncpp': MATHS('') });
const index = path.join(dir, 'ui/pages/Index.lyncpp');

const s = server();
try {
  same(lines(await s.open(index, CLEAN)), [], 'a clean page: nothing, with names of another file');
  const undef = await s.change(index, PAGE('    int k = twice(nosuchvar);'));
  check(undef?.length === 1 && undef[0].range.start.line === 4 && /nosuchvar/.test(undef[0].message) && undef[0].severity === 1 && undef[0].source === 'c++', 'a name that is not declared: an error of the compiler on its line', lines(undef));
  check(undef?.[0]?.range.start.character === 4, 'from the first character of the line that is not blank', undef?.[0]?.range);
  const plus = await s.change(index, PAGE('    int k = twice(3) +;'));
  check(plus?.length === 1 && plus[0].range.start.line === 4 && plus[0].severity === 1 && plus[0].source === 'c++', 'a trailing +: an error of the compiler on its line', lines(plus));
  same(lines(await s.change(index, CLEAN)), [], 'fixed: the errors go');
  const fn = await s.change(index, PAGE('    int k = thrice(3);'));
  check(fn?.length === 1 && fn[0].range.start.line === 4 && /thrice/.test(fn[0].message), 'a function that is not declared', lines(fn));
  const lyn = await s.change(index, PAGE('    int k = 1;').replace('{n} {k}', '{n} {k} <Nope />'));
  check(lyn?.length === 1 && lyn[0].range.start.line === 6 && /Nope/.test(lyn[0].message), 'a mistake that Lyn finds is still shown, alone', lines(lyn));
  same(lines(await s.close(index)), [], 'a closed file loses its diagnostics');
  // What is on disk doesn't matter: the text of the editor is checked, of this file and of the others that are open
  const maths = path.join(dir, 'ui/actions/Maths.lyncpp');
  same(lines(await s.open(maths, MATHS('int thrice(int n) { return n * 3; }'))), [], 'another file, changed in the editor');
  same(lines(await s.open(index, PAGE('    int k = thrice(3);'))), [], 'its new function is known before it is saved');
  // A task that never runs is a warning, beside what the C++ compiler says
  const timer = '\n// @Scheduled("61 * * * *")\nvoid never() {}\n';
  let w = await s.change(index, CLEAN + timer);
  same([w.length, w[0]?.severity, /isn't a time/.test(w[0]?.message)], [1, 2, true], 'a time that can\'t be read is a warning', lines(w));
  w = await s.change(index, PAGE('    int k = twice(nosuchvar);') + timer);
  same(w.map(x => x.severity).sort(), [1, 2], 'the compiler\'s errors come too', lines(w));
  w = await s.change(index, CLEAN);
  same(lines(w), [], 'and both go');
  // A file that ends in .lcpp is the same: it knows the names of the .lyncpp files, and they know its names
  const short = path.join(dir, 'ui/actions/More.lcpp'), MORE = `#include <lyn/lyn.hpp>\nint thrice(int n);\nint twice(int n);\nint six(int n) { return twice(thrice(n)); }\n`;
  fs.writeFileSync(short, MORE);
  same(lines(await s.open(short, MORE)), [], 'a .lcpp file with names of a .lyncpp one');
  same(lines(await s.change(short, MORE.replace('thrice(n)', 'nosuchvar'))).length, 1, 'a mistake in it is shown');
  same(lines(await s.change(short, MORE)), [], 'and goes');
  w = await s.change(index, PAGE('    int k = six(3);'));
  same(lines(w), [], 'its functions are known in a .lyncpp file');
  check(JSON.stringify(await s.ask('textDocument/hover', { textDocument: { uri: 'file://' + short }, position: { line: 0, character: 0 } })).includes('`.lcpp`'), 'the hover names both');
  await s.change(index, CLEAN);
  // The examples
  for (const page of ['examples/coop/ui/pages/Appliances.lyncpp', 'examples/kanban/ui/pages/Index.lyncpp', 'runtime/new/default/ui/pages/Index.lyncpp']) {
    const file = path.join(ROOT, page);
    same(lines(await s.open(file, fs.readFileSync(file, 'utf8'))), [], `${page}: nothing`);
  }
  // Many changes in a row: one check, for the last text
  const coop = path.join(ROOT, 'examples/coop/ui/pages/Appliances.lyncpp'), text = fs.readFileSync(coop, 'utf8');
  const AT = '            const NewLoan made = apply_loan_rpc(3,';
  check(text.split('\n')[22].startsWith(AT), 'line 23 of Appliances calls apply_loan_rpc');
  for (let i = 0; i < 5; i++) s.change(coop, text.replace('lyn::toDouble(down));', i < 4 ? 'lyn::toDouble(nosuchvar));' : 'lyn::toDouble(down));'));
  const after = await s.change(coop, text.replace('lyn::toDouble(down));', 'lyn::toDouble(down)) +;'));
  check(after?.length === 1 && after[0].range.start.line === 22, 'after quick changes, the last text is what is checked', lines(after));
} finally {
  await s.stop();
}

// Without a C++ compiler the server goes on with what Lyn finds, and says so once
const none = server({ LYN_CXX: 'no-such-c-compiler-here' });
try {
  same(lines(await none.open(index, PAGE('    int k = twice(3) +;'))), [], 'no C++ compiler: nothing more');
  same(lines(await none.change(index, PAGE('    int k = twice(nosuchvar);'))), [], 'and again');
  const lyn = await none.change(index, PAGE('    int k = 1;').replace('{n} {k}', '{n} {k} <Nope />'));
  check(lyn?.length === 1, 'what Lyn finds, still', lines(lyn));
} finally {
  await none.stop();
}
check((none.log.match(/no-such-c-compiler-here can't be started/g) || []).length === 1, 'said once', none.log);
// Its own folder (the headers of Lyn, the file it checks) goes when it ends, also when an editor kills it
const own = path.join(TMP, 'lsp-tmpdir');
fs.rmSync(own, { recursive: true, force: true });
fs.mkdirSync(own, { recursive: true });
for (const how of ['stop', 'kill']) {
  const k = server({ TMPDIR: own });
  same(lines(await k.open(index, PAGE('    int k = twice(nosuchvar);'))).length, 1, `checked before ${how}`);
  check(fs.readdirSync(own).length === 1, 'a folder of its own while it runs', fs.readdirSync(own));
  await k[how]();
  same(fs.readdirSync(own), [], `gone after ${how}`);
}
fs.rmSync(own, { recursive: true, force: true });

// Edge cases: odd paths, odd text, the flags of the app, a folder or a compiler that doesn't work
const e = server();
try {
  // A folder with a space and an accent: the editor sends it percent-encoded
  const spaced = app('lsp spaced é', { 'ui/pages/Index.lyncpp': CLEAN, 'ui/actions/Maths.lyncpp': MATHS('') });
  const spacedPage = path.join(spaced, 'ui/pages/Index.lyncpp'), spacedUri = 'file://' + spacedPage.split('/').map(encodeURIComponent).join('/');
  same(lines(await e.open(spacedPage, CLEAN, spacedUri)), [], 'a percent-encoded path: its app is found, nothing wrong');
  const sp = await e.open(spacedPage, PAGE('    int k = twice(nosuchvar);'), spacedUri);
  check(sp?.length === 1 && sp[0].range.start.line === 4 && /nosuchvar/.test(sp[0].message), 'and the compiler\'s error on its line', lines(sp));
  // Not ASCII: LSP counts UTF-16 units, so the error ends where the editor's line ends
  const wide = '    int k = twice(nosuchvar); const char *s = "h\u00e9llo \u{1F642}"; (void)s;';
  const w = await e.change(index, PAGE(wide));
  check(w?.length === 1 && w[0].range.start.line === 4 && w[0].range.start.character === 4 && w[0].range.end.character === wide.length, 'a line with an accent and an emoji: the range in UTF-16', w?.[0]?.range);
  // Windows line endings: the same line, without the \r
  const crlf = await e.change(index, PAGE('    int k = twice(nosuchvar);').replace(/\n/g, '\r\n'));
  check(crlf?.length === 1 && crlf[0].range.start.line === 4 && crlf[0].range.end.character === '    int k = twice(nosuchvar);'.length, 'CRLF: the error on its line, the \\r left out', crlf?.[0]?.range);
  // A big page: still checked, the error still on its line
  const filler = Array.from({ length: 3000 }, (_, i) => `int filler${i}() { return ${i}; }`).join('\n');
  const big = PAGE('    int k = twice(nosuchvar);').replace('// @Route("/")', `${filler}\n// @Route("/")`);
  const bg = await e.change(index, big);
  check(bg?.length === 1 && bg[0].range.start.line === 3004 && /nosuchvar/.test(bg[0].message), 'a page of 3000 more lines: the error on line 3005', lines(bg));
  same(lines(await e.close(index)), [], 'closed');
  // Not in an app (no lyn.json in the 15 folders above it): the page alone, with what Lyn finds
  const deep = path.join(TMP, 'lsp-deep', ...'abcdefghijklmnopq'.split(''));
  fs.mkdirSync(deep, { recursive: true });
  const alone = path.join(deep, 'Page.lyncpp');
  same(lines(await e.open(alone, '#include <lyn/lyn.hpp>\nlyn::Node Index() { return <p>hi</p>; }\n')), [], 'a page in no app: nothing');
  const al = await e.change(alone, '#include <lyn/lyn.hpp>\nlyn::Node Index() { return <p>hi</div>; }\n');
  check(al?.length === 1 && al[0].range.start.line === 1 && al[0].source !== 'c++', 'a page in no app: what Lyn finds', lines(al));
  // The flags of "cc" in lyn.json: -D counts; libraries and linker flags are left out
  const usesFlag = '#include <lyn/lyn.hpp>\n// @Route("/")\nlyn::Node Index() {\n    int k = LIMIT;\n    return <p>{k}</p>;\n}\n';
  const flagged = app('lsp-flags', { 'ui/pages/Index.lyncpp': usesFlag }, { cc: ['-DLIMIT=3', '-lm', '-Wl,-rpath,/nowhere', '-framework', 'Foundation', '-shared', 'plain'] });
  same(lines(await e.open(path.join(flagged, 'ui/pages/Index.lyncpp'), usesFlag)), [], '-DLIMIT=3 of lyn.json: LIMIT is known');
  const unflagged = app('lsp-noflags', { 'ui/pages/Index.lyncpp': usesFlag });
  const nf = await e.open(path.join(unflagged, 'ui/pages/Index.lyncpp'), usesFlag);
  check(nf?.length === 1 && nf[0].range.start.line === 3 && /LIMIT/.test(nf[0].message), 'without it: LIMIT is not declared', lines(nf));
  // Other messages: hover, a request it doesn't know, a notification it doesn't know
  const hover = await e.ask('textDocument/hover', { textDocument: { uri: 'file://' + index }, position: { line: 0, character: 0 } });
  check(typeof hover?.result?.contents?.value === 'string' && hover.result.contents.value.length > 0, 'hover', hover);
  e.tell('initialized');
  e.tell('$/someNotification');
  const unknown = await e.ask('workspace/noSuchRequest');
  same(unknown?.error?.code, -32601, 'a request it does not know: Method not found, and the server goes on');
} finally {
  await e.stop();
}
// A temp folder that can't be made: what Lyn finds, and one line that says so
const noTmp = server({ TMPDIR: path.join(TMP, 'lsp-no-such-folder', 'x') });
try {
  same(lines(await noTmp.open(index, PAGE('    int k = twice(nosuchvar);'))), [], 'no temp folder: no compiler errors');
  const lyn = await noTmp.change(index, PAGE('    int k = 1;').replace('{n} {k}', '{n} {k} <Nope />'));
  check(lyn?.length === 1 && /Nope/.test(lyn[0].message), 'but what Lyn finds', lines(lyn));
  await noTmp.change(index, PAGE('    int k = twice(nosuchvar);'));
} finally {
  await noTmp.stop();
}
check((noTmp.log.match(/can't be made, so the editor shows only what Lyn finds/g) || []).length === 1, 'said once', noTmp.log);
// A compiler that can't make the precompiled header, and never ends on the page: stopped after 30 s with what it started
const slowCc = path.join(TMP, 'lsp-slow-cc.sh'), pidFile = path.join(TMP, 'lsp-slow-cc.pid');
fs.writeFileSync(slowCc, `#!/bin/sh\ncase "$*" in *c++-header*) exit 1;; esac\nsleep 120 &\necho $! > '${pidFile}'\nwait\n`, { mode: 0o755 });
fs.rmSync(pidFile, { force: true });
const slow = server({ LYN_CXX: slowCc });
try {
  const t0 = Date.now(), sl = await slow.open(index, PAGE('    int k = twice(nosuchvar);'), 'file://' + index, 60000);
  same(lines(sl), [], 'a compiler that takes too long: nothing of it');
  check(Date.now() - t0 >= 29000, 'after the time it is given', Date.now() - t0);
  let alive = true;
  for (let i = 0; alive && i < 100; i++) { /* (a process that was stopped is still in the list for a moment) */
    try { process.kill(Number(fs.readFileSync(pidFile, 'utf8')), 0); await new Promise(r => setTimeout(r, 50)); } catch { alive = false; }
  }
  check(!alive, 'what it started is stopped with it');
} finally {
  await slow.stop();
}
check(/took more than 30 s/.test(slow.log), 'and the log says so', slow.log);
for (const d of ['lsp', 'lsp spaced é', 'lsp-deep', 'lsp-flags', 'lsp-noflags', 'lsp-slow-cc.sh', 'lsp-slow-cc.pid']) fs.rmSync(path.join(TMP, d), { recursive: true, force: true });
done('Language server');
