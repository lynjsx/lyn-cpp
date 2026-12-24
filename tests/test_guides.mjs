// What the guides promise happens: all their programs stand in one app, and that app is asked and clicked.
// node tests/test_guides.mjs
import fs from 'node:fs';
import path from 'node:path';
import { LYNC, PORT, ROOT, TMP, app, ask, check, chrome, done, rpc, run, same, serve, sleep } from './lib.mjs';

const read = f => fs.readFileSync(path.join(ROOT, 'docs', f), 'utf8');
const files = {};
let n = 0;
for (const f of fs.readdirSync(path.join(ROOT, 'docs')).sort())
  for (const [, code] of read(f).matchAll(/```cpp(?: kit)?\n([^]*?)```/g))
    files[code.match(/^\/\/ (ui\/\S+\.lyncpp)\n/)?.[1] || `ui/guides/${f.slice(0, -3).replaceAll('-', '_')}_${++n}.lyncpp`] = code;
const show = { Order: 'TeaOrder', Tips: 'TipJar', Search: 'TeaSearch', Loan: 'LoanCheck', Basket: 'BasketPage', Packs: 'PackCounter', Join: 'JoinForm', Bench: 'Workbench', Price: 'PriceTag', Panels: 'PanelPage', Stocks: 'Stock', ReportsPage: 'Reports', TicketsPage: 'Tickets', CounterPage: 'Counter', StepsPage: 'Steps', Notes: 'NoteList' };
for (const [p, c] of Object.entries(show)) files[`ui/pages/${p.toLowerCase()}.lyncpp`] = `lyn::Node ${p}() { return <main id="here"><${c} /></main>; }\n`;
files['ui/pages/index.lyncpp'] = 'lyn::Node Index() { return <h1>Guides</h1>; }\n';
files['public/style.css'] = 'body{margin:0}';
files['database/migrations/001_origin.sql'] = read('database.md').match(/```sql\n([^]*?)```/)[1];
files['.env'] = 'SERVICE_HMAC_SECRET=the secret of the two services\n';
const dir = app('guides', files, { auth: { table: 'users' }, navigation: 'spa' });
for (const c of ['Card', 'DataTable', 'Toast']) await run(['ui:add', c, dir]);

const compiled = await run(['check', dir]);
check(compiled.code === 0, 'all programs of the guides compile together', compiled.out);
same((await run(['split:plan', dir])).out.includes('stock_of'), true, 'split:plan');
check(/sweep_notes/.test((await run(['schedule:list', dir])).out), 'schedule:list');
const there = await run(['migrate', dir]);
check(there.code === 0 && there.out.includes('001_origin.sql'), 'the migration', there.out);
check((await run(['migrate', dir, '--back'])).out.includes('undone'), 'and back');

let s, browser;
const json = (url, method = 'GET', data, cookie = '') => ask(s, url, { method, headers: { ...(data ? { 'Content-Type': 'application/json' } : {}), ...(cookie ? { Cookie: cookie } : {}) }, body: data && JSON.stringify(data) });
const bare = t => t.replace(/<!--.*?-->/g, '');
try {
  s = await serve(dir, PORT);
  const text = async (url, o) => bare((await ask(s, url, o)).text);

  // pages.md
  check(/<h1>mug<\/h1>/.test(await text('/teas/mug')) && /Good tea/.test(await text('/teas/mug')), 'a part of the address, and the default');
  check(/Wash by hand/.test(await text('/teas/mug?tab=care')), 'a value of the query');
  check(/1999, page 2, up to 12\.50/.test(await text('/archive/1999?page=2&max=12.50')), 'numbers of the address', await text('/archive/1999?page=2&max=12.50'));
  const gone = await ask(s, '/archive/1900');
  check(gone.status === 404 && /Nothing here/.test(gone.text), 'Page::notFound', gone.text);
  check((await ask(s, '/nowhere')).status === 404, 'an unknown address');
  const home = await text('/');
  check(/<nav>/.test(home) && /rel="icon" href="\/icon.svg"/.test(home) && /style\.css/.test(home) && /aria-current="page"/.test(home), 'the layout', home);
  check(!/<nav>/.test(await text('/receipt')), '@NoLayout');
  const old = await ask(s, '/old-address');
  same([old.status, old.headers.location], [302, '/about'], 'a redirect');
  same([(await ask(s, '/accounts')).status, (await ask(s, '/accounts')).headers.location], [302, '/login'], 'a guest goes to the sign-in page');

  // forms.md
  const form = (url, body, headers = {}) => ask(s, url, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded', ...headers }, body });
  same((await form('/contact/send', 'email=a%40b.co&text=hi')).headers.location, '/about', 'a form without JavaScript');
  same((await form('/contact/send', 'email=')).status, 422, 'and one that is empty');
  same((await form('/contact/send', 'email=a&text=b', { Origin: 'https://elsewhere.example' })).status, 403, 'a post from another site');
  const file = data => ask(s, '/photo/send', { method: 'POST', headers: { 'Content-Type': 'multipart/form-data; boundary=X' }, body: Buffer.concat([Buffer.from('--X\r\nContent-Disposition: form-data; name="photo"; filename="../../a.png"\r\n\r\n'), data, Buffer.from('\r\n--X--\r\n')]) });
  const png = Buffer.concat([Buffer.from([0x89, 0x50, 0x4e, 0x47, 13, 10, 26, 10, 0, 0, 0, 13]), Buffer.from('IHDR\0\0')]);
  const sent = (await file(png)).json;
  same(sent?.size, png.length, 'an uploaded picture');
  same((await ask(s, sent.url)).headers['content-type'], 'image/png', 'is at its signed address');
  same((await file(Buffer.from('<script>'))).status, 422, 'a file that only says it is a picture');
  same((await rpc(s, 'place_tea_order', ['Ann', 2])).json, { ok: true, result: 'Thank you, Ann' }, 'place_tea_order');
  same((await rpc(s, 'place_tea_order', ['Ann', 99])).json, { ok: false, error: 'A name, please, and 1 to 20 packs' }, 'and its error');

  // server-functions.md
  same([(await rpc(s, 'check_loan', [6000])).json.result, (await rpc(s, 'check_loan', [1000])).json.result], ['This loan needs a co-maker', 'No co-maker needed'], 'check_loan');
  check((await rpc(s, 'check_loan', ['x'])).status === 422 && (await rpc(s, 'check_loan', [1.5])).status === 422 && (await rpc(s, 'check_loan', [3e9])).status === 422, 'a value of another type, or one that does not fit');
  same((await rpc(s, 'search_teas', ['en'])).json.result, [{ sku: 'sencha', name: 'Sencha' }], 'search_teas');
  same((await rpc(s, 'search_teas', [''])).json.error, 'Type a word first', 'lyn::RpcError');
  same([(await rpc(s, 'remove_my_note', [1])).status, (await rpc(s, 'stock_of', ['mug'])).status], [404, 404], 'functions that no handler calls');
  same((await rpc(s, 'give-tip', [1234.5])).json.result, 'Thank you for $1,234.50', '@Rpc');

  // endpoints.md
  same((await json('/api/teas/mug')).json, { sku: 'mug', name: 'Mug', price: 12 }, 'an endpoint');
  same([(await json('/api/teas/none')).status, (await json('/api/teas/none')).json], [404, { ok: false, error: 'No such tea' }], 'lyn::RpcError with a status');
  same((await json('/api/teas/mug', 'DELETE')).status, 405, 'another method');
  same((await json('/api/teas', 'POST', { sku: 'rooibos', name: 'Rooibos "Red"' })).status, 201, 'a JSON body');
  same((await json('/api/teas/rooibos')).json.name, 'Rooibos "Red"', 'was stored as it is');
  same((await json('/api/teas', 'POST', { sku: 'x' })).status, 422, 'a missing field');
  same([(await json('/api/teas/rooibos', 'PATCH', { name: 'Red bush' })).status, (await json('/api/teas/rooibos')).json.name, (await json('/api/teas/none', 'PATCH', { name: 'x' })).status], [200, 'Red bush', 404], 'a change');
  const csv = await ask(s, '/api/teas.csv');
  check(/attachment; filename="teas.csv"/.test(csv.headers['content-disposition']) && /^sku,name,price/.test(csv.text), 'a download', csv.text);
  const robots = await ask(s, '/robots.txt');
  same([robots.text, robots.headers['content-type']], ['User-agent: *\nDisallow: /api/\n', 'text/plain; charset=utf-8'], 'Response::text');
  same((await json('/_lyn/health')).json, { ok: true }, 'health');

  // database.md
  check(/4 teas/.test(await text('/teas')) && /\$12\.00/.test(await text('/teas')), 'rows on a page');
  same((await json('/api/cheap?max=4')).json.map(t => t.sku), ['rooibos', 'assam'], 'values in SQL');
  same((await json('/api/stock-report')).json, { stock: 40 }, 'row by row');
  same((await json('/api/buy/mug', 'POST')).json, { ok: true }, 'a transaction');
  same((await json('/api/stock-report')).json, { stock: 39 }, 'that was kept');
  for (let i = 0; i < 9; i++) await json('/api/buy/mug', 'POST');
  same([(await json('/api/buy/mug', 'POST')).status, (await json('/api/buy/none', 'POST')).status], [409, 409], 'Db::exec gives the number of rows');

  // json-dates-money.md
  const want = f => JSON.parse(read(f).split('```json\n').at(-1).split('```')[0]);
  same((await json('/api/order-example')).json, want('json-dates-money.md'), 'the JSON in the guide');
  same((await json('/api/read-example')).json, { was: 'Mug', next: 8 }, 'reading JSON');
  const dates = (await json('/api/dates')).json;
  check(dates.due === '2027-01-13' && /^\d{4}-\d\d-\d\d$/.test(dates.today) && Math.abs(dates.now - Date.now() / 1000) < 60, 'dates', dates);
  check(/₱4\.50/.test(await text('/invoice')) && /₱42\.00/.test(await text('/invoice')), 'money', await text('/invoice'));
  same((await json('/api/loan')).json, { monthlyPayment: 2665.46, netProceeds: 29400 }, 'a loan');

  // validation.md
  const wrong = await json('/api/members/check', 'POST', { name: 'A', email: 'a@b.co', age: '17' });
  same([wrong.status, wrong.json], [422, want('validation.md')], 'the errors in the guide');
  same((await json('/api/members/check', 'POST', { name: 'Ann', email: 'a@b.co' })).json, {}, 'no errors');
  same((await rpc(s, 'join_club', ['nope'])).json.result, { email: ['Must be a valid email address.'] }, 'errors for a form');

  // auth.md
  same((await rpc(s, 'sign_in', ['ann@example.com', 'wrong'])).json.error, 'Wrong email or password', 'a wrong password');
  same((await rpc(s, 'sign_in', ['nobody@example.com', 'wrong'])).json.error, 'Wrong email or password', 'an unknown account');
  const ann = (await rpc(s, 'sign_in', ['ann@example.com', 'correct horse'])).cookie;
  const me = await text('/me', { headers: { Cookie: ann } });
  check(/Hello, Ann/.test(me) && /Reports/.test(me) && !/password/.test(me), 'signed in, with a permission', me);
  check(/Remove member/.test(await text('/reportspage', { headers: { Cookie: ann } })) && !/Remove member/.test(await text('/reportspage')), 'members.* covers members.remove');
  same((await ask(s, '/accounts', { headers: { Cookie: ann } })).status, 403, 'a wrong role');
  same([(await rpc(s, 'remove_member', [7])).status, (await rpc(s, 'remove_member', [7], ann)).json.result], [401, 'Removed 7'], '@Permission');
  same([(await json('/api/my-cart')).status, (await json('/api/my-cart', 'GET', undefined, ann)).json], [401, []], 'a value for each account');
  let visitor = '';
  const visits = [];
  for (let i = 0; i < 5; i++) { const r = await ask(s, '/api/visits', { headers: visitor ? { Cookie: visitor } : {} }); visitor = r.cookie || visitor; visits.push(r.json); }
  same(visits, [1, 2, 3, 4, 1], 'the session');

  // queue-and-schedule.md, mail.md
  same((await json('/api/letters', 'POST')).status, 202, 'a job');
  same((await json('/api/letters/later', 'POST')).json, (await json('/api/letters/later', 'POST')).json, 'a job with a name is there once');
  await json('/api/welcome', 'POST', { email: 'ann@example.com' });
  let jobs = '';
  for (let i = 0; i < 60; i++) { jobs = await text('/joblist', { headers: { Cookie: ann } }); if (/1 wait, 0 run/.test(jobs)) break; await sleep(250); }
  check(/write_letters: completed 100%/.test(jobs) && /welcome_mail: completed/.test(jobs), 'jobs were done', jobs);
  check(/Hello Ann,[^]*Glad you/.test(fs.readFileSync(path.join(dir, '.lyn-cache/mail.log'), 'utf8')), '.lyn-cache/mail.log');

  // cache.md, storage.md
  const before = (await json('/api/tea-stats')).text;
  await json('/api/teas', 'POST', { sku: 'late', name: 'Late' });
  same((await json('/api/tea-stats')).text, before, 'the cache');
  const url = (await json('/api/teas/export', 'POST')).json.url;
  check(/^sku,name/.test(await text(url)), 'a signed address', url);
  same((await ask(s, url.replace(/sig=.{6}/, 'sig=000000'))).status, 403, 'a changed one');
  same([await text('/api/terms'), await text('/api/terms')], ['Pay within 14 days.', 'Pay within 14 days.'], 'a file');
  check(fs.existsSync(path.join(dir, 'storage/terms.txt')), 'is in storage/');

  // microservices.md
  const at = String(Math.floor(Date.now() / 1000));
  same((await ask(s, '/internal/ping', { method: 'POST', headers: { 'X-Service': 'shop', 'X-Time': at, 'X-Nonce': 'n1', 'X-Signature': '00' }, body: '{}' })).status, 401, 'a request without a signature');

  // admin.md, components.md, browser-code.md
  same((await ask(s, '/_lyn/admin/api/schema', { headers: { 'X-Lyn-Admin': '1', Cookie: ann } })).status, 403, 'the Admin Console is not for Ann');
  await run([path.join(dir, 'database/app.sqlite'), '.timeout 5000', "UPDATE users SET role = 'admin' WHERE email = 'ann@example.com'"], { bin: 'sqlite3' });
  const schema = (await ask(s, '/_lyn/admin/api/schema', { headers: { 'X-Lyn-Admin': '1', Cookie: ann } })).text;
  check(['Members', 'Today', 'Stock', 'Add a tea', 'New prices'].every(t => schema.includes(t)), 'but for administrators, and lists what the guide makes', schema);
  const panels = await text('/panels');
  check(/class="panel level-2"><h2>People/.test(panels) && /1\. Ann/.test(panels) && /panel level-1"><h2>Untitled/.test(panels), 'values from the tag, and children', panels);
  const price = await text('/price');
  check(/100/.test(price) && !/bought/i.test(price) && !/\b70\b/.test(price), 'a value of the server only is not sent', price);
  check(/Assam/.test(await text('/stocks')), 'components of the kit');

  browser = await chrome(PORT + 5);
  if (!browser) console.log('  no Chrome on this computer: nothing was clicked');
  else {
    const page = await browser.page();
    const click = label => page.js(`[...document.querySelectorAll('button')].find(b => b.innerText.trim() === ${JSON.stringify(label)}).click()`);
    const type = (sel, v) => page.js(`(e => { e.value = ${JSON.stringify(v)}; e.dispatchEvent(new Event('input', { bubbles: true })); })(document.querySelector(${JSON.stringify(sel)}))`);
    const sees = t => page.until(`document.body.innerText.includes(${JSON.stringify(t)})`, `the page shows "${t}"`).then(() => check(true, t), e => check(false, e.message));
    const open = p => page.go(s.base + p);
    await open('/order'); await type('input[type=text]', 'Ann'); await type('input[type=number]', '3'); await sees('Order 3, size M');
    await page.js(`document.querySelector('form button').click()`); await sees('Thank you, Ann');
    await type('input[type=number]', '30'); await page.js(`document.querySelector('form').dispatchEvent(new Event('submit', { bubbles: true, cancelable: true }))`); await sees('A name, please');
    await page.js(`document.querySelector('input[type=checkbox]').click()`); await page.until(`document.querySelector('textarea')`, 'a checkbox shows the note');
    await open('/search'); await click('Search'); await sees('Type a word first');
    await type('input', 'sen'); await click('Search'); await sees('Sencha');
    await open('/loan'); for (let i = 0; i < 4; i++) await click('More'); await click('Ask'); await sees('This loan needs a co-maker'); await click('Change'); await sees('5000 to borrow');
    await open('/basket'); await sees('Empty'); await click('Add to basket'); await sees('1 in the basket');
    await page.js(`window.stays = 1; document.querySelector('nav a[href="/"]').click()`); await sees('Guides'); await page.js('history.back()'); await sees('1 in the basket'); same(await page.js('window.stays'), 1, 'a link inside the app keeps the page open, and the context');
    await open('/tips'); await click('Give 2.5'); await sees('Thank you for $2.50');
    await open('/packs'); await click('+'); await click('+'); await sees('2 packs');
    await open('/join'); await type('input', 'x'); await click('Join'); await sees('Must be a valid email address.'); await type('input', 'a@b.co'); await click('Join'); await sees('Welcome!');
    await open('/bench'); await click('Add'); await click('Double'); await click('Open'); await click('Keep'); await sees('12 open Item 12'); await click('Start over'); await sees('1 open');
    await open('/counterpage'); await page.js(`document.querySelector('#here button').click()`); await sees('2, then 4'); await page.js(`document.querySelector('#here button').click()`); await sees('4, then 6'); await page.js(`document.querySelector('#here button').click()`); await sees('Three!'); await click('Again'); await sees('0, then 2');
    await open('/stepspage'); await click('One'); await click('Five'); await sees('now 7');
    await open('/ticketspage'); await click('+'); await click('Order'); await sees('Ordered: 3');
    await open('/stocks'); await click('Save'); await sees('Saved'); await type('input', 'sen'); await page.until(`document.querySelectorAll('tbody tr').length === 1`, 'the search of DataTable');
    await open('/scoreboard'); await sees('0'); await json('/api/score', 'POST', { points: 42 }); await sees('42');
    await open('/notes'); await json('/api/notes', 'POST', { title: 'A new note' }); await sees('A new note');
    await open('/login'); await type('input[type=email]', 'ann@example.com'); await type('input[type=password]', 'correct horse'); await click('Sign in'); await sees('Hello, Ann'); await click('Sign out'); await page.until(`location.pathname === '/login'`, 'signed out');
    same(page.errors, [], 'no errors in the browser');
  }

  // testing.md: its own script, in a new app
  const fresh = path.join(TMP, 'guides-new');
  fs.rmSync(fresh, { recursive: true, force: true });
  await run(['new', fresh]);
  fs.mkdirSync(path.join(fresh, 'tests'));
  fs.writeFileSync(path.join(fresh, 'tests/app.mjs'), read('testing.md').split('```js\n')[1].split('```')[0].replaceAll('8099', String(PORT + 1)));
  // getting-started.md and the README: their programs in that app, as the texts say, beside what it has
  const start = read('getting-started.md').split('```cpp\n')[1].split('```')[0], tickets = fs.readFileSync(path.join(ROOT, 'README.md'), 'utf8').split('```cpp\n')[1].split('```')[0];
  const own = await run(['tests/app.mjs'], { bin: process.execPath, cwd: fresh, env: { PATH: `${path.dirname(path.resolve(LYNC))}:${process.env.PATH}` } });
  same([own.code, own.out.trim()], [0, 'ok'], 'the test in testing.md');
  fs.writeFileSync(path.join(fresh, 'ui/pages/ProductPage.lyncpp'), start);
  fs.writeFileSync(path.join(fresh, 'ui/pages/Tickets.lyncpp'), tickets);
  const pasted = await serve(fresh, PORT + 2);
  try {
    same([(await ask(pasted, '/')).status, (await ask(pasted, '/products/none')).status, (await ask(pasted, '/tickets')).status, (await rpc(pasted, 'order_tickets', [3])).json?.result], [200, 404, 200, 'Ordered: 3'], 'the first pages of the guide and the README in a new app');
  } finally { await pasted.stop(); }
  check(!/rror:|AddressSanitizer|database/.test(s.log), 'the server has nothing to say', s.log);
} catch (e) {
  check(false, `stopped: ${e.message}`, s?.log.slice(-4000));
} finally {
  await browser?.close();
  await s?.stop();
}
done('Guides');
