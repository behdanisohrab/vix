# vix (Vi eXtended)

`vix` is a modernized vi-style terminal editor.

## Architecture (modular)

- `src/main.c`: program orchestration
- `src/editor.c`: vi workflow state, motions, modes, commands
- `src/ui.c`: terminal raw mode, input decoding, rendering
- `src/syntax.c`: syntax highlighting renderer
- `src/lisp_runtime.c`: Lisp config/plugin runtime and events
- `src/buffer.c`, `src/command.c`, `src/keymap.c`: core subsystems

## Build

```sh
make
```

Choose compiler/libc toolchain (writes `config.mk`):

```sh
./configure gnu
./configure musl
./configure diet
make
```

Enable beta async compile flag:

```sh
./configure gnu --beta-async=1
make
```

For low-end/minimal distros:

```sh
./configure musl --profile=minimal
make
```

## Run

```sh
./vix [file]
```

## Lisp runtime

Init files are loaded in order:
1. `./lisp/init.lisp`
2. `$HOME/.config/vix/init.lisp`
3. `$VIX_INIT`

Builtins:
- `(editor-message text)`
- `(editor-command name args)`
- `(editor-set-git-status text)`
- `(events-subscribe event fn)`
- `(events-emit event arg)`
- `(plugin-register name value)`
- `(plugin-get name)`
- `(plugin-count)`
- `(plugin-load path)`
- `(plugin-register-hook hook-name fn)` where hook names are `on_open`, `on_write_pre`, `on_write_post`, `on_key`
- `(plugin-autoload dir)` loads `*.lisp`
- `(str ...)` concatenate values as a string
- `(str-contains haystack needle)`
- `(shell command)` capture command stdout
- `(editor-buffer-path)`
- `(git-status path?)` returns `git:<branch> [clean|dirty]` or empty string
- `(vix-version)`

Notes:
- Status bar git info is plugin-driven (see `lisp/plugins/git.lisp`).
- Language detection handles common filenames (`Makefile`, `Dockerfile`, `CMakeLists.txt`, dotfiles) in addition to extensions.

Special forms:
- `(def name expr)`
- `(fn (args...) body...)`
- `(do expr...)`
- `(if cond then else)`

Optional key hook:
- define `(def vix-on-key (fn (key) ...))` and return truthy to consume input.
