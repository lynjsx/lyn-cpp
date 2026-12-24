// Source files end in .lyncpp or .lcpp: both are read, side by side, and "extension" in lyn.json says which one new files
// get.   node tests/test_source_extension.mjs
import fs from 'node:fs';
import path from 'node:path';
import { PORT, TMP, app, ask, check, done, hub, page, run, same, serve, sleep } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n';
const NAMED = name => `lyn::Node ${name}`;
const COMP = (name, body) => `${H}namespace app::components {\n${NAMED(name)}(const std::string& text) {\n    auto n = lyn::state(0);\n    return <b onClick={[&] { n++; }}>${body} {text} {n}</b>;\n}\n}\n`;
const LAYOUT = `${H}lyn::Node Layout(const lyn::Node& children) { return <main id="own">{children}</main>; }\n`;
const files = dir => fs.readdirSync(dir, { recursive: true }).map(String).filter(f => /\.(lyncpp|lcpp)$/.test(f)).sort();

// ---------------------------------------------------------------------------------------------------------------------
// One app with both: pages, layout, 404 page, endpoint, components of the other kind, functions
// ---------------------------------------------------------------------------------------------------------------------
const USE = 'using namespace app::components;';
const both = app('ext-both', {
  'ui/pages/Layout.lcpp': LAYOUT,
  'ui/pages/Index.lyncpp': page('Index', '    return <Fresh text="from lyncpp" />;', USE),
  'ui/pages/blog/[slug].lcpp': `${H}${USE}\nlyn::Node Post(const std::string& slug) { return <Old text={slug} />; }\n`,
  'ui/pages/NotFound.lcpp': page('NotFound', '    return <p>nothing here</p>;'),
  'ui/pages/Bad.lcpp': page('Bad', '    std::string s = std::to_string(lyn::Db::query("SELECT 1").size());\n    if (s != "never") throw std::runtime_error("broken on purpose");\n    return <p>{s}</p>;'),
  'ui/components/Fresh.lcpp': COMP('Fresh', 'Fresh:'),
  'ui/components/Old.lyncpp': COMP('Old', 'Old:'),
  'ui/api.lcpp': `${H}// @Endpoint("GET", "/api/ping")\nstd::map<std::string, bool> ping() { return {{"ok", true}}; }\n`,
  'ui/components/notes.lcpp.txt': 'not a source', 'ui/components/.lcpp': 'not a source', 'ui/components/Fresh.lcpp~': 'not a source', 'ui/components/LOUD.LCPP': 'not a source', 'ui/components/lcpp': 'not a source',
});
let s = await serve(both, PORT, { env: { LYN_JOBS: 'off' } });
const github = hub('ext');
try {
  const get = async url => (await ask(s, url)).text;
  const home = await get('/');
  check(home.includes('<main id="own">') && home.includes('Fresh: from lyncpp'), 'a .lyncpp page in a .lcpp layout with a .lcpp component', home);
  check((await get('/blog/hello')).includes('Old: hello'), 'a .lcpp page with a .lyncpp component, its address without the ending');
  const missing = await ask(s, '/nowhere');
  same([missing.status, missing.text.includes('nothing here')], [404, true], 'the page for wrong addresses');
  same((await ask(s, '/api/ping')).json, { ok: true }, 'an endpoint');
  const bad = await get('/bad');
  check(/ui\/pages\/Bad\.lcpp/.test(bad) && !/Bad\.lyncpp/.test(bad), 'an error page names the file as it is', bad.slice(0, 1500));
  // A save, a new file and a rename are seen while the server runs
  const change = async (what, now, url, text) => {
    now();
    let got = '';
    for (const until = Date.now() + 60000; Date.now() < until && !got.includes(text); await sleep(150)) got = await get(url);
    check(got.includes(text), what, got.slice(0, 800));
  };
  await change('a saved .lcpp file', () => fs.writeFileSync(path.join(both, 'ui/components/Fresh.lcpp'), COMP('Fresh', 'Newer:')), '/', 'Newer: from lyncpp');
  await change('a new .lcpp file', () => fs.writeFileSync(path.join(both, 'ui/pages/More.lcpp'), page('More', '    return <p>more of it</p>;')), '/more', 'more of it');
  await change('a renamed file keeps its address', () => { fs.writeFileSync(path.join(both, 'ui/pages/More.lyncpp'), page('More', '    return <p>renamed</p>;')); fs.unlinkSync(path.join(both, 'ui/pages/More.lcpp')); }, '/more', 'renamed');
} finally { await s.stop(); }
same((await run(['check', both])).code, 0, 'lyncpp check');
fs.renameSync(path.join(both, 'ui/components/Old.lyncpp'), path.join(both, 'ui/components/Old.lcpp'));
const again = await run(['check', both]);
same([again.code, again.out.includes('Old.lyncpp')], [0, false], `after a rename nothing asks for the old file: ${again.out}`);
fs.writeFileSync(path.join(both, 'ui/pages/Bad.lcpp'), page('Bad', '    return <p>{nowhere}</p>;'));
const wrongName = await run(['check', both]);
check(wrongName.code !== 0 && /Bad\.lcpp:4/.test(wrongName.out), 'what the C++ compiler says has the file and line', wrongName.out);
const alone = await run(['compile', path.join(both, 'ui/components/Fresh.lcpp')]);
same([alone.code, alone.out.includes('Newer:')], [0, true], 'lyncpp compile takes one too');

// ---------------------------------------------------------------------------------------------------------------------
// The same in two files names both
// ---------------------------------------------------------------------------------------------------------------------
const INDEX = page('Index', '    return <p>home</p>;');
const problems = async (name, more, config) => { const r = await run(['check', app(name, { 'ui/pages/Index.lyncpp': INDEX, ...more }, config)]); return { bad: r.code !== 0, out: r.out }; };
const names = (r, ...parts) => r.bad && parts.every(p => r.out.includes(p));
let r = await problems('ext-twice', { 'ui/pages/About.lyncpp': page('About', '    return <p>one</p>;'), 'ui/pages/About.lcpp': page('About', '    return <p>two</p>;') });
check(names(r, 'About.lyncpp', 'About.lcpp'), 'one component in two files', r.out);
const TWO = (dir, file, name) => ({ [`${dir}/${file}.lyncpp`]: `${H}namespace one {\n${NAMED(name)}(const lyn::Node& children) { return <main>{children}</main>; }\n}\n`, [`${dir}/${file}.lcpp`]: `${H}namespace two {\n${NAMED(name)}(const lyn::Node& children) { return <main>{children}</main>; }\n}\n` });
r = await problems('ext-layouts', TWO('ui/pages', 'Layout', 'Layout'));
check(names(r, 'are both the layout of this app', 'Layout.lyncpp', 'Layout.lcpp'), 'two layouts', r.out);
r = await problems('ext-notfound', TWO('ui/pages', 'NotFound', 'NotFound'));
check(names(r, 'are both the page for wrong addresses of this app', 'NotFound.lyncpp', 'NotFound.lcpp'), 'two pages for wrong addresses', r.out);
r = await problems('ext-pages', { 'ui/pages/Faq.lyncpp': `${H}namespace one {\nlyn::Node Faq() { return <p>1</p>; }\n}\n`, 'ui/pages/Faq.lcpp': `${H}namespace two {\nlyn::Node Faq() { return <p>2</p>; }\n}\n` });
check(names(r, 'already answers at /faq', 'Faq.lyncpp', 'Faq.lcpp'), 'two pages at one address', r.out);
const param = (ns, name) => `${H}namespace ${ns} {\nlyn::Node Show(const std::string& ${name}) { return <p>{${name}}</p>; }\n}\n`;
r = await problems('ext-params', { 'ui/pages/post/[id].lyncpp': param('one', 'id'), 'ui/pages/post/[slug].lyncpp': param('two', 'slug') });
check(names(r, 'already answers at /post/[id]', '[id].lyncpp', '[slug].lyncpp'), 'two pages whose addresses differ only in the name of a part', r.out);
r = await problems('ext-params-ok', { 'ui/pages/post/[id].lyncpp': param('one', 'id'), 'ui/pages/post/[id]/edit.lyncpp': param('two', 'id'), 'ui/pages/post/new.lyncpp': page('New_', '    return <p>new</p>;'), 'ui/pages/news/[id].lyncpp': param('three', 'id') });
same(r.bad, false, `pages with other addresses: ${r.out}`);

// ---------------------------------------------------------------------------------------------------------------------
// "extension" in lyn.json
// ---------------------------------------------------------------------------------------------------------------------
for (const [extension, end] of [[undefined, '.lyncpp'], ['lyncpp', '.lyncpp'], ['lcpp', '.lcpp'], [null, '.lyncpp']]) {
  const dir = app('ext-setting', {}, { extension });
  same([(await run(['ui:add', 'Badge', dir])).code, files(dir)], [0, [`ui/components/Badge${end}`]], `"extension": ${JSON.stringify(extension)}`);
}
for (const extension of ['cpp', '.lcpp', 'LCPP', 7, ['lcpp'], '', '../lcpp']) {
  r = await problems('ext-wrong', {}, { extension });
  check(names(r, '"extension" has to be "lyncpp" or "lcpp"', 'lyn.json'), `a wrong "extension" is named: ${JSON.stringify(extension)}`, r.out);
  const added = await run(['ui:add', 'Badge', path.join(TMP, 'ext-wrong')]);
  same([added.code, fs.existsSync(path.join(TMP, 'ext-wrong/ui/components/Badge.lyncpp'))], [0, true], 'and the usual one used');
}

// ---------------------------------------------------------------------------------------------------------------------
// New projects and the kit, in the terminal
// ---------------------------------------------------------------------------------------------------------------------
const fresh = name => { const dir = path.join(TMP, name); fs.rmSync(dir, { recursive: true, force: true }); return dir; };
const STARTER = ['Account', 'components/Tickets', 'pages/Dashboard', 'pages/Index', 'pages/Layout', 'pages/Login', 'pages/NotFound', 'pages/Register'];
const KEYS = ['name', 'sources', 'pages', 'components', 'extension', 'public'];
for (const [args, extension] of [[[], 'lyncpp'], [['--ext=lcpp'], 'lcpp'], [['--ext', 'lcpp'], 'lcpp'], [['--ext=lyncpp'], 'lyncpp']]) {
  const dir = fresh('ext-new'), made = await run(['new', dir, ...args]);
  const config = JSON.parse(fs.readFileSync(path.join(dir, 'lyn.json'), 'utf8'));
  same([made.code, files(dir), config.extension, Object.keys(config).slice(0, 6)], [0, STARTER.map(f => `ui/${f}.${extension}`), extension, KEYS], `lyncpp new ${args.join(' ')}`);
  const says = fs.readFileSync(path.join(dir, `ui/pages/Index.${extension}`), 'utf8') + fs.readFileSync(path.join(dir, 'app/boot.cpp'), 'utf8');
  same([...new Set(says.match(/\.(lyncpp|lcpp)\b/g))], [`.${extension}`], 'its texts name the files as they are');
}
for (const args of [['--ext=cpp'], ['--ext=.lcpp'], ['--ext='], ['--ext=../x'], ['--exit=lcpp'], ['--ext']]) {
  const dir = fresh('ext-new-wrong'), made = await run(['new', dir, ...args]);
  same([made.code, fs.existsSync(dir), args[0].startsWith('--ext=') ? made.out.includes(`Unknown extension '${args[0].slice(6)}': Lyn's source files end in .lyncpp or .lcpp`) : made.out.includes('Usage: ')], [1, false, true], `lyncpp new ${args}: ${made.out}`);
}
const mine = fresh('ext-new');
await run(['new', '--ext=lcpp', mine]);
await run(['ui:add', 'Badge', mine]);
fs.writeFileSync(path.join(mine, 'lyn.json'), fs.readFileSync(path.join(mine, 'lyn.json'), 'utf8').replace('"extension": "lcpp"', '"extension": "lyncpp"'));
const second = await run(['ui:add', 'Badge', mine]);
same([second.code, second.out.includes('Badge.lcpp is already there'), files(mine)], [1, true, [...STARTER.map(f => `ui/${f}.lcpp`), 'ui/components/Badge.lcpp'].sort()], 'no second file beside the first');
fs.writeFileSync(path.join(mine, 'lyn.json'), fs.readFileSync(path.join(mine, 'lyn.json'), 'utf8').replace('"extension": "lyncpp"', '"extension": "lcpp"'));

// ---------------------------------------------------------------------------------------------------------------------
// Studio's generators
// ---------------------------------------------------------------------------------------------------------------------
const SHA = 'a'.repeat(40), RAW = `https://raw.githubusercontent.com/some/kit/${SHA}/`, API = 'https://api.github.com/repos/some/kit/';
const CHIP = `${H}\nnamespace app::components {\n\nlyn::Node Chip(const std::string& text) { return <i>{text}</i>; }\n\n}\n`;
github.tell({ [`${API}commits/main`]: [200, JSON.stringify({ sha: SHA })], [`${RAW}components/Chip.lyncpp`]: [200, CHIP], [`${RAW}components/Tag/Tag.lcpp`]: [200, CHIP.replaceAll('Chip', 'Tag')], [`${RAW}components/Chip.cpp`]: [200, CHIP] });
s = await serve(mine, PORT, { env: { ...github.env, LYN_JOBS: 'off' } });
try {
  const studio = async (action, body) => { const a = await ask(s, '/_lyn/studio/api/' + action, { method: body ? 'POST' : 'GET', headers: { 'X-Lyn-Studio': '1', 'Content-Type': 'application/json' }, body: body && JSON.stringify(body) }); return [a.status, a.json?.path ?? a.json?.error ?? a.json]; };
  same((await studio('overview'))[1].framework?.fileExt, '.lcpp', 'Studio shows the ending of the project');
  const installed = async () => (await studio('ui/catalog'))[1].catalog.filter(c => c.installed).map(c => c.name);
  same(await installed(), ['Badge'], 'what is installed');
  same(await studio('ui/add', { name: 'DataTable' }), [200, 'ui/components/DataTable.lcpp'], 'ui/add');
  same((await studio('ui/add', { name: 'DataTable' }))[0], 409, 'which is there then');
  fs.renameSync(path.join(mine, 'ui/components/Badge.lcpp'), path.join(mine, 'ui/components/Badge.lyncpp'));
  same([await installed(), (await studio('ui/add', { name: 'Badge' }))[0]], [['DataTable', 'Badge'], 409], 'also in a file with the other ending');
  same(await studio('ui/add', { name: 'Badge', force: true }), [200, 'ui/components/Badge.lyncpp'], 'Overwrite replaces that file');
  same(await studio('ui/crud', { model: 'Gadget', fields: 'name:string' }), [200, 'ui/pages/Gadgets.lcpp'], 'ui/crud');
  const bundle = (await studio('ui/export', { file: 'ui/components/DataTable.lcpp' }))[1].bundle;
  same([bundle.name, bundle.schema], ['DataTable', 'lyn-ui/v1'], 'ui/export');
  same((await studio('ui/export', { file: 'ui/components/Nothing.lcpp' }))[0], 404, 'of a file that is there');
  fs.unlinkSync(path.join(mine, 'ui/components/DataTable.lcpp'));
  same(await studio('ui/install', { bundle: JSON.stringify(bundle) }), [200, 'ui/components/DataTable.lcpp'], 'ui/install');
  same(await studio('ui/remote/install', { repo: 'some/kit', file: 'components/Chip.lyncpp' }), [200, 'ui/components/Chip.lcpp'], 'the ending of the project counts, not the one in the repository');
  same(await studio('ui/remote/install', { repo: 'some/kit', file: 'components/Tag/Tag.lcpp' }), [200, 'ui/components/Tag.lcpp'], 'a .lcpp file of a repository');
  same((await studio('ui/remote/install', { repo: 'some/kit', file: 'components/Chip.cpp' }))[0], 422, 'another file isn\'t installed');
  same(files(mine), [...STARTER.map(f => `ui/${f}.lcpp`), 'ui/components/Badge.lyncpp', ...['Chip', 'DataTable', 'Tag'].map(f => `ui/components/${f}.lcpp`), 'ui/pages/Gadgets.lcpp'].sort(), 'one file each');
} finally { await s.stop(); }
const whole = await run(['check', mine]);
same(whole.code, 0, `the project with all that: ${whole.out}`);

done('source files of both endings');
