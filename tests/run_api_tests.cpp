// The parts of lyn.hpp that need no running app: Json, structs, lists, dates, money, tokens.   build/lyn_api_test
#include "lyn/lyn.hpp"
#include "lyn/rt.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

static int passed = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } passed++; } while (0)
template <class E, class F> static bool throws(F &&f) { try { f(); } catch (const E &) { return true; } return false; }

namespace shop {
struct Item { int id = 0; std::string name; double price = 0; bool sold = false; };
LYN_JSON(Item, id, name, price, sold);
struct Order { std::vector<Item> items; std::optional<std::string> note; std::map<std::string, int> stock; };
LYN_JSON(Order, items, note, stock);
}  // namespace shop

int main() {
    using lyn::Json;

    // Json: what isn't there gives the default, never a crash
    Json o = Json::object({{"n", 3}, {"s", "text"}, {"d", 1.5}, {"list", Json::array({1, 2, 3})}});
    CHECK(o.integer("n") == 3 && o.str("s") == "text" && o.num("d") == 1.5 && o.integer("nothing", 7) == 7);
    CHECK(o.get("list").size() == 3 && o.get("list")[9].isNull() && o.get("no").get("deeper").isNull());
    CHECK(o.stringify() == R"({"n":3,"s":"text","d":1.5,"list":[1,2,3]})");
    CHECK(Json::parse(o.stringify()) == o);
    std::string why;
    CHECK(!Json::parse("{\"a\":", &why) && !why.empty());
    o.set("n", 4); o.erase("s");
    CHECK(o.integer("n") == 4 && !o.has("s") && o.keys() == (std::vector<std::string>{"n", "d", "list"}));
    // Only nothing becomes an object or a list: a value of another kind stays, also when a key is only looked for
    Json list = Json::array({1, 2}), text = "tea", fresh, items;
    CHECK(list["error"].isNull() && !list["error"] && list.size() == 2 && text["x"].isNull() && text.asStr() == "tea");
    list["k"] = 5;
    CHECK(list == Json::array({1, 2}) && list["k"].isNull());
    CHECK(throws<std::logic_error>([&] { list.set("k", 1); }) && throws<std::logic_error>([&] { text.push(1); }) && throws<std::logic_error>([&] { o.push(1); }));
    CHECK(throws<std::out_of_range>([&] { o[0] = 1; }) && o.arr().empty() && list.size() == 2 && o.integer("n") == 4);
    fresh["a"]["b"] = 1; items.push(1); items.push(2);
    CHECK(fresh.stringify() == R"({"a":{"b":1}})" && items.size() == 2);
    Json big = Json::object();
    for (int i = 0; i < 2000; i++) big.set("k" + std::to_string(i), i);
    bool all = true;
    for (int i = 0; i < 2000; i++) all = all && big.integer("k" + std::to_string(i)) == i;
    big.erase("k3");
    CHECK(all && big.size() == 1999 && big.integer("k4") == 4 && big.integer("k1999") == 1999 && !big.has("k3"));
    CHECK(!Json() && !Json(0) && !Json("") && Json("0") && Json(0.5));
    CHECK(Json(INT64_MAX).asInt() == INT64_MAX && Json(int64_t{9007199254740993}).stringify() == "9007199254740993");
    CHECK(Json::array({3, 1, 2}).sorted().join() == "1, 2, 3" && Json::array({1, 2, 3, 4}).filter([](const Json &x) { return x.asInt() % 2 == 0; }).size() == 2);

    // Structs go there and back; what doesn't fit throws
    const shop::Order order{{{1, "Tea", 2.5, false}, {2, "Cup", 8, true}}, std::nullopt, {{"Tea", 4}}};
    const Json j = lyn::toJson(order);
    CHECK(j.stringify() == R"({"items":[{"id":1,"name":"Tea","price":2.5,"sold":false},{"id":2,"name":"Cup","price":8,"sold":true}],"note":null,"stock":{"Tea":4}})" ||
          j.get("items")[1].num("price") == 8);
    const auto back = lyn::fromJson<shop::Order>(j);
    CHECK(back.items.size() == 2 && back.items[1].name == "Cup" && back.items[1].sold && !back.note && back.stock.at("Tea") == 4);
    CHECK(throws<std::invalid_argument>([] { (void)lyn::fromJson<int>(Json("7")); }));
    CHECK(throws<std::invalid_argument>([] { (void)lyn::fromJson<int>(Json(1.5)); }));
    CHECK(throws<std::invalid_argument>([] { (void)lyn::fromJson<int>(Json(int64_t{1} << 40)); }));
    CHECK(throws<std::invalid_argument>([] { (void)lyn::fromJson<unsigned>(Json(-1)); }));
    CHECK(throws<std::invalid_argument>([] { (void)lyn::fromJson<std::vector<int>>(Json::object()); }));
    CHECK((lyn::fromJson<std::set<int>>(Json::array({2, 2, 1})) == std::set<int>{1, 2}));

    // Markup: text is made safe, raw() isn't
    CHECK(lyn::Node("<b>&\"").html().find('<') == std::string::npos && lyn::Node::raw("<b>x</b>").html() == "<b>x</b>");

    // Text and lists
    CHECK(lyn::upper("tea") == "TEA" && lyn::lower("TEA") == "tea" && lyn::trim("  a b ") == "a b" && lyn::replace("a-b-c", "-", "+") == "a+b+c");
    CHECK(lyn::slice("hello", 1, 3) == "el" && lyn::slice("hello", -2) == "lo" && lyn::split("a,b,,c", ",").size() == 4 && lyn::initials("Ana Cruz") == "AC");
    CHECK(lyn::toInt("12") == 12 && lyn::toInt("x", 5) == 5 && lyn::toInt("99999999999999999999", 5) >= 5 && lyn::toDouble("2.5") == 2.5);
    CHECK(lyn::urlEncode("a b&c") == "a%20b%26c" || lyn::urlEncode("a b&c") == "a+b%26c");
    CHECK(lyn::range(2, 5) == (std::vector<int>{2, 3, 4}) && lyn::sum(lyn::range(5)) == 10 && lyn::join(lyn::split("a b", " "), "/") == "a/b");
    CHECK(lyn::reversed(std::vector<int>{1, 2}) == (std::vector<int>{2, 1}) && lyn::slice(std::vector<int>{1, 2, 3}, -2).size() == 2);

    // Dates and money
    CHECK(lyn::Date::addDays("2026-12-30", 3) == "2027-01-02" && lyn::Date::weekday("2026-12-20") == 0 && lyn::Date::monday("2026-12-20") == "2026-12-14");
    CHECK(lyn::Date::addDays("2028-02-28", 1) == "2028-02-29" && lyn::Date::today().size() == 10);
    CHECK(lyn::Fmt::money(1234.5) == "$1,234.50" && lyn::Fmt::moneyCents(5) == "$0.05" && lyn::Fmt::count(1234567) == "1,234,567" && lyn::Fmt::fixed(3.1) == "3.10");
    const auto loan = lyn::Finance::amortCalc(12000, 12, 12, 1.5, true);
    CHECK(loan.processingFee == 180 && loan.totalInterest == 1440);
    const auto pay = lyn::Finance::payrollCalc(45, 40, 20);
    CHECK(pay.regularPay == 800 && pay.overtimePay == 150 && pay.totalPay == 950);

    // Crypto
    CHECK(lyn::Crypto::sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(lyn::Crypto::randomHex(16).size() == 32 && lyn::Crypto::randomHex(16) != lyn::Crypto::randomHex(16));
    CHECK(lyn::Crypto::same("a", "a") && !lyn::Crypto::same("a", "b") && !lyn::Crypto::same("a", "ab"));
    const auto pkce = lyn::Pkce::generate();
    CHECK(lyn::Pkce::verify(pkce.verifier, pkce.challenge) && !lyn::Pkce::verify("other", pkce.challenge));

    CHECK(throws<std::invalid_argument>([] { (void)lyn::Service::sign("k", "a", "POST", "/x", std::string("a\0b", 3), 1, "n"); }));

    // Many keys cost no time: 60,000 of them, read, copied and looked up
    {
        std::string text = "{";
        for (int i = 0; i < 60000; i++) text += (i ? ",\"k" : "\"k") + std::to_string(i) + "\":" + std::to_string(i);
        const std::clock_t from = std::clock();
        const Json many = *Json::parse(text + "}");
        bool right = many.size() == 60000;
        for (int i = 0; i < 60000; i += 7) right = right && many.integer("k" + std::to_string(i)) == i;
        CHECK(right && static_cast<double>(std::clock() - from) / CLOCKS_PER_SEC < 3);
    }

    // Outside of a request it says what is wrong
    CHECK(throws<std::logic_error>([] { (void)lyn::Db::query("SELECT 1"); }));

    std::printf("API: %d passed, 0 failed\n", passed);
    return 0;
}
