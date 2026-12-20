# Components, state and events

A function that returns `lyn::Node`, with a capital letter, is a component. In `ui/pages` it is a page; elsewhere it is a tag.

```cpp
// @Public
std::string order_tickets(int quantity) {
    if (quantity < 1 || quantity > 20) throw lyn::RpcError("Order between 1 and 20 tickets");
    return "Ordered: " + std::to_string(quantity);
}

lyn::Node Tickets() {
    const int price = 25;
    auto quantity = lyn::state(2);
    auto answer = lyn::state("");
    return (
        <section>
            <button disabled={quantity == 0} onClick={[&]{ quantity--; }}>-</button>
            {" "}{quantity}{" "}
            <button onClick={[&]{ quantity++; }}>+</button>
            <p>Total: ${quantity * price}</p>
            <button onClick={[&]{ answer = order_tickets(quantity); }}>Order</button>
            <p>{answer}</p>
        </section>
    );
}
```

C++ works out the first page. What follows the state, and the handlers, also become a little JavaScript.

## Values from the tag, and children

They are the parameters of the function. A default makes one optional:

```cpp
lyn::Node Panel(const lyn::Node& children, const std::string& title = "Untitled", int level = 1) {
    return (
        <section class={"panel level-" + std::to_string(level)}>
            <h2>{title}</h2>
            {children}
        </section>
    );
}

lyn::Node PanelPage() {
    const std::vector<std::string> names{"Ann", "Bob"};
    return (
        <>
            <Panel title="People" level={2}>
                <ul>{names.map([&](const std::string& n, int i) { return <li key={n}>{i + 1}. {n}</li>; })}</ul>
            </Panel>
            <Panel><p>No title given</p></Panel>
        </>
    );
}
```

`check` reports a value that the component doesn't know, and one that is missing.

## Markup

Inside `{ }` stands C++:

```jsx
<>two elements <b>side by side</b></>
{rows.empty() && <p>None</p>}
<p class={done ? "done" : "open"} style={"width:" + std::to_string(percent) + "%"}>{percent}%</p>
<input disabled={locked} />
one{" "}two
<article html={trustedHtml} />
```

Text is escaped, and an address like `javascript:...` becomes `about:blank`. `html={...}` writes HTML as it is: only for HTML
that you made, never for a visitor's text.

`.map(f)`, `.filter(f)`, `.some(f)`, `.every(f)`, `.sorted(f)`, `.join(", ")` work on every list of the standard library in a
`.lyncpp` file. `f` may take the place in the list as a second value.

## Values that change

| | |
|---|---|
| `auto n = lyn::state(0);` | the browser may change it, and what depends on it follows |
| `auto cart = lyn::context("cart", 0);` | [state shared by all components on the page](context.md) |
| `auto score = lyn::live("score", 0);` | [follows events from the server](live.md) |

They are plain values: `n` is an `int`, `lyn::state("")` a `std::string`. A struct as state needs `LYN_JSON(Type, member, member)`
below it.

Only values that the browser code uses are sent to the browser. A page without state and events has no JavaScript in
production.

## Conditions and calculations on the state

Write them in C++. `if`, loops, `switch` and calculations follow the state in the browser too:

```cpp
lyn::Node Counter() {
    auto n = lyn::state(0);
    const int next = n + 1;
    if (n == 3) return <p>Three! <button onClick={[&]{ n = 0; }}>Again</button></p>;
    return <button onClick={[&]{ n = next; }}>{n * 2}, then {next * 2}</button>;
}
```

State that the component itself gives a value is worked out like that too:

```cpp
lyn::Node Level() {
    auto count = lyn::state(0);
    auto level = lyn::state("low");
    if (count > 2) { level = "high"; } else { level = "low"; }
    return <p>{level} <button onClick={[&]{ count++; }}>{count}</button></p>;
}
```

`level` is a `std::string` that starts with `"low"` and follows `count`, as `std::string level = "low";` would. When nothing it
reads is state, the server works it out once and it stays as it is. A handler can't change it as well: the next change of
`count` would overwrite that. `lyncpp check` says `state variable "level" is computed in the component body and also changed in
an event handler`. Let handlers change one value, and work out a second one from it.

A function of your own runs on the server only, so it can't follow the state: write it as a lambda in the component.
`lyncpp check` says so, with the line.

## Functions for handlers

A lambda with a name:

```cpp
lyn::Node Steps() {
    auto n = lyn::state(1);
    auto log = lyn::state(std::vector<std::string>{});
    auto go = [&](int by) {
        n += by;
        log.push_back("now " + std::to_string(n));
    };
    return (
        <div>
            <button onClick={[&]{ go(1); }}>One</button>
            <button onClick={[&]{ go(5); }}>Five</button>
            <ol>{log.map([&](const std::string& l) { return <li>{l}</li>; })}</ol>
        </div>
    );
}
```

[What works in the browser](browser-code.md) has more, and [Forms](forms.md) about fields.

## Namespaces

Namespaces are those of C++. Two files with the same names need them:

```cpp
// ui/shop/Badge.lyncpp
namespace shop::parts {

lyn::Node PriceBadge(double price) { return <span class="badge">{lyn::Fmt::money(price)}</span>; }

}  // namespace shop::parts
```

```cpp
// ui/shop/Offer.lyncpp
namespace shop::offers {
using namespace shop::parts;

lyn::Node Offer() { return <p>Today <PriceBadge price={4.5} /></p>; }

}  // namespace shop::offers
```

The browser calls a server function by its full name with dots: `shop.cart.add`.

## Not possible

These are errors when compiling, with the line:

- a component inside a part that the browser draws, or with changing values for a component that the server draws
- a function of the server in markup on a value that follows the state
- changing a `lyn::context(...)` or `lyn::live(...)` value outside of a handler
- changing the same state in the component and in a handler
- `lyn::state(...)` inside an expression
- a handler given to a component: put the handler inside it
- a component as a template
