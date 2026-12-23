# Studio

`/_lyn/studio`, while developing. It looks the same in every Lyn port:

| | |
|---|---|
| Overview | what the app has, and its `.env` settings with the middle of secrets hidden |
| Routes & RPC | pages, endpoints and server functions, and a place to call them |
| Components | [the component graph](#the-component-graph): props, what renders what, and who reads or writes each context |
| Auth & Middleware | act as another account; which guards stand before each address |
| Database | tables, a SQL runner, [migrations](database.md#changing-a-table-later), the queue, the cache |
| UI & Generator | add a [ready-made component](ui-components.md) or one that others share, make a page for a table, save a component as a file for another app |
| Activity | [what the app does when nobody looks](#activity): live events, scheduled tasks, mail |
| Profiler | the last requests, with their queries |
| Diagnostics | what `lyncpp check` finds, now, and in which files |

## Who can open it

A browser on this computer that asks for `localhost`, `*.localhost`, `127.0.0.1` or `[::1]`. Another name of this computer, such as one in
`/etc/hosts`, is allowed in `.env`: `LYN_STUDIO_HOSTS=shop.test`. It is off in production, for the visitors of a tunnel or proxy, and for
requests from another site. A refusal says which header it was. **Some tunnels can't be told from you**, and then everyone they
let in gets Studio: [what Lyn can't see](security.md#while-developing).

To use the Studio of another machine, bring its port to your own computer with `ssh -L 8080:127.0.0.1:8080 you@machine`, and open
`http://localhost:8080/_lyn/studio`.

What changes something also needs the header `X-Lyn-Studio: 1`, which only Studio's own page can send.

## Secrets

A setting whose name has `secret`, `pass`, `token`, `key`, `private`, `credential` or `auth` in it shows only its ends
(`sk_l••••••••3f9a`; under 8 characters, nothing of it). **Unmask** shows the whole value and **Copy** copies it: both ask
`POST /_lyn/studio/api/env/reveal`, which gives only what the `.env` file sets, not the process environment.

A column that is called a password, a token, a secret or an API key shows `[hidden]` instead of its value, in the tables and in
the SQL runner. Messages of errors, also the Admin Console's, lose the user and password in addresses (`redis://•••@host`,
`•••@host`), what follows `password=`, and the values of the secret settings. The profiler hides passwords, tokens and cookies,
also in addresses (`?token=...`, and the path where the route calls it one: `/reset/{token}`), and the values of queries that
write them. The cache tab lists keys, never values.

## Activity

**Live Hub** shows the channels of `lyn::Live::allow` and those that have events, how many pages follow each, and the last 50
events with their value. **Send** publishes one, as `lyn::Live::emit` does, so the pages that follow the channel get it. It says so
when no page may follow that name. Events are in the memory of the server: after each change of a file the list starts empty.

**Schedules** shows every [`@Scheduled`](queue-and-schedule.md#by-the-clock) function, when it runs next, and how its last run
went. **Run now** runs one, due or not:

- in a process of its own, as from the scheduler: nobody is signed in and there is no request. A function that crashes or calls
  `exit` doesn't take the server along. What it prints is in the terminal of `lyncpp serve`. What the app keeps in memory
  isn't there, so an app with `"database": ":memory:"` can't use it.
- It doesn't count as the run of this minute. It is refused while the function runs in this server, or by another **Run now**.
- After three seconds the page goes on, and the result is in the list later.

**Sent Mail** shows the last mails that the app sent or failed to send, also those of `lyncpp queue:work`.

For these pages the last 50 mails (24 hours, 8 MB, 256 KB of each text) and the last run of each task are kept in
`.lyn-cache/studio`, which only you can read. Mails hold sign-in links and people's addresses, so none are kept in production,
with `MAIL_DRIVER=fake`, on another computer than the one `lyncpp serve` was started on, or when nobody has opened Studio for
24 hours; then those that were there are deleted. In containers, give the server and the worker the same `hostname`.

## SQL

The SQL runner shows the rows it gets as a table, one column per field, the first 200 of them; **JSON** shows what the
server sent. Bytes that are no text show as `binary, 3 bytes: 0xff00fe`. It runs one `SELECT` that reads, for ten seconds at
most. For anything else, switch on **Allow write queries**: that is stopped after ten seconds too, and a
transaction that it begins and doesn't end is rolled back. The sessions stay out of reach.

## A page for a table

The generator writes a page with a table's rows, a form that adds one and **Delete** on each, into the pages folder. `Category`
finds the table `category` or `categories`, whatever its case, and leaves it as it is. When there is none, it also writes a
migration that makes `categories`: run it in the Migrations tab. The page is your own file then.

Columns that hold secrets by their names (`password_hash`, `remember_token`, `api_key`, `pwd`, ...) or say who may do what (`role`,
`roles`, `is_admin`, `is_staff`, `is_superuser`, `admin`, `permissions`) stay out of the page: out of the list, the form, what it
saves and what it asks the database for. A comment at its top names them. Name columns in **Fields** and the page has just those,
whatever they are called.

Whole numbers are text in the page, as a browser rounds those beyond 9007199254740991. A row that wasn't added or deleted, because
it is gone or a trigger keeps the table as it is, is an error on the page.

A table without a primary key works, too: its rows go by the number SQLite gives them. One that is `WITHOUT ROWID` needs a primary
key of one column.

## Components of others

**Online Explorer** lists the components of a GitHub repository, `lynjsx/cpp-components` unless you name another, shows their
code and their demo, and copies one into `ui/components`. Both are C++ of somebody else that runs on your computer, so read
the code first; for a repository other than `lynjsx/cpp-components` Studio asks before it runs a demo.

A demo runs in a process of its own, without the settings of your app. While it is compiled, the compiler reads only the
demo's folder, the system's folders and its own. After that the demo can only draw its page: it opens no connection, starts no
program, writes no file, and reads none but its own folder and the system's libraries. It is stopped after ten seconds, or
when it prints more than 4 MB or takes more than 512 MB of memory. One demo runs at a time, and the app goes on meanwhile. Its
page is shown in a frame with an origin of its own, where its scripts reach neither Studio nor the app.

macOS does this with its sandbox, Linux with Landlock (5.13 and later) and a filter of system calls, on x86-64 and ARM64. Where
that isn't there, Studio doesn't run demos and says so. This is a layer, not a virtual machine: a component that you install is
a part of your app, and may do what your app may.

## The component graph

The Components tab draws every component of the app as a box: pages (with their address), the layout and the other
components, in columns from the pages to what they render.

- **Renders**: an arrow from a component to each component tag in its markup, the ones inside `{...}`, attributes and
  lambdas too, labelled with the values the tag gives (`title, count, children`). The layout's dashed arrow points to
  the pages it wraps; a page with `// @NoLayout` has none.
- **Contexts**: every `lyn::context("cart", ...)` as a round box. An orange arrow comes from each component that changes
  it in a handler (`onClick={[&]{ cart++; }}`), a dotted one goes to each component that only reads it.
- Click a box for its details: the props (the parameters, with their types and defaults as written), what it renders
  and with which values, who renders it (and a value without a default that they leave out), the layout around it,
  and its contexts. Clicking a context lists who changes and who reads it.
- The list on the left filters by name, address or file; scroll to zoom and drag to move. Components that nothing
  renders, and files that can't be read, are listed when nothing is selected.

The compiler reads the files for it, as `lyncpp check` does, so a file with an error is listed and the rest is still
drawn. `GET /_lyn/studio/api/graph` answers the same as JSON, in the shape that every Lyn port answers and draws with
the same view:

```json
{ "components": [{ "id": "shop.Card", "name": "Card", "file": "ui/components/Card.lyncpp", "line": 5,
                   "kind": "component", "route": null, "layouts": [],
                   "props": [{ "name": "count", "type": "int", "required": false, "default": "2" }],
                   "renders": [{ "component": "shop.Badge", "tag": "Badge", "props": ["count"], "line": 7 }],
                   "contexts": [{ "id": "client:basket", "key": "basket", "kind": "client", "access": "read", "variable": "basket" }] }],
  "contexts": [{ "id": "client:basket", "key": "basket", "kind": "client", "default": "0",
                 "readers": ["shop.Card", "shop.AddButton"], "writers": ["shop.AddButton"] }],
  "problems": [{ "file": "ui/components/Broken.lyncpp", "line": 3, "message": "..." }] }
```

`id` is the name with its namespace (`shop::Card` is `shop.Card`). `kind` is `page`, `layout` or `component`; the
`NotFound` page is a page without an address. C++ has no request values for components to share on the server, so
every context is `client`.
