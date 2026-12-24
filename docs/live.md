# Live values

A value made with `lyn::live` follows a channel. When the server sends to it, every open page shows the new value:

```cpp
// ui/pages/Scoreboard.lyncpp
lyn::Node Scoreboard() {
    auto score = lyn::live("score", 0);
    return <main><h1 id="score">{score}</h1></main>;
}

// @Init
void live_score() { lyn::Live::allow("score", "public"); }

// @Endpoint("POST", "/api/score")
void api_score(const lyn::Request& request) { lyn::Live::emit("score", request.body().get("points")); }
```

## Load it again instead

When the answer differs from person to person, name a server function. The browser calls it at every event, and what was sent
isn't used:

```cpp
struct Note { int64_t id = 0; std::string title; };
LYN_JSON(Note, id, title);

// @Public
std::vector<Note> list_notes() { return lyn::Db::query<Note>("SELECT id, title FROM notes ORDER BY id DESC LIMIT 20"); }

lyn::Node NoteList() {
    auto notes = lyn::live("notes", list_notes(), list_notes);
    return <ul>{notes.map([&](const Note& n) { return <li key={n.id}>{n.title}</li>; })}</ul>;
}

// @Init
void live_notes() { lyn::Live::allow("notes", "public"); }

// @Endpoint("POST", "/api/notes")
// @RateLimit(30, 60)
void api_add_note(const lyn::Request& request) {
    lyn::Db::exec("INSERT INTO notes (title) VALUES (?)", {request.body().str("title")});
    lyn::Live::emit("notes");
}
```

Every table sends by itself to `table:notes` when a row changes: `lyn::live("table:notes", ...)` with
`lyn::Live::allow("table:notes", "auth")`.

## Who may listen

Nobody, until `lyn::Live::allow` says so:

| | |
|---|---|
| `"public"` | everybody |
| `"auth"` | who is signed in |
| `"role:staff"` | accounts with this role |
| `"owner"` | for `"user:*"`: account 7 may listen to `user:7`; for `"job:*"`: who queued the job |

`"orders:*"` is every channel that starts with `orders:`.

## Good to know

- Other programs can read a stream at `/_lyn/live?channel=score&stream=1`.
- The value isn't stored. For a new visitor, read the current one from the database in the page.
- A page that was away for a moment (another network, a laptop that slept) asks for what it missed when it is back, also when the
  server was started again meanwhile. When that is more than the server keeps, a value with a server function is loaded anew.
- [Studio](studio.md#activity) shows the channels and the last events, and can send one.
- Messages are kept in the memory of one server. Two servers don't hear each other, and a job in `lyncpp queue:work` can't
  send to the pages.
