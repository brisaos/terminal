# BrisaOS Terminal

Native VT100/xterm Wayland terminal emulator for BrisaOS built with `libui.a` and `musl-gcc`.

## Features

- VT100/xterm parser: UTF-8, SGR attributes and 16/256/24-bit TrueColor, cursor addressing, `DECSTBM` scroll regions, DEC line drawing, alternate screen (`?1049h/l`), bracketed paste (`?2004h/l`), and OSC title updates.
- Real Linux PTY (`openpty`) with `TIOCSWINSZ` resize and `~0%` idle CPU `poll()` integration.
- Windows Terminal-inspired Fluent tab bar (`Ctrl+Shift+T`, `Ctrl+Shift+W`, `Ctrl+Tab`, `Alt+1..9`), copy/paste (`Ctrl+Shift+C` / `Ctrl+Shift+V`), mouse drag/double/triple-click selection, 2000-line scrollback with scrollbar, font zoom (`Ctrl+=` / `Ctrl+-` / `Ctrl+0`), and Light/Dark/High Contrast themes.

## Build & Test

Requires an already-built `BrisaOS` repository (`make` in `../os` or `BRISA_OS_DIR=...`):

```bash
make check
make
make unit-test
```
