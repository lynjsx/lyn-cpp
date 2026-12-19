# Endpoints

An address that answers with data instead of a page:

```cpp
// @Endpoint("GET", "/api/teas/{sku}")
lyn::Json api_tea(const lyn::Request& request) {
    const auto tea = lyn::Db::one("SELECT sku, name, price FROM teas WHERE sku = ?", {request.param("sku")});
    if (!tea) throw lyn::RpcError("No such tea", 404);
    return tea;
}
```

```bash
curl http://127.0.0.1:8080/api/teas/mug
```

The method is `GET`, `POST`, `PUT`, `PATCH` or `DELETE`. Another method on the same address gets 405.

## What was sent

`request.body()` is a JSON body, or the fields of a form. `request.files()` has [the files](forms.md#files).

```cpp
// @Endpoint("POST", "/api/teas")
// @RateLimit(30, 60)
lyn::Response api_add_tea(const lyn::Request& request) {
    const auto tea = request.body();
    if (tea.str("sku").empty() || tea.str("name").empty()) throw lyn::RpcError("sku and name, please", 422);
    lyn::Db::exec("INSERT OR IGNORE INTO teas (sku, name, price) VALUES (?, ?, 0)", {tea.str("sku"), tea.str("name")});
    return lyn::Response::json(lyn::Json::object({{"id", lyn::Db::lastId()}}), 201);
}
```

```bash
curl -X POST http://127.0.0.1:8080/api/teas -H 'Content-Type: application/json' -d '{"sku":"rooibos","name":"Rooibos"}'
```

## A change

```cpp
// @Endpoint("PATCH", "/api/teas/{sku}")
// @RateLimit(30, 60)
lyn::Json api_rename_tea(const lyn::Request& request) {
    const auto changed = lyn::Db::exec("UPDATE teas SET name = ? WHERE sku = ?", {request.body().str("name"), request.param("sku")});
    if (changed != 1) throw lyn::RpcError("No such tea", 404);
    return lyn::Json::object({{"ok", true}});
}
```

## Other answers

| | |
|---|---|
| `return value;` | JSON with status 200: any type that a [server function](server-functions.md#values) returns |
| `throw lyn::RpcError("No such tea", 404);` | this status and `{"ok": false, "error": "No such tea"}` |
| `lyn::Response::json(value, 201)` | JSON with another status |
| `lyn::Response::text(t)`, `lyn::Response::html(h)` | text, HTML as it is |
| `lyn::Response::csv("teas.csv", rows)` | a CSV file that the browser saves |
| `lyn::Response::file("a.pdf", "application/pdf", data)` | any other file |
| `lyn::Response::redirect("/about")` | another address of this app |

```cpp
// @Endpoint("GET", "/api/teas.csv")
lyn::Response api_teas_csv() {
    return lyn::Response::csv("teas.csv", lyn::Db::query("SELECT sku, name, price FROM teas ORDER BY sku"));
}

// @Endpoint("GET", "/robots.txt")
lyn::Response robots() { return lyn::Response::text("User-agent: *\nDisallow: /api/\n"); }
```

## What else a request has

`request.method()`, `request.path()`, `request.query("page")`, `request.header("Accept-Language")`, `request.cookie("name")`,
`request.ip()`. Elsewhere, `lyn::request()` is the request that is answered now.

## Guards

`@Auth`, `@Permission` and `@RateLimit` work above endpoints too, and answer 401, 403 and 429 as JSON. Without one an
endpoint is open to everybody.

Except for `GET` and `HEAD`, requests that a browser sends from another site get 403.

## Is the server up?

`/_lyn/health` answers `{"ok":true}` without touching the app.
