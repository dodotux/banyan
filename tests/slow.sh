#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# A disk that takes its time, against docs/interface.md ("The window", "Keys"): in a session of its own
# (tests/session.sh), with tests/slow-disk.c in place of two calls of libc, and what banyan did read from its
# debug lines. The window can be used before its first folder has answered; what is asked for while a folder
# is being read is not lost when that is there at last; what the user did not wait for does not come later;
# a path that is changed while the disk is asked about it is not gone to; a link that takes its time moves no
# list the user has not touched, and opens as a step of the user; one to a disk that never answers holds neither the folder it is in nor the way that goes through it; the main thread asks no disk; and what the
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
mkdir -p "$home/ends.slowdir"
: >"$home/ends.slowdir/a"; : >"$home/ends.slowdir/b"; : >"$home/ends.slowdir/c"
mkdir -p "$home/.config/gtk-3.0"
echo "file:///usr" >"$home/marks.slowopen"
ln -s ../../marks.slowopen "$home/.config/gtk-3.0/bookmarks"
mkdir -p "$home/links/dir" "$home/links/end/of/it"
for l in a-link z-link; do ln -s end "$home/links/$l"; done
mkdir -p "$home/dead.hunglink/of/it"
ln -s ../dead.hunglink "$home/links/m.hunglink"
# A list longer than the window, with a link that is known to be a folder only after a while.
mkdir -p "$home/long" "$home/way" "$home/broken"
ln -s later "$home/broken/lnk.slowstat"
ln -s ../links/end "$home/long/f30x.slowstat"; ln -s ../links/end "$home/way/lnk.slowstat"
for i in $(seq 10 60); do : >"$home/long/f$i"; done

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

# Columns and another view, each with its keys.
for v in 3 2; do
	go "~/ends.slowdir"; ctrl $v
	expect "a folder whose reading takes long ($v)" "path 'Home/ends.slowdir'"
	from_here; key End; refuse "End, before it is read ($v)" "folder 'ends.slowdir' ready"
	expect "leads to its last file ($v)" "selected 'c'"
	go "~/quick"; expect "another folder ($v)" "path 'Home/quick'"
	go "~/ends.slowdir"; expect "once more ($v)" "path 'Home/ends.slowdir'"
	from_here; key End; key Home; refuse "Home after End ($v)" "folder 'ends.slowdir' ready"
	expect "leads to the first ($v)" "selected 'a'"
	go "~/quick"; expect "and away ($v)" "path 'Home/quick'"
done
ctrl 3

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
go "~/long"
expect "a folder that is listed before its link is known" "folder 'long' ready: 52 files"
# A second for the link itself and one for what it leads to.
sleep 2.6; go "~/quick"
expect "stays at its top when that comes above" "path 'Home/quick'" "left, scrolled to 0"
refuse "and nowhere else" "left, scrolled to 2"
go "~/long"
expect "the same folder" "folder 'long' ready: 52 files"
# The focus alone goes to the end, and the list with it: nothing is selected, nor is a wheel turned.
sleep 0.4; wtype -s 50 -M ctrl -k End -m ctrl -s 30; sleep 2.6; go "~/quick"
expect "moved by the user" "path 'Home/quick'" "left, scrolled to"
refuse "it is not taken back to its top" "left, scrolled to 0"
go "~/long/f55"
expect "a file far down, asked for by its name" "selected 'f55'"
sleep 2.6; from_here; go "~/quick"
expect "is still seen when the link is known" "path 'Home/quick'" "left, scrolled to"
refuse "the list is not at its top" "left, scrolled to 0"
go "~/way"
expect "a folder with such a link" "folder 'way' ready: 1 files"
from_here; type "lnk"
expect "which is selected" "selected 'lnk.slowstat'"
expect "opens once it is known" "path 'Home/way/lnk.slowstat'"
from_here; wtype -s 50 -M alt -k Left -m alt -s 30
expect "and is a step of the user" "path 'Home/way'"
refuse "that leads back" "path 'Home/quick'"
sleep 0.3; refuse "and stays there" "path 'Home/way/lnk.slowstat'"
ctrl 1; sleep 0.3; from_here; type "lnk"
expect "among icons it is selected" "selected 'lnk.slowstat'"
from_here; ctrl 2; sleep 0.25; key Return
expect "and opened right after a change of the view" "path 'Home/way/lnk.slowstat'"
sleep 0.3; from_here; wtype -s 50 -M alt -k Left -m alt -s 30
expect "is a step of the user too" "path 'Home/way'"
ctrl 3; sleep 0.3
go "~/broken"; expect "a link that leads nowhere" "folder 'broken' ready"
go "~/quick"; expect "a step after it" "path 'Home/quick'"
sleep 0.3; from_here; wtype -s 50 -M alt -k Left -m alt -s 30
expect "and back" "steps: back, forward" "folder 'broken' ready"
# Broken is what cannot be looked at in three ways, a second each.
sleep 0.3; type "lnk"; expect "the link" "selected 'lnk.slowstat'"
sleep 4; from_here; mkdir "$h/broken/later"
expect "what it leads to is made by another program" "columns 'Home/broken/lnk.slowstat'"
refuse "that is no step of the user" "no forward"
go "~/quick"
expect "a folder to keep" "path 'Home/quick'"
ctrl d; sleep 0.5
gsettings set org.dodotux.banyan view gallery
timeout 10 "$bin" "$h/late.slowstat" >/dev/null 2>&1; sleep 0.3
expect "a gallery before its folder is known" "window mapped"; sleep 1.5
if grep "without a current allocation" "$w/out" >&2; then fail "it draws nothing that has no place yet"; fi
echo "PASS it draws nothing that has no place yet" >>"$w/results"
finish 2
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
