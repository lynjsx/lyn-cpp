# Validation

`lyn::Validator::check` takes the values and the rules, and gives the errors. Empty: all is well.

```cpp
// @Endpoint("POST", "/api/members/check")
lyn::Json api_check_member(const lyn::Request& request) {
    const auto errors = lyn::Validator::check(request.body(), lyn::Json::object({
        {"name", "required|min:2|max:40"},
        {"email", "required|email"},
        {"age", "integer|min:18"},
    }));
    if (!errors.empty()) lyn::Page::status(422);
    return errors;
}
```

```json
{"name":["Must be at least 2 characters."],"age":["Must be at least 18."]}
```

| rule | |
|---|---|
| `required` | not empty |
| `min:3`, `max:40` | the length of text, the size of a number, the number of items in a list |
| `email`, `url` | one address, without blanks; `url` is for `http` and `https` |
| `numeric`, `integer` | a number, a whole number |
| `in:S,M,L` | one of these |

- Rules other than `required` let an empty value pass.
- With `numeric` or `integer`, `min` and `max` compare the size, also of text like `"17"`.
- A misspelled rule is an error of that field, so nothing passes by accident.

## Errors beside the fields

```cpp
// @Public
// @RateLimit(10, 60)
std::map<std::string, std::vector<std::string>> join_club(const std::string& email) {
    const auto errors = lyn::Validator::check(lyn::Json::object({{"email", email}}), lyn::Json::object({{"email", "required|email"}}));
    return lyn::fromJson<std::map<std::string, std::vector<std::string>>>(errors);
}

lyn::Node JoinForm() {
    auto email = lyn::state("");
    auto problem = lyn::state("");
    auto joined = lyn::state(false);
    auto join = [&](const lyn::Event& e) {
        e.preventDefault();
        const auto errors = join_club(email);
        joined = errors.empty();
        problem = joined ? "" : errors.at("email")[0];
    };
    return (
        <form onSubmit={join}>
            <input type="text" name="email" value={email} onInput={[&](const lyn::Event& e) { email = e.target.value; }} />
            {!problem.empty() && <small role="alert">{problem}</small>}
            <button>Join</button>
            {joined && <p>Welcome!</p>}
        </form>
    );
}
```
