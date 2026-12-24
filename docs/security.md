# Security

## Who may do what

Guards are annotations in a comment of their own, above the function. They work above pages, components, endpoints and
server functions. One that is misspelled, in the wrong place or in the middle of other text is an error when compiling,
and so is one that comes after `@brief`, `@note` or another documentation word in the same comment.

| | |
|---|---|
| `// @Auth` | signed in |
| `// @Auth("admin", "staff")` | with one of these roles |
| `// @Permission("loans.approve")` | with this permission |
| `// @RateLimit(10, 60)` | 10 times in 60 seconds from one address |
| `// @Public` | everybody; for server functions only |

```cpp
// @Permission("loans.approve")
std::string approve_loan(int64_t id) { return "Approved loan " + std::to_string(id); }

// @Init
void board_role() {
    lyn::Perms::defineRole("board", "The board");
    lyn::Perms::grantRole("board", "loans.approve");
}
```

- A browser can only call functions that handlers call. Every other name gets the same 404.
- A guard is asked when the request comes from a browser, not when one C++ function calls another.
- `<button permission="loans.approve">` leaves the button out of the page. It guards nothing: the function needs its own.
- A function must still check whether this person may touch this row.

## C++ is C++

Lyn checks what comes in from the browser, and its own code is tested with AddressSanitizer. Your C++ has the dangers C++ always
has: a reference to something that is gone, an index that is too large. Use `.at(i)`, containers and values instead of raw pointers.
When the app crashes, the server starts again by itself.

An exception never stops the server. Visitors see the text of a `lyn::RpcError`; of every other one only "Server error".

While developing, the page of an error shows you what was thrown, the file with its line, and the source around it; so does the
JSON of a server function or an endpoint (`exception`, `file`, `line`). That is for [a browser on this computer](#while-developing)
only, and so is the page of an app that doesn't compile: whoever comes through a tunnel, a proxy or the network gets a plain page.
Passwords and the values of secret settings are masked for everybody, in the terminal too. An exception that is thrown inside the
C++ library (`v.at(9)`) has the line in your file that called it; on macOS a few have none.

## Signing in

Name the table in `lyn.json`:

```json
{ "name": "Shop", "database": "database/app.sqlite", "auth": { "table": "users" } }
```

Then every request looks the account up again: a deleted account is signed out, a changed role counts at once, and a changed
password ends the old sessions. Without `auth.table` none of that happens.

Use `lyn::Auth::hash` and `lyn::Auth::verify` for passwords: 600,000 rounds of PBKDF2. See [Signing in](auth.md).

## While developing

Studio, reloading, the Admin Console without a sign-in and `lyn::isDev()` are only for you: a browser on this computer that asks for
`localhost`, `*.localhost`, `127.0.0.1` or `[::1]`. A tunnel or proxy on this computer connects from here too, for visitors
anywhere, so Lyn reads what it says about them:

- Every address in `X-Forwarded-For`, `X-Real-IP`, `CF-Connecting-IP`, `True-Client-IP`, `X-Client-IP`, `X-Cluster-Client-IP`,
  `Fly-Client-IP` and `Forwarded` has to be this computer's, and so has the name in `X-Forwarded-Host` and in the `host=` of `Forwarded`.
- A proxy that sends `Via` or `X-Forwarded-...` but no address is refused.
- `TRUSTED_PROXIES` changes nothing about it.

**What Lyn can't see.** These pass on nothing about the visitor, who then looks like you and gets Studio, with your database and
`.env`. Never put one in front of a `lyncpp serve` that others can reach, unless it runs in [production](#in-production):

- raw TCP: `ssh -R`, `ngrok tcp` and other forwarded ports
- a proxy that isn't set to pass on the address, such as nginx with only `proxy_pass`

A proxy of your own needs these lines, in nginx:

```nginx
proxy_set_header Host $host;
proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
```

Apache sends the address by itself, and needs `ProxyPreserveHost On`. Then the tools work for you through the proxy too, at a name
like `shop.localhost`.

## In production

```ini
LYN_ENV=production
APP_KEY=at-least-32-characters-from-openssl-rand-hex-32
TRUSTED_PROXIES=127.0.0.1
```

**`serve` runs in development when `LYN_ENV` and `APP_ENV` say nothing, or `development`, `dev`, `local`, `test` or `testing`.**
`production`, `prod` and every name that Lyn doesn't know, such as `staging`, are production; for an unknown one the server says so
once. In production it doesn't start without
`APP_KEY`, and Studio and reloading are off. Keep `.env` out of git. When `.env` is there and can't be read, the server doesn't start:
without it, it would run in development.

Put a web server in front for TLS and for slow or very many visitors: Lyn speaks HTTP/1.1 without TLS.

## Addresses that a visitor gives

Before your server fetches one, ask `lyn::Outbound::allowed(url)`: it refuses addresses inside your network.

## Not included

- Mail goes to a relay on this computer or network: there is no TLS.
- `lyn::Auth::login` trusts what it gets: check the password first.
- Permissions have no expiry.
