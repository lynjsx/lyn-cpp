# Ready-made components

```bash
lyncpp ui:list
lyncpp ui:add DataTable
```

`ui:add` copies the component to `ui/components`. From then on it is your file: change what you like.

| | |
|---|---|
| `Button` | a link that looks like a button |
| `Card` | a box with a heading |
| `DataTable` | rows with a search field |
| `Modal` | a button that opens a dialog |
| `Toast` | a message that any component can show |
| `Badge`, `StatCard` | a status, a figure |
| `FormField` | a field with its label and error |
| `Tabs` | tabs that switch in the browser |

## Use them

They are in the namespace `app::components`:

```bash
lyncpp ui:add Card && lyncpp ui:add DataTable && lyncpp ui:add Toast
```

```cpp kit
using namespace app::components;

lyn::Node SaveButton() {
    auto toast = lyn::context("toast", "");
    return <button onClick={[&]{ toast = "Saved"; }}>Save</button>;
}

lyn::Node Stock() {
    const auto rows = lyn::Db::query("SELECT name, stock FROM teas ORDER BY name");
    const auto columns = lyn::Json::array({
        lyn::Json::object({{"key", "name"}, {"label", "Tea"}}),
        lyn::Json::object({{"key", "stock"}, {"label", "Packs"}}),
    });
    return (
        <main>
            <Card title="Stock"><DataTable rows={rows} columns={columns} /></Card>
            <SaveButton />
            <Toast />
        </main>
    );
}
```

They bring class names (`card`, `btn`, `badge`, `data-table`, `modal`, `toast`, `tab`) and no styles: write those in your
stylesheet.
