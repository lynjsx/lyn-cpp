# Changes for existing apps

0.1.0 is the first release. For apps written with the code before it:

- **Guards:** every function that a handler calls says who may: `@Public`, `@Auth` or `@Permission`. `@Server` is gone, and
  misspelled or misplaced annotations are errors.
- **Folders:** components and server functions are in `ui/`, pages in `ui/pages/`.
- **Structs** that go to the browser or come from the database need `LYN_JSON(Type, member, member)` below them.
- **Markup behind `&&`** is fine: `open && <p>...</p>`. A `lyn::Node` that is a value needs `open ? node : nullptr`.
- **Signing in** goes through `lyn::Auth::login` and `lyn::Auth::logout`. Set `auth.table` in `lyn.json` so that changed accounts
  count at once.
- **Production** needs an `APP_KEY` of 32 characters or more.
- **The start function** in `bootstrap.cpp` is `void lyn_app_bootstrap(lyn::App& app)`.
