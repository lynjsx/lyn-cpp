# Lyn C++ (`.lyncpp`)

Write web pages in C++20 with JSX. The C++ compiler of your system makes machine code of them for the server; the parts that react
to clicks also become a little JavaScript.

**[Lyn C++ on lynjsx.com](https://lynjsx.com/cpp)** · [Guides](https://lynjsx.com/cpp/docs) · [Live demos](https://lynjsx.com/cpp/demo)

```cpp
// @Public
std::string order_tickets(int quantity) {
    if (quantity < 1 || quantity > 20) throw lyn::RpcError("Order between 1 and 20 tickets");
    return std::format("Ordered: {}", quantity);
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

This is an early release for macOS and Linux.

## Start

You need a C++20 compiler with `std::format` (Xcode 16, g++ 13 or later), `make` and SQLite 3. macOS has them after `xcode-select --install`; on
Ubuntu 24.04 `apt-get install build-essential libsqlite3-dev`.

```bash
make                              # bin/lyncpp
./bin/lyncpp new my-app
./bin/lyncpp serve my-app         # http://127.0.0.1:8080
```

`lyncpp check my-app` reports mistakes with file and line. `make test` runs all tests; it needs Node 22 or later, and Chrome for
the browser tests. `make coverage` runs them once more and shows which lines they reach; it needs clang.

## Demos

| | Folder | Port in `lyn.json` |
|---|---|---|
| Tea shop | `examples/site` | 8081 |
| SprintFlow, a task board | `examples/kanban` | 8082 |
| ShiftGrid, staff shifts and payroll | `examples/roster` | 8083 |
| BayaniCoop, a cooperative's loans and savings | `examples/coop` | 8084 |

They have made-up people with known passwords: don't put them on the internet with data that matters.

## More

[**All guides**](docs/README.md): [Getting started](docs/getting-started.md) ·
[Project structure](docs/project-structure.md) · [Pages](docs/pages.md) ·
[Components](docs/components.md) · [Forms](docs/forms.md) · [Server functions](docs/server-functions.md) ·
[Database](docs/database.md) · [Signing in](docs/auth.md) · [Jobs](docs/queue-and-schedule.md) ·
[Every call](docs/reference.md) · [Running it for visitors](docs/deploying.md) ·
[Changes for existing apps](docs/upgrading.md) · [llms.txt, for a language model](llms.txt)

MIT licence. To report a vulnerability, see [SECURITY.md](SECURITY.md).
