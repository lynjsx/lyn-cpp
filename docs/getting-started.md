# Getting started

## What the machine needs

git, a C++20 compiler with `std::format` (Xcode 16, g++ 13 or later), `make` and SQLite 3 with its header:

```bash
sudo apt install git build-essential libsqlite3-dev        # Ubuntu, Debian
xcode-select --install                                     # macOS: it has all of them
```

A server that runs an app needs the compiler and SQLite, too.

## The first app

```bash
git clone https://github.com/lynjsx/lyn-cpp
make -C lyn-cpp
export PATH="$PWD/lyn-cpp/bin:$PATH"
lyncpp new my-app
cd my-app
lyncpp migrate
lyncpp serve
```

Open http://127.0.0.1:8080, and sign up at http://127.0.0.1:8080/register. [Studio](studio.md), the developer's tools, is at
http://127.0.0.1:8080/_lyn/studio.

The line with `export` counts in this terminal only: put it into `~/.profile` (`~/.zprofile` on macOS) with the whole path, or
copy or link `lyn-cpp/bin/lyncpp` into a folder of your `PATH`. It is one file and needs nothing else from its folder. Apps are
compiled with the same compiler that made it. Make apps
beside `lyn-cpp`, not in it: git would take them for a part of Lyn.

| | |
|---|---|
| `lyncpp new my-app` | a page, sign-up, sign-in and a dashboard |
| `lyncpp new my-app --saas` | the same with projects and settings, each account its own |
| `lyncpp new my-app --minimal` | one page |
| `lyncpp new my-app --api` | endpoints, no pages |

`serve` compiles the app and compiles it again when a file changes; a mistake is shown in the browser.

## The files

| | |
|---|---|
| `lyn.json` | name, folders, `database` (a file, or `:memory:`), `port`, `auth.table` |
| `.env` | secrets and settings, see [Security](security.md) |
| `public/` | files served as they are |
| `database/` | the database, and `migrations/` |
| `ui/pages/Index.lyncpp` | `/` |
| `ui/pages/Login.lyncpp`, `Register.lyncpp`, `Dashboard.lyncpp` | `/login`, `/register`, `/dashboard`: [signing in](auth.md) |
| `ui/Account.lyncpp` | the server functions that they call |
| `ui/pages/Layout.lyncpp` | goes around every page, which stands at `{children}` |
| `ui/pages/NotFound.lyncpp` | the 404 page |
| `ui/components/Tickets.lyncpp` | a component and the server function that it calls |
| `ui/**/*.lyncpp` | everything else that you add: `ui/pages/About.lyncpp` is `/about` |
| `app/boot.cpp`, `app/**/*.cpp`, `*.hpp` | ordinary C++, compiled with the app; `lyn_app_bootstrap` runs at the start |

Every Lyn port has this layout: see [Project structure](project-structure.md).

## A page with data

`ui/pages/ProductPage.lyncpp`, a new file:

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

`/products/none` is a 404 until the table has rows. `lyncpp make:crud Product` makes a page that shows, adds and deletes
them, for who is signed in.

Values go into SQL through `?` and a list, never by `+` or `std::format`.

## C++ in a .lyncpp file

- `#include <lyn/lyn.hpp>` is there by itself. Include the other standard headers that you use.
- What the server works out is ordinary C++20: templates, lambdas, containers, exceptions, namespaces.
- Other libraries: `"cc": ["-I/opt/x/include", "-lx"]` in `lyn.json`.

## Next

- [Pages and addresses](pages.md), [Components](components.md), [Server functions](server-functions.md)
- [Database](database.md), [Signing in](auth.md), [Every command](cli.md)
- Four whole apps are in the clone: `lyncpp serve lyn-cpp/examples/kanban`
