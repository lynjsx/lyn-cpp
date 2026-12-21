# Studio

`/_lyn/studio`, while developing:

| | |
|---|---|
| Overview | what the app has, and its `.env` settings with the middle of secrets hidden |
| Routes | pages, endpoints and server functions, and a place to call them |
| Auth | act as another account; who may do what |
| Database | tables, read-only SQL with the result as a table, [migrations](database.md#changing-a-table-later), the queue |
| UI | add a [ready-made component](ui-components.md), or make a page for a table |
| Profiler | the last requests, with their queries |

It is for a browser on this computer that asks for `localhost` or `127.0.0.1`. It is off in production, behind a proxy, and
for requests from another site.

A setting whose name has `secret`, `pass`, `token`, `key`, `private`, `credential` or `auth` in it shows only its ends
(`sk_l••••••••3f9a`; under 8 characters, nothing of it). **Unmask** shows the whole value and **Copy** copies it: both ask
`POST /_lyn/studio/api/env/reveal`, which only Studio's own page can call (the `X-Lyn-Studio: 1` header, from this site),
and which gives only what the `.env` file sets, not the process environment.

The SQL runner shows the rows it gets as a table, one column per field, the first 200 of them; **JSON** shows what the
server sent.
