#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The window of Banyan on a real compositor: Debian's labwc, headless, on a session bus of its own.
# banyan with no argument maps a window within 30 s; Alt+F4 (labwc's own key for Close, typed with wtype)
# closes it, and the process, which keeps nothing once its last window is gone, exits 0 within 10 s.
# No GTK or GLib critical is printed on the way, and a build with the sanitizers reports nothing (its
# options come from meson test). The session has no accessibility bus: GTK_A11Y=none keeps GTK from
# warning about it. Run by meson test on the build tree and by
# tools/ci-build.sh on the installed program.
#
# Usage: tests/window.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "window.sh: usage: tests/window.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
for t in labwc wtype dbus-run-session timeout; do
	command -v "$t" >/dev/null && continue
	if [ -n "${CI:-}" ]; then echo "window.sh: $t is missing: the window was NOT tested" >&2; exit 2; fi
	echo "window.sh: SKIP: $t is missing (Debian: labwc, wtype, dbus-daemon)" >&2
	exit 77
done
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-window.XXXXXX") || { echo "window.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
mkdir -m 700 "$work/run" "$work/home"

# What runs inside the session: start banyan, wait for its window, type Alt+F4, wait for it to exit.
# Each outcome is a file in $work, read below once labwc is gone.
cat >"$work/session.sh" <<'SESSION'
set -u
w=$1 bin=$2
G_MESSAGES_DEBUG=banyan "$bin" >"$w/out" 2>&1 &
pid=$!
n=0
until grep -q 'window mapped' "$w/out"; do
	kill -0 "$pid" 2>/dev/null || break
	n=$((n + 1)); [ "$n" -le 300 ] || break
	sleep 0.1
done
if grep -q 'window mapped' "$w/out"; then
	: >"$w/mapped"
	sleep 0.5
	wtype -M alt -k F4 -m alt >"$w/wtype" 2>&1 || echo "wtype failed" >>"$w/wtype"
	n=0
	while kill -0 "$pid" 2>/dev/null && [ "$n" -le 100 ]; do n=$((n + 1)); sleep 0.1; done
fi
if kill -0 "$pid" 2>/dev/null; then
	echo alive >"$w/rc"
	kill "$pid"
	wait "$pid" || true
else
	wait "$pid" && rc=0 || rc=$?
	echo "$rc" >"$w/rc"
fi
labwc --exit
SESSION

HOME="$work/home" XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/home/.config" \
	WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 GSK_RENDERER=cairo GTK_A11Y=none LANG=C.UTF-8 \
	timeout 90 dbus-run-session -- labwc -s "sh $work/session.sh $work $bin" >"$work/labwc.log" 2>&1 && lrc=0 || lrc=$?

failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
show() { for f in "$@"; do [ -s "$work/$f" ] && { echo "--- $f"; tail -n 15 "$work/$f"; }; done; return 0; }
if [ ! -f "$work/rc" ]; then
	bad "the session did not finish (labwc exit $lrc)"
	show labwc.log out
fi
if [ -f "$work/mapped" ]; then ok "the window is mapped"
else bad "the window is mapped: no 'window mapped' within 30 s"; show out labwc.log; fi
rc=$(cat "$work/rc" 2>/dev/null || echo none)
if [ "$rc" = 0 ]; then ok "Alt+F4 closes the window and banyan exits 0"
else bad "Alt+F4 closes the window and banyan exits 0: $rc"; show wtype out; fi
grep -E -e '-CRITICAL' -e '-ERROR' -e 'ERROR:' "$work/out" >"$work/criticals" && grc=0 || grc=$?
case $grc in
0) bad "no critical from GTK or GLib"; show criticals ;;
1) ok "no critical from GTK or GLib" ;;
*) bad "no critical from GTK or GLib: banyan's output could not be read" ;;
esac
echo "== $failures failed"
[ "$failures" = 0 ]
