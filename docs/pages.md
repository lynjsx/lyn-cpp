# Pages and addresses

A function with markup in `ui/pages` is a page.

| file | address |
|---|---|
| `ui/pages/Index.lyncpp` | `/` |
| `ui/pages/About.lyncpp` | `/about` |
| `ui/pages/products/Index.lyncpp` | `/products` |
| any, with `// @Route("/teas/{sku}")` | `/teas/mug`, `/teas/pot`, ... |

## A part of the address, and the query

`/teas/mug?tab=care`:

```cpp
// ui/pages/TeaPage.lyncpp

// @Route("/teas/{sku}")
lyn::Node TeaPage() {
    const auto request = lyn::request();
    const std::string sku = request.param("sku"), tab = request.query("tab");
    lyn::Page::title(sku);
    return (
        <main>
            <h1>{sku}</h1>
            <a href={"/teas/" + sku + "?tab=care"}>Care</a>
            {tab == "care" ? <p>Wash by hand.</p> : <p>Good tea.</p>}
        </main>
    );
}
```

What isn't in the address is `""`. Numbers, with a default:

```cpp
// ui/pages/Archive.lyncpp

// @Route("/archive/{year}")
lyn::Node Archive() {
    const auto request = lyn::request();
    const auto year = lyn::toInt(request.param("year"));
    const auto page = lyn::toInt(request.query("page"), 1);
    const double most = lyn::toDouble(request.query("max"));
    if (year < 1959) {
        lyn::Page::notFound();
        return nullptr;
    }
    return <h1>{year}, page {page}, up to {lyn::Fmt::fixed(most)}</h1>;
}
```

`lyn::Page::notFound` answers 404 with your `NotFound` page.

## Around every page

```cpp
// ui/pages/Layout.lyncpp
lyn::Node Layout(const lyn::Node& children) {
    const std::string path = lyn::Page::path();
    lyn::Page::stylesheet("/style.css");
    lyn::Page::head("<link rel=\"icon\" href=\"/icon.svg\" />");
    return (
        <div>
            <nav>
                <a href="/" aria-current={path == "/" ? "page" : nullptr}>Home</a>
                <a href="/about" aria-current={path == "/about" ? "page" : nullptr}>About</a>
            </nav>
            {children}
        </div>
    );
}
```

`lyn::Page::head` writes its HTML as it is: never give it text from a visitor.

A page without the layout:

```cpp
// ui/pages/Receipt.lyncpp

// @NoLayout
lyn::Node Receipt() {
    return <main class="print"><h1>Receipt</h1></main>;
}
```

## Not found

```cpp
// ui/pages/NotFound.lyncpp
lyn::Node NotFound() {
    lyn::Page::title("Not found");
    return <p>Nothing here. <a href="/">Home</a></p>;
}
```

## Going somewhere else

```cpp
// ui/pages/Old.lyncpp

// @Route("/old-address")
lyn::Node OldAddress() {
    lyn::Page::redirect("/about");
    return nullptr;
}
```

Only addresses of this app work. An address of another site is ignored, so `?next=https://...` can't send visitors away.

In the browser: `<a href="/about">`, or `onClick={[&]{ lyn::navigate("/about"); }}`.

With `"navigation": "spa"` in `lyn.json`, a link inside the app changes the page without loading it anew.

## For some visitors only

```cpp
// ui/pages/Accounts.lyncpp

// @Auth("admin")
lyn::Node Accounts() {
    return <h1>Accounts</h1>;
}
```

Somebody who isn't signed in goes to `/login` when the app has that page, and gets 401 otherwise. A wrong role gets 403.
See [Signing in and permissions](auth.md).
