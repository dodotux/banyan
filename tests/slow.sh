#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# A disk that takes its time, against docs/interface.md ("The window", "Keys"): in a session of its own
# (tests/session.sh), with tests/slow-disk.c in place of two calls of libc, and what banyan did read from its
# debug lines. The window can be used before its first folder has answered; what is asked for while a folder
# is being read is not lost when that is there at last; what the user did not wait for does not come later;
# a path that is changed while the disk is asked about it is not gone to; a link to a disk that never answers
# holds neither the folder it is in nor the way that goes through it; the main thread asks no disk; and what the
# user asked for last is written before the program ends.
#
# Usage: tests/slow.sh BANYAN SLOW_DISK   BANYAN: the program to test; SLOW_DISK: the library built from
#        tests/slow-disk.c
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 2 ] && [ -x "$1" ] && [ -f "$2" ] || { echo "slow.sh: usage: tests/slow.sh BANYAN SLOW_DISK" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
slow=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
export slow
me=slow.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-slow.XXXXXX") || { echo "slow.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/first.slowstat" "$home/quick/a" "$home/quick/b" "$home/net.slowstat/x.slowdir" "$home/late.slowstat"
: >"$home/net.slowstat/x.slowdir/file"
mkdir -p "$home/.config/gtk-3.0"
echo "file:///usr" >"$home/marks.slowopen"
ln -s ../../marks.slowopen "$home/.config/gtk-3.0/bookmarks"
mkdir -p "$home/links/dir" "$home/links/end/of/it"
for l in a-link m.hunglink z-link; do ln -s end "$home/links/$l"; done

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
go() { from_here; ctrl l; type "$1"; key Return; }

# A sanitizer wants to be the first library; here it need not be.
start env LD_PRELOAD="$slow" ASAN_OPTIONS=verify_asan_link_order=0 "$bin" "$h/first.slowstat"
expect "the window is there before its folder" "window mapped"
go "quick"
expect "a path can be typed by then, from the home folder" "path 'Home/quick'"
sleep 1.3
refuse "and the first folder does not come after it" "path 'Home/first.slowstat'"

# The disk is asked twice, for the text of the path and then for what to open.
go "~/late.slowstat"
expect "a folder is asked for" "path as crumbs"
key Down
expect "the user goes on while a folder is asked for" "selected 'a'"
sleep 1.3
refuse "which does not come then" "path 'Home/late.slowstat'"

go "~/late.slowstat"; sleep 0.2; type "x"; sleep 1.3
refuse "a path that is changed meanwhile is not gone to" "path as crumbs"
key Escape

go "~/net.slowstat/x.slowdir/file"
expect "a file in a folder that is still being read" "path 'Home/net.slowstat/x.slowdir'"
go "~/late.slowstat"
expect "it is there at last, while another folder is asked for" "selected 'file'"
expect "that is not forgotten for it" "path 'Home/late.slowstat'"

go "~/links"
expect "a folder with a link that never answers is there" "folder 'links' ready: 5 files"
from_here; type "a-l"
expect "a link that answers is a folder" "columns 'Home/links/a-link'"
: >"$h/links/new"; sleep 1.2; from_here; type "new"
expect "the folder still follows the disk" "selected 'new'"
sleep 3.5; from_here; type "z-l"
expect "and the links after the one that hangs" "columns 'Home/links/z-link'"
go "~/links/m.hunglink/of"
expect "the way through a link that never answers" "path 'Home/links/m.hunglink/of'"
sleep 0.8
refuse "stays open" "columns 'Home/links'"
go "~/quick"
expect "a folder to keep" "path 'Home/quick'"
ctrl d
finish 1
if grep -qx "file://$h/quick" "$h/marks.slowopen"; then echo "PASS a favorite made last is written before the program ends" >>"$w/results"
else echo "FAIL a favorite made last is written before the program ends" >>"$w/results"; fi
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
# But for the settings, whose file GLib watches in a session without dconf.
if grep "the main thread asks the disk" "$work/out" | grep -v '/\.config/glib-2\.0/'; then bad "the main thread asks no disk"
else ok "the main thread asks no disk"; fi
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
