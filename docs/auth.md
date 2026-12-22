# Signing in and permissions

## The table

Name it in `lyn.json`, so that every request looks the account up again:

```json
{ "name": "Club", "database": "database/app.sqlite", "auth": { "table": "users" } }
```

```cpp
// ui/Users.lyncpp

// @Init
void club_users() {
    lyn::Db::execScript("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, email TEXT UNIQUE NOT NULL, name TEXT NOT NULL, role TEXT NOT NULL, password_hash TEXT NOT NULL)");
    if (lyn::Db::scalarInt("SELECT COUNT(*) FROM users") > 0) return;
    // For trying out. Choose another password before anybody else can reach the app
    lyn::Db::exec("INSERT INTO users (email, name, role, password_hash) VALUES ('ann@example.com', 'Ann', 'staff', ?)", {lyn::Auth::hash("correct horse")});
}
```

## The sign-in page

```cpp
// ui/pages/Login.lyncpp

// @Public
// @RateLimit(5, 300)
void sign_in(const std::string& email, const std::string& password) {
    const auto row = lyn::Db::one("SELECT password_hash FROM users WHERE email = ?", {email});
    // Without an account it takes as long, so that the time doesn't tell which accounts exist
    if (!lyn::Auth::verify(password, row.str("password_hash"))) throw lyn::RpcError("Wrong email or password");
    lyn::Auth::login(lyn::Db::one("SELECT id, name, role FROM users WHERE email = ?", {email}));
}

lyn::Node Login() {
    auto email = lyn::state("");
    auto password = lyn::state("");
    auto problem = lyn::state("");
    lyn::Page::title("Sign in");
    auto send = [&](const lyn::Event& e) {
        e.preventDefault();
        try {
            sign_in(email, password);
            lyn::navigate("/me");
        } catch (const std::exception& error) {
            problem = error.what();
        }
    };
    return (
        <form onSubmit={send}>
            <input type="email" autocomplete="username" required value={email} onInput={[&](const lyn::Event& e) { email = e.target.value; }} />
            <input type="password" autocomplete="current-password" required value={password} onInput={[&](const lyn::Event& e) { password = e.target.value; }} />
            <button>Sign in</button>
            {!problem.empty() && <p role="alert">{problem}</p>}
        </form>
    );
}
```

`lyn::Auth::login` trusts what it gets: check the password first.

## Who is it?

```cpp
// ui/pages/Me.lyncpp

// @Public
void sign_out() { lyn::Auth::logout(); }

// @Auth
lyn::Node Me() {
    const auto user = lyn::Auth::user();
    return (
        <main>
            <h1>Hello, {user.str("name")}</h1>
            {lyn::can("reports.make") && <a href="/reports">Reports</a>}
            <button onClick={[&]{ sign_out(); lyn::navigate("/login"); }}>Sign out</button>
        </main>
    );
}
```

`reports.make` is a permission, which [a role gives](#roles-and-permissions): `lyncpp check` wants one role that has it.

`lyn::Auth::user()` is the account without its password columns. On a page without `@Auth` it is `null` for a guest.
`lyn::Auth::check()` says whether somebody is signed in, `lyn::Auth::id()` who, as text.

## Roles and permissions

`@Auth("staff")` compares the account's `role`. Permissions are finer; roles have them, and accounts have roles:

```cpp
// @Init
void club_roles() {
    lyn::Perms::defineRole("staff", "Works here");
    lyn::Perms::grantRole("staff", {"reports.make", "members.*"});
    lyn::Perms::assignRole("1", "staff");
}

// @Permission("members.remove")
std::string remove_member(int64_t id) { return "Removed " + std::to_string(id); }

// @Permission("reports.make")
lyn::Node Reports() {
    auto said = lyn::state("");
    return (
        <main>
            <h1>Reports</h1>
            <button permission="members.remove" onClick={[&]{ said = remove_member(7); }}>Remove member 7</button>
            {said}
        </main>
    );
}
```

- `members.*` is every permission that starts with `members.`, and `*` is all of them.
- The first value of `assignRole` is the account's `id`, as text.
- `denyRole` takes a permission away again, also from `members.*`.
- `permission="..."` on a tag leaves it out of the page. The function still needs its own guard.

## A new password

```cpp
// @Auth
// @RateLimit(5, 300)
std::string change_password(const std::string& password) {
    if (password.size() < 12) throw lyn::RpcError("At least 12 characters, please");
    const auto id = lyn::Auth::id();
    lyn::Db::exec("UPDATE users SET password_hash = ? WHERE id = ?", {lyn::Auth::hash(password), id});
    lyn::Auth::endSessions(id);
    return "Changed. Sign in again";
}
```

`endSessions` signs the account out on every device.

Hashes made with fewer rounds than today's still work. After a good sign-in, `lyn::Auth::needsRehash(hash)` says whether to store
a new one.

## The session

Small things about one visitor, also without an account:

```cpp
// @Endpoint("GET", "/api/visits")
int64_t api_visits() {
    const int64_t visits = lyn::Session::get("visits", 0).asInt() + 1;
    if (visits > 3) lyn::Session::del("visits");
    else lyn::Session::set("visits", visits);
    return visits;
}
```

Sessions are in the database. The cookie holds a signed, random number only. They end after 12 hours without a visit, or
after 7 days. `"sessionCookie": "club_session"` in `lyn.json` gives the cookie another name: needed when two apps run on one
host.

## Not included

Sign-in with Google or GitHub, second factors and password mails aren't built in.
