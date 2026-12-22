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
| Profiler | the last requests, with their queries |
| Diagnostics | what `lyncpp check` finds, now |

## Who can open it

A browser on this computer that asks for `localhost`, a name that ends in `.localhost`, or an IP address. Other names are
allowed in `.env`: `LYN_STUDIO_HOSTS=shop.test`. It is off in production and for requests from another site.

**Not through a tunnel or a proxy that says for whom it asks.** ngrok, cloudflared and web servers connect from `127.0.0.1` for
visitors anywhere, and name them in `X-Forwarded-For`, `X-Real-IP`, `CF-Connecting-IP`, `Forwarded` and the like. Studio answers
403, and says which header it was, unless every address there is this computer's; also at a name in `LYN_STUDIO_HOSTS`, and also
when `X-Forwarded-Host` names another host than the one that is asked for.

**What passes on no address opens Studio to everyone it lets in**, because nothing tells its visitors from you. Never put one of
these in front of a development server that others can reach:

- a bare connection that is passed on: `ssh -R`, `ngrok tcp`, a port that a router forwards;
- a web server that isn't told to pass the address on, such as nginx with only `proxy_pass`. One on your own computer needs these
  lines (Apache passes the address on by itself; add `ProxyPreserveHost On`):

```nginx
proxy_set_header Host $host;
proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
```

To use the Studio of another machine, bring its port to your own computer with `ssh -L 8080:127.0.0.1:8080 you@machine`, and open
`http://localhost:8080/_lyn/studio`.

What changes something also needs the header `X-Lyn-Studio: 1`, which only Studio's own page can send.

## Secrets

A setting whose name has `secret`, `pass`, `token`, `key`, `private`, `credential` or `auth` in it shows only its ends
(`sk_l••••••••3f9a`; under 8 characters, nothing of it). **Unmask** shows the whole value and **Copy** copies it: both ask
`POST /_lyn/studio/api/env/reveal`, which gives only what the `.env` file sets, not the process environment.

A column that is called a password, a token, a secret or an API key shows `[hidden]` instead of its value, in the tables and
in the SQL runner. The profiler hides passwords, tokens and cookies, also in addresses (`?token=...`, and the path where the
route calls it one: `/reset/{token}`), and the values of queries that write them. The cache tab lists keys, never values.

## SQL

The SQL runner shows the rows it gets as a table, one column per field, the first 200 of them; **JSON** shows what the
server sent. Bytes that are no text show as `binary, 3 bytes: 0xff00fe`. It runs one `SELECT` that reads, for ten seconds at
most. For anything else, switch on **Allow write queries**; the sessions stay out of reach.

## A page for a table

The generator writes a page with a table's rows, a form that adds one and **Delete** on each, into the pages folder. `Category`
finds the table `category` or `categories`, whatever its case, and leaves it as it is. When there is none, it also writes a
migration that makes `categories`: run it in the Migrations tab. The page is your own file then.

A table without a primary key works, too: its rows go by the number SQLite gives them. One that is `WITHOUT ROWID` needs a primary
key of one column.

## Components of others

**Online Explorer** lists the components of a GitHub repository, `lynjsx/cpp-components` unless you name another, shows their
code and their demo, and copies one into `ui/components`. Both are C++ of somebody else that runs on your computer, the demo
as soon as you open it: read the code first. A demo runs in a process of its own, without the settings of your app and with
an empty home folder; it can still read what your account can. It is stopped after ten seconds, or when it prints more than 4
MB or takes more than 512 MB of memory; a program that it starts and lets go isn't. One demo runs at a time, and the app goes
on meanwhile. Its page is shown in a frame with an origin of its own, where its scripts reach neither Studio nor the app.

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
