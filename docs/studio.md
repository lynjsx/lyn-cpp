# Studio

`/_lyn/studio`, while developing:

| | |
|---|---|
| Overview | what the app has, and its `.env` settings with the middle of secrets hidden |
| Routes | pages, endpoints and server functions, and a place to call them |
| Components | the [component graph](#components): props, what renders what, and who reads or changes each context |
| Auth | act as another account; who may do what |
| Database | tables, read-only SQL with the result as a table, [migrations](database.md#changing-a-table-later), the queue |
| UI | add a [ready-made component](ui-components.md), or make a page for a table |
| Profiler | the last requests, with their queries |

It is for a browser on this computer that asks for `localhost`, `*.localhost`, `127.0.0.1` or `[::1]`. It is off in production,
for the visitors of a tunnel or proxy, and for requests from another site. Some tunnels can't be told from you:
[what Lyn can't see](security.md#while-developing).

A setting whose name has `secret`, `pass`, `token`, `key`, `private`, `credential` or `auth` in it shows only its ends
(`sk_l••••••••3f9a`; under 8 characters, nothing of it). **Unmask** shows the whole value and **Copy** copies it: both ask
`POST /_lyn/studio/api/env/reveal`, which only Studio's own page can call (the `X-Lyn-Studio: 1` header, from this site),
and which gives only what the `.env` file sets, not the process environment.

The SQL runner shows the rows it gets as a table, one column per field, the first 200 of them; **JSON** shows what the
server sent.
## Components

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
