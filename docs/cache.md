# Cache

Keep an answer that takes long to work out:

```cpp
// @Endpoint("GET", "/api/tea-stats")
lyn::Json api_tea_stats() {
    auto stats = lyn::Cache::get("tea-stats");
    if (stats.isNull()) {
        stats = lyn::Db::one("SELECT COUNT(*) AS teas, AVG(price) AS price FROM teas");
        lyn::Cache::set("tea-stats", stats, 600);
    }
    return stats;
}
```

The last value is how many seconds it lasts. `lyn::Cache::del("tea-stats")` takes it out sooner.

## One value for each visitor

Put the account into the key, or one visitor sees what is another's:

```cpp
// @Auth
// @Endpoint("GET", "/api/my-cart")
lyn::Json api_my_cart() {
    const auto cart = lyn::Cache::get("cart:" + lyn::Auth::id());
    return cart.isNull() ? lyn::Json::array() : cart;
}
```

## Where it is

| `CACHE_DRIVER` | |
|---|---|
| `memory` | in the server; the default, gone after a restart |
| `file` | `.lyn-cache/data` |
| `redis` | `REDIS_HOST` and `REDIS_PORT`; several servers share it. The keys begin with `lyn:cache:` |
