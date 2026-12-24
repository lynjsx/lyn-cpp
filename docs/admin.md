# Admin Console

`/_lyn/admin` is a site for the people who run the app. It lists functions and endpoints, draws what they answer, and makes a
form for what they take. It is there in development and in production, and looks the same in every Lyn port.

```cpp
// @Auth("admin")
// @Admin(title="Members", type="table", group="People", columns="id,name,role")
lyn::Json admin_members() { return lyn::Db::query("SELECT id, name, role FROM users"); }

// @Auth("admin")
// @Admin(title="Today", type="stats", group="Shop", order=1)
lyn::Json admin_today() { return lyn::Db::one("SELECT COUNT(*) AS teas, SUM(stock) AS packs FROM teas"); }

// @Auth("admin")
// @Admin(title="Stock", type="chart", group="Shop", order=2)
lyn::Json admin_stock() { return lyn::Db::query("SELECT name AS label, stock AS value FROM teas ORDER BY stock DESC LIMIT 10"); }
```

Such a function has no address: only the console calls it. The console's own **Documentation** (at the left) has more
examples, and tells for every item of your app why it is there.

| `type` | shows |
|---|---|
| `table` | a list of rows, to search, sort and save as CSV |
| `stats` | `{"members": 7}`: a figure for each field |
| `detail` | one row, or an object: a line for each field |
| `chart` | `[{"label": "Mon", "value": 5}]` |
| `log` | rows as lines |
| `form` | a field for every value the function takes, and a button |
| `action` | a button |
| `import` | a CSV file, given to the function as a list of rows |
| `custom` | the answer as it is, as JSON |

Without `type` the name decides: `list_...` is a table, `import_...` an import, `delete_...` an action. Any of them can take values:
a table with `const std::string& role` has a field `role` above it.

## Forms, actions and imports

```cpp
// @Auth("admin")
// @Admin(title="Add a tea", type="form", group="Shop", submitLabel="Add", fields='{"kind": {"options": ["black", "green"]}, "price": {"min": 0, "step": 0.1}}')
std::string admin_add_tea(const std::string& sku, const std::string& name, const std::string& kind = "black", double price = 2.5) {
    const auto errors = lyn::Validator::check(lyn::Json::object({{"sku", sku}, {"name", name}}),
                                              lyn::Json::object({{"sku", "required|max:20"}, {"name", "required"}}));
    if (!errors.empty()) throw lyn::Invalid(errors);   // each message beside its field
    lyn::Db::exec("INSERT INTO teas (sku, name, price) VALUES (?, ?, ?)", {sku, name, price});
    return "Added a " + kind + " tea";
}

// @Auth("admin")
// @Admin(title="Delete all notes", type="action", group="Shop", confirm="Really delete them all?", danger=true)
std::string admin_wipe_notes() {
    lyn::Db::exec("DELETE FROM notes");
    return "Deleted";
}

// @Auth("admin")
// @Admin(title="New prices", type="import", group="Shop", columns="sku,price")
std::string admin_prices(const lyn::Json& rows) {
    for (const auto& r : rows) lyn::Db::exec("UPDATE teas SET price = ? WHERE sku = ?", {lyn::toDouble(r.str("price")), r.str("sku")});
    return std::to_string(rows.size()) + " rows";
}
```

Numbers and `bool` make a number field and a checkbox; lists, maps and structs with `LYN_JSON` a field for JSON. A default value
(`double price = 2.5`) is in the field already, and a `std::optional` may stay empty.

## What @Admin takes

| | |
|---|---|
| `title`, `description`, `icon` | the heading, a line under it, a [picture](#tabs) |
| `group`, `order`, `groupOrder` | the tab, the place in it, the place of the tab |
| `type` | see above |
| `fields='{"role": {...}}'` | JSON for a field: `label`, `type`, `options`, `placeholder`, `help`, `default`, `required`, `min`, `max`, `step`, `rows` |
| `columns="id,name"` | which columns of a table come first; the columns of an import's example file |
| `confirm`, `danger`, `submitLabel` | ask first, a red button, its text |
| `autoLoad=false` | don't load it before somebody asks |
| `ability="shop.prices"` | who may see and run it: a permission, or a role |
| `hidden=true` | leave it out |

## Endpoints

An endpoint takes the request, not values, so `fields` names what it reads. `{id}` in the address is a field by itself:

```cpp
// @Endpoint("GET", "/api/admin/teas/{sku}/notes")
// @Auth("admin")
// @Admin(title="Notes of a tea", type="log", group="Shop", fields='{"limit": {"type": "number", "default": 20}}')
lyn::Json api_admin_tea_notes(const lyn::Request& request) {
    return lyn::Db::query("SELECT title FROM notes WHERE title LIKE ? LIMIT ?", {"%" + request.param("sku") + "%", lyn::toInt(request.query("limit"), 20)});
}
```

Some are there without `@Admin`: endpoints below `/api/admin` or `/admin`, functions that a page calls whose name begins with
`admin_`, and those with `@Auth("admin")`. A plain function never is. In `lyn.json`:

```json
{ "admin": { "title": "Tea shop office", "permission": "shop.manage", "autoDiscover": false, "includeAll": false } }
```

| | |
|---|---|
| `title` | the console's name; else the app's `name` with "Admin" after it |
| `permission` | who may come in beside administrators; else `admin.access` |
| `autoDiscover` | `false`: only what has `@Admin` |
| `includeAll` | `true`: every endpoint and every function a page calls |

## Tabs

```cpp
static lyn::Json forget(const lyn::Json& args) {
    const std::string name = args.str("name");
    if (!args.flag("dry_run")) lyn::Cache::del(name);
    return "Forgot " + name;
}

// @Init
void shop_admin() {
    lyn::Admin::group("Shop", "database", 1, "Teas, prices and notes");   // name, icon, order, description
    lyn::Admin::group("People", "users", 2, "Members and staff");
    lyn::Admin::add({.id = "forget", .title = "Forget a cached value", .group = "Shop", .type = "action",
                     .params = "name, dry_run:bool", .run = forget});
}
```

`lyn::Admin::group` says how a tab looks. `lyn::Admin::add` puts a plain C++ function in the console, for example one of a library; it
gets its values as an object. Its other fields are those of `@Admin`: `.description`, `.icon`, `.fields`, `.columns`, `.ability`,
`.confirm`, `.submitLabel`, `.order`, `.danger`. Both also work in `app/boot.cpp`.

The console's documentation shows all icons and copies their names.

## Who gets in

Somebody signs in at `/_lyn/admin` with an account of the app (`auth.table` in `lyn.json`, see [Signing in](auth.md)), or is
signed in to the app already. It has to be:

- an account with the role `admin`, `super`, `superadmin`, `super_admin` or `owner`, or
- one with the permission `admin.access` (or the one of `lyn.json`).

An app without accounts, or a second way in, has one name and password in `.env`:

| | |
|---|---|
| `LYN_ADMIN_PASSWORD_HASH` | what `lyn::Auth::hash` gives for the password |
| `LYN_ADMIN_PASSWORD` | or the password itself |
| `LYN_ADMIN_EMAIL`, `LYN_ADMIN_USER` | the name; else `admin` |
| `LYN_ADMIN_TOKEN` | for scripts: requests with it in the header `X-Lyn-Admin-Token` count as an administrator's; 32 characters or more |
| `LYN_ADMIN_HOSTS` | names the console answers to, `office.example.com`; without it, every name on a live site, and while developing only `localhost`, `*.localhost` and IP addresses (without a password only this computer's) |

While a password is set there, the sign-in page takes only that one.

**In development, an app that has neither accounts nor a password in `.env` is open to a browser on this computer.** Every other
app asks, also in development and at this computer: a password there lets nobody in without it, you neither.

When the database can't be read, nobody can tell whether the app has accounts: the console stays closed for everybody then, and
says so (403, its API 503). `LYN_ADMIN_PASSWORD_HASH` or `LYN_ADMIN_PASSWORD` in `.env` still lets you in.

While no password is set in `.env`, the sign-in page lists the administrators' accounts, and one click signs in. That is for the
developer only:

- The address in the browser is `localhost`, `*.localhost`, `127.0.0.1` or `[::1]`. A name in `LYN_ADMIN_HOSTS` doesn't count, since
  it may be a tunnel's; the page then says to open it at `localhost`.
- The request comes from this computer, and not for the visitor of a tunnel or proxy, except those that
  [Lyn can't tell from you](security.md#while-developing).

Such a session ends when it comes from elsewhere, when the account changes, and when a password is set.

To show somebody the console of your computer, set `LYN_ADMIN_PASSWORD`, the tunnel's name in `LYN_ADMIN_HOSTS`, and use an HTTP
tunnel, such as `ngrok http` or `cloudflared`.

Being in the console isn't enough to run something: `@Auth`, `@Permission`, `@RateLimit` and `ability` of each function count here
too, for administrators as for everybody, and what somebody may not run they don't see. Give the role what it needs:
`lyn::Perms::grantRole("admin", "*")`. Only who came in with the password or the token of `.env` has no account to
ask about, and may run everything.

After ten tries in a minute an address has to wait.

## Access control

The tab **Access Control** shows and changes roles, permissions, groups of accounts and exceptions for single accounts, tells
why an account may do something or not, and lists who changed what. Changes count at once, are kept in the database, and are
laid over what the app's code defines. It is for administrators and accounts with the permission `admin.rbac`; those can't give
away a permission that they don't have.
