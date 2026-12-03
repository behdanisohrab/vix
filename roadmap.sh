# vix Roadmap

## v0.1.0 (Current)
- [x] Core vi modes (Normal, Insert, Visual char/line, Command-line)
- [x] Operators and motions (`dd`, `dw`, `d$`, `cc`, `cw`, `c$`, `yy`, `A`, `I`, `.` repeat, count prefixes)
- [x] Auto-indent (4-space) and auto-bracket pairing
- [x] Relative line numbers (`:set relativenumber` / Lisp option)
- [x] Command-line history (`Up` / `Down`)
- [x] Modular file browser (`:browse`)
- [x] Embedded Lisp runtime (`init.lisp`, plugins, hooks, options)
- [x] Robust filetype detection beyond extension mapping

## v0.2.0
- [x] Visual block mode (`Ctrl-v`)
- [x] Command-line completion (`Tab`)
- [x] Search highlight and match count in statusline
- [x] Interactive `:browse` file operations (create, rename, delete)
- [x] Lisp keymap binding API (`keymap-set`)

## v0.3.0
- [ ] Embedded PTY pane for `:term`
- [ ] Streaming output panel for `:!`
- [ ] Git gutter hunk indicators and `:Gstatus` panel
- [ ] Syntax engine: `contains`, `nextgroup`, `skip`, and per-filetype caching
- [ ] Non-interactive core & integration test suite
