# Project structure and lyn.json

Every Lyn port (PHP, Go, Python, Ruby, and the rest) uses the same project layout and the same `lyn.json` keys, so a Lyn app
looks the same whatever language runs it. This page is the same in every port; only the code-entry file and the namespace
syntax change. In lyn-cpp the code entry is `app/boot.cpp`, and a file has the namespaces of C++ (`namespace shop::pages { ... }`).

## The layout

`lyncpp new my-app` creates:

```text
my-app/
├── lyn.json              the project's settings (below)
├── .env                  APP_ENV, a random APP_KEY, the app's name; never committed
├── .gitignore            .env, the cache, storage/, build/, dist/, *.sqlite*
├── ui/
│   ├── pages/            pages: ui/pages/Index.lyncpp is /, ui/pages/Layout.lyncpp goes around them
│   └── components/       components the pages use
├── public/               static files (images, CSS, favicon), served as they are
├── database/
│   ├── app.sqlite        the SQLite database (made at the first start, not in git)
│   └── migrations/       migrations, run in the order of their names
├── app/                  server code in C++, with the start file (lyn-cpp: app/boot.cpp)
└── tests/                if you like
```

What the app writes while it runs is made when it is needed: `storage/` for [files](storage.md), `.lyn-cache/` for what was
compiled, the [cache](cache.md), `mail.log` and what [Studio](studio.md#activity) keeps.

Other folders under `ui/` are yours: `ui/api/` for JSON endpoints, `ui/billing/` for a team's feature. Every `.lyncpp` and
`.lcpp` file under a source folder belongs to the project. C++ that isn't UI is in `app/`: every `.cpp` file there is compiled with the app, and every
`.lyncpp` file can include its headers.

## File extensions

A source file ends in `.lyncpp` or in `.lcpp`: `Card.lyncpp` and `Card.lcpp` are the same kind of file. Use the one you like, or
both in one project; components, pages, layouts and hot reloading work across them. To switch, rename the files: nothing in them
changes, and addresses stay the same (`ui/pages/About.lcpp` is still `/about`).

`"extension"` in `lyn.json` says which one new files get (`lyncpp ui:add`, Studio's UI kit and its generator).
`lyncpp new my-app --ext=lcpp` starts an app with it. A component can't be in two files, so having both `Card.lyncpp` and
`Card.lcpp` declare `Card` is an error that names both files. The generators replace or refuse the file that is there, whichever
extension it has.

Every Lyn port has two extensions: its own `.lyn…` one, and `l` with the language's (`.lpy`, `.lrs`, `.lgo`).

## lyn.json

```json
{
    "name": "My App",
    "sources": ["ui"],
    "pages": "ui/pages",
    "components": "ui/components",
    "extension": "lyncpp",
    "public": "public",
    "cache": ".lyn-cache",
    "navigation": "spa",
    "bootstrap": "app/boot.cpp",
    "database": "database/app.sqlite",
    "migrations": "database/migrations",
    "auth": { "table": "users" },
    "port": 8080
}
```

Every key may be left out; the default is used then. A key with a value of the wrong kind, such as `"pages": 7`, is an error for
`lyncpp check`; the server says which one it is, uses the default, and the others count. Only a wrong `sources` or `bootstrap` stops
the server too: without its bootstrap an app would run without its sign-in and access rules. Lyn says nothing about keys it doesn't
know. `lyncpp new` writes them all so they are easy to find and change. Paths are
relative to the folder `lyn.json` is in (absolute paths work too).

| Key | Meaning | Default |
|---|---|---|
| `name` | The app's name: the title of pages without one, and the Admin Console's (`<name> Admin`) | none (`Lyn Admin`) |
| `sources` | The source folders. A list, or an object as in other ports (`{"ui": ""}`); what stands beside a folder isn't used, because a `.lyncpp` file says its namespace itself | the whole project |
| `pages` | The pages folder; `false` for none (`@Route` and `@Endpoint` still work) | `ui/pages` |
| `components` | The components folder: where `lyncpp ui:add`, Studio's UI kit and its generator put components | `ui/components` |
| `extension` | What new source files end in: `"lyncpp"` or `"lcpp"`. Files of both are always read | `"lyncpp"` |
| `public` | Static files, served as they are (never dotfiles) | `public` |
| `cache` | What was compiled, the cache's files, `mail.log`: a folder of its own. `lyncpp clear` deletes only what Lyn made in it, and nothing at all when it is a folder of the app | `.lyn-cache` |
| `navigation` | `"spa"`: links load the next page in the background and keep shared layouts alive; `"mpa"`: every link loads a whole page | `"mpa"`; new apps say `"spa"` |
| `bootstrap` | The C++ file with `lyn_app_bootstrap`, which runs once at the start, after the database is open | `app/boot.cpp`, when it is there |
| `database` | The SQLite database, or `":memory:"` | in memory |
| `migrations` | The migrations folder: `lyncpp migrate`, Studio's Migrations tab | `database/migrations` |
| `port` | The port `lyncpp serve` listens on unless `--port` is given | `8080` |

`"ssr"` is accepted as another name for `"mpa"`. lyn-cpp also reads `lang`, `auth`, `admin`, `sessionCookie` and `cc`: see
[Commands](cli.md#lynjson).

The other ports use `"spa"` when `navigation` is missing. lyn-cpp keeps `"mpa"`, so that an app from before goes on as it was.

## The code entry: app/boot.cpp

```cpp
#include <lyn/lyn.hpp>

void lyn_app_bootstrap(lyn::App&) {
    lyn::Perms::defineRole("staff", "Runs the shop");
    lyn::Perms::grantRole("staff", "shop.prices");
}
```

lyn-cpp has read `.env` and opened the database by then. Functions with `@Init` in `.lyncpp` files run after it. An app may do with
one of the two, or neither.

## Folder names and case

The standard folders are lowercase: `ui/pages`, `ui/components`. A port may keep another case only where its language has a hard
rule that requires it.

**lyn-cpp has no such rule.** Files have the name of the component in them, `ui/pages/About.lyncpp`, and the address is that name in
lowercase: `/about`. A component has the name of its function (`<Counter />` is `lyn::Node Counter(...)`), whatever its file is
called; `lyncpp ui:add Card` writes `ui/components/Card.lyncpp`. `lyncpp new`, Studio and the generator write the namespaces
`app::pages` and `app::components`, but folders give no namespace by themselves: a file without one has none, and two files with
the same names need one each, whatever their folders are.

## Compatibility

Projects made before this layout keep working unchanged. Where lyn-cpp finds an old name, it prints one line with the new one:

| Old | Now |
|---|---|
| `bootstrap.cpp` | `app/boot.cpp` |
| `migrations/` | `database/migrations/` |
| `data/` (`storage/`, `cache/`, `mail.log` in it) | `storage/` and `.lyn-cache/` |
| `src/pages/` | `ui/pages/` |
| `"db"` in `lyn.json` | `"database"` |

- A key in `lyn.json` that names the old folder (`"migrations": "migrations"`) keeps it, without the line.
- `ui/Pages` and `ui/Components` are found when `pages` and `components` aren't set.
- `.cpp` files in `src/` and `lib/` are compiled with the app as before.
- Other ports read their old keys and folders too (for example COBOL's `src/`, Lua's `sourceDir`, Java's and OCaml's `title`).

`lyncpp new` only writes the standard layout.

## What `lyncpp new` writes

`lyn.json` with every key above, `.env` with a random `APP_KEY` that only you can read, `.gitignore`, `app/boot.cpp`,
`database/migrations/`, `public/style.css`, `ui/pages/Index.lyncpp`, `Layout.lyncpp` and `NotFound.lyncpp`. And with

- no option: `ui/components/Tickets.lyncpp`, and the sign-in: `ui/Account.lyncpp`, `ui/pages/Login.lyncpp`, `Register.lyncpp`, `Dashboard.lyncpp` and
  the migration of the table `users`
- `--saas`: the sign-in, `ui/pages/Projects.lyncpp` and `Settings.lyncpp`, and the migration of `projects`
- `--minimal`: nothing more, and no `"auth"` in `lyn.json`
- `--api`: `ui/api/Ping.lyncpp` in place of the pages, and no `"auth"`

`--preset=saas` is the same as `--saas`. The folder has to be empty, but for what a new repository has:
`.git`, `README.md`, `LICENSE` and a `.gitignore`, which gets the lines that it lacks.

The app's name comes from its folder: `lyncpp new my-shop` names it "My Shop" in `lyn.json` and `.env`.

## Upgrading an existing project

Nothing has to change. To use the standard layout, see [Changes for existing apps](upgrading.md#040).
