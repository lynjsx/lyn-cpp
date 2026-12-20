// State that the component body gives a value is computed: the same as a variable of C++ there.
// node tests/test_computed_state.mjs
import fs from 'node:fs';
import path from 'node:path';
import { TMP, app, ask, check, done, page, PORT, run, same, serve } from './lib.mjs';

const END = '\n    return <section><p>{level}</p><button onClick={[&]{ count++; }}>{count}</button></section>;';
const index = (first, change) => page('Index', `    auto count = lyn::state(0);\n    ${first}\n    ${change}${END}`);
const file = path.join(TMP, 'computed.lyncpp');
async function js(text) {
  fs.writeFileSync(file, text);
  const r = await run(['compile', file]);
  check(r.code === 0, 'compiles', r.out);
  return r.out.split('/* ========== JavaScript ========== */')[1] || r.out;
}

// ---- The browser code is that of a variable ----
for (const [state, plain] of [
  ['auto level = lyn::state("low");', 'std::string level = "low";'],
  ['std::string level = lyn::state("low");', 'std::string level = "low";'],
  ['auto level = lyn::state<std::string>("low");', 'std::string level = "low";'],
  ['auto level = lyn::state<std::string>();', 'std::string level;'],
]) for (const change of ['if (count > 2) { level = "high"; } else { level = "low"; }', 'if (count > 2) level = "high";', 'switch (count) { case 1: level = "one"; break; default: level += "?"; }']) {
  const computed = await js(index(state, change));
  same(computed, await js(index(plain, change)), `${state} ${change}: the same browser code as ${plain}`);
  check(/function D\(/.test(computed) && !/\$s\.level/.test(computed), 'the browser works it out', computed);
}

// ---- Run in Node: what D gives for another count ----
const D = (await js(index('auto level = lyn::state("low");', 'if (count > 2) level = "high"; else level = "low";'))).match(/function D\([^]*?return \$d\}/)[0];
const level = count => new Function(`${D}; return D({ count: ${count} }, {}).level`)();
same([0, 2, 3, 1].map(level), ['low', 'low', 'high', 'low'], 'the value follows count');

// ---- Nothing in it follows state: the server works it out once ----
const fixed = await js(index('auto level = lyn::state("user");', 'if (lyn::isDev()) level = "developer";'));
check(!/level|function D/.test(fixed), 'the browser knows nothing of it', fixed);

// ---- The page, and what stays on the server ----
const rows = (a, b) => `    auto count = lyn::state(0);
    ${a}
    if (lyn::request().query("who") == "boss") { rows.push_back("SALARY"); rows.push_back("x" + std::to_string(count)); }
    ${b}
    n = count + static_cast<int>(rows.size());
    return <section>{rows.size()}<button onClick={[&]{ count++; }}>{n}</button></section>;`;
const dir = app('computed', {
  'ui/pages/index.lyncpp': page('Index', `    const bool boss = lyn::request().query("who") == "boss";
    auto count = lyn::state(static_cast<int>(lyn::toInt(lyn::request().query("n"))));
    auto level = lyn::state("low");
    auto note = lyn::state("none");
    auto sum = lyn::state(1);
    auto one = lyn::state(One{});
    auto maybe = lyn::state(std::optional<int>());
    if (count > 2) { level = "high"; } else { level = "low"; }
    if (boss) { note = secret("SEC"); if (count > 5) note = secret("MORE "); }
    sum = sum + 4; sum += 2; sum *= 3; sum--;
    if (sum == 20) sum = twice(sum);
    one.name = "Ada";
    maybe = sum;
    static_assert(std::is_same_v<decltype(level), std::string> && std::is_same_v<decltype(sum), int> && std::is_same_v<decltype(one), One>);
    lyn::Page::title(std::to_string(sum));
    return <section><p>{level}|{note}|{sum}|{one.name}|{maybe}</p><button onClick={[&]{ count++; }}>{count}</button></section>;`,
    '#include <optional>\n#include <string>\n#include <type_traits>\nstruct One { std::string name; };\nLYN_JSON(One, name);\nstatic std::string secret(const char *x) { return std::string(x) + "RET"; }\nstatic int twice(int x) { return 2 * x; }'),
  'ui/pages/rows.lyncpp': page('Rows', rows('auto rows = lyn::state(std::vector<std::string>{});', 'auto n = lyn::state(0);'), '#include <string>\n#include <vector>'),
  'ui/pages/plain.lyncpp': page('Plain', rows('std::vector<std::string> rows{};', 'int n = 0;'), '#include <string>\n#include <vector>'),
});
const server = await serve(dir, PORT);
try {
  const at = async q => (await ask(server, `/${q}`)).text;
  const shown = t => t.replace(/<!--.*?-->/g, '').match(/<p>(.*?)<\/p>/)?.[1];
  same(shown(await at('')), 'low|none|40|Ada|40', 'the server draws the values');
  same(shown(await at('?n=3')), 'high|none|40|Ada|40', 'the server draws the other branch');
  same(shown(await at('?n=3&who=boss')), 'high|SECRET|40|Ada|40', 'and what is for some only');
  check((await at('')).includes('<title>40'), 'Page::title takes it');
  check(!(await at('?n=3')).includes('SECRET') , 'the browser gets nothing of a branch that the server leaves out', await at('?n=3'));
  const sent = t => t.match(/data-pe-state="c1">(.*?)<\/script>/)?.[1];
  for (const who of ['', '?who=boss']) {
    const a = await at(`rows${who}`), b = await at(`plain${who}`);
    check(sent(a) && a.replace(/<!--.*?-->/g, '').includes(who ? '>2</button>' : '>0</button>'), 'a list counts', a);
    same(sent(a), sent(b), 'the same values are sent as for ordinary variables');
  }
  check(!(await at('rows')).match(/data-pe-state.*SALARY/), 'and none of what the server leaves out');
} finally { await server.stop(); }
done('Computed state');
