# Server functions

A function with a guard above it can be called from a handler. Here the two stand in one file:

```cpp
// ui/components/LoanCheck.lyncpp

// @Public
std::string check_loan(int amount) {
    return amount >= 5000 ? "This loan needs a co-maker" : "No co-maker needed";
}

lyn::Node LoanCheck() {
    auto loan = lyn::state(1000);
    auto answer = lyn::state("");
    if (!answer.empty()) {
        return <p><strong>{answer}</strong> <button onClick={[&]{ answer = ""; }}>Change</button></p>;
    }
    return (
        <p>
            {loan} to borrow
            <button onClick={[&]{ loan += 1000; }}>More</button>
            <button onClick={[&]{ answer = check_loan(loan); }}>Ask</button>
        </p>
    );
}
```

1. A click on **Ask** sends `loan` to the server. The browser never gets the code of `check_loan`.
2. The answer goes into `answer`. That is state, so the `if` now draws the other `return`.

The call looks like any other, and the handler goes on when the answer is there. The page stays usable meanwhile.

## Who may call it

One of these above the function, or `check` refuses it:

```text
// @Public                        everybody
// @Auth                          who is signed in
// @Auth("admin", "staff")        with one of these roles
// @Permission("loans.approve")   with this permission
// @RateLimit(10, 60)             also: 10 times in 60 seconds from one address
```

A function that no handler calls can't be called from outside either, whatever stands above it.

## Values

A value of another type than the function takes is refused before it runs.

| C++ | from the browser |
|---|---|
| `int`, `int64_t`, `unsigned`, ... | a whole number that fits |
| `double` | a number |
| `bool` | `true` or `false` |
| `std::string` | text |
| `std::vector<T>`, `std::map<std::string, T>`, `std::optional<T>` | a list, an object, a value or nothing |
| a struct with `LYN_JSON` | an object |
| `lyn::Json` | anything: check it yourself |

It returns one of these too, or nothing (`void`).

## Errors

Throw `lyn::RpcError`. The handler catches it:

```cpp
struct FoundTea { std::string sku, name; };
LYN_JSON(FoundTea, sku, name);

// @Public
// @RateLimit(60, 60)
std::vector<FoundTea> search_teas(const std::string& word) {
    if (word.empty()) throw lyn::RpcError("Type a word first");
    return lyn::Db::query<FoundTea>("SELECT sku, name FROM teas WHERE name LIKE '%' || ? || '%' ORDER BY name LIMIT 20", {word});
}

lyn::Node TeaSearch() {
    auto word = lyn::state("");
    auto found = lyn::state(std::vector<FoundTea>{});
    auto problem = lyn::state("");
    auto busy = lyn::state(false);
    auto search = [&] {
        busy = true;
        problem = "";
        try {
            found = search_teas(word);
        } catch (const std::exception& error) {
            problem = error.what();
        }
        busy = false;
    };
    return (
        <section>
            <input type="search" value={word} onInput={[&](const lyn::Event& e) { word = e.target.value; }} />
            <button disabled={busy} onClick={search}>Search</button>
            {!problem.empty() && <p role="alert">{problem}</p>}
            <ul>{found.map([&](const FoundTea& t) { return <li key={t.sku}>{t.name}</li>; })}</ul>
        </section>
    );
}
```

The text of a `lyn::RpcError` is shown to visitors; its second value is the status, else 400. Of every other exception they see
"Server error", and the text is in the log. While developing, [you see more](security.md#c-is-c), at this computer.

## Is it theirs?

A guard says who may call, not which row they may touch. Put the owner into the `WHERE`:

```cpp
// @Auth
bool remove_my_note(int64_t id) {
    return lyn::Db::exec("DELETE FROM notes WHERE id = ? AND owner_id = ?", {id, lyn::Auth::id()}) == 1;
}
```

## Another name outside

The browser calls a function by its name, with its namespace: `shop.cart.add`. `// @Rpc("give-tip")` gives it another one:

```cpp
// @Rpc("give-tip")
// @Public
std::string give_tip(double amount) { return "Thank you for " + lyn::Fmt::money(amount); }

lyn::Node TipJar() {
    auto thanks = lyn::state("");
    return <p><button onClick={[&]{ thanks = give_tip(2.5); }}>Give 2.5</button> {thanks}</p>;
}
```

## From outside

The browser sends `POST /_lyn/rpc` with `Content-Type: application/json` and `X-Lyn-Rpc: 1`:

```json
{ "fn": "check_loan", "args": [6000] }
```

For other programs, write an [endpoint](endpoints.md): that has an address of its own.
