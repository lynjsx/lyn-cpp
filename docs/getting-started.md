# Getting started

You need a C++20 compiler with `std::format` (Xcode 16, g++ 13 or later), `make` and SQLite 3:

```bash
xcode-select --install                                     # macOS: it has all three
sudo apt-get install build-essential libsqlite3-dev        # Ubuntu, Debian
```

```bash
git clone https://github.com/lynjsx/lyn-cpp && cd lyn-cpp
make
./bin/lyncpp new my-app
./bin/lyncpp serve my-app
```

Open http://127.0.0.1:8080. The guides write `lyncpp` for `./bin/lyncpp`: copy `bin/lyncpp` into a folder of your `PATH`. It is
one file and needs nothing else from this folder. Apps are compiled with the same compiler that made it.

`serve` compiles the app and compiles it again when a file changes; a mistake is shown in the browser.

## The files

| | |
|---|---|
| `lyn.json` | name, folders, `database` (a file, or `:memory:`), `port`, `auth.table` |
| `.env` | secrets and settings, see [Security](security.md) |
| `public/` | files served as they are |
| `database/` | the database, and `migrations/` |
| `ui/pages/Index.lyncpp` | `/` |
| `ui/pages/About.lyncpp` | `/about` |
| `ui/pages/Layout.lyncpp` | goes around every page, which stands at `{children}` |
| `ui/pages/NotFound.lyncpp` | the 404 page |
| `ui/**/*.lyncpp` | components and server functions |
| `app/boot.cpp`, `app/**/*.cpp`, `*.hpp` | ordinary C++, compiled with the app; `lyn_app_bootstrap` runs at the start |

Every Lyn port has this layout: see [Project structure](project-structure.md).

## A page with data

```cpp
struct Product { std::string sku, name; double price = 0; };
LYN_JSON(Product, sku, name, price);

// @Route("/products/{sku}")
lyn::Node ProductPage() {
    const auto product = lyn::Db::one<Product>("SELECT * FROM products WHERE sku = ?", {lyn::request().param("sku")});
    if (!product) {
        lyn::Page::notFound();
        return nullptr;
    }
    lyn::Page::title(product->name);
    return <h1>{product->name}: {lyn::Fmt::money(product->price)}</h1>;
}

// @Init
void make_tables() {
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS products (sku TEXT PRIMARY KEY, name TEXT, price REAL)");
}
```

Values go into SQL through `?` and a list, never by `+` or `std::format`.

## C++ in a .lyncpp file

- `#include <lyn/lyn.hpp>` is there by itself. Include the other standard headers that you use.
- What the server works out is ordinary C++20: templates, lambdas, containers, exceptions, namespaces.
- Other libraries: `"cc": ["-I/opt/x/include", "-lx"]` in `lyn.json`.

## Next

- [Pages and addresses](pages.md), [Components](components.md), [Server functions](server-functions.md)
- [Database](database.md), [Signing in](auth.md), [Every command](cli.md)
- Four whole apps are in `examples/`: `./bin/lyncpp serve examples/kanban`
