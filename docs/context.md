# State that components share

Two components that name the same `context` have one value. A change in one shows in the other at once:

```cpp
// ui/components/Basket.lyncpp
lyn::Node BasketButton() {
    auto packs = lyn::context("basket", 0);
    return <button class="add" onClick={[&]{ packs++; }}>Add to basket</button>;
}

lyn::Node BasketBadge() {
    auto packs = lyn::context("basket", 0);
    if (packs == 0) return <span class="badge">Empty</span>;
    return <span class="badge">{packs} in the basket</span>;
}

lyn::Node BasketPage() {
    return <main><BasketBadge /><BasketButton /></main>;
}
```

Give it the same first value everywhere.

## A basket by product

A map as the value, and a key from the tag:

```cpp
lyn::Node PackCounter(const std::string& sku = "mug") {
    auto packs = lyn::context("packs", std::map<std::string, int>{});
    return (
        <p>
            {packs.contains(sku) ? packs.at(sku) : 0} packs
            <button onClick={[&]{ packs[sku]++; }}>+</button>
        </p>
    );
}
```

## How long it lasts

A context is in the open page. With `"navigation": "spa"` in `lyn.json` it stays when the visitor follows a link inside the
app; it is gone after a reload. For longer, keep it in the [session](auth.md#the-session) or the [database](database.md).
