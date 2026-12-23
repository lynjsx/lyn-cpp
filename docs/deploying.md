# Running it for visitors

The server needs `lyncpp`, a C++ compiler and SQLite: the app is compiled there at its first start. `lyncpp` is one file; build it
on a computer of the same kind and copy it.

## 1. Settings

```ini
# .env, readable only for the account that runs the app
LYN_ENV=production
APP_KEY=the-64-characters-of-openssl-rand-hex-32
TRUSTED_PROXIES=127.0.0.1
```

**Without `LYN_ENV=production` it runs in development**: Studio, and the [Admin Console](admin.md#who-gets-in) of an app without
accounts, are open to this computer, and to everybody behind a web server that [doesn't pass on the
address](security.md#while-developing).

## 2. Look first

```bash
lyncpp check /srv/shop
lyncpp migrate /srv/shop
```

An app with a mistake doesn't start.

## 3. Keep it running

```ini
# /etc/systemd/system/shop.service
[Unit]
After=network.target

[Service]
User=shop
WorkingDirectory=/srv/shop
ExecStart=/usr/local/bin/lyncpp serve /srv/shop --port 8080
Restart=always

[Install]
WantedBy=multi-user.target
```

The account must be able to write to `/srv/shop/database`, `/srv/shop/storage` and `/srv/shop/.lyn-cache`.

When the app crashes, the server starts it again, and visitors wait a moment.

## 4. A web server in front

Lyn speaks HTTP/1.1 without TLS. With Caddy:

```text
shop.example.com {
    reverse_proxy 127.0.0.1:8080
}
```

With nginx:

```nginx
location / {
    proxy_pass http://127.0.0.1:8080;
    proxy_set_header Host $host;
    proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
    proxy_set_header X-Forwarded-Proto $scheme;
}
```

`TRUSTED_PROXIES` has the address of that server. Without it every visitor seems to come from there, and `@RateLimit`
counts them together. An IPv6 visitor is counted by the first half of the address: a customer of a provider has all of the other.

## 5. A new version

```bash
cd /srv/shop && git pull && lyncpp check . && lyncpp migrate . && sudo systemctl restart shop
```

In production changed files don't restart the app.

An app that moves to the [standard layout](project-structure.md) has its database and `storage/` moved on the server as well: see
[Changes for existing apps](upgrading.md#after-031).

## Copies

The database is one file. Copy it with SQLite, which is safe while the app runs:

```bash
sqlite3 /srv/shop/database/app.sqlite ".backup /srv/backup/shop.sqlite"
```

Copy `storage/` too.

## Is it up?

`/_lyn/health` answers `{"ok":true}`.
