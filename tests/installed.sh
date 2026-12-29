#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# What a desktop finds of Banyan once it is installed (docs/interface.md, "Package and command"): the desktop
# entries are valid, what they start is there, their icon is in the icon theme every other falls back to, the
# preview window is in no menu, and folders still open in the file manager that was there before. No display.
# Run by tools/ci-build.sh on the installed program.
#
# Usage: tests/installed.sh BANYAN   BANYAN: the program as installed, <prefix>/bin/banyan
# Exit: 0 every check passed, 1 a check failed, 2 could not test.
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "installed.sh: usage: tests/installed.sh BANYAN (an executable)" >&2; exit 2; }
prefix=$(cd "$(dirname "$1")/.." && pwd)
for t in desktop-file-validate update-desktop-database gio; do
	command -v "$t" >/dev/null || { echo "installed.sh: $t is missing: NOT tested" >&2; exit 2; }
done
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-installed.XXXXXX") || { echo "installed.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
entries=$prefix/share/applications
icons=$prefix/share/icons/hicolor
# <entry> <key>: its value.
value() { sed -n "s/^$2=//p" "$entries/$1" 2>/dev/null; }

for e in org.dodotux.Banyan.desktop org.dodotux.Preview.desktop; do
	out=$(desktop-file-validate "$entries/$e" 2>&1) && rc=0 || rc=$?
	if [ "$rc" = 0 ] && [ -z "$out" ]; then ok "$e is valid, without a warning"
	else bad "$e is valid, without a warning: $out"; fi
	program=$(value "$e" Exec)
	program=${program%% *}
	if [ -n "$program" ] && [ -x "$prefix/bin/$program" ]; then ok "$e starts a program that is installed"
	else bad "$e starts a program that is installed: '$program'"; fi
	icon=$(value "$e" Icon)
	if [ -n "$icon" ] && [ -s "$icons/scalable/apps/$icon.svg" ]; then ok "$e has its icon"
	else bad "$e has its icon: '$icon'"; fi
done
if [ -s "$icons/symbolic/apps/org.dodotux.Banyan-symbolic.svg" ]; then ok "the icon is there in one colour too"
else bad "the icon is there in one colour too"; fi
if [ "$(value org.dodotux.Preview.desktop NoDisplay)" = true ] && [ -z "$(value org.dodotux.Banyan.desktop NoDisplay)" ]; then
	ok "Banyan is in the menu, its preview window is not"
else bad "Banyan is in the menu, its preview window is not"; fi
# Not that of folders alone: any type named here may change what a file opens in.
if grep -q '^MimeType' "$entries/org.dodotux.Banyan.desktop" "$entries/org.dodotux.Preview.desktop"; then
	bad "the entries name no type of file: $(grep -h '^MimeType' "$entries/org.dodotux.Banyan.desktop" "$entries/org.dodotux.Preview.desktop" | tr '\n' ' ')"
else ok "the entries name no type of file"; fi

# Another file manager that names folders, and no default set anywhere, as on a desktop that was never asked.
mkdir -p "$work/share/applications" "$work/home"
printf '[Desktop Entry]\nType=Application\nName=Another\nExec=true %%U\nMimeType=inode/directory;\n' >"$work/share/applications/thunar.desktop"
cp "$entries/org.dodotux.Banyan.desktop" "$entries/org.dodotux.Preview.desktop" "$work/share/applications/"
update-desktop-database "$work/share/applications"
# GIO passes over an entry whose program it does not find.
said=$(env -i PATH="$prefix/bin:$PATH" HOME="$work/home" XDG_DATA_DIRS="$work/share" XDG_CONFIG_DIRS="$work/none" gio mime inode/directory 2>&1) || true
if printf '%s\n' "$said" | sed 1q | grep -q 'thunar\.desktop$'; then ok "folders open in the file manager that was there"
else bad "folders open in the file manager that was there: $(printf '%s' "$said" | tr '\n' ' ')"; fi
if printf '%s\n' "$said" | grep -q 'org\.dodotux'; then bad "Banyan does not offer itself for folders: $(printf '%s' "$said" | tr '\n' ' ')"
else ok "Banyan does not offer itself for folders"; fi

echo "== $failures failed"
[ "$failures" = 0 ]
