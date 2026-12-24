#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The window of Banyan on a real compositor (tests/session.sh).
# banyan with no argument maps a window within 30 s; Alt+F4 (labwc's own key for Close, typed with wtype)
# closes it, and the process, which keeps nothing once its last window is gone, exits 0 within 10 s.
# All of that with the standard theme of GTK, light and then dark, and no other installed.
# No GTK or GLib critical or warning is printed on the way, and a build with the sanitizers reports nothing (its
# options come from meson test). Run by meson test on the build tree and by tools/ci-build.sh on the
# installed program.
#
# Usage: tests/window.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "window.sh: usage: tests/window.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=window.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-window.XXXXXX") || { echo "window.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP

# What runs inside the session: start banyan, wait for its window, type Alt+F4, wait for it to exit.
# Each outcome is a file in $work, read below once labwc is gone.
cat >"$work/session.sh" <<'SESSION'
set -u
# The light theme first; below the dark one, step by step.
G_MESSAGES_DEBUG=banyan "$bin" >"$w/light" 2>&1 &
pid=$!
n=0
until grep -q 'window mapped' "$w/light" || [ "$n" -gt 300 ]; do n=$((n + 1)); sleep 0.1; done
sleep 0.5
wtype -M alt -k F4 -m alt
wait "$pid" && lrc=0 || lrc=$?
echo "$lrc" >"$w/light-rc"
GTK_THEME=Default:dark G_MESSAGES_DEBUG=banyan "$bin" >"$w/out" 2>&1 &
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

run_session 90 "$work/session.sh" && lrc=0 || lrc=$?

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
if [ "$(cat "$work/light-rc" 2>/dev/null)" = 0 ] && grep -q 'window mapped' "$work/light"; then ok "so it does with the light theme"
else bad "so it does with the light theme"; show light; fi
cat "$work/light" >>"$work/out"
if grep -e '-WARNING' "$work/out" >"$work/warnings"; then bad "no warning, of a colour or an icon that is missing or of anything else"; show warnings
else ok "no warning, of a colour or an icon that is missing or of anything else"; fi
report_criticals "$work/out"
echo "== $failures failed"
[ "$failures" = 0 ]
