# Changes for existing apps

## 0.3.2

- **Annotations after `@brief`, `@note` and the like in the same comment** did nothing until 0.3.1: a page or an endpoint with its
  `@Auth` there was open to everybody. That is an error when compiling now. Put them first, or in a comment of their own.
- **Behind a proxy (`TRUSTED_PROXIES`)** the visitor's address is read from the end of `X-Forwarded-For`, however long the list is.
- **`.env`:** a comment may follow a value (`APP_ENV=production # live`), and a byte order mark before the first name is ignored.
  Both hid `APP_ENV=production` until 0.3.1. Put a value that contains a `#` with a blank before it in quotes.

## 0.3.1

- **Studio, reloading, the open Admin Console and `lyn::isDev()`** are off for the visitors of every tunnel and proxy that says for whom
  it asks: [while developing](security.md#while-developing).
- **While developing everybody signs in once more:** older sessions don't say how they were made. In production they go on.

## 0.1.0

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
