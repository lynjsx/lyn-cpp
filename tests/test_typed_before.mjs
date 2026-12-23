// What a visitor typed or chose before the page's scripts ran stays, in inputs and textareas inside a block too, when the
// server wrote the field for the value that the state has. A served page, run by pages/typed-before.js in jsdom, which
// has a browser's own rules for fields (`npm ci --ignore-scripts` in tests/pages).
//   node tests/test_typed_before.mjs
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { ROOT, TMP, app, ask, check, done, run, same, serve, PORT } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n';
/** Each input in a block that keeps the server's elements (keep) and in one that builds them again (copy) */
const fields = at => `
  <input id="${at}-text" value={text} onInput={[&](const lyn::Event& e) { text = e.target.value; }} />
  <input id="${at}-search" type="search" value={text} />
  <input id="${at}-email" type="email" value={mail} />
  <input id="${at}-number" type="number" value={num} onInput={[&](const lyn::Event& e) { num = static_cast<int>(lyn::toInt(e.target.value)); }} />
  <input id="${at}-range" type="range" value={num} />
  <input id="${at}-date" type="date" value={day} />
  <input id="${at}-null" value={none} />
  <input id="${at}-false" value={no} />
  <input id="${at}-zero" value={zero} />
  <input id="${at}-true" value={yes} />
  <input id="${at}-free" type="range" />
  <input id="${at}-hidden" type="hidden" value={text} />
  <input id="${at}-file" type="file" />
  <input id="${at}-on" type="checkbox" value={text} checked={yes} onChange={[&](const lyn::Event& e) { yes = e.target.checked; }} />
  <input id="${at}-off" type="checkbox" value={none} checked={no} />
  <input id="${at}-left" type="checkbox" checked={yes} />
  <input id="${at}-alone" type="radio" value={none} checked={yes} />
  <input id="${at}-a" type="radio" name="${at}" value="a" checked={pick == "a"} />
  <input id="${at}-b" type="radio" name="${at}" value="b" checked={pick == "b"} />
  <input id="${at}-c" type="radio" name="${at}" value="c" checked={pick == "c"} />`;
const dir = app('typed-before', {
  'ui/pages/Index.lyncpp': `${H}lyn::Node Index() {
    auto n = lyn::state(0);
    auto open = lyn::state(true);
    auto text = lyn::state("saved");
    auto mail = lyn::state("saved@example.com");
    auto num = lyn::state(5);
    auto day = lyn::state("2026-01-02");
    auto none = lyn::state(lyn::Json());
    auto no = lyn::state(false);
    auto zero = lyn::state(0);
    auto yes = lyn::state(true);
    auto pick = lyn::state("a");
    auto rows = lyn::state(std::vector<int>{1, 2, 3});
    return <form>
      <p id="n">{n}</p>
      <div>{open ? <section>{n}${fields('keep')}<input id="both-keep" type="radio" name="both" checked={pick == "b"} /></section> : nullptr}</div>
      <div>{open ? <section><b>x</b><i>{n}</i>{n >= 0 ? <u>${fields('copy')}<input id="both-copy" type="radio" name="both" checked={pick == "a"} /></u> : nullptr}</section> : nullptr}</div>
      <ul>{rows.map([&](int r) { return <li key={r}><b>{n}</b>{r > 0 ? <u><input id={"row-" + std::to_string(r)} type="radio" name="row" checked={r == zero + 1} /></u> : nullptr}</li>; })}</ul>
    </form>;
}
`,
  'ui/pages/Areas.lyncpp': `${H}lyn::Node Areas() {
    auto open = lyn::state(true);
    auto n = lyn::state(0);
    auto text = lyn::state("saved");
    auto lines = lyn::state("\\n\\nafter two </textarea>");
    auto yes = lyn::state(true);
    return <form>
      <textarea id="plain" value={text}></textarea>
      {open ? <p>{n}<textarea id="in-block" value={text}></textarea><textarea id="lines-block" value={lines}></textarea><textarea id="yes-block" value={yes}></textarea></p> : nullptr}
      <textarea id="lines" value={lines}></textarea>
      <textarea id="yes" value={yes}></textarea>
      <textarea id="own">{"\\nown </b>"}</textarea>
      <input id="field" value={yes} />
      <button id="more" type="button" onClick={[&] { n++; }}>+</button>
    </form>;
}
`,
});
const s = await serve(dir, PORT);
/** The page with its scripts in it instead of their addresses */
async function whole(url) {
  const r = await ask(s, url);
  same(r.status, 200, `${url} is served`);
  let html = r.text;
  for (const [tag, src] of [...html.matchAll(/<script[^>]*\ssrc="([^"]*)"[^>]*><\/script>/g)]) {
    const js = await ask(s, src.replaceAll('&amp;', '&'));
    same(js.status, 200, src);
    html = html.replace(tag, () => `<script>${js.text.replaceAll('</script', '<\\/script')}</script>`);
  }
  return html;
}
let index, areas;
try { index = await whole('/'); areas = await whole('/areas'); } finally { await s.stop(); }
check(/<input id="keep-text"[^>]* value="saved"/.test(index) && !/<script[^>]*\ssrc=/.test(index), 'the server fills the inputs in, and all scripts are in the page', index.slice(0, 1500));
check(areas.includes('id="field" value="1"'), 'value={true} is the text 1', areas);

const jsdom = path.join(ROOT, 'tests/pages/node_modules/jsdom');
if (!fs.existsSync(jsdom)) {
  check(!process.env.CI, 'CI has jsdom (npm ci --ignore-scripts in tests/pages)');
  console.log('  no jsdom here: LEFT OUT (npm ci --ignore-scripts in tests/pages)');
} else {
  fs.writeFileSync(path.join(TMP, 'typed-before.html'), index);
  for (const name of ['untouched', 'typed', 'reported', 'chosen', 'anotherState', 'anotherChoice', 'chosenFile']) {
    const r = await run([path.join(ROOT, 'tests/pages/typed-before.js'), path.join(TMP, 'typed-before.html'), name], { bin: process.execPath });
    same(r.out.trim(), `${name}: ok`, `typed before the start: ${name}`);
  }
  fs.rmSync(path.join(TMP, 'typed-before.html'));

  // textareas: as the server sent them, and once the page's scripts ran
  const { JSDOM } = createRequire(import.meta.url)(jsdom);
  const code = [], page = areas.replace(/<script(?![^>]*\bsrc=)([^>]*)>([^]*?)<\/script>/g, (all, attrs, js) => { if (/type="(?!text\/javascript|module)/.test(attrs)) return all; code.push(js); return ''; });
  const open = () => { const w = new JSDOM(page, { url: 'http://localhost/areas', runScripts: 'outside-only' }).window; Object.assign(w, { matchMedia: () => ({ matches: false, addEventListener() {} }), scrollTo() {} }); return w; };
  const start = async w => { for (const js of code) w.eval(js); if (w.document.readyState === 'loading') await new Promise(r => w.document.addEventListener('DOMContentLoaded', r)); await new Promise(r => setTimeout(r, 5)); };
  const all = w => Object.fromEntries([...w.document.querySelectorAll('textarea')].map(t => [t.id, t.value]));
  const SAVED = { plain: 'saved', 'in-block': 'saved', 'lines-block': '\n\nafter two </textarea>', 'yes-block': '1', lines: '\n\nafter two </textarea>', yes: '1', own: '\nown </b>' };
  let w = open();
  same(all(w), SAVED, 'the served textareas have their whole text');
  await start(w);
  same(all(w), SAVED, 'also after the start');
  w = open();
  for (const id of ['plain', 'in-block', 'lines-block', 'yes-block']) w.document.getElementById(id).value = 'typed';
  await start(w);
  same(all(w), { ...SAVED, plain: 'typed', 'in-block': 'typed', 'lines-block': 'typed', 'yes-block': 'typed' }, 'what was typed before the start stays');
  w.document.getElementById('more').dispatchEvent(new w.Event('click', { bubbles: true }));
  await new Promise(r => setTimeout(r, 20));
  same(w.document.getElementById('in-block').value, 'saved', 'the next time that block is drawn it shows the state');
}
done('Typed before the start');
