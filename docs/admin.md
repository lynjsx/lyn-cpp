# Admin Console

`/_lyn/admin` lists the functions with `@Admin` and shows what they answer.

```cpp
// @Admin(title="Members", type="table", group="People")
lyn::Json admin_members() { return lyn::Db::query("SELECT id, name, role FROM users"); }

// @Admin(title="Today", type="stats", group="Shop")
lyn::Json admin_today() { return lyn::Db::one("SELECT COUNT(*) AS teas, SUM(stock) AS packs FROM teas"); }

// @Admin(title="Stock", type="chart", group="Shop")
lyn::Json admin_stock() { return lyn::Db::query("SELECT name AS label, stock AS value FROM teas ORDER BY stock DESC LIMIT 10"); }
```

| `type` | shows |
|---|---|
| `table` | a list of rows |
| `stats`, `detail` | `{"members": 7}` |
| `chart` | `[{"label": "Mon", "value": 5}]` |
| `log` | rows as lines |
| `json` | the value as it is |
| `form` | a field for every value the function takes, and a button |
| `action` | a button |
| `import` | a CSV file, given to the function as a list of rows |

## Forms, actions and imports

```cpp
// @Admin(title="Add a tea", type="form", group="Shop", submitLabel="Add")
std::string admin_add_tea(const std::string& sku, const std::string& name, double price) {
    if (sku.empty() || name.empty()) throw lyn::RpcError("Fill in sku and name", 422);
    lyn::Db::exec("INSERT INTO teas (sku, name, price) VALUES (?, ?, ?)", {sku, name, price});
    return "Added";
}

// @Admin(title="Delete all notes", type="action", group="Shop", confirm="Really delete them all?", danger=true)
std::string admin_wipe_notes() {
    lyn::Db::exec("DELETE FROM notes");
    return "Deleted";
}

// @Admin(title="New prices", type="import", group="Shop")
std::string admin_prices(const lyn::Json& rows) {
    for (const auto& r : rows) lyn::Db::exec("UPDATE teas SET price = ? WHERE sku = ?", {lyn::toDouble(r.str("price")), r.str("sku")});
    return std::to_string(rows.size()) + " rows";
}
```

Also: `description="..."`, `icon="..."`, `order=10`, `groupOrder=1`. With `@Permission` above it too, only staff with that
permission sees and runs it.

## Who gets in

- accounts with the role `admin` or `superadmin`, or the permission `admin.access`
- who knows `LYN_ADMIN_PASSWORD`, when it is set; the name is `LYN_ADMIN_USER`, or `admin`
- requests with the header `X-Lyn-Admin-Token`, when `LYN_ADMIN_TOKEN` has 32 characters or more
- **in development also every browser on this computer**, without signing in

## Access control

The tab **Access Control** shows and changes roles, groups of accounts and permissions, and tells why somebody may do
something or not.

A table can be saved as CSV, without password and token columns. Text that a spreadsheet would run as a formula gets a `'` in
front.
