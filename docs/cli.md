# Commands

`[dir]` is the app's folder; without it, the current one. A folder inside the app is good, too: the nearest `lyn.json` above it counts.
Without one, a command says so and makes nothing. An option that a command doesn't know is an error.

| | |
|---|---|
| `lyncpp new <dir> [--minimal\|--api\|--saas] [--ext=lcpp]` | a new app in the [standard layout](project-structure.md), in a folder without files; it says what to type next. Without an option it has a sign-in, see [Getting started](getting-started.md#the-first-app). `--ext=lcpp`: its files end in [`.lcpp`](project-structure.md#file-extensions) |
| `lyncpp serve [dir] [--port N] [--host A]` | run it (`lyncpp dev` is the same) |
| `lyncpp check [dir]` | report mistakes |
| `lyncpp build [dir]` | the same; what was compiled is in `.lyn-cache/` |
| `lyncpp list [dir] [--json]` | pages, endpoints, functions a browser can call, admin views |
| `lyncpp compile <file.lyncpp>` | print the C++ and the JavaScript made from a file |
| `lyncpp migrate [dir]` | run `database/migrations/*.sql`, see [Database](database.md#changing-a-table-later) |
| `lyncpp migrate:rollback [dir]` | undo what the last one did (`lyncpp migrate --back` is the same) |
| `lyncpp migrate:status [dir]` | which have run |
| `lyncpp make:page <name> [dir]` | a new page: `about`, `shop/price-list`, `teas/[id]` |
| `lyncpp make:component <Name> [dir]` | a new component |
| `lyncpp make:migration <name> [dir]` | a new migration; `create_notes` makes the table `notes` |
| `lyncpp make:crud <Model> [field:type ...] [dir]` | a page for a table, see [below](#makecrud) |
| `lyncpp queue:work [dir] [--once]` | run jobs |
| `lyncpp queue:stats [dir]` | how many jobs wait, run, are done or failed |
| `lyncpp queue:failed [dir]` | the jobs that failed for good, and why |
| `lyncpp schedule:list [dir]` | functions with `@Scheduled` |
| `lyncpp schedule:run [dir]` | run those that are due in this minute, once: for the system's cron, with `LYN_JOBS=off` for the server |
| `lyncpp ui:list` | ready-made components |
| `lyncpp ui:add <Name> [dir]`, `lyncpp ui:add --all [dir]` | copy one, or all, into the app |
| `lyncpp service:keygen` | keys for signed requests between services |
| `lyncpp split:plan [dir]` | functions with `@Service` |
| `lyncpp clear [dir]` | delete what was compiled: `.lyn-cache`, or what Lyn made in [another cache folder](project-structure.md#lynjson); never a file of the app |
| `lyncpp lsp` | mistakes while typing, for editors |
| `lyncpp version`, `lyncpp help` | its version, and this list |

## make:crud

```bash
lyncpp make:crud Product name:string price:float      # or --fields=name:string,price:float
lyncpp migrate
```

It writes `ui/pages/Products.lyncpp`, which shows the rows, adds and deletes some, and a migration when there is no such table
yet. For a table that is there it takes the table's columns. Types: `string`, `text`, `int`, `float`, `bool`, `date`,
`datetime`. `--virtual` makes one long list in place of pages, `--force` replaces the file.

Who is signed in may open the page and call its functions. `--public` opens both to everybody. The page of the accounts (`users`, or
`auth.table`) is for the role `admin` unless you say `--public`. Studio's SQL runner gives the role while you develop:
`UPDATE users SET role = 'admin' WHERE email = 'you@example.com'`.

## check

```text
ui/pages/index.lyncpp:9: There is no component Tikets. Did you mean Tickets? [COMPONENT]
```

It ends with status 1 when something is wrong, so it can stop a build. It opens no database and runs no `@Init`.

## lyn.json

The folders, `name`, `database`, `navigation` and `port` are in [Project structure](project-structure.md#lynjson). Also:

| | |
|---|---|
| `lang` | the language of the pages: `"en"` |
| `auth.table`, `auth.id` | the accounts and their key column (`id`), see [Signing in](auth.md) |
| `sessionCookie` | the name of the cookie |
| `admin` | the [Admin Console](admin.md#endpoints)'s title and what it finds |
| `cc` | more for the C++ compiler: `["-lcurl"]` |

## .env

Settings and secrets, one `NAME=value` on a line. What is set in the environment wins. A value with blanks at its ends or a `#` in it
goes in quotes (`"a # b"`); what follows a blank and `#` is a comment.

| | |
|---|---|
| `LYN_ENV`, or `APP_ENV` | `production` (`prod`), or `development` (`dev`, `local`, `test`, `testing`), which is also the default. Any other name counts as production, and the server says so |
| `APP_KEY` | signs sessions and addresses; 32 characters or more |
| `TRUSTED_PROXIES` | addresses of your own web servers in front |
| `LYN_JOBS` | `off`: this server runs no jobs and no schedule |
| `LYN_ADMIN_PASSWORD_HASH`, `LYN_ADMIN_PASSWORD`, `LYN_ADMIN_EMAIL`, `LYN_ADMIN_USER`, `LYN_ADMIN_TOKEN` | the way into the [Admin Console](admin.md#who-gets-in) without an account |
| `LYN_ADMIN_HOSTS`, `LYN_STUDIO_HOSTS` | names that the Admin Console and [Studio](studio.md#who-can-open-it) answer to |
| `MAIL_DRIVER`, `MAIL_FROM`, `SMTP_HOST`, `SMTP_PORT` | [Mail](mail.md) |
| `CACHE_DRIVER`, `REDIS_HOST`, `REDIS_PORT` | [Cache](cache.md) |

In C++: `lyn::Env::get("SHOP_KEY")`.

Outside the app, for the compiler: `LYN_CXX` names the C++ compiler (else `CXX`, else `c++`), and `LYN_CC_JOBS` says how many run
at once (2).
