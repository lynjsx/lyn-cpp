# Splitting an app

Mark what other services would need:

```cpp
// @Service("stock")
// @Auth
int64_t stock_of(const std::string& sku) { return lyn::Db::scalarInt("SELECT stock FROM teas WHERE sku = ?", {sku}); }
```

```bash
lyncpp split:plan        # lists the functions with @Service and their files
lyncpp service:keygen    # makes keys for signed requests
```

That is a plan, not a split: `@Service` changes nothing while the app runs. To talk to an app from another program, give it
an [endpoint](endpoints.md).

## Signed requests

Both sides know one secret. The sender signs, the receiver checks, and a request that is sent twice is refused:

```cpp
// @Endpoint("POST", "/internal/ping")
std::string internal_ping(const lyn::Request& request) {
    if (!lyn::Service::verify(lyn::Env::get("SERVICE_HMAC_SECRET"), request)) throw lyn::RpcError("Not signed", 401);
    return "pong";
}

// @Endpoint("GET", "/internal/example")
lyn::Json internal_example() {
    const auto time = lyn::Date::now();
    const auto nonce = lyn::Crypto::randomHex(16);
    const auto secret = lyn::Env::get("SERVICE_HMAC_SECRET");
    return lyn::Json::object({{"X-Service", "shop"}, {"X-Time", std::to_string(time)}, {"X-Nonce", nonce},
                              {"X-Signature", lyn::Service::sign(secret, "shop", "POST", "/internal/ping", "{}", time, nonce)}});
}
```

The second function shows what the sender puts into the headers; don't leave it in an app. Lyn has no HTTP client: use libcurl for
the sending side.
