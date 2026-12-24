# Changes for existing apps

## 0.5.0

- **`lyncpp clear` never deletes the app.** With a `cache` in `lyn.json` that is the app's own folder, or has something of the app in
  it, it deletes nothing and says so. In a folder that others use too, only the files that Lyn made go.
- **A folder without an app is refused** by `serve`, `check`, `migrate` and the others: one that has no `lyn.json` in it or above it, and
  no source files in `ui/` or `src/`. For an app that is laid out in another way and has no `lyn.json`, make one with `{}` in it.
- **An option that a command doesn't know is an error**, and so is one word too many. They were ignored before.
- **`lyncpp new` wants an empty folder** and makes an app with a sign-in; `--minimal` makes one without.
- **Studio's "Create CRUD" for the table of the accounts** makes a page for the role `admin`. An unknown type of a field is an error; it was
  text before.

## 0.4.0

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

- **A second file extension:** a source file may end in `.lcpp` as well as in `.lyncpp`: see [File extensions](project-structure.md#file-extensions).
  Files that end in `.lcpp` already and are something else have to go out of the source folders.

- **Mail:** while developing, the last mails are kept in `.lyn-cache/studio` for [Studio](studio.md#activity). Keep `.lyn-cache`
  out of git and out of what you copy to a server. `MAIL_DRIVER=fake` keeps none.
- **Accounts with another key column** (`auth.id` in `lyn.json`): `lyn::Auth::user()["id"]` is what that column has, also when the
  table has a column `id` as well. Until 0.3.1 it was the other one, and so were the accounts of roles.
- **Only if your own code calls them:** `lyn_schedule_due` also gives the position of the task. `lyn_schedule_take` and
  `lyn_schedule_release` lock and unlock the one at a position; the two functions that did it by name are gone.
  `lyn_resolve_client_ip` gives `""` for an address that isn't known, no longer `127.0.0.1`.

What is stricter, or answers differently:

- **Errors while developing** have the file, the line and the source around it, and only a browser on this computer sees them. That
  goes for the page of an app that doesn't compile too, which everybody could see until 0.3.1. Through a tunnel or a proxy, and at a
  phone in your network, the page says only that something failed: the terminal has the rest. In JSON the developer gets
  `exception`, `file` and `line` beside `error`.
- **`.env`:** a `#` after a blank begins a comment, also behind a quoted value: write `NAME="a # b"` for a value that has one. A
  `.env` that is there and can't be read, or isn't text, stops the server.
- **`LYN_ENV` or `APP_ENV` with a name of your own**, such as `docker` or `staging`, counts as production, and the server says so once.
  It counted as development: Studio, reloading and the open Admin Console were there. To develop with it, write `local`.
- **Failed jobs:** `last_error` is `The job failed` for a page; it was `Server error`, or that a job has no function. The text of a
  `lyn::RpcError` stays, and Studio has the reason.
- **A job's payload** may be any JSON: a text or a number that is pushed arrives as one. A text came with its quotes, `null` as the
  text `null`. A payload that can't be read makes the job fail; the function ran with the raw text.
- **A page that Studio made from a table** until 0.3.1 (`ui/pages/<table>_table.lyncpp`) shows every column but those with `password`,
  `secret`, `token`, `api_key` and the like in their names, to every visitor unless you ticked that they sign in. So look at yours when
  the table has columns such as `role`, `is_admin`, `apiKey`, `pwd` or `ssn`: take them out of its `SELECT`, or make the page anew.
  A new page leaves them out. It also says when a row wasn't added or deleted, and keeps a whole number beyond 9007199254740991 as it
  was typed; the browser rounded it.
- **A redirect's address** is percent-encoded where it has letters outside ASCII or blanks: `/café` goes out as `/caf%C3%A9`.
- **Live values:** the number of an event is a time now, so that pages that stay open over a restart miss nothing. It isn't 1, 2, 3
  any more; code that reads `/_lyn/live` itself should only compare numbers.
- **`@Scheduled` with a time that can't be read** is a warning, no longer an error: the app starts, and that function doesn't run.
- **Annotations in a comment that begins with `@brief`, `@note` and the like** did nothing until 0.3.1, so that a page with `@Auth`
  there was open. That is an error now: put them first, or in a comment of their own.
- **The rule `email`** takes one plain address: a blank, a line break or a second address was accepted at its end until 0.3.1.
  Trim what people type first, if you want to be kind. `lyn::Mailer::send` sends to the address in `<...>` only, and to nobody when
  there are two.
- **Permissions:** when the tables of roles and permissions can't be read, nobody has a permission. `lyn::Perms::assignRole`,
  `unassignRole` and the others throw when the database didn't take the change; it seemed done until 0.3.1.
- **`value={true}`** in a field is `1` in the page, as it is in the browser, and `0.0000001` is written `1e-7`, as JavaScript does.
- **Two pages at one address:** `/post/[id]` and `/post/[slug]` were both accepted, and only the first was ever shown. It is an
  error that names both files.
- **`"database"` in `lyn.json`** takes the path of a file. An address (`file:app.sqlite`) is an error; it made a folder of that name.
- **Fields:** what somebody typed before the page's JavaScript ran stays there when it starts. See [Forms](forms.md#fields).

The **Admin Console** and **Studio** are new:

- **The console asks everybody to sign in when the app has accounts or a password in `.env`, also at this computer while developing.**
  Until 0.3.1 it was open to you there, whatever was set. Give an account the role `admin`, or set `LYN_ADMIN_PASSWORD_HASH`:
  see [Who gets in](admin.md#who-gets-in).
- While developing, `LYN_ADMIN_PASSWORD` no longer opens the console to every name: allow yours, or a tunnel's, with
  `LYN_ADMIN_HOSTS=shop.test`.
- `@Permission` above an `@Admin` function counts for administrators too. Give the role what it needs:
  `lyn::Perms::grantRole("admin", "*")`.
- Endpoints below `/api/admin`, and functions with `@Auth("admin")` that a page calls, are in the console without `@Admin`.
  `"admin": {"autoDiscover": false}` in `lyn.json` turns that off.
- `ability=` in `@Admin` is new, beside `@Permission`. `type="json"` is now called `custom`; the old name works.
- **Export CSV** saves the rows that a table shows. The address `/_lyn/admin/api/export.csv` is gone: write an endpoint with
  `lyn::Response::csv` for that.
- `POST /_lyn/admin/api/call` is `POST /_lyn/admin/api/invoke` with `{"id": "...", "args": {...}}`, for scripts that use
  `LYN_ADMIN_TOKEN`.

## 0.3.1

- **Studio, reloading, the open Admin Console and `lyn::isDev()`** are off for the visitors of every tunnel and proxy that says for whom
  it asks: [while developing](security.md#while-developing).
- **While developing everybody signs in once more:** older sessions don't say how they were made. In production they go on.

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
