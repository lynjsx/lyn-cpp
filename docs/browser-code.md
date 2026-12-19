# What works in the browser

Handlers, and markup that follows the state, become JavaScript. You write C++, and it keeps the meaning of C++: `7 / 2` is `3`,
`==` compares text, a copy is a copy.

```cpp
struct Kept { std::string label; };
LYN_JSON(Kept, label);

lyn::Node Workbench() {
    auto n = lyn::state(1);
    auto open = lyn::state(false);
    auto items = lyn::state(std::vector<Kept>{});
    return (
        <div>
            <button onClick={[&]{ n += 5; }}>Add</button>
            <button onClick={[&]{ if (n > 100) n = 0; else n *= 2; }}>Double</button>
            <button onClick={[&]{ open = !open; }}>Open</button>
            <button onClick={[&]{ items.push_back(Kept{.label = "Item " + std::to_string(n)}); }}>Keep</button>
            <button onClick={[&]{ n = 1; items.clear(); }}>Start over</button>
            <p>{n} {open ? "open" : "closed"} {items.map([&](const Kept& i) { return i.label; }).join(", ")}</p>
        </div>
    );
}
```

## What there is

| | |
|---|---|
| values | numbers, `bool`, `char`, `std::string`, structs with `LYN_JSON`, `lyn::Json` |
| containers | `std::vector`, `std::array`, `std::deque`, `std::list`, `std::map`, `std::set`, the unordered ones, `std::pair`, `std::optional` |
| statements | `if`, `for`, range-for, `while`, `switch`, `return`, `try` and `catch`, `throw lyn::RpcError(...)`, structured bindings |
| lambdas | yours, with a name or where they are used |
| functions | `std::to_string`, `std::stoi`, `std::stod`, `std::format`, `std::min`, `std::max`, `std::clamp`, `std::abs`, `std::round`, `std::sort`, `std::find_if`, `std::count_if`, `std::accumulate`, ... |
| of Lyn | `lyn::Fmt`, `lyn::toInt`, `lyn::upper`, `lyn::trim`, `lyn::split`, `lyn::join`, `lyn::range`, `lyn::sorted`, ... |

In a handler, a struct is made with the names of its members: `Kept{.label = "Tea"}`.

What isn't there is an error of `lyncpp check`, with its line. It never becomes a wrong value.

Only in handlers:

| | |
|---|---|
| `place_order(x)` | a [server function](server-functions.md) |
| `lyn::navigate("/path")`, `lyn::reload()` | another page of this app, this page again |
| `lyn::confirm("Sure?")`, `lyn::alert(text)`, `lyn::prompt(question)` | ask the visitor |
| `lyn::later(500, f)`, `lyn::every(1000, f)`, `lyn::stop(id)` | after so many milliseconds |
| `lyn::store(key, value)`, `lyn::stored(key)` | kept in this browser |
| `lyn::copyText(text)`, `lyn::focus("#name")`, `lyn::print()` | small things of the page |
| `lyn::upload("/photo/send", e.target.files)` | sends files |
| `lyn::js("...")` | JavaScript as it is, when nothing else does it |

## A function of the server

It runs on the server only. Work its value out above, outside of what follows the state:

```cpp
static std::string tea_of_the_day() { return lyn::Date::weekday(lyn::Date::today()) == 0 ? "Sencha" : "Assam"; }

lyn::Node TodaysTea() {
    const std::string tea = tea_of_the_day();
    auto packs = lyn::state(1);
    return <button onClick={[&]{ packs++; }}>{packs} packs of {tea}</button>;
}
```

## What is sent

Only values that browser code uses, and never a server function's code. What only the server needs stays there:

```cpp
lyn::Node PriceTag() {
    const int bought_for = 70;
    const int price = bought_for + 30;
    auto quantity = lyn::state(1);
    return <button onClick={[&]{ quantity++; }}>{quantity * price}</button>;
}
```

The page has `quantity` and `price` in it; `bought_for` isn't there.

Of a row only the members that the browser reads are sent. Columns with passwords and tokens never are. A part under a condition
without state, such as `{lyn::can("costs.see") && ...}`, isn't sent to who may not see it.

## A little different

- Numbers are those of JavaScript: whole ones are exact up to 9,007,199,254,740,991. An `int` that grows beyond its size wraps
  around instead of being undefined.
- `.size()` of text counts bytes, as in C++: `"é"` has 2.
- Text of an exception that isn't `lyn::RpcError` can differ from the server's.

## What visitors can read

The browser code of a component is the same for everyone. Values and markup behind a condition of the server aren't sent to
visitors for whom it is false, but they can read the handlers, with the names of the server functions in them. What protects a
server function is its `@Auth` or `@Permission`, not a hidden button.
