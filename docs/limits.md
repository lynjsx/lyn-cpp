# Limits

## How much at once

**App code runs one at a time.** While one request waits for a slow query, the other visitors wait too. So:

- keep queries short, and add indexes
- cache what takes long: [Cache](cache.md)
- give long jobs `lyncpp queue:work`: [Jobs and schedules](queue-and-schedule.md#long-jobs)

Files in `public/` and `/_lyn/health` don't wait.

| | |
|---|---|
| connections at a time | 256 |
| a request | 1 MB, with files 50 MB |
| JSON | 64 levels deep |
| calls in one batch from the browser | 100 |
| live channels in one request | 32 |

## Memory

`static` variables stay between requests, for all visitors together. Don't keep what belongs to one visitor there.

## Numbers in the browser

See [A little different](browser-code.md#a-little-different).

## Compiling

A file takes a few seconds the first time, because of the headers of the standard library. After that only files that changed
are compiled.

## Not there yet

- Windows
- TLS, HTTP/2 and WebSocket: use a web server in front
- an HTTP client
- mail over TLS
- sign-in with other sites, second factors
- databases other than SQLite
- several servers that share live channels or the schedule

## Not in markup

See [Not possible](components.md#not-possible) for what the compiler refuses.
