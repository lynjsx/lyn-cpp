# Values, JSON, dates and money

`lyn::Json` holds any value: nothing, yes/no, a number, text, a list, an object. Where data has a shape, use a struct instead.

## Make

```cpp
// @Endpoint("GET", "/api/order-example")
lyn::Json api_order_example() {
    return lyn::Json::object({
        {"name", "Ann \"Tea\" Lee"},
        {"packs", 3},
        {"tags", lyn::Json::array({"gift", 3, lyn::Json::object({{"fast", true}})})},
    });
}
```

```json
{"name":"Ann \"Tea\" Lee","packs":3,"tags":["gift",3,{"fast":true}]}
```

`o.set("name", value)` changes a field, `list.push(value)` adds an item. An empty `lyn::Json` becomes an object or a list by that; for a value of
another kind they throw `std::logic_error`, and `list["name"] = value` does nothing and says so in the log. `lyn::Json::parse(text)` reads JSON; it gives
`std::nullopt` when the text isn't JSON. `v.stringify()` writes it.

## Read

```cpp
// @Endpoint("GET", "/api/read-example")
lyn::Json api_read_example() {
    const lyn::Json row = lyn::Json::parse(R"({"name":"Mug","stock":7})").value();
    return lyn::Json::object({{"was", row.str("name")}, {"next", row.integer("stock") + 1}});
}
```

What is missing, or of another kind, gives `""`, `0` or the second value you name. It never fails.

| | |
|---|---|
| `o.str("name")` `o.integer("n")` `o.num("price")` `o.flag("open")` | a field as text, whole number, number, `bool` |
| `o.get("tags")`, `o.has("tags")` | a field as it is, whether it is there |
| `list[0]`, `list.size()`, `for (const auto& x : list)` | items |
| `v.asStr()` `v.asInt()` `v.asDouble()` `v.asBool()` | the value itself |
| `v.isNull()` `v.isString()` `v.isArray()` ... | its kind |

## Structs

`LYN_JSON` below a struct names the members that go out and come in:

```cpp
struct Address { std::string street, city; };
LYN_JSON(Address, street, city);
struct Customer { std::string name; Address address; std::vector<std::string> phones; std::optional<int> age; };
LYN_JSON(Customer, name, address, phones, age);

// @Endpoint("POST", "/api/customer-example")
lyn::Json api_customer_example(const lyn::Request& request) {
    auto customer = lyn::fromJson<Customer>(request.body());
    customer.name = lyn::trim(customer.name);
    return customer;
}
```

`lyn::fromJson` throws `std::invalid_argument` when a value has the wrong type. What you leave out of `LYN_JSON` is never sent.

## Dates

```cpp
// @Endpoint("GET", "/api/dates")
lyn::Json api_dates() {
    return lyn::Json::object({{"today", lyn::Date::today()}, {"due", lyn::Date::addDays("2026-12-30", 14)}, {"now", lyn::Date::now()}});
}
```

Dates are text, `2026-12-30`, in the time zone of the server. So `<` and `ORDER BY` put them in order.

## Money

Count in cents, as whole numbers: `0.1 + 0.2` isn't `0.3` in a `double`.

```cpp
// ui/pages/Invoice.lyncpp
lyn::Node Invoice() {
    const int64_t price = 1250, packs = 3;
    const int64_t tax = (price * packs * 12 + 50) / 100;
    return (
        <dl>
            <dt>Tax</dt><dd>{lyn::Fmt::moneyCents(tax, "₱")}</dd>
            <dt>Total</dt><dd>{lyn::Fmt::moneyCents(price * packs + tax, "₱")}</dd>
        </dl>
    );
}
```

## A loan

```cpp
// @Endpoint("GET", "/api/loan")
lyn::Json api_loan() {
    const auto loan = lyn::Finance::amortCalc(30000, 12, 12, 2, false);
    return lyn::Json::object({{"monthlyPayment", loan.monthlyPayment}, {"netProceeds", loan.netProceeds}});
}
```

30,000 over 12 months at 12% a year with a fee of 2%: 2665.46 a month, and 29,400 paid out. With `true` instead of `false` the
interest is over the whole amount for the whole time.
