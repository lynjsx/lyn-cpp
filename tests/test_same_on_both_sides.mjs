// What the server draws and what the browser draws must be the same HTML. The browser only touches what changed, so
// comparing after a click says nothing about the rest. Here the whole part goes away and comes back: two clicks on
// a toggle, and then every expression in it was worked out by the browser.   node tests/test_same_on_both_sides.mjs
import { app, ask, serve, chrome, check, same, done, page, PORT } from './lib.mjs';

// Names of state: see FIELDS
const EXPRESSIONS = [
  // numbers
  'num', 'dec', 'neg', 'big', 'num + 1', 'num * dec', 'num / 3', '10 / 4', '10 / 4.0', '-7 / 2', '-7 % 3', 'num - 100', '0.1 + 0.2', '7 % 4', '-num', '+num', '~num', '(num + 2) / 2', 'big / 1000', 'big % 10', 'big + 1', 'num / 2.0', '1.0', '1.50', '1e21', '0.000001', '0.0000001', '1234567890123',
  'num & 3', 'num | 8', 'num ^ 2', '1 << num', 'big >> 3', "'a' + 1", "char('a' + num)", "letter", "letter == 'x' ? 1 : 2", "letter - 'a'", "static_cast<int>(letter)", 'int(dec)', 'static_cast<int>(neg)', '(int)3.99', 'double(num) / 2', 'static_cast<double>(num) / 2', 'int64_t(dec * 10)', 'unsigned(num)',
  'count - 8 > 5 ? "wraps" : "no"', 'num < count ? 1 : 2', '-1 < count ? "less" : "C++ says no"', 'words.size() - 1', 'empty.size() - 1 > 5 ? "wraps" : "no"', 'half / 2', 'half * 3', 'ratio()',
  // yes and no
  'num == 7 ? "yes" : "no"', 'num != 7 ? 1 : 2', 'num > 3 && dec < 5 ? 1 : 2', 'num == 1 || num == 7 ? 1 : 2', '!(num == 7) ? 1 : 2', '!num ? 1 : 2', 'num ? 1 : 2', 'dec ? 1 : 2', 'on ? "on" : "off"', 'on', 'num >= 7 && on ? "both" : "no"', 'not on ? 1 : 2', 'on and num > 3 ? 1 : 2', 'on or false ? 1 : 2',
  // text
  'text', 'empty', 'utf', 'text + "!"', '"a" + empty + "b"', "text + '!'", 'text == "Tea & <b>cup</b>" ? "same" : "other"', 'text != empty ? 1 : 2', 'text < utf ? 1 : 2', 'text.size()', 'utf.size()', 'utf.length()', 'empty.empty() ? "empty" : "full"', 'text[0]', 'text.at(1)', 'text.front()', 'text.back()', 'text.substr(0, 3)', 'text.substr(4)', 'utf.substr(0, 4)',
  'text.find("cup")', 'text.find("nope") == std::string::npos ? "no" : "yes"', 'text.rfind("b")', 'text.starts_with("Tea") ? 1 : 0', 'text.ends_with(">") ? 1 : 0', 'text.compare("Tea") > 0 ? 1 : 0', 'std::string("x") + "y"', 'std::string(3, \'z\')', 'std::to_string(num)', 'std::to_string(dec)', 'std::to_string(0.0078125)', 'std::to_string(1.0 / 3)', 'std::to_string(on)', 'std::to_string(big)', 'std::stoi("12px")', 'std::stod("1.5kg")', 'std::stoi(digits) + 1',
  'lyn::upper(text)', 'lyn::upper(utf)', 'lyn::lower(text)', 'lyn::trim("  x ")', 'lyn::replace(text, "b", "i")', 'lyn::split("a,b,,c", ",").size()', 'lyn::join(words)', 'lyn::join(words, "+")', 'lyn::slice(text, -4)', 'lyn::slice(text, 1, 3)', 'lyn::initials("Ana de la Cruz")', 'lyn::urlEncode(text)', 'lyn::toInt("12px")', 'lyn::toInt("x", -1)', 'lyn::toDouble("2.5")', 'std::toupper(letter)', 'char(std::toupper(letter))', 'std::isdigit(digits[0]) ? 1 : 0', 'std::isalpha(\'7\') ? 1 : 0',
  // std::format, money
  'std::format("{} of {}", num, text)', 'std::format("{:.2f}", dec)', 'std::format("{:.1f}|{:.0f}|{:.0f}", 0.25, 2.5, 3.5)', 'std::format("{:>5}|{:<5}|{:^5}|{:05}", num, num, num, num)', 'std::format("{0}-{1}-{0}", "a", "b")', 'std::format("{:x} {:#x} {:b} {:X}", 255, 255, 5, 255)', 'std::format("{:*^9}", words[0])', 'std::format("{{{}}}", on)', 'std::format("{:+}", num)', 'std::format("{}", dec)', 'std::format("{:8.3f}|", neg)', 'std::format("{:.2}", text)', "std::format(\"{}\", letter)",
  'lyn::Fmt::money(dec)', 'lyn::Fmt::money(1234567.5, "€")', 'lyn::Fmt::money(-3)', 'lyn::Fmt::money(1.005)', 'lyn::Fmt::money(-0.001)', 'lyn::Fmt::moneyCents(123456)', 'lyn::Fmt::fixed(2.005)', 'lyn::Fmt::fixed(dec, 1)', 'lyn::Fmt::fixed(2.5, 0)', 'lyn::Fmt::count(1234567)', 'lyn::Fmt::count(-1234)',
  // <cmath>, <algorithm>
  'std::round(2.5)', 'std::round(-2.5)', 'std::lround(2.4)', 'std::floor(neg)', 'std::ceil(2.1)', 'std::trunc(neg)', 'std::sqrt(16.0)', 'std::pow(2, 10)', 'std::abs(neg)', 'std::abs(-3)', 'std::fmod(7.5, 2)', 'std::hypot(3, 4)', 'std::max(1, num)', 'std::min(1, num)', 'std::max({1, 9, 3})', 'std::clamp(num, 1, 5)',
  'std::accumulate(list.begin(), list.end(), 0)', 'std::accumulate(list.begin(), list.end(), 1, [](int a, int b) { return a * b; })', 'std::accumulate(parts.begin(), parts.end(), 0.0)', 'std::accumulate(parts.begin(), parts.end(), 0)', 'std::count(list.begin(), list.end(), 3)', 'std::count_if(list.begin(), list.end(), [](int x) { return x > 1; })', 'std::ranges::count_if(list, [](int x) { return x > 1; })', 'std::any_of(list.begin(), list.end(), [&](int x) { return x > num; }) ? 1 : 0', 'std::ranges::all_of(list, [](int x) { return x > 0; }) ? 1 : 0',
  '*std::max_element(list.begin(), list.end())', '*std::ranges::min_element(list)', 'std::find(list.begin(), list.end(), 1) - list.begin()', 'std::find(list.begin(), list.end(), 99) == list.end() ? "none" : "there"', '*(list.begin() + 2)', 'std::distance(list.begin(), list.end())', 'std::ranges::find_if(rows, [](const Row& r) { return r.n == 2; })->s', '*std::next(list.begin())',
  // containers
  'list.size()', 'list[1]', 'list.at(2)', 'list.front()', 'list.back()', 'list.empty() ? 1 : 2', 'words[2]', 'words[0] + words[1]', 'rows[0].s', 'rows[1].n * 2', 'rows.size()', 'stock.at("mug")', 'stock.count("tea")', 'stock.contains("pot") ? 1 : 0', 'stock.size()', 'stock.find("tea")->second', 'stock.find("x") == stock.end() ? "no" : "yes"', 'byId.at(10)', 'tags.count("a")', 'tags.size()', 'pairs[0].first + std::to_string(pairs[0].second)', 'list == std::vector<int>{3, 1, 2} ? "same" : "other"', 'rows[0] == rows[0] ? 1 : 0',
  'maybe.has_value() ? 1 : 0', 'maybe ? *maybe : 0', 'maybe.value_or(0)', 'nothing.value_or(42)', 'nothing ? "some" : "none"', '!nothing ? "none" : "some"', 'one.tags.size()', 'one.s', 'one.n + 1', 'Row{.n = 5, .s = "five"}.s', 'Row{}.n', 'std::pair<int, int>{3, 4}.second', 'lyn::sum(list)', 'lyn::sum(rows, [](const Row& r) { return r.n; })', 'lyn::range(3).size()', 'lyn::join(lyn::map(list, [](int x) { return std::to_string(x * 2); }), " ")', 'lyn::filter(list, [](int x) { return x > 1; }).size()', 'lyn::sorted(list)[0]', 'lyn::reversed(list)[0]', 'lyn::slice(list, 1).size()', 'lyn::sorted(rows, [](const Row& a, const Row& b) { return a.s > b.s; })[0].s',
  // lyn::Json
  'json["name"]', 'json["missing"]', 'json["deep"]["x"]', 'json.str("name")', 'json.str("missing", "none")', 'json.integer("zero")', 'json.num("price") * 2', 'json.flag("t") ? 1 : 0', 'json.flag("f") ? 1 : 0', 'json["nul"].isNull() ? "null" : "not"', 'json["tags"].size()', 'json["tags"][1]', 'json["tags"].join("-")', 'json.has("zero") ? 1 : 0', 'json["zero"] ? 1 : 0', 'json["name"] ? 1 : 0', 'json["name"] == "Ada" ? 1 : 0', 'json["price"]', 'json["t"]', 'json["t"].asStr()', 'json["price"].asInt()', 'json.integer("text")', 'json["tags"].stringify()', 'json.keys().size()', 'lyn::sumValues(order)', 'lyn::join(order.keys())', 'lyn::Json::object({{"a", num}})["a"]', 'lyn::Json::parse("[1,2]")->size()', 'json["tags"].map([](const lyn::Json& x) { return "#" + x.asStr(); }).size()',
  // names from outside
  'server', 'server + std::to_string(num)', 'doubled(7)', 'shout("hey")', 'LIMIT', 'limit + num', 'role', 'num > 5 ? server : "x"', 'triple(num)', 'label(num)', 'num > 5 ? (dec > 5 ? "a" : "b") : "c"', 'total', 'best', 'joined', 'Color::Green == color ? "green" : "other"',
];
const MARKUP = [
  '<p title={num == 7 ? nullptr : "x"} class={num == 8 ? nullptr : "y"}>{num == 7 ? nullptr : "x"}</p>', '<p title={role == "admin" ? nullptr : "x"} class={role == "x" ? nullptr : "y"}>{role == "admin" ? nullptr : "x"}</p>',
  '<p>{num}{" "}{text}</p>', '<p title={text} class={num == 7 ? "on" : "off"}>x</p>', '<p hidden={num == 7}>x</p>', '<p hidden={num == 8}>x</p>',
  '<input type="text" value={text} disabled={num > 100} required />', '<input type="checkbox" checked={num == 7} />', '<a href={url}>bad</a>', '<a href={"/x?q=" + lyn::urlEncode(text)}>ok</a>',
  '<ul>{list.map([&](int x, int i) { return (<li class={"n" + std::to_string(i)}>{x}{i == 0 ? <b>first</b> : nullptr}</li>); })}</ul>', '<table><tbody>{rows.map([&](const Row& r) { return (<tr key={r.n}><td>{r.n}</td><td>{r.s}</td></tr>); })}</tbody></table>',
  '<ul>{rows.map([&](const auto& r) { if (r.n == 1) return (<li>first</li>); const int twice = r.n * 2; return (<li>{twice} {r.s}</li>); })}</ul>', '<ul>{stock.map([&](const auto& kv) { return (<li>{kv.first}: {kv.second}</li>); })}</ul>', '<ul>{json["tags"].map([&](const auto& x) { return (<li>{x}</li>); })}</ul>', '<ul>{lyn::filter(rows, [&](const Row& r) { return r.n > 1; }).map([&](const Row& r) { return (<li>{r.s}</li>); })}</ul>',
  '<ul>{stock.map([&](const auto& kv) { const auto& [name, left] = kv; return (<li>{name} {left}</li>); })}</ul>',
  '<p>{num == 7 && <u>seven</u>}</p>', '<p>{num == 7 ? <b>a</b> : <i>b</i>}</p>', '<p>a{nullptr}b{""}c{false}{true}</p>', '<p>&amp; &lt; &copy; “x”</p>', '<><b>1</b><i>2</i></>', '<p style={"width:" + std::to_string(num) + "px"}>w</p>',
  '<select value={pick}><option value="a">A</option><option value="b">B</option></select>', '<p data-n={num} aria-hidden={num == 7 ? "true" : "false"}>d</p>', '<textarea value={text}></textarea>',
  '<p>{/* a comment */}x</p>', '<p>{list}</p>', '<p>{words}</p>', '<p>{maybe}{nothing}</p>', '<p>{server}</p>', '<p>{role == "admin" ? <b>{server}</b> : "no"}</p>', '<p>{[&] { int n = 0; for (int x : list) n += x; return n; }()}</p>',
];
const FIELDS = `    auto show = lyn::state(1);
    auto text = lyn::state("Tea & <b>cup</b>");
    auto utf = lyn::state("ñandú café");
    auto empty = lyn::state("");
    auto digits = lyn::state("42");
    auto num = lyn::state(7);
    auto count = lyn::state<unsigned>(7);
    auto letter = lyn::state('x');
    auto dec = lyn::state(2.50);
    auto neg = lyn::state(-3.5);
    auto half = lyn::state(5);
    auto on = lyn::state(true);
    auto big = lyn::state(123456789012345LL);
    auto url = lyn::state("javascript:alert(1)");
    auto pick = lyn::state("b");
    auto list = lyn::state(std::vector<int>{3, 1, 2});
    auto parts = lyn::state(std::vector<double>{0.6, 0.7, 1.5});
    auto words = lyn::state(std::vector<std::string>{"ab", "cd", "<e>"});
    auto rows = lyn::state(std::vector<Row>{{1, "<a>", {}}, {2, "two", {"x"}}});
    auto one = lyn::state(Row{9, "nine", {"p", "q"}});
    auto stock = lyn::state(std::map<std::string, int>{{"tea", 4}, {"mug", 2}});
    auto byId = lyn::state(std::map<int, std::string>{{10, "ten"}, {9, "nine"}});
    auto tags = lyn::state(std::set<std::string>{"b", "a"});
    auto pairs = lyn::state(std::vector<std::pair<std::string, int>>{{"p", 1}});
    auto maybe = lyn::state(std::optional<int>(5));
    auto nothing = lyn::state(std::optional<int>());
    auto json = lyn::state(*lyn::Json::parse(R"({"name":"Ada","deep":{"x":4},"zero":0,"price":2.5,"t":true,"f":false,"nul":null,"text":"12px","tags":["a","b"]})"));
    auto order = lyn::state(*lyn::Json::parse(R"({"b":1,"2":5,"1":3})"));
    auto color = lyn::state(Color::Green);
    const std::string server = "from <C++>";
    const std::string role = "admin";
    const int limit = 5;
    auto triple = [](int x) { return x * 3; };
    auto label = [&](int x) -> std::string { if (x > limit) return "above " + std::to_string(num); return "below"; };
    auto ratio = [&] { return num / half; };
    double total = 0;
    for (const auto& p : parts) total += p;
    int best = 0;
    for (size_t i = 0; i < list.size(); i++) { if (list[i] > best) best = list[i]; else continue; }
    std::string joined;
    for (const auto& [name, left] : stock) { joined += name; joined += '='; joined += std::to_string(left) + ";"; }`;
const ABOVE = `#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <vector>
enum class Color { Red, Green };
struct Row { int n = 0; std::string s; std::vector<std::string> tags; bool operator==(const Row&) const = default; };
LYN_JSON(Row, n, s, tags);
constexpr int LIMIT = 12;
static int doubled(int n) { return n * 2; }
static std::string shout(const std::string& t) { return t + "!"; }
`;

// A condition on the state, in every form: the server draws it for ?n=0, 1, 2 and the browser gets there from n=0
const NEXT = '<button onClick={[&]{ n = n == 2 ? 0 : n + 1; }}>next</button>';
const VIEWS = {
  IfReturn: `if (n == 1) return <div><b>one</b>${NEXT}</div>;\n return <div><i>{n}</i>${NEXT}</div>;`,
  IfBraces: `if (n == 1) {\n return (<div><b>one</b>${NEXT}</div>);\n }\n return (<div><i>{n}</i>${NEXT}</div>);`,
  IfElse: `if (n > 0) { return <div><b>{n}</b>${NEXT}</div>; } else { return <p>none ${NEXT}</p>; }`,
  ElseIf: `if (n == 0) return <div>zero${NEXT}</div>; else if (n == 1) return <p>one${NEXT}</p>; else return <h3>two${NEXT}</h3>;`,
  Assigned: `std::string t = "small"; int d = n * 10; if (d > 5) t = "big"; return <div>{d} {t}${NEXT}</div>;`,
  AssignedElse: `std::string t; if (n > 1) { t = "big"; } else { t = "small"; } return <div class={t}>{t}${NEXT}</div>;`,
  Derived: `const auto d = n * 10; if (d > 5) { return <div>{d}${NEXT}</div>; } return <p>low ${NEXT}</p>;`,
  Sum: `double sum = 1.5; if (n >= 1) sum += 2; if (n >= 2) { sum = sum * 2; } return <div>{sum}${NEXT}</div>;`,
  Flag: `bool ready = n == 1; const bool notReady = !ready; if (notReady) return <p>wait${NEXT}</p>; return <p>{ready ? "ready" : "?"}${NEXT}</p>;`,
  Fragment: `if (n == 1) return <><b>one</b>${NEXT}</>; return <><i>{n}</i>${NEXT}</>;`,
  Nothing: `if (n == 1) return <div>one${NEXT}</div>; return <div>{n == 2 ? <b>two</b> : nullptr}${NEXT}</div>;`,
  Nested: `return <div>{n == 0 ? <p>{n == 0 ? <b>in</b> : <i>out</i>}</p> : <u>{"n" + std::to_string(n)}</u>}${NEXT}</div>;`,
  NestedIf: `std::string t = "a"; if (n > 0) { if (n > 1) t = "c"; else t = "b"; } return <div>{t}${NEXT}</div>;`,
  Handler: `std::string t = "low"; if (n > 1) t = "high"; auto seen = lyn::state(""); return <div>{n}<u>{seen}</u><button onClick={[&]{ seen += t[0]; n = n == 2 ? 0 : n + 1; }}>next</button></div>;`,
  Node: `lyn::Node inner = <i>{n}</i>; if (n == 1) inner = <b>one</b>; return <div>{inner}${NEXT}</div>;`,
  Format: `const auto t = std::format("{} has {} ({:.2f})", "Ada", n, n / 4.0); return <p>{t}${NEXT}</p>;`,
  Division: `const int half = (n + 5) / 2; return <p>{half} {(n + 5) % 3}${NEXT}</p>;`,
  Ternary: `const std::string t = n == 1 ? "one" : "other"; return <p class={t}>{t}${NEXT}</p>;`,
  Optional: `std::optional<std::string> t; if (n > 0) t = "n" + std::to_string(n); if (t) return <p>{*t} {t->size()}${NEXT}</p>; return <p>none${NEXT}</p>;`,
  Init: `if (const auto twice = n * 2; twice > 2) return <p>{twice}${NEXT}</p>; return <p>low${NEXT}</p>;`,
  Loop: `std::vector<std::string> l; for (int i = 0; i <= n; ++i) l.push_back("i" + std::to_string(i)); return <ul>{l.map([&](const auto& x) { return <li>{x}</li>; })}<li>${NEXT}</li></ul>;`,
  Bound: `const auto [a, b] = std::pair<int, std::string>{n, "b" + std::to_string(n)}; return <p>{a}{b}${NEXT}</p>;`,
  Lambda: `auto name = [&](int x) { switch (x) { case 0: return "zero"; case 1: return "one"; default: return "many"; } }; return <p>{name(n)}${NEXT}</p>;`,
  Erase: `std::vector<int> l{0, 1, 2, 3}; l.erase(std::remove_if(l.begin(), l.end(), [&](int x) { return x == n; }), l.end()); std::sort(l.begin(), l.end(), std::greater<int>()); return <p>{l}${NEXT}</p>;`,
  Function: `auto go = [&] { n = n == 2 ? 0 : n + 1; };\n return <div>{n}<button onClick={go}>next</button></div>;`,
  // state that the body gives a value is a variable like the ones above
  StateIfElse: `auto t = lyn::state("low"); if (n > 1) { t = "high"; } else { t = "low"; } return <div class={t}>{t} {t.size()}${NEXT}</div>;`,
  StateFirst: `std::string t = lyn::state("low"); if (n > 1) t = "high"; return <div>{t}${NEXT}</div>;`,
  StateChain: `auto a = lyn::state(0); a = n * 2; auto b = lyn::state<std::string>("small"); if (a > 2) { b = "big"; } auto c = lyn::state<double>(1); c += a / 4.0; c++; return <p>{a} {b} {c}${NEXT}</p>;`,
  StateTypes: `auto d = lyn::state<double>(7); if (n) d = d / 2; auto i = lyn::state(7); if (n) i = i / 2; auto u = lyn::state<std::string>(); u += 'a'; if (n == 1) u += "b"; return <p>{d} {i} {u}${NEXT}</p>;`,
  StateMixed: `auto fixed = lyn::state(1); fixed = fixed + 1; if (fixed == 2) fixed += 5; auto t = lyn::state(fixed); t = n + fixed; return <p>{fixed} {t}${NEXT}</p>;`,
  StateFromState: `auto t = lyn::state(n * 10); if (t > 10) t = 5; return <p>{t}${NEXT}</p>;`,
  StateLists: `auto list = lyn::state(std::vector<int>{3}); for (int i = 0; i < n; i++) list.push_back(i); std::sort(list.begin(), list.end()); auto m = lyn::state(std::map<std::string, int>{}); m["x"] = n; return <ul>{list.map([&](int x) { return <li>{x}</li>; })}<li>{m.at("x")}</li>${NEXT}</ul>;`,
  StateReturn: `auto t = lyn::state(false); t = n == 1; if (t) return <p>one${NEXT}</p>; return <p>{t ? "?" : "other"}${NEXT}</p>;`,
  StateAfter: `if (n == 1) return <p>one${NEXT}</p>; auto t = lyn::state("a"); t = "n" + std::to_string(n); return <p>{t}${NEXT}</p>;`,
  WhileLoop: `int i = 0, s = 0; while (true) { if (++i > n + 2) break; s += i; } return <p>{s}${NEXT}</p>;`,
};

// Rows of a value of the server, each with a handler: the browser draws them again when it takes over
const CHAINS = ['people', 'lyn::slice(people, 0, 2)', 'people.slice(0, 2).filter([](const auto& x) { return x.n > 1; })', 'people.filter([](const auto& x) { return x.n != 2; })', 'box.people', 'box.people.slice(1)', '(many ? people : box.people)'];

const dir = app('same', {
  'ui/pages/chains.lyncpp': page('Chains', `    const std::vector<Person> people{{1, "Ada"}, {2, "Bo"}, {3, "Cy"}};
    const Box box{people};
    const bool many = people.size() > 2;
    auto got = lyn::state("");
    return (<main><u>{got}</u>${CHAINS.map(c => `<section>{${c}.map([&](const Person& p) { return <button key={p.n} onClick={[&]{ got = p.s; }}>{p.s}</button>; })}</section>`).join('\n')}</main>);`, `struct Person { int n; std::string s; };
LYN_JSON(Person, n, s);
struct Box { std::vector<Person> people; };`),
  'ui/pages/index.lyncpp': page('Index', `${FIELDS}
    return (<main>
        <button id="toggle" onClick={[&]{ show = !show; }}>toggle</button>
        {show ? (<div id="all">
${EXPRESSIONS.map(e => `            <p>{${e}}</p>`).join('\n')}
${MARKUP.map(m => `            <section>${m}</section>`).join('\n')}
        </div>) : nullptr}
    </main>);`, ABOVE),
  'ui/pages/views.lyncpp': page('Views', `    return (<main>${Object.keys(VIEWS).map(v => `<section id="${v}"><V${v} /></section>`).join('\n')}</main>);`),
  'ui/views.lyncpp': '#include <algorithm>\n#include <format>\n#include <functional>\n' + Object.entries(VIEWS).map(([n, body]) => page(`V${n}`, `    auto n = lyn::state(static_cast<int>(lyn::toInt(lyn::request().query("n"))));\n    ${body}`)).join('\n'),
});

// The markup without the marks by which the browser code finds its places
// (what is in a field the browser keeps as a property, so that counts and not the attribute)
const BARE = `(e => { const c = e.cloneNode(true); c.querySelectorAll('input').forEach(x => { if (x.type === 'checkbox') x.toggleAttribute('checked', x.checked); else { const v = x.value; x.removeAttribute('value'); x.setAttribute('value', v); } }); c.querySelectorAll('script').forEach(x => x.remove()); return c.innerHTML.replace(/<!--.*?-->/g, '').replace(/ data-pe[a-z-]*(="[^"]*")?/g, ''); })`;

let server, browser;
try {
  [server, browser] = await Promise.all([serve(dir, PORT), chrome(PORT + 5)]);
  if (!browser) console.log('  no Chrome on this computer: only checked that the pages compile and are drawn');
  else {
    const p = await browser.page();
    await p.go(server.base + '/');
    const rows = `[...document.querySelectorAll('#all > *')].map(${BARE})`;
    const drawn = await p.js(rows);
    same(drawn.length, EXPRESSIONS.length + MARKUP.length, 'the server draws every row');
    await p.js(`document.querySelector('#toggle').click()`);
    await p.until(`!document.querySelector('#all')`, 'the part goes away');
    await p.js(`document.querySelector('#toggle').click()`);
    await p.until(`document.querySelector('#all')`, 'the part comes back');
    const again = await p.js(rows);
    [...EXPRESSIONS, ...MARKUP].forEach((e, i) => same(again[i], drawn[i], `browser and server agree on ${e}`));
    if (process.env.SHOW) [...EXPRESSIONS, ...MARKUP].forEach((e, i) => console.log(`${e.padEnd(60)} ${drawn[i]}`));
    same(p.errors.splice(0), [], 'no errors in the browser');

    await p.go(`${server.base}/chains`);
    const raw = (await ask(server, '/chains')).text.match(/<main.*<\/main>/s)[0].split('<section').slice(1).map(x => [...x.matchAll(/<button[^>]*>([^<]*)/g)].map(m => m[1]).join(' '));
    const live = await p.js(`[...document.querySelectorAll('main > section')].map(s => [...s.querySelectorAll('button')].map(b => b.textContent).join(' '))`);
    CHAINS.forEach((c, i) => { check(raw[i] !== '', `${c} has rows`); same(live[i], raw[i], `${c}.map(...) stays when the browser takes over`); });
    for (let i = 0; i < CHAINS.length; i++) same(await p.js(`(async () => { const b = [...document.querySelectorAll('main > section')[${i}].querySelectorAll('button')].pop(); b.click(); await new Promise(r => setTimeout(r, 30)); return document.querySelector('u').textContent === b.textContent; })()`), true, `${CHAINS[i]}: the handler of a row knows its row`);
    same(p.errors.splice(0), [], 'no errors in the browser');

    const seen = `Object.fromEntries([...document.querySelectorAll('main > section')].map(s => [s.id, ${BARE}(s)]))`;
    const byServer = [];
    for (const n of [0, 1, 2]) { await p.go(`${server.base}/views?n=${n}`); byServer.push(await p.js(seen)); }
    for (const v of Object.keys(VIEWS)) check(new Set(byServer.map(s => s[v])).size > 1, `${v} changes with the state`, byServer.map(s => s[v]));
    await p.go(`${server.base}/views?n=0`);
    for (const n of [1, 2, 0, 1]) { // the last two: back to a return that was there before
      await p.js(`document.querySelectorAll('main > section').forEach(s => s.querySelector('button').click())`);
      await p.js('new Promise(r => setTimeout(r, 60))');
      const now = await p.js(seen);
      for (const v of Object.keys(VIEWS)) if (v !== 'Handler') same(now[v], byServer[n][v], `${v} with ${n}`);
      if (n === 0) same(now.Handler.includes('<u>llh</u>'), true, 'a handler sees the value of a variable as it is now');
    }
    same(p.errors, [], 'no errors in the browser');
  }
  check(!/\[lyn\]|rror/.test(server.log), 'the server has nothing to say', server.log);
} finally {
  await server?.stop();
  await browser?.close();
}
done('Server and browser');
