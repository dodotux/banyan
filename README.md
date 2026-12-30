# Banyan

Banyan is the file manager of [Dodotux](https://dodotux.org), a classic desktop built on Debian:
folders in Miller columns, previews of files without opening them, and a toolbar you arrange yourself.
It is written in C on plain GTK 4, light on memory, and keeps no process running once its last window
is closed.

**Status: an early release, 0.2.0.** You can look through folders in columns, as a list, as icons or in a gallery,
see thumbnails and previews, read PDF files, open files with their applications and keep favorites. It does not
copy, move, rename or delete files yet, so keep the file manager you have beside it; Banyan does not make itself the
default. [NEWS.md](NEWS.md) says what is there, [docs/interface.md](docs/interface.md) what it promises to the
rest of the system.

## Install it

On Debian forky, amd64 or arm64, you can install Banyan as the package `dodo-banyan` from the Dodotux
archive. It gets new versions with `apt upgrade` and installs beside the file manager you have.
[Here is how](https://github.com/dodotux/dodotux/blob/main/docs/install.md#banyan-beside-your-file-manager).

Anywhere else, build it from source.

## Building

```sh
meson setup build
meson compile -C build
meson test -C build        # needs more programs, see below
sudo meson install -C build
```

It needs GTK 4.16 or newer, meson 1.1 or newer and a C compiler. With libglycin 2 and GStreamer it has the window that
Space opens, with libjpeg and libpng thumbnails of JPEG files of its own, with poppler (`poppler-glib`) the pages of PDF
files; meson leaves out what is missing unless it is asked for
(`-Dpreview=enabled -Djpeg-thumbnailer=enabled -Dpdf=enabled`). Thumbnails are made only where `bwrap`
(bubblewrap) is installed, and without it that window shows icons in place of pictures. Sound and films need the
base and good plugins of GStreamer.

The tests open windows in a compositor of their own, out of sight. They need labwc, wtype, wlrctl, wlr-randr and
dbus-daemon, and what the window that Space opens needs. In a clone of the repository `tools/ci-build.sh` builds and
tests it as CI does, in a clean Debian forky container; that script names every package.

## Licence

GPL-2.0-or-later. Copyright (C) 2026 The Dodotux authors ([AUTHORS](AUTHORS)).
