# Banyan

Banyan is the file manager of [Dodotux](https://dodotux.org), a classic desktop built on Debian:
folders in Miller columns, previews of files without opening them, and a toolbar you arrange yourself.
It is written in C on plain GTK 4, light on memory, and keeps no process running once its last window
is closed.

**Status: an early release, 0.1.0.** You can look through folders in columns, as a list, as icons or in a gallery,
see thumbnails and previews, open files with their applications and keep favorites. It does not copy, move,
rename or delete files yet, so keep the file manager you have beside it; Banyan does not make itself the
default. [NEWS.md](NEWS.md) says what is there, [docs/interface.md](docs/interface.md) what it promises to the
rest of the system.

## Building

```sh
meson setup build
meson compile -C build
meson test -C build        # the window tests need labwc, wtype and dbus-daemon
sudo meson install -C build
```

It needs GTK 4.14 or newer, meson and a C compiler. With libglycin 2 and GStreamer it has the window that
Space opens, with libjpeg and libpng thumbnails of JPEG files of its own; meson leaves out what is missing unless
it is asked for (`-Dpreview=enabled -Djpeg-thumbnailer=enabled`). Thumbnails are made only where `bwrap`
(bubblewrap) is installed. `tools/ci-build.sh` builds and tests it as CI does,
in a clean Debian forky container.

## Licence

GPL-2.0-or-later. Copyright (C) 2026 The Dodotux authors ([AUTHORS](AUTHORS)).
