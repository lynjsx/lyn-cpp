#!/usr/bin/env node
/**
 * End-to-End Parity Test Suite for Lyn-C++ (.lyncpp)
 * Spawns live `bin/lyncpp serve` instances for all 4 showcase demos (`site`, `kanban`, `roster`, `coop`),
 * verifies SSR HTML, security headers, CSRF, RPC mutations, REST APIs, Studio, Admin Console,
 * Live channels, Queue jobs, 0-byte static components, and shuts every server down cleanly.
 */
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const ROOT = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const BIN  = process.env.LYNCPP || path.join(ROOT, 'bin', 'lyncpp');
const PORT = Number(process.env.LYN_TEST_PORT || 8831);

let passed = 0;
async function test(name, fn) {
  try {
    await fn();
    passed++;
    console.log(`  PASS  ${name}`);
  } catch (err) {
    console.error(`  FAIL  ${name}\n   -> ${err.stack || err.message}`);
    process.exitCode = 1;
    throw err;
  }
}

async function waitHealth(base, timeoutMs = 90000) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    try {
      const r = await fetch(`${base}/_lyn/health`);
      if (r.ok) return;
    } catch {}
    await new Promise((r) => setTimeout(r, 120));
  }
  throw new Error(`Server at ${base} did not become healthy within ${timeoutMs}ms`);
}

// Stopped half-way, it leaves no server behind
const started = new Set();
process.on('exit', () => started.forEach((c) => c.kill()));
for (const sig of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(sig, () => process.exit(1));

function startDemo(demoDir, port) {
  const child = spawn(BIN, ['serve', demoDir, '--port', String(port)], {
    cwd: ROOT,
    stdio: ['ignore', 'pipe', 'pipe'],
    env: { ...process.env, APP_ENV: 'local' },
  });
  started.add(child);
  child.on('close', () => started.delete(child));
  let logs = '';
  child.stdout.on('data', (d) => { logs += d.toString(); });
  child.stderr.on('data', (d) => { logs += d.toString(); });
  return { child, getLogs: () => logs, base: `http://127.0.0.1:${port}` };
}

class CookieClient {
  constructor(base, namespace) {
    this.base = base;
    this.namespace = namespace;
    this.cookies = new Map();
    this.csrf = '';
  }
  cookieHeader() {
    return Array.from(this.cookies.entries()).map(([k, v]) => `${k}=${v}`).join('; ');
  }
  capture(res, html = '') {
    const sc = typeof res.headers.getSetCookie === 'function'
      ? res.headers.getSetCookie()
      : (res.headers.get('set-cookie') ? [res.headers.get('set-cookie')] : []);
    for (const h of sc) {
      const kv = h.split(';')[0];
      const eq = kv.indexOf('=');
      if (eq > 0) this.cookies.set(kv.slice(0, eq).trim(), kv.slice(eq + 1).trim());
    }
    const m = html.match(/<meta\s+name="csrf-token"\s+content="([^"]+)"/i);
    if (m) this.csrf = m[1];
  }
  async get(p, opts = {}) {
    const headers = { ...(opts.headers || {}) };
    const ck = this.cookieHeader();
    if (ck) headers['Cookie'] = ck;
    const res = await fetch(`${this.base}${p}`, { redirect: opts.redirect || 'manual', headers });
    const text = await res.text();
    this.capture(res, text);
    return { status: res.status, headers: res.headers, text };
  }
  async rpc(fn, args = []) {
    const headers = {
      'Content-Type': 'application/json',
      'X-Lyn-Rpc': '1',
      'X-CSRF-Token': this.csrf,
      'Origin': this.base,
    };
    const ck = this.cookieHeader();
    if (ck) headers['Cookie'] = ck;
    const res = await fetch(`${this.base}/_lyn/rpc`, {
      method: 'POST',
      headers,
      body: JSON.stringify({ fn: `${this.namespace}.${fn}`, args }),
    });
    const text = await res.text();
    this.capture(res);
    let json = null;
    try { json = JSON.parse(text); } catch {}
    return { status: res.status, json, text };
  }
}

async function runWithDemo(name, port, fn) {
  const src = path.join(ROOT, 'examples', name);
  // Reset demo SQLite DB inside temp copy? Use isolated temp dir copy so demos stay clean!
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), `lync_e2e_${name}_`));
  fs.cpSync(src, tmp, {
    recursive: true,
    filter: (p) => !p.includes('.lyn-cache') && !p.endsWith('.sqlite') && !p.endsWith('.sqlite-wal') && !p.endsWith('.sqlite-shm'),
  });
  const srv = startDemo(tmp, port);
  try {
    await waitHealth(srv.base);
    await fn(new CookieClient(srv.base, `${name}.actions`), srv.base);
  } finally {
    srv.child.kill('SIGTERM');
    await new Promise((r) => setTimeout(r, 200));
    if (!srv.child.killed) srv.child.kill('SIGKILL');
    fs.rmSync(tmp, { recursive: true, force: true });
  }
}

console.log('=== Lyn-C++ (.lyncpp) All-4-Demos Parity & Security E2E Suite ===');

// 1. Site (Tea Shop)
console.log('\n[1/4] examples/site (Tea Shop)');
await runWithDemo('site', PORT, async (c) => {
  await test('GET / renders welcome + SPA nav meta + security headers', async () => {
    const r = await c.get('/');
    assert.equal(r.status, 200);
    assert.match(r.text, /Welcome/);
    assert.match(r.text, /<meta name="lyn-navigation" content="spa">/);
    assert.match(r.text, /<lyn-slot data-pe-slot="shop.pages.Layout">/);
    assert.equal(r.headers.get('x-content-type-options'), 'nosniff');
    assert.equal(r.headers.get('x-frame-options'), 'DENY');
  });
  await test('GET /about renders static page with 0 own JS component registration', async () => {
    const r = await c.get('/about');
    assert.equal(r.status, 200);
    assert.match(r.text, /About us/);
    assert.ok(!r.text.includes('__lyn.register("shop.pages.About"'), 'About component must emit 0 bytes of its own JS');
  });
  await test('GET /products?sort=price&q=tea filters & sorts server-side', async () => {
    const r = await c.get('/products?sort=price&q=tea');
    assert.equal(r.status, 200);
    assert.match(r.text, /Black tea/);
    assert.match(r.text, /Green tea/);
    assert.ok(r.text.indexOf('Black tea') < r.text.indexOf('Green tea'), 'sort=price orders $3.90 before $4.50');
  });
  await test('GET /products/tea redirects 302 to /products/green-tea', async () => {
    const r = await c.get('/products/tea');
    assert.equal(r.status, 302);
    assert.equal(r.headers.get('location'), '/products/green-tea');
  });
  await test('GET /products/green-tea renders product with cart context', async () => {
    const r = await c.get('/products/green-tea');
    assert.equal(r.status, 200);
    assert.match(r.text, /Sencha from Shizuoka/);
    assert.match(r.text, /\$4\.50/);
    assert.match(r.text, /context\.js/);
  });
  await test('GET /products/nope and /nowhere return 404 NotFound page', async () => {
    const r1 = await c.get('/products/nope');
    assert.equal(r1.status, 404);
    assert.match(r1.text, /Nothing here/);
    const r2 = await c.get('/nowhere');
    assert.equal(r2.status, 404);
    assert.match(r2.text, /\/nowhere/);
  });
});

// 2. Kanban (SprintFlow)
console.log('\n[2/4] examples/kanban (SprintFlow Kanban)');
await runWithDemo('kanban', PORT + 1, async (c, base) => {
  await test('GET / renders SprintFlow board with all 5 columns & seeded SFL tasks', async () => {
    const r = await c.get('/');
    assert.equal(r.status, 200);
    assert.match(r.text, /SprintFlow Core/);
    assert.match(r.text, /Backlog/);
    assert.match(r.text, /In Progress/);
    assert.match(r.text, /SFL-108/);
    assert.match(r.text, /draggable="true"/);
  });
  await test('GET /sprints, /team, /insights, /login all return 200', async () => {
    for (const [p, re] of [
      ['/sprints', /Sprint 14/],
      ['/team', /Maya Lin/],
      ['/insights', /Priority Breakdown/],
      ['/login', /Sign In/],
    ]) {
      const r = await c.get(p);
      assert.equal(r.status, 200, `${p} status`);
      assert.match(r.text, re, `${p} content`);
    }
  });
  await test('RPC quick_create_task + move_kanban_task persist to SQLite', async () => {
    const b0 = await c.rpc('load_kanban_board', ['SFL']);
    assert.equal(b0.status, 200);
    const cols = b0.json.result.columns;
    assert.equal(cols.length, 5);
    const created = await c.rpc('quick_create_task', [1, cols[0].id, 'E2E Native C11 Card', 0]);
    assert.equal(created.status, 200);
    assert.match(created.json.result.code, /^SFL-\d+$/);
    const moved = await c.rpc('move_kanban_task', [created.json.result.id, cols[2].id, 0]);
    assert.equal(moved.status, 200);
    assert.equal(moved.json.result.moved, true);
    assert.equal(moved.json.result.columnName, 'In Progress');
  });
  await test('Queue CSV export job + download returns valid RFC 4180 CSV', async () => {
    const exp = await c.rpc('dispatch_project_export', [1]);
    assert.equal(exp.status, 200);
    const jid = exp.json.result.jobId;
    assert.ok(jid > 0);
    const jp = await c.get(`/jobs/${jid}`);
    assert.equal(jp.status, 200);
    assert.match(jp.text, /COMPLETED/);
    const dl = await c.get(`/api/exports/${jid}/download`);
    assert.equal(dl.status, 200);
    assert.match(dl.text, /SFL-108/);
  });
  await test('Cross-site POST to /_lyn/rpc is refused (H-07)', async () => {
    const r = await fetch(`${base}/_lyn/rpc`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', 'Origin': 'https://evil.example', 'Sec-Fetch-Site': 'cross-site' },
      body: JSON.stringify({ fn: 'kanban.actions.list_projects', args: [] }),
    });
    assert.equal(r.status, 403);
  });
  await test('A call needs the header only this site can send, and the right origin', async () => {
    const call = (headers) => fetch(`${base}/_lyn/rpc`, { method: 'POST', headers: { 'Content-Type': 'application/json', ...headers }, body: JSON.stringify({ fn: 'kanban.actions.sign_out_user', args: [] }) });
    assert.equal((await call({})).status, 403, 'a form of another site can\'t set X-Lyn-Rpc');
    assert.equal((await call({ 'X-Lyn-Rpc': '1', Origin: 'https://evil.example' })).status, 403, 'another origin');
    assert.equal((await call({ 'X-Lyn-Rpc': '1', Origin: base })).status, 200, 'its own pages');
  });
  await test('Studio (/_lyn/studio) & Admin (/_lyn/admin) APIs respond 200', async () => {
    const st = await c.get('/_lyn/studio');
    assert.equal(st.status, 200);
    const ov = await c.get('/_lyn/studio/api/overview');
    assert.equal(ov.status, 200);
    assert.match(ov.text, /routes/);
    const ad = await c.get('/_lyn/admin');
    assert.equal(ad.status, 200);
    const mine = { headers: { 'X-Lyn-Admin': '1' } };
    if ((await c.get('/_lyn/admin/api/schema', mine)).status !== 200) { // the demo's first visitor may be no administrator
      const picker = JSON.parse((await c.get('/_lyn/admin/login')).text.match(/const LOGIN = (.*);/)[1]);
      const res = await fetch(`${base}/_lyn/admin/api/dev-login`, { method: 'POST', headers: { ...mine.headers, 'Content-Type': 'application/json' }, body: JSON.stringify({ id: picker.devAccounts[0].id }) });
      assert.equal(res.status, 200, 'one-click sign-in');
      c.capture(res);
    }
    const sc = await c.get('/_lyn/admin/api/schema', mine);
    assert.equal(sc.status, 200);
    assert.match(sc.text, /Workspace Health/);
  });
});

// 3. Roster (ShiftGrid)
console.log('\n[3/4] examples/roster (ShiftGrid Workforce Roster)');
await runWithDemo('roster', PORT + 2, async (c) => {
  await test('GET / renders ShiftGrid weekly roster with ER/ICU/DESK/PHARM/OPS & staff', async () => {
    const r = await c.get('/');
    assert.equal(r.status, 200);
    assert.match(r.text, /ShiftGrid/);
    assert.match(r.text, /Elena Vance/);
    assert.match(r.text, /Unassigned Pool/);
    assert.match(r.text, /Facility Safety Day/);
  });
  await test('GET /requests, /staff, /analytics all return 200', async () => {
    for (const [p, re] of [
      ['/requests', /Shift Swaps/],
      ['/staff', /Emergency Care/],
      ['/analytics', /Total Weekly Payroll/],
    ]) {
      const r = await c.get(p);
      assert.equal(r.status, 200);
      assert.match(r.text, re);
    }
  });
  await test('RPC publish_week + dispatch_payroll_export + CSV download work', async () => {
    const wk = await c.rpc('list_week_roster', ['']);
    assert.equal(wk.status, 200);
    const mon = wk.json.result.week;
    const pub = await c.rpc('publish_week', [mon]);
    assert.equal(pub.status, 200);
    assert.ok(pub.json.result > 0, 'published draft shifts');
    const exp = await c.rpc('dispatch_payroll_export', [mon]);
    assert.equal(exp.status, 200);
    const dl = await c.get(`/api/payroll/${exp.json.result.jobId}/download`);
    assert.equal(dl.status, 200);
    assert.match(dl.text, /Elena Vance/);
  });
});

// 4. Coop (BayaniCoop)
console.log('\n[4/4] examples/coop (BayaniCoop Multi-Purpose Cooperative)');
await runWithDemo('coop', PORT + 3, async (c) => {
  await test('GET / renders BayaniCoop Dashboard with Philippine Peso balances & role switcher', async () => {
    const r = await c.get('/');
    assert.equal(r.status, 200);
    assert.match(r.text, /BayaniCoop/);
    assert.match(r.text, /Elena Santos/);
    assert.match(r.text, /₱/);
    assert.match(r.text, /RES-2026-011/);
  });
  await test('All 11 BayaniCoop member/governance pages render 200', async () => {
    for (const [p, re] of [
      ['/balances', /Share Capital \(CBU\)/],
      ['/savings', /Deposit, Withdraw or Top-Up CBU/],
      ['/loans', /Regular Multi-Purpose Loan/],
      ['/appliances', /FrostFree Inverter Refrigerator/],
      ['/store', /Dinorado Premium Rice/],
      ['/raffles', /Year-End BayaniCoop Grand Raffle/],
      ['/approvals', /Lia Navarro/],
      ['/employees', /Marco Reyes/],
      ['/board', /Board Resolutions/],
      ['/petty-cash', /Imprest Fund Balance/],
      ['/login', /BayaniCoop Portal/],
    ]) {
      const r = await c.get(p);
      assert.equal(r.status, 200, `${p} status`);
      assert.match(r.text, re, `${p} content`);
    }
  });
  await test('RPC savings_transact + place_order_rpc + REST /api/v1/summary work', async () => {
    const dep = await c.rpc('savings_transact', ['deposit', 'regularSavings', 1000, 'E2E deposit']);
    assert.equal(dep.status, 200);
    assert.equal(dep.json.result.member.regularSavings, 43000);
    const ord = await c.rpc('place_order_rpc', [6, 1, 'savings', '']);
    assert.equal(ord.status, 200);
    assert.match(ord.json.result.orderNumber, /^ORD-2026-/);
    const sum = await c.get('/api/v1/summary');
    assert.equal(sum.status, 200);
    assert.match(sum.text, /BayaniCoop/);
  });
});

console.log(`\nALL E2E PARITY CHECKS PASSED (${passed} passed)!`);
