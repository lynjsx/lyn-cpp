// `lyncpp check` names every mistake with its file and line, and says nothing about what is right.
// node tests/test_check.mjs
import { app, check, done, page, run } from './lib.mjs';

const N = '    auto n = lyn::state(1);\n';
const P = (body, above = '', notes = '') => page('Index', N + body, above, notes);
const ONE = 'lyn::Node One() { return <p>1</p>; }\n';
const SAVE = '// @Public\nint save(int a, int b) { return a + b; }\n';
// [file, what the message has to say]. In P the body starts on line 5 (4 is the state), plus the lines above it.
const wrong = {
  'an unknown name in markup': [P('    return <p>{missing}</p>;'), /:5: .*missing/],
  'an unknown name in a handler': [P('    return <p onClick={[&]{ missing = 1; }}>x</p>;'), /:5: There is no missing here/],
  'an unknown name in C++': [P('    int a = missing + 1; (void)a;\n    return <p>x</p>;'), /:5: There is no missing here/],
  'an unknown function in C++': [P('    nothere(1);\n    return <p>x</p>;'), /:5: .*nothere/],
  'an unknown function in markup': [P('    return <p>{nothere(1)}</p>;'), /:5: .*nothere/],
  'an unknown function in a handler': [P('    return <p onClick={[&]{ nothere(); }}>x</p>;'), /:5: .*nothere/],
  'an unknown function of lyn': [P('    return <p>{lyn::nothere(1)}</p>;'), /:5: There is no lyn::nothere/],
  'state without lyn::': [page('Index', '    auto n = state(1);\n    return <p>{n}</p>;'), /:4: Write lyn::state/],
  'a misspelled lyn::state': [page('Index', '    auto n = lyn::stat(1);\n    return <p>{n}</p>;'), /:4: There is no lyn::stat/],
  'an unknown method': [P('    return <p>{n.toUpperCase()}</p>;'), /:5: /],
  'an unknown member in a handler': [P('    auto r = lyn::state(Row{});\n    return <p onClick={[&]{ r.nmae = "x"; }}>{r.name}</p>;', 'struct Row { std::string name; }; LYN_JSON(Row, name);\n'), /:7: .*nmae/],
  'an unknown component': [P('    return <Nope />;'), /:5: There is no component Nope/],
  'an unknown prop': [P('    return <Titled titel="x" />;', 'lyn::Node Titled(const std::string& title = "") { return <p>{title}</p>; }\n'), /:6: <Titled> takes no titel\. Did you mean title/],
  'a prop that is missing': [P('    return <Needs />;', 'lyn::Node Needs(const std::string& title) { return <p>{title}</p>; }\n'), /:6: <Needs> needs title/],
  'a tag that is not closed': [P('    return (<p><b>x</p>);'), /:5: /],
  'an attribute that is not closed': [P('    return (<p class="x>x</p>);'), /:5: /],
  'C++ the compiler refuses': [P('    int x = 1 + ;\n    return <p>x</p>;'), /:5: /],
  'a missing ;': [P('    int x = 1\n    return <p>x</p>;'), /:[56]: /],
  'a misspelled guard': [P('    return <p>x</p>;', '', '// @Permision("a")\n'), /:3: There is no annotation @Permision\. Did you mean @Permission/],
  'an annotation of an earlier version': [P('    return <p>x</p>;', '// @Server\nint f() { return 1; }\n'), /:2: There is no annotation @Server/],
  'a permission nobody has': [P('    return <p>x</p>;', '', '// @Permission("a.b")\n'), /:3: No role has the permission "a\.b"/],
  'a permission nobody has, in C++': [P('    if (lyn::can("c.d")) return nullptr;\n    return <p>x</p>;'), /:5: No role has the permission "c\.d"/],
  'a permission nobody has, on an element': [P('    return <p><b permission="e.f">x</b></p>;'), /:5: No role has the permission "e\.f"/],
  'two components with one name': [P('    return <p>x</p>;', 'lyn::Node Two() { return <p>1</p>; }\nlyn::Node Two() { return <p>2</p>; }\n'), /:3: There is already a Two/],
  'two functions with one name': [P('    return <p>x</p>;', 'static int two() { return 1; }\nstatic int two() { return 2; }\n'), /:3: .*two/],
  'a function without a guard': [P('    return <p onClick={[&]{ save(); }}>x</p>;', 'int save() { return 1; }\n'), /:6: save can't be called from the browser\. Above it, say who may: \/\/ @Public/],
  'a function of C': [P('    return <p onClick={[&]{ std::strlen("x"); }}>x</p>;', '#include <cstring>\n'), /:6: .*strlen/],
  'too few values': [P('    return <p onClick={[&]{ keep(1); }}>x</p>;', SAVE.replace('save', 'keep')), /:7: keep .*2 values.*1/],
  'a value of C++ that a handler changes': [P('    int c = 0;\n    return <p onClick={[&]{ c = 1; }}>{c}</p>;'), /:6: c can't change in the browser.*lyn::state/],
  'a context that C++ changes': [page('Index', '    auto n = lyn::context("n", 1);\n    n = 2;\n    return <p>{n}</p>;'), /:5: n is state/],
  'a live value that C++ changes': [page('Index', '    auto n = lyn::live("n", 1);\n    n++;\n    return <p>{n}</p>;'), /:5: n is state/],
  'state that the body and a handler change': [P('    auto m = lyn::state(0);\n    m = n * 2;\n    return <p onClick={[&]{ m = 1; }}>{m}</p>;'), /:7: state variable "m" is computed in the component body and also changed in an event handler\. Change it in one place/],
  'state that the body and a lambda change': [P('    auto m = lyn::state(0);\n    if (n > 1) m++;\n    auto go = [&] { m += 1; };\n    return <p onClick={go}>{m}</p>;'), /:7: state variable "m" is computed in the component body and also/],
  'a list that the body and a handler change': [P('    auto m = lyn::state(std::vector<int>{});\n    for (int i = 0; i < 2; i++) m.push_back(i);\n    return <p onClick={[&]{ m.clear(); }}>{m}{n}</p>;'), /:7: state variable "m" is computed in the component body and also/],
  'computed state with two first values': [P('    auto m = lyn::state(0, 1);\n    m = n * 2;\n    return <p>{m}</p>;'), /:5: lyn::state takes its first value/],
  'computed state from a function of the server': [P('    auto m = lyn::state(std::string());\n    m = std::getenv(std::to_string(n).c_str());\n    return <p>{m}</p>;'), /:6: m comes from state.*std::getenv\(\) runs on the server only/],
  'a return in a switch on state': [P('    switch (n) { case 1: return <p>one</p>; default: return <p>more</p>; }'), /:5: /],
  'a return in a loop over state': [P('    for (int i = 0; i < n; i++) return <p>one</p>;\n    return <p>none</p>;'), /:5: /],
  'a function of the server on state': [P('    const std::string t = std::getenv(std::to_string(n).c_str());\n    return <p>{t}</p>;'), /:5: t comes from state.*std::getenv\(\) runs on the server only/],
  'a component in what the browser draws': [P('    return <div>{n > 1 ? <One /> : nullptr}</div>;', ONE), /:6: <One> is a component/],
  'a handler that is a value': [P('    return <p onClick={n}>x</p>;'), /:5: onClick needs a lambda/],
  'a handler for a component': [P('    return <One onClick={[&]{ n = 1; }} />;', ONE), /:6: .*can't be given a function/],
  'a server function as handler': [P('    return <p onClick={save}>x</p>;', SAVE), /:7: save runs on the server: write onClick=\{\[&\]\{ save\(\.\.\.\); \}\}/],
  'a change in markup': [P('    return <p>{n = 2}</p>;'), /:5: /],
  'an address that runs as code': [P('    return <a href="javascript:alert(1)">x</a>;'), /:5: href can't go to this address/],
  'text of a script from a value': [P('    return <script>{n}</script>;'), /:5: In <script>/],
  'state inside an expression': [page('Index', '    auto n = 1 + lyn::state(1);\n    return <p>{n}</p>;'), /:4: lyn::state\(\.\.\.\) stands alone/],
  'state of a type the browser does not get': [page('Index', '    auto n = lyn::state(Odd{});\n    return <p>x</p>;', 'struct Odd { int a = 0; };\n'), /:5: .*LYN_JSON/],
  '&& before a Node that is a value': [P('    const lyn::Node a = true && one();\n    return <p>{a}{n}</p>;', 'static lyn::Node one() { return <b>1</b>; }\n'), /:6: Here && would make true or false/],
  'characters changed through a reference': [P('    auto t = lyn::state("abc");\n    return <p onClick={[&]{ for (char& c : t) c = \'x\'; }}>{t}{n}</p>;'), /:6: /],
  'the same @Route twice': [P('    return <p>x</p>;', '// @Route("/x")\nlyn::Node A() { return <p>a</p>; }\n// @Route("/x")\nlyn::Node B() { return <p>b</p>; }\n'), /:\d: .*\/x/],
  'a wrong @RateLimit': [P('    return <p>x</p>;', '', '// @RateLimit(5)\n'), /:3: @RateLimit/],
  'a component as a template': [P('    return <p>x</p>;', 'template <class T> lyn::Node Any(T a) { return <p>{a}</p>; }\n'), /:2: A component can't be a template/],
};
const files = {}, c = {};
Object.entries(wrong).forEach(([what, [text, message]], i) => { if (message) files[`ui/pages/p${i}.lyncpp`] = text.replace('Index', `P${i}`); });
const first = await run(['check', app('check-all', files)]);
const left = {};
const says = (out, i, message) => out.split('\n').some(l => l.includes(`/p${i}.lyncpp:`) && message.test(l.slice(l.indexOf(`/p${i}.lyncpp`) + 8 + String(i).length)));
Object.entries(wrong).forEach(([what, [text, message]], i) => { if (message && !first.out.includes(`/p${i}.lyncpp:`)) left[what] = i; });
// What only the C++ compiler can see comes when the rest is right
for (const [, i] of Object.entries(left)) c[`ui/pages/p${i}.lyncpp`] = files[`ui/pages/p${i}.lyncpp`];
const second = Object.keys(c).length ? await run(['check', app('check-c', c)]) : { out: '', code: 1 };
check(first.code === 1 && second.code === 1, 'mistakes end with 1');
Object.entries(wrong).forEach(([what, [, message]], i) => { if (message) { const own = [first.out, second.out].join('\n').split('\n').filter(l => l.includes(`/p${i}.lyncpp:`)).join('\n'); check(says(first.out, i, message) || says(second.out, i, message), `reports ${what}`, own || 'nothing'); if (process.env.SHOW) console.log(`${what.padEnd(44)} ${own.replace(/^.*\.lyncpp:/gm, '')}`); } });
check(!/\.lyn-cache|gen\//.test(first.out + second.out), 'no message names a generated file', (first.out + second.out).split('\n').filter(l => /\.lyn-cache/.test(l)).slice(0, 3));

// ---- What is right ----
const right = {
  'ui/pages/Index.lyncpp': P('    return <p onClick={[&]{ n = n + 1; }}>{n}</p>;'),
  'ui/pages/Below.lyncpp': page('Below', '    auto list = lyn::live("list", list_of(2), list_of_all);\n    return <p>{list.size()}</p>;') + '// @Public\nstd::vector<int> list_of_all() { return list_of(3); }\nstd::vector<int> list_of(int n) { std::vector<int> l; while (n-- > 0) l.push_back(n); return l; }\n',
  'ui/shop/A.lyncpp': '#include <lyn/lyn.hpp>\nnamespace shop::a { lyn::Node Card() { return <p>shop</p>; } }\n',
  'ui/shop/B.lyncpp': '#include <lyn/lyn.hpp>\nnamespace shop::b { lyn::Node Card() { return <p>other</p>; } }\n',
  'ui/pages/Use.lyncpp': '#include <lyn/lyn.hpp>\nnamespace pages::use {\nusing namespace shop::a;\nlyn::Node Use() { return <div><Card /></div>; }\n}\n',
  'ui/pages/Words.lyncpp': P('    /* a { and a " and <p> in a comment */\n    const std::string t = "a < b && c > d \\" {"; const char q = \'"\'; const bool less = 1 < 2; const auto raw = R"x(<b> " { )x"; (void)q; (void)less; (void)raw;\n    return <p title="it\'s {fine}">{t} it\'s 5 &gt; 4 {"{"}</p>;').replace('Index', 'Words'),
  'ui/pages/Plain.lyncpp': P('    int sum = 0;\n    for (int i = 0; i < 4; i++) { if (i == 2) continue; sum += i; }\n    switch (sum) { case 4: sum = 5; break; default: break; }\n    return <p onClick={[&]{ n = n + 1; }}>{sum} {n}</p>;').replace('Index', 'Plain'),
  // a struct in the file of the function that gives it, under a name that Lyn could have had
  'ui/pages/Loops.lyncpp': P('    int sum = 0;\n    for (int i = 0; i < n; i++) sum += i;\n    if (n > 1) { for (int i = 0; i < 3; i++) sum += i; }\n    std::string t;\n    switch (n) { case 1: t = "one"; break; default: t = "more"; }\n    return <p onClick={[&]{ n++; }}>{sum} {t}</p>;').replace('Index', 'Loops'),
  'ui/pages/Computed.lyncpp': P('    auto m = lyn::state(0);\n    m = n * 2;\n    auto go = [&](int m) { m = m + 1; n = m; };\n    return <p onClick={[&]{ int m = 3; m = 4; go(m); }}>{m}</p>;').replace('Index', 'Computed'),
  'ui/pages/Own.lyncpp': page('Own', '    auto id = lyn::state(0);\n    return <p onClick={[&]{ id = make_it().id; }}>{id}</p>;', 'struct User { int id = 0; };\nLYN_JSON(User, id);\n// @Public\nUser make_it() { return {1}; }\n'),
  'ui/pages/Text.lyncpp': page('Text', '    return <Bar label="Two &quot;words&quot;" />;', 'lyn::Node Bar(const std::string& label) { return <p>{label}</p>; }\n'),
};
const dir = app('check-right', right);
const ok = await run(['check', dir]);
check(ok.code === 0 && ok.out.startsWith('OK'), 'and nothing about what is right', ok.out);
const kit = [...(await run(['ui:list'])).out.matchAll(/^ +([A-Z]\w+)/gm)].map(x => x[1]);
check(kit.length >= 6, 'the kit has components', kit);
for (const name of kit) { const r = await run(['ui:add', name, dir]); check(r.code === 0, `ui:add ${name}`, r.out); }
const all = await run(['check', dir]);
check(all.code === 0, 'the whole kit compiles', all.out);
check((await run(['ui:add', kit[0] || 'x', dir])).code !== 0, 'ui:add leaves a file that exists alone');
// ---- bootstrap.cpp: what it has runs, however it is written; without its function it is an error ----
const boot = text => app('check-boot', { 'ui/pages/Index.lyncpp': right['ui/pages/Index.lyncpp'], 'bootstrap.cpp': `#include <lyn/lyn.hpp>\n#include <cstdio>\n${text}\n` });
for (const [what, head] of Object.entries({ 'with lyn::App&': '(lyn::App& app)', 'without a name': '(lyn::App &)', 'without a parameter': '()', 'over lines': '(\n    lyn::App& app\n)\n' })) {
  const r = await run(['list', boot(`void lyn_app_bootstrap${head} { std::puts("STARTED"); }`)]);
  check(r.code === 0 && r.out.includes('STARTED'), `bootstrap ${what} runs`, r.out);
}
const none = await run(['check', boot('// void lyn_app_bootstrap(lyn::App& app) { }\nvoid start(lyn::App&) { }')]);
check(none.code === 1 && /bootstrap\.cpp:1: This file has no void lyn_app_bootstrap/.test(none.out), 'bootstrap.cpp without its function is an error', none.out);
const shared = await run(['check', boot('int shared(int n) { return n + 1; }')]);
check(shared.code === 0, 'bootstrap.cpp with functions for the pages only is fine', shared.out);
const typo = await run(['check', boot('void lyn_bootstrap() { }')]);
check(typo.code === 1 && /has no void lyn_app_bootstrap/.test(typo.out), 'a name that is almost right is an error', typo.out);
done('Check');
