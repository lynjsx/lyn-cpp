# Every call

They are in `namespace lyn`, in every `.lyncpp` file, and in `.cpp` files with `#include <lyn/lyn.hpp>`. The types are in that header,
`include/lyn/lyn.hpp`.

## Pages

[Guide](pages.md)

| | |
|---|---|
| `Page::title(text)` | the title |
| `Page::stylesheet(address)` | a stylesheet |
| `Page::head(html)` | HTML in the `<head>`, as it is |
| `Page::path()` | the address without its query |
| `Page::redirect(address)` | go to another address of this app |
| `Page::notFound()` | answer 404 with the `NotFound` page |
| `Page::status(201)` | another status |

## Components

[Guide](components.md)

| | |
|---|---|
| `lyn::Node` | what markup is. `lyn::Node::raw(html)` takes HTML as it is, `return {};` draws nothing |
| `state(first)` | a value the browser may change |
| `context(name, first)` | the same, [shared on the page](context.md) |
| `live(channel, first)`, `live(channel, first, "function")` | a value that [follows the server](live.md) |
| `const lyn::Props& props` | the values of the tag: `props.str(name, fallback)` `integer` `num` `flag` `get` `has` `all()` `children()` |

## The request

[Guide](endpoints.md)

| | |
|---|---|
| `const lyn::Request& request`, or `lyn::request()` | the request that is answered now |
| `request.param(name)` | a part of the address; `""` when it isn't there |
| `request.query(name, fallback)` | a value after the `?` |
| `request.header(name)`, `request.cookie(name)` | a header, a cookie |
| `request.method()`, `request.path()`, `request.ip()` | `GET`, `/teas`, the visitor's address |
| `request.body()`, `request.rawBody()` | JSON or the fields of a form, the same as text |
| `request.files()` | [files of a form](forms.md#files) |
| `Response::json(value, status)` `Response::text` `Response::html` `Response::csv(filename, rows)` `Response::file(filename, type, data)` `Response::redirect(address)` | answers |
| `throw lyn::RpcError(message, status)` | fail; the visitor sees the message |
| `throw lyn::Invalid(errors)` | fail with 422 and what `Validator::check` found; the Admin Console shows each message beside its field |
| `isDev()` | a request from this computer while developing, [not through a tunnel](security.md#while-developing) |

## Database

[Guide](database.md)

| | |
|---|---|
| `Db::query(sql, values)`, `Db::query<Tea>(sql, values)` | all rows |
| `Db::one(sql, values)`, `Db::one<Tea>(sql, values)` | the first row, or nothing |
| `Db::scalarInt(sql, values)` | one whole number |
| `Db::exec(sql, values)` | how many rows changed |
| `Db::execScript(sql)` | several statements |
| `Db::lastId()` | the `id` of the last `INSERT` |
| `Db::transaction(f)`, `Db::begin()` `Db::commit()` `Db::rollback()` | a transaction |
| `Db::csvFromQuery(sql, values)` | CSV as text |

`lyn::Model` saves values that a visitor sent, and takes only the columns you name:

```cpp
static const lyn::ModelSchema NOTE{"notes", "id", {"title"}};

// @Endpoint("POST", "/api/model-notes")
lyn::Json api_model_note(const lyn::Request& request) {
    return lyn::Model::find(NOTE, lyn::Model::create(NOTE, request.body()));
}
```

`Model::create` gives the new `id`. `Model::update(schema, id, values)`, `Model::find(schema, id)`, `Model::all(schema)` and
`Model::remove(schema, id)` are there, too.

## Accounts

[Guide](auth.md)

| | |
|---|---|
| `Auth::user()`, `Auth::check()`, `Auth::id()` | the account or `null`, is there one, its `id` as text |
| `Auth::login(account)`, `Auth::logout()` | sign in, sign out |
| `Auth::hash(password)` | what to store |
| `Auth::verify(password, hash)` | is it right? Without a hash it is false, and takes as long |
| `Auth::needsRehash(hash)` | was it made with fewer rounds than today's? |
| `Auth::endSessions(id)` | sign an account out everywhere |
| `can("loans.approve")` | has this account the permission? |
| `Session::get(name)` `Session::str(name)` `Session::set(name, value)` `Session::del(name)` | small things about a visitor |
| `Session::csrf()` | the token of the session, for pages that post in a way of their own |
| `Perms::defineRole(role, text)` | a role |
| `Perms::define(permission, group, text)` | a text for a permission, for the Admin Console |
| `Perms::grantRole(role, permissions)`, `Perms::denyRole(role, permission)` | a role may; a role may not, whatever else it has |
| `Perms::assignRole(id, role)`, `Perms::unassignRole(id, role)` | an account has a role, and no longer |
| `Perms::grantUser(id, permission)`, `Perms::denyUser(id, permission)` | for one account |
| `Perms::userCan(id, permission)`, `Perms::roles(id)`, `Perms::inspect(id, permission)` | may it, its roles, and why |

## Live values, jobs

[Live](live.md), [Jobs](queue-and-schedule.md)

| | |
|---|---|
| `Live::allow(channel, who)` | `"public"`, `"auth"`, `"role:staff"`, `"owner"` |
| `Live::emit(channel, value)` | send to the open pages |
| `Live::prune(200)` | forget older events |
| `Queue::push(job, values, options)` | do it later; gives the job's number |
| `Queue::get(id)`, `Queue::list()`, `Queue::stats()` | a job of this account, the last jobs of everybody, how many |
| `Queue::work(3)` | run up to 3 waiting jobs now |
| `job.id`, `job.payload`, `job.progress(percent, text)` | in a job with `const lyn::Job& job` |

## Cache, mail, files

[Cache](cache.md), [Mail](mail.md), [Files](storage.md)

| | |
|---|---|
| `Cache::get(key)`, `Cache::set(key, value, seconds)`, `Cache::del(key)` | `get` is `null` when it isn't there |
| `Mailer::send(to, subject, text)`, `Mailer::sent()` | was it sent? What `MAIL_DRIVER=fake` kept |
| `Storage::put(path, data)` `Storage::get(path)` `Storage::exists(path)` `Storage::del(path)` | files in `storage/` |
| `Storage::url(path, seconds)` | an address that works for so long |

## Admin Console

[Guide](admin.md#tabs)

| | |
|---|---|
| `Admin::group(name, icon, order, description)` | how a tab looks |
| `Admin::add({.id = "...", .run = function})` | a plain C++ function in the console |

## Values, text, dates

[Guide](json-dates-money.md). All but the last two rows work in the browser too.

| | |
|---|---|
| `Json` | [any value](json-dates-money.md) |
| `map(list, f)` `filter` `sorted` `reversed` `slice(list, from, to)` `sum` `join(list, ", ")` | a new list, or one value |
| `range(5)`, `range(1, 6)` | 0 to 4, 1 to 5 |
| `upper` `lower` `trim` `replace(text, what, with)` `split(text, between)` `slice(text, from, to)` | text |
| `initials("Ana Cruz")`, `urlEncode(text)` | `AC`, text for an address |
| `toInt(text, fallback)`, `toDouble(text, fallback)` | numbers from text; they never throw |
| `sumValues(object)` | the sum of its values |
| `Fmt::money(4.5)` `Fmt::moneyCents(450)` `Fmt::fixed(3.1, 2)` `Fmt::count(1234)` | `$4.50` `$4.50` `3.10` `1,234` |
| `Date::today()` `Date::addDays(date, days)` `Date::weekday(date)` `Date::monday(date)` `Date::iso()` `Date::now()` `Date::nowMs()` | `2026-12-30`; `weekday` is 0 on Sunday |
| `Finance::amortCalc(...)`, `Finance::payrollCalc(hours, regularHours, hourlyRate)` | [a loan](json-dates-money.md#a-loan), a wage with overtime at 1.5 |
| `fromJson<Tea>(value)`, `toJson(value)` | to a type of yours, and back |

## In handlers

[Guide](browser-code.md)

`navigate` `reload` `confirm` `alert` `prompt` `later` `every` `stop` `store` `stored` `copyText` `focus` `print` `upload`
`setStyle` `setAttribute` `removeAttribute` `debug` `js`

## Security, other programs

| | |
|---|---|
| `Validator::check(values, rules)` | [check values](validation.md) |
| `Env::get(name, fallback)`, `Env::isProd()` | `.env` and the environment |
| `Outbound::allowed(address)` | false for addresses inside your network |
| `Crypto::sha256` `Crypto::hmacSha256(key, data)` `Crypto::randomHex(16)` `Crypto::same(a, b)` | `same` takes as long when they differ |
| `Token::sign(type, audience, claims, seconds)`, `Token::verify(token, type, audience)` | a signed text that ends |
| `Service::sign(...)`, `Service::verify(secret, request)` | [signed requests](microservices.md#signed-requests) |
| `Pkce::generate()`, `Pkce::verify(verifier, challenge)` | for sign-in with other sites |
| `app.folder()`, `app.config()` | in `lyn_app_bootstrap`: the folder of the app, its `lyn.json` |

## Annotations

In a `//` comment of their own, above the function:

| | |
|---|---|
| `@Public` `@Auth` `@Auth("admin")` `@Permission("a.b")` `@RateLimit(10, 60)` | [who may](security.md) |
| `@Route("/teas/{sku}")` `@Layout` `@NoLayout` `@NotFound` | [pages](pages.md) |
| `@Endpoint("GET", "/api/teas")` | [endpoints](endpoints.md) |
| `@Rpc("name")` | another name for a [server function](server-functions.md) |
| `@Init` | runs at the start |
| `@Job("name")` `@Scheduled("0 2 * * *")` | [jobs](queue-and-schedule.md) |
| `@Admin(title="...", type="table", group="...")` | [Admin Console](admin.md) |
| `@Service("name")` | [splitting an app](microservices.md) |
