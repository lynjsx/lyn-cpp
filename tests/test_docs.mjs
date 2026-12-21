// The documentation is true: programs in it compile, and every call, command and setting it names exists.
// node tests/test_docs.mjs
import fs from 'node:fs';
import path from 'node:path';
import { ROOT, app, check, done, run, same } from './lib.mjs';

const read = f => fs.readFileSync(path.join(ROOT, f), 'utf8');
const docs = ['README.md', 'SECURITY.md', 'llms.txt', ...fs.readdirSync(path.join(ROOT, 'docs')).map(f => `docs/${f}`)];
const source = fs.readdirSync(path.join(ROOT, 'src')).map(f => read(`src/${f}`)).join('\n');
const header = read('include/lyn/lyn.hpp').replace(/\/\*[^]*?\*\//g, '').replace(/^namespace detail \{[^]*?^\}.*$/gm, '').replace(/^#define[^]*?[^\\]$/gm, '').replace(/^private:[^]*?^\};/gm, '};');
// What lyn.hpp has: functions in namespaces as Db::query, the members of Request, Response and Props, and what stands in lyn itself
const calls = new Set(['state', 'context', 'live']);
for (const [, ns, body] of header.matchAll(/^namespace ([A-Z]\w*) \{([^]*?)\}\s*(?:\/\/ namespace \1)?$/gm)) for (const [, c] of body.matchAll(/(?:[\w>&*]+ |auto )(\w+)\(/g)) if (!['if', 'return', 'decltype', 'static_assert', 'LYN_JSON'].includes(c)) calls.add(`${ns}::${c}`);
for (const [, c] of header.matchAll(/^(?:inline |template <[^\n]*?> (?:requires \S+ )?)*[A-Za-z_][\w:]*(?:<[^\n()]*?>)?  ?(\w+)\((?!\))/gm)) if (/^[a-z]/.test(c) && !c.startsWith('lyn_') && !c.startsWith('key_')) calls.add(c);
for (const c of ['print', 'reload', 'isDev', 'request']) calls.add(c);
const members = {};
for (const t of ['Request', 'Response', 'Props', 'Json', 'Node']) members[t] = new Set([...header.match(new RegExp(`\\n(?:class|struct) ${t} \\{[^]*?\\n\\};`))[0].matchAll(/ (\w+)\(/g)].map(m => m[1]).filter(c => !['if', 'for', 'return', 'static_assert', 'give', 'LYN_JSON', 'req_', 'data_', 'kids_', t].includes(c)));
const notes = new Set([...read('src/lynpp_compiler.cpp').matchAll(/^ {4}\{"(\w+)", A_/gm)].map(m => m[1]));
const index = '#include <lyn/lyn.hpp>\nlyn::Node Index() { return <p>x</p>; }\n';
check(notes.size > 12, 'the annotations were found', [...notes]);

let programs = 0;
const queue = [];
for (const f of docs) {
  const text = read(f);
  for (const [, code] of text.matchAll(/```cpp\n([^]*?)```/g)) {
    const n = programs++;
    queue.push(async () => {
      // A permission needs a role that has it: that is in another program of the same guide
      const roles = /lyn::can|@Permission|permission="/.test(code) && !code.includes('Perms::grantRole') ? [...text.matchAll(/```cpp\n([^]*?)```/g)].map(m => m[1]).find(c => c.includes('Perms::grantRole')) : '';
      // A namespace that another program of the guide has
      const used = [...code.matchAll(/using namespace (shop::[\w:]+);/g)].map(m => [...text.matchAll(/```cpp\n([^]*?)```/g)].map(x => x[1]).find(c => c.includes(`\nnamespace ${m[1]} {`))).filter(Boolean);
      const r = await run(['check', app(`docs-${n}`, { ...Object.fromEntries(used.map((c, i) => [`ui/used${i}.lyncpp`, c])), 'ui/pages/index.lyncpp': index, ...(roles ? { 'ui/roles.lyncpp': roles } : {}), [code.match(/^\/\/ (ui\/\S+\.lyncpp)\n/)?.[1] || 'ui/example.lyncpp']: code })]);
      check(r.code === 0, `${f}: program ${code.match(/(\w+)\(/)?.[1]} compiles`, r.out);
    });
  }
  const told = text.replace(/`[A-Z][A-Z_]+`/g, '').replace(/```(?!cpp\n|cpp kit\n)\w*\n[^]*?```/g, '');
  const known = (ns, c) => calls.has(ns ? `${ns}::${c}` : c) || members[ns]?.has(c);
  same([...new Set([...told.matchAll(/\blyn::(?:([A-Z]\w*)::)?([a-z]\w*)\b/g)].filter(m => !known(m[1], m[2])).map(m => m[0]))], [], `${f}: every call exists`);
  same([...new Set([...text.matchAll(/`([A-Z][a-z]+)::([a-z]\w*)/g)].filter(m => !known(m[1], m[2])).map(m => m[0]))], [], `${f}: and every one without lyn::`);
  same([...new Set([...told.matchAll(/\brequest\.(\w+)\(/g)].map(m => m[1]))].filter(c => !members.Request.has(c)), [], `${f}: every call of a request`);
  same([...new Set([...text.matchAll(/(?:^|[`/ ])lyncpp (new|[a-z]+:[a-z]+|serve|check|list|lsp|build|test|migrate|clear|compile|version)\b/gm)].map(m => m[1]))].filter(c => !read('src/main.c').includes(`strcmp(cmd, "${c}")`)), [], `${f}: every command exists`);
  same([...new Set(text.match(/\b(?:LYN|APP|MAIL|SMTP|REDIS|CACHE|TRUSTED)_[A-Z0-9_]+\b/g) || [])].filter(c => !source.includes(`"${c}"`)), [], `${f}: every setting exists`);
  if (f !== 'docs/upgrading.md') same([...new Set([...text.matchAll(/(?:^|[`/ ])@([A-Z]\w+)/gm)].map(m => m[1]))].filter(a => !notes.has(a)), [], `${f}: every annotation exists`);
  const prose = text.replace(/```[^]*?```/g, '').replace(/`[^`\n]*`/g, '`');
  for (const [, to, at] of prose.matchAll(/\]\(([^)#:]*)#([^)]+)\)/g)) check(read(to ? path.join(path.dirname(f), to) : f).split('\n').some(l => /^#+ /.test(l) && l.replace(/^#+ /, '').toLowerCase().replace(/[^a-z0-9 -]/g, '').replaceAll(' ', '-') === at), `${f}: link to ${to}#${at}`);
  for (const [, to] of prose.matchAll(/\]\(([^)#:]+)\)/g)) check(fs.existsSync(path.join(ROOT, path.dirname(f), to)), `${f}: link to ${to}`);
  same(text.match(/\blync\b|\blyn-c\b|lyn-cp{3,}|\bLyn C(?!\+\+)/g), null, `${f}: names this port, not the one for C`);
  same(text.match(/\/(?:Users|Volumes|home)\/\w+/g), null, `${f}: no folder of somebody's computer`);
}
// The snippets of the Lyn extension are right, too: from lyn-editors (LYN_EDITORS, or a checkout next to this one)
const snippetFile = path.join(process.env.LYN_EDITORS || path.join(ROOT, '..', 'lyn-editors'), 'vscode', 'snippets', 'lyncpp.json');
const snippets = fs.existsSync(snippetFile) ? JSON.parse(fs.readFileSync(snippetFile, 'utf8')) : {};
for (const [name, { body }] of Object.entries(snippets)) queue.push(async () => {
  let code = body.join('\n').replace(/\$\{\d+\|([^,|]*)[^}]*\}/g, '$1');
  for (let was = ''; was !== code;) { was = code; code = code.replace(/\$\{\d+:([^{}]*)\}/g, '$1').replace(/\$\{?\d+\}?/g, ''); }
  if (/^ *auto \w+ = lyn::/.test(code)) code = `lyn::Node X() {\n${code}\n    return <p>x</p>;\n}`;
  if (name === 'List') code = `struct Item { int64_t id; std::string name; };\nLYN_JSON(Item, id, name);\nlyn::Node X() { std::vector<Item> items; return <ul>${code}</ul>; }`;
  if (code.includes('@Permission')) code += '\n// @Init\nvoid roles() { lyn::Perms::grantRole("staff", "items.manage"); }\n';
  const r = await run(['check', app(`docs-snippet-${name.replace(/\W+/g, '-')}`, { 'ui/pages/index.lyncpp': index, 'ui/example.lyncpp': code })]);
  check(r.code === 0, `the editor's snippet "${name}" compiles`, r.out + code);
});
await Promise.all([1, 2, 3].map(async () => { while (queue.length) await queue.shift()(); }));
check(programs >= 50, 'the programs were found', programs);

check(calls.size > 100 && calls.has('Db::query') && calls.has('upper') && calls.has('Finance::payrollCalc'), 'the calls were found', [...calls]);
for (const f of ['llms.txt', 'docs/reference.md']) {
  same([...calls].filter(c => !new RegExp(`\\b${c}\\b`).test(read(f))), [], `${f} has every call`);
  for (const t of ['Request', 'Response', 'Props']) same([...members[t]].filter(c => !new RegExp(`\\b${c}\\b`).test(read(f))), [], `${f} has everything of ${t}`);
  same([...notes].filter(a => !read(f).includes(`@${a}`)), [], `${f} has every annotation`);
}
const examples = docs.map(f => [...read(f).matchAll(/```(?:cpp|cpp kit)\n([^]*?)```/g)].map(m => m[1]).join('')).join('');
same([...notes].filter(a => !examples.includes(`@${a}`) && !['Layout', 'NotFound'].includes(a)), [], 'every annotation has an example');
const linked = read('docs/README.md');
same(docs.filter(f => f.startsWith('docs/') && f !== 'docs/README.md' && !linked.includes(`](${f.slice(5)})`)), [], 'docs/README.md links to every guide');
const help = (await run(['help'])).out;
same([...read('docs/cli.md').matchAll(/^\| `lyncpp ([\w:]+)/gm)].map(m => m[1]).filter(c => !help.includes(`lyncpp ${c}`) && c !== 'build'), [], 'docs/cli.md and lyncpp help have the same commands');
same([...help.matchAll(/^ {2}lyncpp ([\w:]+)/gm)].map(m => m[1]).filter(c => !read('docs/cli.md').includes(`lyncpp ${c}`)), [], 'and the other way round');
done('Documentation');
