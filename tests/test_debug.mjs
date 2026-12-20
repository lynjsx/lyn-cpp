// Debugging: source maps while developing and none in production, serve --reuse and --debug, and the files of `lyncpp new`
// for VS Code.   node tests/test_debug.mjs
import fs from 'node:fs';
import path from 'node:path';
import { TMP, app, ask, check, done, PORT, run, same, serve } from './lib.mjs';

const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
/** [generated line, source line, source column], from 0 */
function decode(mappings) {
  const at = [0, 0, 0, 0], out = [];
  mappings.split(';').forEach((l, line) => {
    at[0] = 0;
    for (const s of l.split(',').filter(Boolean)) {
      let k = 0, v = 0, shift = 0;
      for (const c of s) { const d = B64.indexOf(c); v |= (d & 31) << shift; shift += 5; if (!(d & 32)) { at[k++] += v & 1 ? -(v >> 1) : v >> 1; v = shift = 0; } }
      out.push([line, at[2], at[3]]);
    }
  });
  return out;
}

const SOURCE = `#include <lyn/lyn.hpp>
#include <vector>
lyn::Node Index() {
    auto count = lyn::state(0);
    auto level = lyn::state("low");
    if (count > 2) {
        level = "high";
    }
    const std::string secret = "ONLY IN THE FILE"; (void)secret;
    auto add = [&](int by) {
        count = count + by;
        if (count > 9) {
            count = 0;
        }
    };
    const auto twice = count * 2;
    return (
        <p>ñ {level}
            <button onClick={[&]{ add(1); }}>{count}</button> ñ <i onClick={[&]{ count = 5; }}>five</i>
            <button onClick={[&](const lyn::Event& e) {
                int n = 3;
                for (int x : std::vector<int>{1, 2}) { n += x; }
                count = n;
            }}>six</button>
            {count > 1 ? <b onClick={[&]{ count = 1; }}>many</b> : nullptr}
            <Other />{twice}
        </p>
    );
}
`;
const dir = app('debug map', {
  'ui/pages/index.lyncpp': SOURCE,
  'ui/other.lyncpp': '#include <lyn/lyn.hpp>\nlyn::Node Other() {\n    auto n = lyn::state(1);\n    return <u onClick={[&]{ n++; }}>{n}</u>;\n}\n',
});
const scripts = html => [...html.matchAll(/<script data-lyn-components>\n([^]*?)<\/script>/g)].map(m => m[1]);
const env = { LYN_ENV: 'production', APP_KEY: 'k'.repeat(40) };

let s = await serve(dir, PORT);
let dev;
try {
  dev = scripts((await ask(s, '/')).text);
  same(dev.length, 2, 'each component is a script of its own');
  const code = dev.find(c => c.includes('register("Index"')), lines = code.split('\n');
  check(/\/\/# sourceURL=lyn:\/\/\/\S+\/ui\/pages\/index\.lyncpp\.Index\.js\n/.test(code), 'with a name of its own', code.slice(-300));
  const map = JSON.parse(Buffer.from(code.match(/sourceMappingURL=data:application\/json;base64,(\S+)/)[1], 'base64'));
  same(map.sources.map(u => fs.realpathSync(new URL(u))), [fs.realpathSync(path.join(dir, 'ui/pages/index.lyncpp'))], 'the map names the file');
  check(!map.sourcesContent && !code.includes('ONLY IN THE FILE') && !JSON.stringify(map).includes('ONLY IN'), 'and has nothing of its text');
  const found = decode(map.mappings), text = SOURCE.split('\n');
  const of = (line, column) => found.filter(f => f[1] === line - 1 && (column === undefined || f[2] === column)).map(f => lines[f[0]]);
  for (const [line, want] of [[6, /^if\(/], [7, /^\(\$d\.level="high"/], [11, /^\(\$s\.count=/], [12, /^if\(/], [13, /^\(\$s\.count=0\)/], [16, /^\$d\.twice=/], [21, /^let n\$\d+=3;/], [23, /^\(\$s\.count=n\$/], [25, /^\(\$s\.count=1\)/]])
    check(of(line).length === 1 && want.test(of(line)[0]), `line ${line}: ${text[line - 1].trim()}`, of(line));
  same(of(19, text[18].indexOf('count = 5')), ['($s.count=5);'], 'a column counts as JavaScript counts');
  same(of(19, text[18].indexOf('add(1)')), ['f$add($s,$p,null,1);'], 'two handlers on one line');
  check(of(22, text[21].indexOf('n += x')).length === 1, 'a statement inside a loop of a handler', of(22));
  const handlers = found.filter(f => f[1] >= 10 && f[1] !== 15).map(f => lines[f[0]]);
  check(handlers.length > 8 && !handlers.some(l => /register|function|texts:|\$d\.|\}\)\(\)/.test(l)), 'no line of a handler runs when the page loads', handlers);
  same(await run(['serve', dir, '--port', String(PORT), '--reuse']), { code: 0, out: `Already running at http://127.0.0.1:${PORT}\n` }, 'serve --reuse: this app is served there');
  const plain = await run(['serve', dir, '--port', String(PORT)]);
  check(plain.code === 1 && /already in use by another server.*--port/.test(plain.out) && !/Listening/.test(plain.out), 'without it the port is taken', plain.out);
  const other = await run(['serve', app('debug-other', { 'ui/pages/index.lyncpp': SOURCE.replace('<Other />', '') }), '--port', String(PORT), '--reuse']);
  check(other.code === 1 && /already in use/.test(other.out), 'the server of another app is an error', other.out);
  const id = (await ask(s, '/_lyn/hmr')).headers['x-lyn-project'];
  check(/^[0-9a-f]{16}$/.test(id), 'the server tells its project without its folder', id);
} finally { await s.stop(); }

s = await serve(dir, PORT, { env });
try {
  const html = (await ask(s, '/')).text, live = scripts(html);
  check(!/sourceMap|sourceURL|\x01|\x02/.test(html) && live.length === 1, 'production has no source map', html.slice(-600));
  const bare = t => t.replace(/\/\/# .*\n/g, '').replace(/\s/g, '');
  same(bare(dev.join('')), bare(live[0]), 'and the same code');
  check(!(await ask(s, '/_lyn/hmr')).headers['x-lyn-project'], 'and tells no project');
  check((await run(['serve', dir, '--port', String(PORT), '--reuse'])).code === 1, '--reuse is for development');
} finally { await s.stop(); }

// ---- the debugger's server ----
const free = await serve(dir, PORT, { args: ['--reuse'] });
check(/^Listening on http/m.test(free.log), '--reuse starts the server when nobody has the port', free.log);
await free.stop();
const debug = await serve(dir, PORT, { args: ['--debug'] });
try {
  check((await ask(debug, '/')).text.includes('low'), 'serve --debug answers');
  const bin = path.join(dir, '.lyn-cache/bin');
  check(fs.readdirSync(bin).some(f => f.endsWith('.o') && fs.readFileSync(path.join(bin, f)).includes('debug_info')), 'and has what a debugger reads');
} finally { await debug.stop(); }
same(debug.ended, 0, 'and ends when it is asked');

// ---- lync new: the files for VS Code ----
const made = path.join(TMP, 'debug-new');
fs.rmSync(made, { recursive: true, force: true });
check((await run(['new', made])).code === 0, 'lyncpp new');
const read = f => JSON.parse(fs.readFileSync(path.join(made, '.vscode', f), 'utf8'));
const { configurations } = read('launch.json'), { tasks } = read('tasks.json');
same(read('settings.json')['debug.allowBreakpointsEverywhere'], true, 'breakpoints in .lyncpp files');
same(configurations.map(c => c.name), ['Lyn: full stack (server + browser)', 'Lyn: server only', 'Lyn: browser only', 'Lyn: browser for full stack'], 'the options');
const port = JSON.parse(fs.readFileSync(path.join(made, 'lyn.json'), 'utf8')).port;
for (const c of configurations) {
  check(!c.preLaunchTask || tasks.some(t => t.label === c.preLaunchTask), `${c.name}: its task exists`);
  check(!c.serverReadyAction || configurations.some(x => x.name === c.serverReadyAction.name && x.type === 'chrome'), `${c.name}: its browser exists`);
  if (c.serverReadyAction) same(debug.log.match(new RegExp(c.serverReadyAction.pattern))?.[1], debug.base, 'the pattern finds the address');
  if (c.preLaunchTask === 'lyn serve') same(c.url, `http://127.0.0.1:${port}`, 'the browser opens the port of lyn.json');
}
const serving = tasks.find(t => t.label === 'lyn serve'), ends = new RegExp(serving.problemMatcher.background.endsPattern, 'm');
check(serving.isBackground && serving.command === 'lyncpp serve --reuse', 'the task of the browser');
check(ends.test(free.log) && ends.test(`Already running at ${free.base}`), 'sees that the server is ready', free.log);
done('Debugging');
