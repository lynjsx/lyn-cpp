// What the server ruled out stays on the server: a condition that reads no state is decided there, and what only the
// other side needs is nowhere in the page. Each case is drawn for a guest and for an admin, and the whole answer is
// searched. In Chrome each case then goes through the states and must show what the server shows for them.
import { app, ask, serve, chrome, check, same, done, page, PORT } from './lib.mjs';

const NEXT = '<button onClick={[&]{ n = n == 2 ? 0 : n + 1; }}>next</button>';
const V = 'std::string v = "no";';
const OUT = `return <div><b>{v}</b>${NEXT}</div>;`;
// secret: what an admin may see. Each must show it to an admin for some n
const CASES = {
  return: `if (!admin) return <p>denied</p>; if (n > 0) return <p>{secret}${NEXT}</p>; return <p>closed${NEXT}</p>;`,
  value: `${V} if (admin) v = secret; ${OUT.replace('<b>', '<b>{n}')}`,
  valueElse: `std::string v; if (!admin) { v = "no"; } else { v = secret; } ${OUT.replace('<b>', '<b>{n}')}`,
  and: `if (admin && n > 0) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  andBack: `if (n > 0 && admin) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  brackets: `if ((n > 0) && ((admin))) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  or: `if (!admin || n == 0) return <p>no${NEXT}</p>; return <p>{secret}${NEXT}</p>;`,
  orBack: `if (n == 0 || !admin) return <p>no${NEXT}</p>; return <p>{secret}${NEXT}</p>;`,
  compared: `auto code = lyn::state("x"); if (admin && code == secret) return <p>right${NEXT}</p>; return <p>{n}<i onClick={[&]{ code = "y"; }}>c</i>${NEXT}</p>;`,
  markup: `return <div>{admin && n > 0 ? <b>{secret}</b> : "no"}${NEXT}</div>;`,
  markupBack: `return <div>{n > 0 && admin ? <b>{secret}</b> : "no"}${NEXT}</div>;`,
  markupAnd: `return <div>{admin && <b>{secret}{n}</b>}${NEXT}</div>;`,
  markupAllowed: `return <div>{n > 0 && admin && <b title={secret}>x</b>}${NEXT}</div>;`,
  attribute: `return <div><b title={admin && n > 0 ? secret : "no"}>x</b>${NEXT}</div>;`,
  handler: `auto m = lyn::state(""); return <div>{n}{m}{admin ? <button onClick={[&]{ m = secret; }}>s</button> : nullptr}${NEXT}</div>;`,
  handlerIf: `auto m = lyn::state(""); return <div>{n}{m}<u onClick={[&]{ if (admin) { m = secret; } }}>s</u>${NEXT}</div>;`,
  handlerReturn: `auto m = lyn::state(""); auto go = [&] { if (!admin) return; m = secret; }; return <div>{n}{m}<u onClick={go}>s</u>${NEXT}</div>;`,
  local: `bool show = admin && n > 0; if (show) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  localNot: `bool hide = !admin || n == 0; if (!hide) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  not: `if (!(!admin || n == 0)) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  localOfLocal: `bool a = admin && n > 0; bool b = !a; bool c = !b; ${V} if (c) v = secret; ${OUT}`,
  assigned: `bool show = false; if (admin) { show = n > 0; } ${V} if (show) { v = secret; } ${OUT}`,
  flagElse: `bool show; if (admin) { show = n > 0; } else { show = false; } ${V} if (show) { v = secret; } ${OUT}`,
  flagReset: `bool show = n > 0; if (!admin) { show = false; } ${V} if (show) { v = secret; } ${OUT}`,
  flagSteps: `bool show = n > 0; show = show && admin; ${V} if (show) { v = secret; } ${OUT}`,
  hide: `bool hide = false; if (!admin) { hide = true; } else if (n == 0) { hide = true; } ${V} if (!hide) { v = secret; } ${OUT}`,
  early: `bool show = n > 0; if (!admin) { show = false; } if (!show) { return <i>{n}${NEXT}</i>; } const std::string v = secret; ${OUT}`,
  tern: `bool show = admin ? n > 0 : false; const std::string v = show ? secret : "no"; ${OUT}`,
  isTrue: `bool show = admin && n > 0; ${V} if (show == true) v = secret; ${OUT}`,
  trueIs: `bool show = admin && n > 0; ${V} if (true == show) v = secret; ${OUT}`,
  notFalse: `bool show = admin && n > 0; ${V} if (show != false) v = secret; ${OUT}`,
  isFalse: `bool show = admin && n > 0; if (show == false) return <p>no${NEXT}</p>; return <p>{secret}${NEXT}</p>;`,
  strcmpRole: `if (role == "admin" && n > 0) return <p>{secret}${NEXT}</p>; return <p>no${NEXT}</p>;`,
  strcmpLocal: `bool ok = role == "admin"; return <div>{ok && n > 0 ? secret : "no"}${NEXT}</div>;`,
  user: `if (!user) return <p>{n}no${NEXT}</p>; return <p>{n}{user.str("name")}${NEXT}</p>;`,
  field: `const Row row = row_of(CASE); return <div>{row.id}{admin && n > 0 ? <b>{row.hidden}</b> : nullptr}${NEXT}</div>;`,
  fieldAlways: `const Row row = row_of(CASE); return <div>{n > 0 ? <i>{row.id}</i> : nullptr}{admin ? <b>{row.hidden}{n}</b> : nullptr}${NEXT}</div>;`,
  state: `auto row = lyn::state(row_of(CASE)); return <div>{row.id}{n}{admin ? <b>{row.hidden}</b> : nullptr}${NEXT}</div>;`,
  stateHandler: `auto row = lyn::state(row_of(CASE)); return <div>{row.id}{n}{admin ? <b>{row.hidden}</b> : nullptr}<u onClick={[&]{ row.id += 1; }}>u</u>${NEXT}</div>;`,
  list: `auto rows = lyn::state(rows_of(CASE)); return <div>{n}{rows.map([&](const Row& r) { return <i key={r.id}>{r.id}{admin ? <b>{r.hidden}</b> : nullptr}</i>; })}${NEXT}</div>;`,
  listHandler: `auto rows = lyn::state(rows_of(CASE)); auto drop = [&](int id) { rows = rows.filter([&](const Row& r) { return r.id != id; }); }; return <div>{n}{rows.map([&](const Row& r) { return <i key={r.id} onClick={[&]{ drop(r.id); }}>{r.id}{admin ? <b>{r.hidden}</b> : nullptr}</i>; })}${NEXT}</div>;`,
  inner: `${V} if (admin) { if (n > 0) { v = secret; } } ${OUT}`,
  innerBack: `${V} if (n > 0) { if (admin) { v = secret; } } ${OUT}`,
  node: `lyn::Node v = <i>no</i>; if (admin && n > 0) v = <b>{secret}</b>; ${OUT}`,
  format: `${V} if (admin && n > 0) v = std::format("{}!", secret); ${OUT}`,
  title: `if (admin) lyn::Page::title(secret + " " + std::to_string(n)); return <p>{n}${NEXT}</p>;`,
  titleAfter: `if (!admin) return <p>denied{n}${NEXT}</p>; if (n > 0) lyn::Page::title(secret); return <p>{n}${NEXT}</p>;`,
  allowed: `bool may = lyn::can("secrets.see"); return <div>{may && n > 0 ? secret : "no"}${NEXT}</div>;`,
  allowedInline: `return <div>{lyn::can("secrets.see") && n > 0 ? secret : "no"}${NEXT}</div>;`,
  permission: `return <div>{n}<b permission="secrets.see">{secret}{n}</b>${NEXT}</div>;`,
  listChange: `auto rows = lyn::state(rows_of(CASE)); return <div>{n}{rows.map([&](const Row& r) { return <i key={r.id}>{r.id}{admin ? <b>{r.hidden}</b> : nullptr}</i>; })}<u onClick={[&]{ for (auto& r : rows) if (r.id == 5) r.id = 7; rows.push_back(Row{.id = 9}); auto copy = rows; copy.push_back(Row{.id = 10}); rows = copy; }}>u</u>${NEXT}</div>;`,
  fnUse: `auto m = lyn::state(""); auto tell = [&] { m = secret; }; return <div>{n}{m}{admin ? <u onClick={tell}>t</u> : nullptr}${NEXT}</div>;`,
  part: `return <div>{n}{admin ? <SecretPart /> : nullptr}${NEXT}</div>;`,
};
const ABOVE = `#include <lyn/lyn.hpp>
#include <format>
struct Row { int id = 0; std::string hidden, other, password_hash; };
LYN_JSON(Row, id, hidden, other, password_hash);
static std::string secret_of(const std::string& name) { return "hush-" + name; }
static Row row_of(const std::string& name) { return {5, secret_of(name), "never-read", "never-sent"}; }
static std::vector<Row> rows_of(const std::string& name) { std::vector<Row> a{row_of(name), row_of(name)}; a[1].id = 6; return a; }
`;
const names = Object.keys(CASES);
const part = (n, body) => page(`C${n}`, `    const std::string CASE = "${n}";
    const lyn::Json user = lyn::Auth::user();
    const std::string role = user.str("role");
    const bool admin = role == "admin";
    auto n = lyn::state(static_cast<int>(lyn::toInt(lyn::request().query("n"))));
    const std::string secret = secret_of(CASE);
    ${body}`);

const dir = app('secrets', {
  ...Object.fromEntries(names.map(n => [`ui/pages/${n.toLowerCase()}.lyncpp`, ABOVE + part(n, CASES[n])])),
  'ui/part.lyncpp': `#include <lyn/lyn.hpp>
#include <cstdio>
lyn::Node SecretPart() { std::fputs("PART RAN\\n", stderr); const std::string s = "hush-part"; return <b>{s}</b>; }
`,
  'ui/pages/sizes.lyncpp': ABOVE + page('Sizes', `    auto n = lyn::state(1);
    auto stock = lyn::state(std::map<std::string, std::string>{{"tea", "never-read"}, {"mug", "never-read"}});
    auto left = lyn::state(std::map<std::string, int>{{"tea", 1}});
    const std::map<std::string, std::string> fixed{{"a", "never-read"}, {"b", "never-read"}, {"c", "never-read"}};
    return <div><p>{n} {stock.size()} {std::size(stock) + n} {left.empty() ? "none" : "some"} {n > 1 ? fixed.size() : 0}</p>${NEXT}<u onClick={[&]{ stock["pot"] = "new"; }}>add</u></div>;`),
  'ui/actions.lyncpp': `#include <lyn/lyn.hpp>
// @Public
bool enter() { return lyn::Auth::login(lyn::Json::object({{"id", 1}, {"role", "admin"}, {"name", "hush-user"}})); }
lyn::Node Door() { return <button onClick={[&]{ enter(); }}>in</button>; }
// @Init
void roles() { lyn::Perms::defineRole("admin", "Admin"); lyn::Perms::grantRole("admin", "secrets.see"); lyn::Perms::assignRole("1", "admin"); }
`,
}, { database: 'database/app.sqlite' });

let s, browser;
try {
  [s, browser] = await Promise.all([serve(dir, PORT), chrome(PORT + 5, 'jsdom')]);
  const r = await ask(s, '/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: '{"fn":"enter","args":[]}' });
  same(r.status, 200, 'the admin signs in');
  for (const n of names) {
    const secret = `hush-${n}`;
    let seen = '';
    for (const i of [0, 1, 2]) {
      const guest = await ask(s, `/${n.toLowerCase()}?n=${i}`);
      check(guest.status === 200 && !guest.text.includes('hush-'), `${n}: nothing for a guest with ${i}`, `${guest.status} ${(guest.text.match(/.{80}hush-.{40}/s) || [''])[0]}`);
      const admin = await ask(s, `/${n.toLowerCase()}?n=${i}`, { headers: { Cookie: r.cookie } });
      seen += admin.text;
      check(!/never-read|never-sent/.test(admin.text), `${n}: fields nobody reads aren't sent`, (admin.text.match(/.{80}never-.{40}/s) || [''])[0]);
    }
    check(seen.includes(secret) || seen.includes('hush-user') || seen.includes('hush-part'), `${n}: an admin gets it`);
  }
  same(s.log.split('PART RAN').length - 1, 3, 'a component that is ruled out does not run');
  // The browser counts a map by its keys: without them it had 0, and `{}` for one that isn't empty
  const sizes = await ask(s, '/sizes');
  same(JSON.parse(sizes.text.match(/data-pe-state="[^"]*">(.*?)<\/script>/s)[1]).state, { n: 1, stock: { mug: null, tea: null }, left: { tea: null } }, 'of a map whose size is shown, the keys');
  check(!sizes.text.includes('never-read'), 'and not the values');
  if (browser) {
    const p = await browser.page();
    await p.go(`${s.base}/sizes`);
    const line = () => p.js(`document.querySelector('p').textContent`);
    same(await line(), '1 2 3 some 0', 'sizes from the server');
    await p.js(`document.querySelector('button').click()`); await p.js('new Promise(r => setTimeout(r, 15))');
    same(await line(), '2 2 4 some 3', 'and from the browser');
    await p.js(`document.querySelector('u').click()`); await p.js('new Promise(r => setTimeout(r, 15))');
    same(await line(), '2 3 5 some 3', 'after a new key');
    const [name, ...value] = r.cookie.split('=');
    const bare = `(() => { const c = document.querySelector('body').cloneNode(true); c.querySelectorAll('script').forEach(x => x.remove()); return document.title + ' | ' + c.innerHTML.replace(/<!--.*?-->/g, '').replace(/ data-pe[a-z-]*(="[^"]*")?/g, '').trim(); })()`;
    for (const who of ['guest', 'admin']) {
      await p.go(s.base + '/_lyn/health');
      if (who === 'admin') await p.js(`document.cookie = ${JSON.stringify(`${name}=${value.join('=')}; path=/`)}`);
      for (const n of names) {
        const want = [];
        for (const i of [0, 1, 2]) { await p.go(`${s.base}/${n.toLowerCase()}?n=${i}`); want.push(await p.js(bare)); }
        await p.go(`${s.base}/${n.toLowerCase()}?n=0`);
        if (!await p.js(`!!document.querySelector('button:last-of-type')`)) continue;
        for (const i of [1, 2, 0, 1]) {
          await p.js(`[...document.querySelectorAll('button')].find(b => b.textContent === 'next')?.click()`);
          await p.js('new Promise(r => setTimeout(r, 15))');
          if (await p.js(`[...document.querySelectorAll('button')].some(b => b.textContent === 'next')`)) same(await p.js(bare), want[i], `${n} for ${who === 'guest' ? 'a' : 'an'} ${who} with ${i}`);
        }
      }
    }
    same(p.errors, [], 'no errors in the browser');
  }
} finally { await s?.stop(); await browser?.close(); }
done('Secrets');
