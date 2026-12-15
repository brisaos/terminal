# Brisa Terminal (`bterm`)

[![CI](https://github.com/brisaos/terminal/actions/workflows/ci.yml/badge.svg)](https://github.com/brisaos/terminal/actions/workflows/ci.yml) [![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Native VT100/xterm Wayland terminal emulator for BrisaOS built with `libui.a` and static `musl-gcc`.

- **Binary:** `/bin/bterm`
- **App ID:** `org.brisa.bterm` (descriptor: [`share/apps/terminal.app`](share/apps/terminal.app))

## Features

- VT100/xterm parser: UTF-8, SGR attributes and 16/256/24-bit TrueColor, cursor addressing, `DECSTBM` scroll regions, DEC line drawing, alternate screen (`?1049h/l`), bracketed paste (`?2004h/l`), and OSC title updates.
- Real Linux PTY (`openpty`) with `TIOCSWINSZ` resize and `~0%` idle CPU `poll()` integration.
- Windows Terminal-inspired Fluent tab bar (`Ctrl+Shift+T`, `Ctrl+Shift+W`, `Ctrl+Tab`, `Alt+1..9`), copy/paste (`Ctrl+Shift+C` / `Ctrl+Shift+V`), mouse drag/double/triple-click selection, 2000-line scrollback with scrollbar, font zoom (`Ctrl+=` / `Ctrl+-` / `Ctrl+0`), and Light/Dark/High Contrast themes.

## Build & Test

Requires Linux x86_64 or WSL2 (Ubuntu 24.04 is the reference) and a checkout of [BrisaOS](https://github.com/brisaos/brisaos), which provides the UI toolkit (`libui.a`) and the graphics libraries. The `Makefile` expects it at `../../os`; set `BRISA_OS_DIR=...` to use another path.

```bash
sudo apt-get install -y build-essential musl-tools linux-libc-dev bison bzip2 meson ninja-build pkg-config python3-mako curl git

git clone https://github.com/brisaos/brisaos.git os
git clone https://github.com/brisaos/terminal.git brisa-apps/terminal
make -C os build-app APP=terminal   # builds libui.a, its dependencies and this app
cd brisa-apps/terminal
```

Then, inside this repository:

```bash
make check
make
make unit-test
```

From the BrisaOS repository:

```bash
make run-app APP=terminal            # run on host Wayland (WSLg/Linux), no QEMU
bash scripts/test-terminal.sh        # headless QEMU integration test
```

## Contributing

See [`CONTRIBUTING.md`](CONTRIBUTING.md). Report security issues privately, as described in [`SECURITY.md`](SECURITY.md).

## License

[MIT](LICENSE). The binary links statically against third-party libraries listed in the BrisaOS [third-party licenses](https://github.com/brisaos/brisaos/blob/main/THIRD_PARTY_LICENSES.md). BrisaOS is an independent project, not affiliated with Microsoft.
