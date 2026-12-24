# Database

SQLite. `lyn.json` names the file, which is made at the first start:

```json
{ "name": "Tea shop", "database": "database/app.sqlite" }
```

`":memory:"` keeps everything in memory until the server stops.

## Tables

Functions with `@Init` run at every start, before the first visitor:

```cpp
// ui/Tables.lyncpp

// @Init
void tea_tables() {
    lyn::Db::execScript(R"(
        CREATE TABLE IF NOT EXISTS teas (sku TEXT PRIMARY KEY, name TEXT NOT NULL, price REAL NOT NULL, stock INTEGER NOT NULL DEFAULT 10);
        CREATE TABLE IF NOT EXISTS notes (id INTEGER PRIMARY KEY, owner_id INTEGER, title TEXT NOT NULL);
    )");
    if (lyn::Db::scalarInt("SELECT COUNT(*) FROM teas") == 0)
        lyn::Db::exec("INSERT INTO teas (sku, name, price) VALUES ('assam','Assam',3.9), ('sencha','Sencha',4.5), ('mug','Mug',12)");
}
```

In `app/boot.cpp` the function is `void lyn_app_bootstrap(lyn::App& app)`, without `@Init`.

## Rows on a page

A struct with `LYN_JSON` is filled from the columns with the same names:

```cpp
// ui/pages/Teas.lyncpp
struct Tea { std::string sku, name; double price = 0; };
LYN_JSON(Tea, sku, name, price);

lyn::Node Teas() {
    const auto teas = lyn::Db::query<Tea>("SELECT sku, name, price FROM teas ORDER BY name");
    return (
        <main>
            <h1>{teas.size()} teas</h1>
            <ul>{teas.map([&](const Tea& t) { return <li key={t.sku}><a href={"/teas/" + t.sku}>{t.name}</a> {lyn::Fmt::money(t.price)}</li>; })}</ul>
            {teas.empty() && <p>Nothing yet.</p>}
        </main>
    );
}
```

Without a struct, rows are `lyn::Json`: `row.str("name")`.

## Values

Every `?` takes a value from the list, in order. Never build SQL from a visitor's text with `+` or `std::format`.

```cpp
// @Endpoint("GET", "/api/cheap")
lyn::Json api_cheap(const lyn::Request& request) {
    const double most = lyn::toDouble(request.query("max"), 5);
    return lyn::Db::query("SELECT sku, price FROM teas WHERE price <= ? AND stock >= ? ORDER BY price", {most, 1});
}
```

## The calls

They are in `lyn::Db`. A statement that fails throws `std::runtime_error` with what SQLite says; visitors see "Server error". In the
terminal and on the error page, texts of a statement that names a password or another secret are left out.

| | |
|---|---|
| `query(sql, values)`, `query<Tea>(sql, values)` | all rows |
| `one(sql, values)`, `one<Tea>(sql, values)` | the first row: `null`, or an empty `std::optional`, when there is none |
| `scalarInt(sql, values)` | one whole number |
| `exec(sql, values)` | the number of rows that changed |
| `execScript(sql)` | several statements, without values |
| `lastId()` | the `id` of the last `INSERT` |
| `transaction(f)` | all or nothing |
| `csvFromQuery(sql, values)` | the rows as CSV |

## Row by row

```cpp
// @Endpoint("GET", "/api/stock-report")
lyn::Json api_stock_report() {
    int64_t total = 0;
    for (const auto& row : lyn::Db::query("SELECT stock FROM teas")) total += row.integer("stock");
    return lyn::Json::object({{"stock", total}});
}
```

## All or nothing

```cpp
// @Endpoint("POST", "/api/buy/{sku}")
lyn::Json api_buy(const lyn::Request& request) {
    const auto sku = request.param("sku");
    lyn::Db::transaction([&] {
        if (lyn::Db::exec("UPDATE teas SET stock = stock - 1 WHERE sku = ? AND stock > 0", {sku}) != 1) throw lyn::RpcError("Sold out", 409);
        lyn::Db::exec("INSERT INTO notes (title) VALUES ('Sold ' || ?)", {sku});
    });
    return lyn::Json::object({{"ok", true}});
}
```

An exception undoes everything in it. `begin()`, `commit()` and `rollback()` are there too; a transaction that is still open when
the request ends is rolled back, and the log says so.

## Changing a table later

Files in `database/migrations/`, in the order of their names. What stands below `-- down` undoes it:

```sql
-- database/migrations/001_origin.sql
ALTER TABLE teas ADD COLUMN origin TEXT DEFAULT '';
-- down
ALTER TABLE teas DROP COLUMN origin;
```

```bash
lyncpp migrate            # runs what hasn't run yet
lyncpp migrate:rollback   # undoes what the last one did
lyncpp migrate:status     # which have run
```

`lyncpp make:migration add_origin` makes a new file. Its name begins with the time in UTC and is always later than those that are
there, so they run in the order in which they were made.

When one file fails, nothing of that run is kept. `serve` runs no migrations: do that before you start it. It says when some wait.
