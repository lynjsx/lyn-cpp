# Editors

`lyncpp lsp` reports the mistakes of `lyncpp check` while you type, completes names and explains them, in every editor that speaks
the Language Server Protocol.

## VS Code

The Lyn extension colours `.lyncpp`, suggests names, jumps to definitions and shows this language server's errors. It covers
every Lyn language and works in VS Code, Cursor, Windsurf and VSCodium. Download the `.vsix` of its latest `vscode-v…` release
from [lynjsx/lyn-editors](https://github.com/lynjsx/lyn-editors/releases?q=vscode-v&expanded=true) and run "Extensions:
Install from VSIX". Plugins for the other editors are in the same repository.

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

## Debug in VS Code

`lyncpp new` writes a `.vscode` folder with three options for *Run and Debug*. Set a breakpoint in a `.lyncpp` file and press F5.

| | |
|---|---|
| Lyn: browser only | starts `lyncpp serve` if it doesn't run yet, opens Chrome and stops in handlers and in what the browser works out again. Port 8080 |
| Lyn: server only | runs the app in the debugger and stops in C++: components, server functions, jobs. Open the address yourself. Port 8090 |
| Lyn: full stack (server + browser) | both. Port 8090 |

- The two with a server need the extension *C/C++* from Microsoft, and gdb on Linux. `lyncpp` must be in your `PATH`.
- They run `lyncpp serve --debug`: the app is compiled without optimization and runs in one process. It doesn't compile again when
  a file changes: start the debugger again.
- A browser breakpoint works only with a development server. With `LYN_ENV=production` the pages have no source map.
- When `lyn.json` names another port, change `url` in `launch.json` as well.
- When the DevTools of that Chrome window are open, both stop at a breakpoint. Close DevTools, or continue in both.

For an app without the folder, make a new one beside it and copy the files:

```bash
lyncpp new /tmp/new-app
cp -R /tmp/new-app/.vscode my-app/
```
