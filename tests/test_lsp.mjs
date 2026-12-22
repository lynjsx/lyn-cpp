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
  const waiting = new Map();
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
      const w = m.method === 'textDocument/publishDiagnostics' && waiting.get(m.params.uri);
      if (w) { waiting.delete(m.params.uri); w(m.params.diagnostics); }
    }
  });
  const send = m => { const s = JSON.stringify({ jsonrpc: '2.0', ...m }); p.stdin.write(`Content-Length: ${Buffer.byteLength(s)}\r\n\r\n${s}`); };
  const next = uri => new Promise(r => { waiting.set(uri, r); setTimeout(() => { if (waiting.get(uri) === r) { waiting.delete(uri); r(null); } }, 30000); });
  send({ id: ++id, method: 'initialize', params: {} });
  let version = 1;
  return {
    get log() { return log; },
    open(file, text) { const uri = 'file://' + file, got = next(uri); send({ method: 'textDocument/didOpen', params: { textDocument: { uri, languageId: 'lyncpp', version: 1, text } } }); return got; },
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
  // The examples
  for (const page of ['examples/coop/ui/pages/Appliances.lyncpp', 'examples/kanban/ui/pages/Index.lyncpp', 'runtime/new/ui/pages/Index.lyncpp']) {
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
fs.rmSync(path.join(TMP, 'lsp'), { recursive: true, force: true });
done('Language server');
