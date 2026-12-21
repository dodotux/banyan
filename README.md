# Banyan

Banyan is the file manager of [Dodotux](https://dodotux.org), a classic desktop built on Debian:
folders in Miller columns, previews of files without opening them, and a toolbar you arrange yourself.
It is written in C on plain GTK 4, light on memory, and keeps no process running once its last window
is closed.

**Status: just started.** The repository holds an empty window, the checks and CI; nothing to use yet.
What the first version will do, and what it promises to the rest of the system, is in
[docs/interface.md](docs/interface.md).

## Building

```sh
meson setup build
meson compile -C build
meson test -C build        # the window test needs labwc, wtype and dbus-daemon
```

It needs GTK 4.14 or newer, meson and a C compiler. `tools/ci-build.sh` builds and tests it as CI does,
in a clean Debian forky container.

## Licence

GPL-2.0-or-later. Copyright (C) 2026 The Dodotux authors ([AUTHORS](AUTHORS)).
