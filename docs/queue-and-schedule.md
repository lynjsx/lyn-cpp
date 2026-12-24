# Jobs and schedules

## Work for later

Put a job into the queue, and answer the visitor at once:

```cpp
// @Endpoint("POST", "/api/letters")
lyn::Response api_letters() {
    const auto id = lyn::Queue::push("write_letters", lyn::Json::object({{"month", "December"}}));
    return lyn::Response::json(lyn::Json::object({{"job", id}}), 202);
}

// @Job("write_letters")
std::string write_letters(const lyn::Job& job) {
    for (int i = 1; i <= 4; i++) job.progress(i * 25, "Writing");
    return "Letters for " + job.payload.str("month");
}
```

- An exception makes the job fail. It is tried 3 times, with 10 and then 20 seconds between. After that it is `dead`.
- Pages read of a failed job that `The job failed`, or the text of a `lyn::RpcError`, which is written for visitors. The reason is in
  [Studio](studio.md) and on the terminal, also while developing.
- A job without a function for it, or with a payload in the table that isn't JSON, fails too.
- A job can run twice, for example after a crash. Write it so that this does no harm.
- A job has 300 seconds; every `progress` starts them anew.

More is in the third value. `priority`: a higher number goes first, 5 is the middle. `delay`: seconds. `unique`: a second one with
this name isn't added. `attempts`: how many tries. `owner`: whose job it is, else the account that is signed in.

```cpp
// @Endpoint("POST", "/api/letters/later")
lyn::Json api_letters_later() {
    return lyn::Json::object({{"job", lyn::Queue::push("write_letters", lyn::Json::object(), {.delay = 3600, .attempts = 1, .unique = "letters"})}});
}
```

## What is in the queue

`lyn::Queue::get(id)` gives a job to the account it belongs to, and to admins: `status`, `progress`, `progress_msg`, `result`,
`last_error`.

```cpp
// ui/pages/JobList.lyncpp

// @Auth
lyn::Node JobList() {
    const auto stats = lyn::Queue::stats();
    return (
        <main>
            <p>{stats["pending"]} wait, {stats["running"]} run, {stats["dead"]} failed</p>
            <ul>{lyn::Queue::list().map([&](const lyn::Json& j) {
                return <li key={j.integer("id")}>{j.str("type")}: {j.str("status")} {j.integer("progress")}%</li>;
            })}</ul>
        </main>
    );
}
```

`lyn::Queue::list` gives the jobs of everybody: show it to staff only.

`lyn::Queue::work(3)` runs up to 3 waiting jobs here and now, inside the request.

```bash
lyncpp queue:stats
```

## By the clock

```cpp
// @Scheduled("30 8 * * 1-5")
void sweep_notes() { lyn::Db::exec("DELETE FROM notes WHERE title = ''"); }
```

Minute, hour, day, month, day of the week: 8:30 from Monday to Friday, in the time zone of the server.

| | |
|---|---|
| `0 2 * * *` | at 2:00 every night |
| `*/15 * * * *` | every 15 minutes |
| `0 9 1 * *` | at 9:00 on the first of the month |

A function that crashes ends the server's worker, and another one starts. That one doesn't run the function again in the
same minute, and [waits a little](deploying.md#3-keep-it-running) before it runs jobs and scheduled functions again.

`lyncpp schedule:list` shows them, and [Studio](studio.md#activity) when each runs next and how it went; **Run now** runs one at once.
Each server runs the schedule: with two servers, a function runs twice.

A time that can't be read (`61 * * * *`, or a month that isn't there) doesn't stop the app: the server and `lyncpp check` name the
file and the line, Studio shows it at the task, and that function doesn't run. The others do.

## Long jobs

App code runs one at a time, so **visitors wait while a job runs in the server**. Give long work a process of its own:

```bash
LYN_JOBS=off lyncpp serve
lyncpp queue:work
```

- `queue:work` runs jobs only. With `LYN_JOBS=off` nothing runs `@Scheduled` functions.
- `lyncpp queue:work --once` ends when nothing waits.
- It needs a database in a file, not `:memory:`.
