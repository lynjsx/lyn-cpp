# Studio

`/_lyn/studio`, while developing:

| | |
|---|---|
| Overview | what the app has, and its settings with the secrets hidden |
| Routes | pages, endpoints and server functions, and a place to call them |
| Auth | act as another account; who may do what |
| Database | tables, read-only SQL, [migrations](database.md#changing-a-table-later), the queue |
| UI | add a [ready-made component](ui-components.md), or make a page for a table |
| Profiler | the last requests, with their queries |

It is for a browser on this computer that asks for `localhost` or `127.0.0.1`. It is off in production, behind a proxy, and
for requests from another site.
