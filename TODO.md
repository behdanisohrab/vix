# TODO

## High Priority
- Implement `cc`, `cw`, `d$`, `A`, `I`, and `.` repeat.
- Add visual modes (character/line/block) with operator integration.
- Improve command parser to support count prefixes more consistently.
- Add robust filetype detection beyond extension mapping.

## Syntax Engine
- Extend Vim syntax subset support (`contains`, `nextgroup`, `skip`, basic links).
- Improve region handling for nested and escaped delimiters.
- Cache parsed syntax definitions per filetype for faster switching.
- Add syntax test fixtures for C, Lua, Python, Rust, Markdown.

## Workflow and UX
- Add command history and command-line completion.
- Add search highlight and match count in statusline.
- Add optional relative line numbers.
- Improve `:browse` into a full interactive tree view with create/rename/delete.
- Improve `:term` to run as an embedded PTY pane instead of shell escape.
- Improve `:!` to stream command output into a split/output panel.
- Improve Markdown renderer coverage (tables, links, fenced code colors).
- Add richer `:about` diagnostics (runtime OS, locale, terminal capabilities).

## Plugin and Lua
- Add plugin discovery/auto-load from `~/.config/vix/plugins`.
- Add isolated plugin error reporting and disable-on-failure option.
- Add documented stable Lua API versioning.

## Git Features
- Add hunk/line change indicators in gutter.
- Add simple `:Gstatus` command output panel.
- Add branch refresh on buffer switch and periodic background refresh.

## Quality
- Add non-interactive core tests for buffer, motions, operators, undo/redo.
- Add integration tests for command parsing and Lua hooks.
- Add benchmark for large files and optimize redraw path.
