# Testing

## Every change

```bash
lyncpp check
```

It compiles everything and finds unknown names, components, annotations and permissions.

## A running app

Test from outside, with the tool you like. With Node:

```js
// tests/app.mjs: node tests/app.mjs
import assert from 'node:assert';
import { spawn } from 'node:child_process';

const base = 'http://127.0.0.1:8099';
const server = spawn('lyncpp', ['serve', '.', '--port', '8099'], { stdio: 'ignore' });
try {
  for (let i = 0; i < 100; i++) {
    if (await fetch(`${base}/_lyn/health`).then(r => r.ok, () => false)) break;
    await new Promise(r => setTimeout(r, 100));
  }
  const page = await fetch(`${base}/`);
  assert.equal(page.status, 200);
  assert.match(await page.text(), /It works/);

  const order = await fetch(`${base}/_lyn/rpc`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' },
    body: JSON.stringify({ fn: 'app.components.order_tickets', args: [3] }),
  });
  assert.deepEqual(await order.json(), { ok: true, result: 'Ordered: 3 tickets' });
  console.log('ok');
} finally { server.kill(); }
```

This one passes in a new app made with `lyncpp new`. It goes with the page that `lyncpp new` made: change it when you change that.

- Give the tests a database of their own: a copy of the app with `"database": ":memory:"` in `lyn.json`.
- `MAIL_DRIVER=fake` sends no mail, and none is kept for Studio.
- A wrong answer for a function: `{"ok": false, "error": "..."}`, with the status of `@Auth` (401, 403), `@RateLimit` (429) or
  `lyn::RpcError`.
- For clicks, use a browser tool such as Playwright.

## Your own C++

Put what you want to test alone into a `.cpp` file in `app/`, and compile it with a test of yours.

To find memory mistakes in the C++ of an app, build Lyn with sanitizers and run the app with that:

```bash
make SAN=1
./build/asan/lyncpp serve my-app
```

## In GitHub Actions

```yaml
- run: sudo apt-get update && sudo apt-get install -y libsqlite3-dev build-essential
- run: git clone --depth 1 -b v0.4.0 https://github.com/lynjsx/lyn-cpp /tmp/lyn && make -C /tmp/lyn
- run: /tmp/lyn/bin/lyncpp check .
```
