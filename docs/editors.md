# Editors

`lyncpp lsp` reports the mistakes of `lyncpp check` while you type, completes names and explains them, in every editor that speaks
the Language Server Protocol.

## VS Code

The folder `editors/vscode` has the colours, icons and snippets for `.lyncpp`. Copy it into your extensions, then restart VS Code:

```bash
cp -R editors/vscode ~/.vscode/extensions/lyn-cpp
```

## Neovim

```lua
vim.filetype.add({ extension = { lyncpp = "lyncpp" } })
vim.lsp.config("lyncpp", { cmd = { "lyncpp", "lsp" }, filetypes = { "lyncpp" }, root_markers = { "lyn.json" } })
vim.lsp.enable("lyncpp")
```

## Helix

```toml
# languages.toml
[language-server.lyncpp]
command = "lyncpp"
args = ["lsp"]

[[language]]
name = "lyncpp"
scope = "source.lyncpp"
file-types = ["lyncpp"]
roots = ["lyn.json"]
comment-token = "//"
language-servers = ["lyncpp"]
```

## While you work

`lyncpp serve` compiles again when a file of the app, `lyn.json` or `.env` changes, and the browser loads the new page. A change
in a stylesheet shows without loading the page. A mistake is shown in the browser until it is fixed.
