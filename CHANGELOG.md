# Changelog

## 0.2.0 - 2026-05-24

### Added
- Renamed editor to **vix** (Vi eXtended).
- Modular architecture (`main`, `editor`, `ui`, `syntax`, `lua_runtime`, `buffer`, `command`, `keymap`).
- Fullscreen terminal UI with raw input, statusline, command line, and line numbers.
- Vi-style navigation and editing workflow:
  - motions: `h j k l`, `w`, `b`, `0`, `$`, `gg`, `G`, `PgUp`, `PgDn`
  - edit actions: `i`, `o`, `O`, `x`, `dd`, `dw`, `yy`, `p`
  - history: undo/redo (`u`, `Ctrl-r`)
- Search workflow: `/pattern`, `?pattern`, `n`, `N`.
- Multi-buffer support:
  - `:e <file>`, `:bnext`, `:bprev`
- Lua plugin runtime with hook API:
  - `plugin.register_hook("on_open"|"on_write_pre"|"on_write_post"|"on_key", fn)`
- Git Lua plugin (`lua/plugins/git.lua`) with branch + dirty/clean status.
- Persistent Git info in statusline via `editor.set_git_status(...)`.
- Syntax highlighting sourced from Vim syntax files (`src/syntax/*.vim`) with fallback lookup in `/usr/share/vim/vim92/syntax`.

### Changed
- Replaced earlier ad-hoc highlighting logic with a simpler Vim-syntax-driven loader/interpreter subset.
- Improved C-family comment rendering stability including viewport state priming for multiline regions.
- Removed vendored legacy `bcopy` usage; buffer copy path now uses libc `memmove`/`memcpy`.
- Lua runtime now has broader compatibility shims and a more pluggable plugin API (`register/get/list/load/autoload`).
- Added optional beta async runtime (`BETA_ASYNC=1`) with deferred/interval Lua callbacks.

### Fixed
- Insert key support (`Insert`) now enters insert mode.
- Statusline truncation and syntax parsing stability issues.

## 0.1.0 - 2026-05-24

### Added
- Initial vi-tree-based `vix` bootstrap under `vi/`.
- Legacy code reuse by linking vendored `vendor/vi/bcopy.c`.
- Basic buffer editing, commands (`:q`, `:w`, `:wq`), and Lua init loading.
