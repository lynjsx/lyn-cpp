# Forms

## Fields

Give a value `lyn::state`, show it with `value`, and change it with `e.target.value`:

```cpp
// @Public
// @RateLimit(20, 60)
std::string place_tea_order(const std::string& name, int count) {
    if (name.empty() || name.size() > 40 || count < 1 || count > 20) throw lyn::RpcError("A name, please, and 1 to 20 packs");
    return "Thank you, " + name;
}

lyn::Node TeaOrder() {
    auto name = lyn::state("");
    auto size = lyn::state("M");
    auto count = lyn::state(1);
    auto gift = lyn::state(false);
    auto note = lyn::state("");
    auto message = lyn::state("");
    auto send = [&](const lyn::Event& e) {
        e.preventDefault();
        try {
            message = place_tea_order(name, count);
        } catch (const std::exception& error) {
            message = error.what();
        }
    };
    return (
        <form onSubmit={send}>
            <input type="text" required value={name} onInput={[&](const lyn::Event& e) { name = e.target.value; }} />
            <input type="number" min="1" max="20" value={count} onInput={[&](const lyn::Event& e) { count = static_cast<int>(lyn::toInt(e.target.value)); }} />
            <select value={size} onChange={[&](const lyn::Event& e) { size = e.target.value; }}>
                <option>S</option><option>M</option><option>L</option>
            </select>
            <label><input type="checkbox" checked={gift} onChange={[&]{ gift = !gift; }} /> A gift</label>
            {gift && <textarea value={note} onInput={[&](const lyn::Event& e) { note = e.target.value; }}></textarea>}
            <button disabled={name.empty()}>Order {count}, size {size}</button>
            <p role="status">{message}</p>
        </form>
    );
}
```

`required`, `min` and `disabled` help the visitor. They guard nothing: the server function checks again.

What a visitor typed or chose in an `<input>` or `<textarea>` before the page's JavaScript ran stays when it starts; the next
re-render of that markup shows the state again, so give the field a handler that stores what it holds. A `<select>` shows the state
from the start.

A field gives text. Where a number is needed, write `lyn::toInt(e.target.value)` or `lyn::toDouble(...)`.

## What an event knows

`e.target.value`, `e.target.checked`, `e.key`, `e.preventDefault()` and more: see `lyn::Event` in `lyn.hpp`.

```jsx
<input type="checkbox" onChange={[&](const lyn::Event& e) { gift = e.target.checked; }} />
<input type="text" onKeyDown={[&](const lyn::Event& e) { if (e.key == "Escape") name = ""; }} />
```

## A form without JavaScript

It posts to an endpoint, which sends the visitor on:

```cpp
// ui/pages/Contact.lyncpp
lyn::Node Contact() {
    return (
        <form method="post" action="/contact/send">
            <input type="email" name="email" required />
            <textarea name="text" required></textarea>
            <button>Send</button>
        </form>
    );
}

// @Endpoint("POST", "/contact/send")
// @RateLimit(5, 300)
lyn::Response contact_send(const lyn::Request& request) {
    const auto form = request.body();
    if (form.str("email").empty() || form.str("text").empty()) throw lyn::RpcError("Fill in both fields", 422);
    return lyn::Response::redirect("/about");
}
```

Posts from another site are refused, so no token is needed in the form.

## Files

```cpp
// ui/pages/Photo.lyncpp
lyn::Node Photo() {
    return (
        <form method="post" action="/photo/send" enctype="multipart/form-data">
            <input type="file" name="photo" accept="image/*" required />
            <button>Send</button>
        </form>
    );
}

// @Endpoint("POST", "/photo/send")
// @RateLimit(10, 300)
lyn::Json photo_send(const lyn::Request& request) {
    const auto file = request.files()[0];
    if (file.str("mime") != "image/png") throw lyn::RpcError("A PNG picture, please", 422);
    lyn::Storage::put("photos/last.png", file.str("data"));
    return lyn::Json::object({{"size", file.integer("size")}, {"url", lyn::Storage::url("photos/last.png", 600)}});
}
```

`mime` comes from the first bytes of the file, not from its name. `filename` is what the visitor called it: don't use it as a
path. `field`, `size` and `data` are there too. A request may have 50 MB.

More rules at once: [Validation](validation.md).
