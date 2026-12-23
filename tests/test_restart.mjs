// What must not be lost or done twice: live events when the server starts again, and jobs while a request has a
// transaction open.   node tests/test_restart.mjs
import fs from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import path from 'node:path';
import { app, ask, check, done, run, same, serve, sleep, PORT } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n#include <fstream>\n#include <thread>\n#include <chrono>\n';
const dir = app('restart', {
  'app/boot.cpp': `${H}std::string where;
void lyn_app_bootstrap(lyn::App& app) {
    where = app.folder();
    lyn::Live::allow("news", "public");
    lyn::Live::allow("other", "public");
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS notes (id INTEGER PRIMARY KEY, text TEXT)");
}\n`,
  'ui/pages/Index.lyncpp': `${H}
// @Endpoint("GET", "/tell")
std::string tell() { lyn::Live::emit("news", lyn::Json::object({{"n", 1}})); return "ok"; }
// @Public
std::string read_it() { return "read"; }
static std::string changed_meanwhile() { lyn::Live::emit("news", 7); return "old"; }
lyn::Node Index() {
    auto v = lyn::live("news", changed_meanwhile(), read_it);
    return <p>{v}</p>;
}
`,
  'ui/work.lyncpp': `${H}
extern std::string where;
// @Job("count")
void count(const lyn::Json& p) { std::ofstream(where + "/effects.txt", std::ios::app) << p.integer("n") << "\\n"; }
// @Endpoint("GET", "/queue/{n}")
int queue_it(const lyn::Request& r) { return (int) lyn::Queue::push("count", lyn::Json::object({{"n", lyn::toInt(r.param("n"))}})); }
// @Job("slow")
void slow(const lyn::Json& p) { std::this_thread::sleep_for(std::chrono::milliseconds(1500)); count(p); }
// @Endpoint("GET", "/slow")
int queue_slow() { return (int) lyn::Queue::push("slow", lyn::Json::object({{"n", 77}})); }
// @Job("letter")
void letter(const lyn::Json&) { if (!lyn::Mailer::send("ann@example.com", "Large", std::string(8000000, 'x'))) throw std::runtime_error("not sent"); }
// Has a transaction open for a while, and takes it back
// @Endpoint("GET", "/hold")
std::string hold() {
    lyn::Db::begin();
    lyn::Db::exec("INSERT INTO notes (text) VALUES ('never kept')");
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    lyn::Db::rollback();
    return "undone";
}
`,
});
const news = async (s, since, channels = 'news') => (await ask(s, `/_lyn/live?channels=${channels}&since=${since}`)).json;

/* ---------------- live events ---------------- */
let s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } }), before;
try {
  const html = (await ask(s, '/')).text, from = Number(/"cursor":(\d+)/.exec(html)?.[1]);
  const missed = await news(s, from);
  check(from > 1.7e12, 'a page starts with a number that is the clock\'s', String(from));
  same(missed.events.map(e => e.payload), [7], 'what changes while the page\'s first value is read arrives at the page');
  for (let i = 0; i < 5; i++) await ask(s, '/tell');
  before = (await news(s, missed.cursor)).cursor;
  same([(await news(s, missed.cursor)).events.length, (await news(s, before)).events], [5, []], 'five events, each once');
} finally { await s.stop(); }
s = await serve(dir, PORT, { env: { LYN_JOBS: 'off' } });
try {
  const again = await news(s, before, 'news,other');
  same(again.events.map(e => [e.channel, e.payload]), [['news', null], ['other', null]], 'after a restart a page that was open reads its values again, once: something may have been missed');
  check(again.cursor > before && again.events.every(e => e.cursor <= again.cursor), 'the numbers go on', `${before} ${again.cursor}`);
  same((await news(s, again.cursor)).events, [], 'only once');
  await ask(s, '/tell');
  const next = await news(s, again.cursor);
  same([next.events.map(e => e.payload), next.cursor > again.cursor], [[{ n: 1 }], true], 'and hears the next event');
  same((await news(s, 0)).events.map(e => e.payload), [{ n: 1 }], 'who says no number gets what there is');
  const ahead = next.cursor + 60000; // the clock was set back
  same((await news(s, ahead)).events.map(e => [e.channel, e.payload]).at(0), ['news', null], 'a number that doesn\'t exist yet: the page reads again');
  let stream = '';
  await new Promise(ok => { const r = http.get(`${s.base}/_lyn/live?channels=news&stream=1&since=${ahead}`, res => res.on('data', d => stream += d)); r.on('error', () => {}); setTimeout(() => { r.destroy(); ok(); }, 1500); });
  same(stream.match(/^data: .*/gm)?.length, 1, 'in a stream it is told once, not at every look');
} finally { await s.stop(); }

/* ---------------- a job while a request has a transaction open ---------------- */
s = await serve(dir, PORT);
try {
  const jobs = 6, effects = () => { try { return fs.readFileSync(path.join(dir, 'effects.txt'), 'utf8').trim().split('\n'); } catch { return []; } };
  for (let n = 1; n <= jobs; n++) {
    await ask(s, `/queue/${n}`);
    same((await ask(s, '/hold')).json, 'undone', `a request that takes its transaction back (${n})`);
  }
  for (let i = 0; i < 200 && new Set(effects()).size < jobs; i++) await sleep(50);
  await sleep(600);
  same(effects().sort(), Array.from({ length: jobs }, (_, i) => String(i + 1)), 'each job is done once');
  const left = (await run(['-batch', path.join(dir, 'database/app.sqlite'), '.timeout 5000', "SELECT status || attempts, COUNT(*) FROM lyn_jobs GROUP BY 1; SELECT COUNT(*) FROM notes;"], { bin: 'sqlite3' })).out.trim();
  same(left, `completed1|${jobs}\n0`, 'at the first try, and nothing of the requests is there');

  /* another program keeps the database for longer than a statement waits (5 seconds), when a job ends */
  const db = path.join(dir, 'database/app.sqlite'), state = async () => (await run(['-batch', '-readonly', db, "SELECT status || attempts FROM lyn_jobs WHERE type = 'slow'"], { bin: 'sqlite3' })).out.trim();
  await ask(s, '/slow');
  for (let i = 0; i < 200 && await state() !== 'running1'; i++) await sleep(20);
  const kept = await run(['-batch', db, '.timeout 5000', 'BEGIN IMMEDIATE', '.shell sleep 8', 'COMMIT'], { bin: 'sqlite3' });
  same([kept.out.trim(), effects().filter(n => n === '77').length], ['', 1], 'the job ended while the database was kept');
  for (let i = 0; i < 60 && await state() !== 'completed1'; i++) await sleep(100);
  same(await state(), 'completed1', 'its end is written down once that is possible, so it doesn\'t run again');
} finally { await s.stop(); }
/* ---------------- a mail server that hangs up in the middle of a mail ---------------- */
const relay = net.createServer(c => { c.on('error', () => {}); c.write('220 a\r\n'); c.on('data', d => { if (/^DATA/m.test(d)) { c.write('354 b\r\n'); setTimeout(() => c.destroy(), 20); c.pause(); } else c.write('250 c\r\n'); }); });
await new Promise(r => relay.listen(PORT + 3, '127.0.0.1', r));
fs.writeFileSync(path.join(dir, '.env'), `MAIL_DRIVER=smtp\nMAIL_FROM=shop@example.com\nSMTP_HOST=127.0.0.1\nSMTP_PORT=${PORT + 3}\n`);
try {
  const db = path.join(dir, 'database/app.sqlite'), sql = async q => (await run(['-batch', db, '.timeout 5000', q], { bin: 'sqlite3' })).out.trim();
  await sql("DELETE FROM lyn_jobs; INSERT INTO lyn_jobs (type, payload, status, available_at, created_at, updated_at) VALUES ('letter', '{}', 'pending', 0, 0, 0)");
  const worker = await run(['queue:work', dir, '--once']);
  same([worker.code, await sql("SELECT status || attempts || failure FROM lyn_jobs")], [0, 'pending1std::runtime_error: not sent'], 'is an error of that job, not the end of the worker');
} finally { relay.close(); }
done('Restarts and jobs');

