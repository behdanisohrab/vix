# vix

`vix` (Vi eXtended) is a lightweight, vi-inspired terminal text editor written in C11 and configured with an embedded Lisp runtime.

It keeps the modal editing model of `vi`—Normal, Insert, Visual, and Command-line modes, counts, operators (`dd`, `dw`, `d$`, `cc`, `cw`, `c$`, `yy`), `.` repeat, undo/redo, auto-indent, and auto-brackets—while staying small, dependency-free, and fast to build.

## Building

```sh
make
./vix [file]
```

You can also target a specific toolchain or minimal build profile using `./configure`:

```sh
./configure gnu          # or: musl, diet
./configure musl --profile=minimal
make
```

## Configuration

`vix` loads Lisp configuration files on startup in the following order:

1. `./lisp/init.lisp`
2. `$HOME/.config/vix/init.lisp`
3. `$VIX_INIT`

Example `init.lisp`:

```lisp
(editor-set-option "number" true)
(editor-set-option "relativenumber" true)

(plugin-autoload "lisp/plugins")
(def git (plugin-get "git"))
(if git (git))
```

Available editor builtins include `editor-message`, `editor-command`, `editor-set-option`, `editor-get-option`, `editor-buffer-path`, `editor-set-git-status`, `events-subscribe`, `events-emit`, `plugin-register`, `plugin-get`, `plugin-load`, `plugin-autoload`, `plugin-register-hook`, `git-status`, and `shell`.

## License

BSD-3-Clause
