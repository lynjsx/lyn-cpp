# Changes for existing apps

## After 0.2.0

**An app from before starts as it is.** Where it has an old name, the server says once what the new one is.

The layout is now [the one of every Lyn port](project-structure.md):

| Before | Now |
|---|---|
| `bootstrap.cpp` | `app/boot.cpp` |
| `migrations/` | `database/migrations/` |
| `data/storage/` | `storage/` |
| `data/cache/`, `data/mail.log` | `.lyn-cache/data/`, `.lyn-cache/mail.log` |
| `"database": "data/app.sqlite"` | `"database": "database/app.sqlite"`; the old one goes on, too: it is a path like any other |

To move an app, stop it first, so that the database is whole:

```bash
mkdir -p app database
git mv bootstrap.cpp app/boot.cpp
git mv migrations database/migrations
mv data/shop.sqlite* database/        # and "database": "database/shop.sqlite" in lyn.json
mv data/storage storage               # where there is one
rm -r data                            # the rest is mail.log and the cache
```

- A `#include "x.hpp"` in `bootstrap.cpp` still finds a header in the app's folder. `.cpp` files in `src/` and `lib/` are compiled as before.
- Add `storage/` and `database/*.sqlite*` to `.gitignore`.
- **On a server** the database and `storage/` aren't in git: move them there too, before the new version starts. With the new path
  in `lyn.json` and no file, SQLite starts with an empty database.
- `lyncpp check` now fails for a key in `lyn.json` that holds the wrong kind of value, and the server names it. A `sources` or
  `bootstrap` that can't be read stops the server.
- **Redis:** the cache's keys now begin with `lyn:cache:`. What was kept under the old names is worked out again.

The **Admin Console** and **Studio** are new:

- The console asks everybody to sign in when the app has accounts, also in development on this computer. Give an account the
  role `admin`, or set `LYN_ADMIN_PASSWORD_HASH`: see [Who gets in](admin.md#who-gets-in).
- The sign-in with one click, while developing, now only works at `localhost`, `*.localhost`, `127.0.0.1` or `[::1]`, and not for
  the visitors of a tunnel. While developing, everybody who was signed in signs in once more: nothing tells the sessions that a
  tunnel's visitors got before from yours. Those on a live site go on.
- While developing, `LYN_ADMIN_PASSWORD` no longer opens the console to every name: allow yours with `LYN_ADMIN_HOSTS=shop.test`.
- `@Permission` above an `@Admin` function counts for administrators too. Give the role what it needs:
  `lyn::Perms::grantRole("admin", "*")`.
- Endpoints below `/api/admin`, and functions with `@Auth("admin")` that a page calls, are in the console without `@Admin`.
  `"admin": {"autoDiscover": false}` in `lyn.json` turns that off.
- `ability=` in `@Admin` is new, beside `@Permission`. `type="json"` is now called `custom`; the old name works.
- **Export CSV** saves the rows that a table shows. The address `/_lyn/admin/api/export.csv` is gone: write an endpoint with
  `lyn::Response::csv` for that.
- `POST /_lyn/admin/api/call` is `POST /_lyn/admin/api/invoke` with `{"id": "...", "args": {...}}`, for scripts that use
  `LYN_ADMIN_TOKEN`.

## 0.1.0

The first release. For apps written with the code before it:

- **Guards:** every function that a handler calls says who may: `@Public`, `@Auth` or `@Permission`. `@Server` is gone, and
  misspelled or misplaced annotations are errors.
- **Folders:** components and server functions are in `ui/`, pages in `ui/pages/`.
- **Structs** that go to the browser or come from the database need `LYN_JSON(Type, member, member)` below them.
- **Markup behind `&&`** is fine: `open && <p>...</p>`. A `lyn::Node` that is a value needs `open ? node : nullptr`.
- **Signing in** goes through `lyn::Auth::login` and `lyn::Auth::logout`. Set `auth.table` in `lyn.json` so that changed accounts
  count at once.
- **Production** needs an `APP_KEY` of 32 characters or more.
- **The start function** in `bootstrap.cpp` is `void lyn_app_bootstrap(lyn::App& app)`.
