# Commands

`[dir]` is the app's folder; without it, the current one.

| | |
|---|---|
| `lyncpp new <dir>` | a new app; a folder that exists is left alone |
| `lyncpp serve [dir] [--port N] [--host A]` | run it |
| `lyncpp serve --reuse` | the same; when this app's server already has the port, say so and end with status 0 |
| `lyncpp serve --debug` | run it for a debugger, see [Debug in VS Code](editors.md#debug-in-vs-code) |
| `lyncpp check [dir]` | report mistakes |
| `lyncpp build [dir]` | the same; what was compiled is in `.lyn-cache/` |
| `lyncpp list [dir] [--json]` | pages, endpoints, functions a browser can call, admin views |
| `lyncpp compile <file.lyncpp>` | print the C++ and the JavaScript made from a file |
| `lyncpp migrate [dir] [--back]` | run `migrations/*.sql`, see [Database](database.md#changing-a-table-later) |
| `lyncpp queue:work [dir] [--once]` | run jobs |
| `lyncpp queue:stats [dir]` | how many jobs wait, run, are done or failed |
| `lyncpp schedule:list [dir]` | functions with `@Scheduled` |
| `lyncpp ui:list` | ready-made components |
| `lyncpp ui:add <Name> [dir]` | copy one into the app |
| `lyncpp service:keygen` | keys for signed requests between services |
| `lyncpp split:plan [dir]` | functions with `@Service` |
| `lyncpp clear [dir]` | delete `.lyn-cache` |
| `lyncpp lsp` | mistakes while typing, for editors |
| `lyncpp version` | its version |

## check

```text
ui/pages/index.lyncpp:9: There is no component Tikets. Did you mean Tickets? [COMPONENT]
```

It ends with status 1 when something is wrong, so it can stop a build. It opens no database and runs no `@Init`.

## lyn.json

| | |
|---|---|
| `name` | the title of pages without one |
| `lang` | the language of the pages: `"en"` |
| `database` | a file, or `":memory:"` |
| `port` | for `serve` without `--port`; else 8080 |
| `navigation` | `"spa"`: links inside the app change the page without loading it |
| `auth.table`, `auth.id` | the accounts and their key column (`id`), see [Signing in](auth.md) |
| `sessionCookie` | the name of the cookie |
| `cc` | more for the C++ compiler: `["-lcurl"]` |

## .env

Settings and secrets, one `NAME=value` on a line. What is set in the environment wins.

| | |
|---|---|
| `LYN_ENV` | `production` or `development` (the default) |
| `APP_KEY` | signs sessions and addresses; 32 characters or more |
| `TRUSTED_PROXIES` | addresses of your own web servers in front |
| `LYN_JOBS` | `off`: this server runs no jobs and no schedule |
| `LYN_ADMIN_PASSWORD`, `LYN_ADMIN_USER`, `LYN_ADMIN_TOKEN` | the way into the [Admin Console](admin.md) without an account |
| `MAIL_DRIVER`, `MAIL_FROM`, `SMTP_HOST`, `SMTP_PORT` | [Mail](mail.md) |
| `CACHE_DRIVER`, `REDIS_HOST`, `REDIS_PORT` | [Cache](cache.md) |

In C++: `lyn::Env::get("SHOP_KEY")`.

Outside the app, for the compiler: `LYN_CXX` names the C++ compiler (else `CXX`, else `c++`), and `LYN_CC_JOBS` says how many run
at once (2).
