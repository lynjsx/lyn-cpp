# Files

Files that the app writes are in `data/storage`, where no address leads. A signed address lets somebody fetch one:

```cpp
// @Endpoint("POST", "/api/teas/export")
lyn::Json api_export_teas() {
    if (!lyn::Storage::put("exports/teas.csv", lyn::Db::csvFromQuery("SELECT sku, name FROM teas ORDER BY sku"))) throw lyn::RpcError("Not written", 500);
    return lyn::Json::object({{"url", lyn::Storage::url("exports/teas.csv", 600)}});
}
```

The address works for 600 seconds, for everybody who has it.

## Read one back

```cpp
// @Endpoint("GET", "/api/terms")
lyn::Response api_terms() {
    auto text = lyn::Storage::get("terms.txt");
    if (!text) {
        text = "Pay within 14 days.";
        lyn::Storage::put("terms.txt", *text);
    }
    return lyn::Response::text(*text);
}
```

`lyn::Storage::exists("terms.txt")` asks, `lyn::Storage::del("terms.txt")` deletes. A path with `..` or through a link out of the
folder is refused.

## Files for everybody

What is in `public/` has an address: `public/logo.svg` is `/logo.svg`.

## Uploads

See [Forms](forms.md#files).
