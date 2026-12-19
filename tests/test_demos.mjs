// The four demos in a browser, as a visitor and as every role: each page, each button, each server function.
import { ask, chrome, check, done, example, PORT, rpc, run, same, serve } from './lib.mjs';

const ANY = ['/nope'];
const DEMOS = {
  site: { roles: {}, pages: ['/', '/products', '/products?sort=price', '/products?q=mug', '/products/mug', '/about', ...ANY] },
  kanban: {
    sign: 'sign_in_user', out: 'sign_out_user', demo: 'switch_user', home: '/login',
    roles: { admin: ['maya@sprintflow.io', 'demo1234', 1], lead: ['jordan@sprintflow.io', 'demo1234', 2], member: ['lucas@sprintflow.io', 'demo1234', 4] },
    pages: ['/', '/sprints', '/team', '/insights', '/login', ...ANY],
    everybody: ['check_task_size'],
    signedIn: ['list_projects', 'load_kanban_board', 'fetch_project_metrics', 'move_kanban_task', 'quick_create_task', 'get_task_detail', 'save_task_detail', 'add_checklist_item', 'toggle_checklist_item', 'add_task_comment',
      'load_sprints_overview', 'load_team_workload', 'load_insights', 'dispatch_project_export', 'get_job_status', 'assign_task_sprint'],
    some: { 'admin lead': ['delete_kanban_task', 'save_board_column', 'create_sprint', 'transition_sprint', 'send_sprint_digest', 'trigger_scheduled_tasks', 'dispatch_auto_balance', 'process_kanban_jobs'] },
  },
  roster: {
    sign: 'sign_in_employee', out: 'sign_out_employee', demo: 'switch_persona', home: '/login',
    roles: { manager: ['elena@shiftgrid.io', 'demo1234', 1], lead: ['marcus@shiftgrid.io', 'demo1234', 2], staff: ['priya@shiftgrid.io', 'demo1234', 3] },
    pages: ['/', '/?view=coverage', '/requests', '/staff', '/analytics', '/login', ...ANY],
    everybody: ['check_shift_length'],
    signedIn: ['pending_approvals_count', 'list_week_roster', 'claim_open_shift', 'list_requests', 'create_swap_request', 'create_time_off', 'list_staff_directory', 'get_analytics', 'get_roster_job'],
    some: {
      'manager lead': ['preview_shift_conflicts', 'save_shift', 'delete_shift', 'publish_week', 'copy_previous_week', 'review_swap', 'review_time_off', 'dispatch_auto_schedule', 'dispatch_payroll_export', 'process_queued_jobs'],
      manager: ['save_employee', 'toggle_employee_active'],
    },
  },
  coop: {
    sign: 'sign_in_member', out: 'sign_out_member', demo: 'switch_demo_member', home: '/login',
    roles: { chair: ['elena@coop.local', 'coop1234', 'elena@coop.local'], director: ['ramon@coop.local', 'coop1234', 'ramon@coop.local'], staff: ['marco@coop.local', 'coop1234', 'marco@coop.local'], member: ['carla@coop.local', 'coop1234', 'carla@coop.local'] },
    pages: ['/', '/balances', '/savings', '/loans', '/appliances', '/store', '/raffles', '/approvals', '/employees', '/board', '/petty-cash', '/login', '/signup', ...ANY],
    closed: { member: ['/approvals', '/employees', '/board', '/petty-cash'] },
    everybody: ['check_comaker', 'sign_up_member'],
    signedIn: ['savings_transact', 'apply_loan_rpc', 'respond_comaker_rpc', 'pay_installment_rpc', 'load_loans_rpc', 'place_order_rpc', 'load_store_rpc', 'buy_raffle_tickets_rpc', 'load_raffles_rpc'],
    some: {
      'chair director staff': ['update_order_status_rpc', 'draw_raffle_rpc', 'load_approvals_rpc', 'review_member_rpc', 'review_loan_rpc', 'load_employees_rpc', 'update_loan_config_rpc', 'load_board_rpc', 'record_petty_cash_rpc'],
      'chair director': ['vote_loan_rpc', 'create_resolution_rpc', 'vote_resolution_rpc'],
    },
  },
};
const short = f => f.split('.').pop();

/** Who may call which server function, asked over HTTP: first with development on, then without */
async function functions(name, d, port) {
  const list = JSON.parse((await run(['list', `examples/${name}`, '--json'])).out);
  const full = Object.fromEntries(Object.keys(list.rpc).map(f => [short(f), f]));
  const expected = { ...Object.fromEntries(d.everybody.map(f => [f, '*'])), ...Object.fromEntries(d.signedIn.map(f => [f, Object.keys(d.roles).join(' ')])), [d.sign]: '*', [d.out]: '*', [d.demo]: '*' };
  for (const [who, fns] of Object.entries(d.some)) for (const f of fns) expected[f] = who;
  same(Object.keys(full).filter(f => !(f in expected)), [], `${name}: this test knows every function the browser may call`);
  const s = await serve(example(name), port, { env: { APP_ENV: 'production', APP_KEY: 'a-key-of-a-test-0123456789abcdef0123' } });
  try {
    const cookies = { visitor: '' };
    for (const [role, [email, password]] of Object.entries(d.roles)) {
      const r = await rpc(s, full[d.sign], [email, password]);
      same(r.status, 200, `${name}: ${role} signs in with a password`);
      cookies[role] = r.cookie;
    }
    same((await rpc(s, full[d.sign], [Object.values(d.roles)[0][0], 'wrong-password'])).status, 401, `${name}: not with a wrong one`);
    for (const id of Object.values(d.roles).map(r => r[2])) same((await rpc(s, full[d.demo], [id])).status, 404, `${name}: nobody becomes ${id} without a password outside of development`);
    const home = await ask(s, '/');
    same([home.status, home.headers.location], [302, '/login'], `${name}: outside of development nobody starts signed in`);
    check(!(await ask(s, '/login')).text.includes('demo persona'), `${name}: nor is there a list of accounts to pick from`);
    for (const [f, who] of Object.entries(expected)) {
      if (!full[f] || [d.sign, d.out, d.demo].includes(f)) continue;
      for (const role of Object.keys(cookies)) {
        const may = who === '*' || who.split(' ').includes(role), r = await rpc(s, full[f], [], cookies[role]);
        check(may ? ![401, 403, 404, 500].includes(r.status) : r.status === (role === 'visitor' ? 401 : 403), `${name}: ${role} ${may ? 'may' : 'may not'} call ${f}`, `${r.status} ${r.text.slice(0, 120)}`);
      }
    }
  } finally { await s.stop(); }
}

const TEXT = `(d => { const b = d.body.cloneNode(true); b.querySelectorAll('script, style').forEach(x => x.remove()); return b.textContent.replace(/\\s+/g, ' ').trim(); })`;
const CALLS = `(() => {
  window.__calls = []; window.__busy = 0;
  const f = window.fetch;
  window.fetch = async (u, o) => { window.__busy++; try { const r = await f(u, o); if (String(u).includes('/_lyn/rpc')) window.__calls.push([JSON.parse(o.body).fn.split('.').pop(), r.status]); return r; } finally { window.__busy--; } };
  window.confirm = () => true;
})()`;
const FRAME = 'new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))';

/** Every page as this role: what the server drew stays when the browser takes over, nothing is wider than a phone */
async function pages(name, d, s, p, role) {
  for (const url of d.pages) {
    const what = `${name} ${url} as ${role}`, closed = d.roles[role] === undefined && name !== 'site' ? !['/login', '/signup', '/nope'].includes(url) : d.closed?.[role]?.includes(url);
    await p.size(1280, 900);
    await p.go(s.base + url);
    const [drawn, shown, at] = await p.js(`(async () => { const t = await (await fetch(location.href)).text(); await ${FRAME}; return [${TEXT}(new DOMParser().parseFromString(t, 'text/html')), ${TEXT}(document), location.pathname + location.search]; })()`);
    if (closed) { check(at !== url, `${what} is closed`, at); continue; }
    same(at, url, `${what} opens`);
    if (drawn !== shown) { let i = 0; while (drawn[i] === shown[i]) i++; check(false, `${what}: browser and server show the same`, `server  ${drawn.slice(Math.max(0, i - 30), i + 60)}\n       browser ${shown.slice(Math.max(0, i - 30), i + 60)}`); } else check(true, what);
    same(['undefined', 'NaN', '[object'].filter(w => shown.includes(w)), [], `${what}: no leftovers of code`);
    await p.size(390, 844);
    await p.go(s.base + url);
    const out = await p.js(`document.documentElement.scrollWidth <= 390 ? '' : document.documentElement.scrollWidth + ' of ' + innerWidth + ': ' + [...document.querySelectorAll('body *')].filter(e => e.getBoundingClientRect().right > 391 && getComputedStyle(e.parentElement).overflowX === 'visible').slice(0, 6).map(e => e.tagName + '.' + e.className + ' ' + Math.round(e.getBoundingClientRect().right)).join(', ')`);
    check(!out, `${what}: nothing sticks out on a phone`, out);
    same(p.errors.splice(0), [], `${what}: no errors in the browser`);
  }
}

/** Every kind of button on every page: no error, and nothing is offered that the server then refuses */
async function buttons(name, d, s, p, role) {
  const OWN = `[...document.querySelectorAll('button')].filter(b => !b.disabled && !/Sign Out|Switch Role/.test(b.textContent) && !/\\((Board Chair|Loan Officer|Member|Store & Petty Cash|Treasurer|Director)\\)$/.test(b.textContent.trim()))`;
  const LABEL = `(b => (b.className + '|' + b.textContent.trim().replace(/\\d+/g, '#')).slice(0, 60))`;
  let pressed = 0;
  await p.size(1280, 900);
  for (const url of d.pages.filter(u => !['/login', '/signup', '/nope'].includes(u) && !d.closed?.[role]?.includes(u))) {
    const tried = new Set();
    for (;;) {
      await p.go(s.base + url);
      await p.until('!!window.__lyn');
      const next = (await p.js(`${OWN}.map(${LABEL})`)).find(l => !tried.has(l) && !(url !== d.pages[0] && /Switch to|Theme|^\|Dark|^\|Light/.test(l)));
      if (next === undefined) break;
      tried.add(next);
      const calls = await p.js(`(async () => { ${OWN}.find(b => ${LABEL}(b) === ${JSON.stringify(next)}).click(); do { await ${FRAME}; } while (window.__busy); await ${FRAME}; return window.__calls; })()`).catch(() => []); // it left for another page
      pressed++;
      const bad = calls.filter(([, status]) => status >= 400 && status !== 422); // 422: the form says what is missing
      same([bad, p.errors.splice(0)], [[], []], `${name} ${url} as ${role}: "${next.split('|').pop()}" works`);
    }
  }
  return pressed;
}

/** What each demo is about, done by hand */
const STORIES = {
  async site({ s, p }) {
    const link = async h => { await p.js(`document.querySelector('a[href="${h}"]').click()`); await p.until(`location.pathname === '${h}'`); };
    await p.go(s.base + '/about');
    await p.until('!!window.__lyn');
    await p.js('window.__same = 1');
    await link('/products');
    await p.until(`document.querySelector('a[href="/products/mug"]')`);
    await link('/products/mug');
    await p.until(`document.querySelector('.add')`);
    await p.js(`${FRAME}.then(() => [...document.querySelectorAll('button')].find(b => b.textContent === '+').click())`);
    await p.js(`document.querySelector('.add').click()`);
    await p.until(`document.querySelector('.in-cart').textContent === '2 in your cart'`);
    await link('/about');
    await link('/products');
    await p.until(`document.querySelector('a[href="/products/mug"]')`);
    same(await p.js(`[document.querySelector('.cart').textContent, window.__same, document.title]`), ['Cart: 2', 1, 'Products'], 'site: the cart stays while pages change without loading anew');
  },
  async kanban({ s, p, as }) {
    await as('member');
    const T = 'A card of a test';
    await p.go(s.base + '/');
    const b = (await p.js(`(async () => (await (await fetch('/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: JSON.stringify({ fn: 'kanban.actions.load_kanban_board', args: ['SFL'] }) })).json()).result)()`));
    const call = (fn, ...args) => p.js(`(async () => { const r = await fetch('/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: JSON.stringify({ fn: 'kanban.actions.${fn}', args: ${JSON.stringify(args)} }) }); return [r.status, (await r.json()).result]; })()`);
    const [status, made] = await call('quick_create_task', 1, b.columns[0].id, T, 0);
    same(status, 200, 'kanban: a member makes a card');
    await p.until(`document.body.innerText.includes('${T}')`, 'kanban: the open board shows the new card by itself');
    same((await call('delete_kanban_task', made.id))[0], 403, 'kanban: a member may not delete it');
    await as('lead');
    same((await call('delete_kanban_task', made.id))[0], 200, 'kanban: a lead may');
  },
  async roster({ s, p, as }) {
    await as('staff');
    await p.go(s.base + '/');
    check(await p.js(`![...document.querySelectorAll('button')].some(b => /Publish|Auto-Fill|Copy Prev/.test(b.textContent))`), 'roster: staff see no buttons for planning');
    await as('manager');
    const call = (fn, ...args) => p.js(`(async () => { const r = await fetch('/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: JSON.stringify({ fn: 'roster.actions.${fn}', args: ${JSON.stringify(args)} }) }); return [r.status, (await r.json()).result]; })()`);
    const person = (await call('list_staff_directory'))[1].employees.find(e => e.email === 'priya@shiftgrid.io');
    same(await call('toggle_employee_active', person.id), [200, false], 'roster: a manager switches an employee off');
    same((await rpc(s, 'roster.actions.sign_in_employee', ['priya@shiftgrid.io', 'demo1234'])).status, 401, 'roster: who then can\'t sign in');
    same(await call('toggle_employee_active', person.id), [200, true], 'roster: and on again');
    same((await rpc(s, 'roster.actions.sign_in_employee', ['priya@shiftgrid.io', 'demo1234'])).status, 200, 'roster: and can');
  },
  async coop({ s }) {
    const call = (fn, args, cookie) => rpc(s, `coop.actions.${fn}`, args, cookie);
    const sign = async who => (await call('sign_in_member', DEMOS.coop.roles[who].slice(0, 2))).cookie;
    const [chair, staff] = [await sign('chair'), await sign('staff')];
    const up = await call('sign_up_member', ['Test Person', 'new@coop.local', '', '', '', 1000, 'secret99']);
    same(up.json.result.redirect, '/pending', 'coop: a new member waits for approval');
    same((await call('savings_transact', ['deposit', 'regularSavings', 100, ''], up.cookie)).status, 403, 'coop: and can do nothing before');
    const waiting = (await call('load_approvals_rpc', [], staff)).json.result;
    const id = waiting.pendingMembers.find(m => m.email === 'new@coop.local').id;
    same((await call('review_member_rpc', [id, 'approve'], staff)).status, 200, 'coop: staff approve');
    same((await call('review_member_rpc', [id, 'approve'], staff)).status, 404, 'coop: once: the pledge is not paid twice');
    same((await call('savings_transact', ['deposit', 'regularSavings', 100, ''], up.cookie)).status, 200, 'coop: now the member may save');
    const loan = waiting.pendingLoans.find(l => l.status === 'pending_board');
    if (loan) {
      same((await call('review_loan_rpc', [loan.id, 'approve', ''], staff)).status, 403, 'coop: staff don\'t decide for the Board');
      same((await call('review_loan_rpc', [loan.id, 'approve', ''], chair)).status, 200, 'coop: the Board does');
      same((await call('review_loan_rpc', [loan.id, 'approve', ''], chair)).status, 409, 'coop: once: the loan is not paid out twice');
    }
  },
};

/** The component that asks the server: the if follows the state */
const ASKS = { site: ['/products', 'Ask the shop', 4, 'Delivery in 2 days for $4', 'Free delivery in 2 days'], kanban: ['/insights', 'Check the size', 7, 'Fits in one sprint', 'Split this task'],
  roster: ['/staff', 'Check the rules', 5, 'Allowed, with a 30-minute break', 'Too long: split this shift'], coop: ['/loans', 'Ask the co-op', 4, 'No co-maker needed', 'This loan needs a co-maker'] };
async function asks(name, { s, p }) {
  const [url, label, more, small, big] = ASKS[name];
  const press = t => p.js(`[...document.querySelectorAll('button')].find(b => b.textContent === ${JSON.stringify(t)}).click()`);
  await p.go(s.base + url);
  await p.until('!!window.__lyn');
  await press(label);
  await p.until(`document.body.innerText.includes(${JSON.stringify(small)})`);
  check(await p.js(`![...document.querySelectorAll('button')].some(b => b.textContent === ${JSON.stringify(label)})`), `${name}: the answer takes the place of the question`);
  await press('Change');
  await p.until(`[...document.querySelectorAll('button')].some(b => b.textContent === 'Less' && b.disabled)`, `${name}: the question is back, at its smallest`);
  for (let i = 0; i < more; i++) await p.js(`(async () => { [...document.querySelectorAll('button')].find(b => b.textContent === 'More').click(); await ${FRAME}; })()`);
  await press(label);
  await p.until(`document.body.innerText.includes(${JSON.stringify(big)})`);
  check(true, name);
}

async function demo(name, port, browser) {
  const d = DEMOS[name];
  if (d.sign) await functions(name, d, port);
  if (!browser) return;
  const s = await serve(example(name), port);
  try {
    const fresh = async role => {
      const p = await browser.page();
      await p.send('Page.addScriptToEvaluateOnNewDocument', { source: CALLS });
      const as = async r => {
        await p.go(`${s.base}/nope`);
        const [fn, args] = r === 'visitor' ? [d.out, []] : [d.demo, [d.roles[r][2]]];
        same(await p.js(`fetch('/_lyn/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Lyn-Rpc': '1' }, body: JSON.stringify({ fn: '${name}.actions.${fn}', args: ${JSON.stringify(args)} }) }).then(x => x.status)`), 200, `${name}: become ${r}`);
      };
      if (d.sign && role) await as(role);
      return { s, p, as };
    };
    for (const role of ['visitor', ...Object.keys(d.roles)]) { const { p } = await fresh(role); await pages(name, d, s, p, role); await p.close(); }
    const t = await fresh(Object.keys(d.roles)[0]);
    await STORIES[name](t);
    if (d.sign) await t.as(Object.keys(d.roles)[0]);
    await asks(name, t);
    same(t.p.errors, [], `${name}: no errors in the browser`);
    await t.p.close();
    let pressed = 0;
    for (const role of name === 'site' ? ['visitor'] : Object.keys(d.roles)) { const { p } = await fresh(role); pressed += await buttons(name, d, s, p, role); await p.close(); }
    console.log(`  ${name}: ${pressed} buttons pressed`);
    check(!/\[lyn\]|rror:/.test(s.log), `${name}: the server has nothing to say`, s.log.slice(-600));
  } finally { await s.stop(); }
}

const browser = await chrome(PORT + 5);
if (!browser) console.log('  no Chrome on this computer: only who may call which function');
try { // two at a time
  const order = process.argv[2]?.split(',') || ['coop', 'kanban', 'roster', 'site'], next = async () => { for (let n; (n = order.shift());) await demo(n, PORT + Object.keys(DEMOS).indexOf(n), browser); }; // each its own port: the browser keeps /style.css of an address
  const ended = await Promise.allSettled([next(), next()]);
  for (const e of ended) if (e.status === 'rejected') check(false, 'the demos run to the end', e.reason.stack);
} finally { await browser?.close(); }
done('Demos');
