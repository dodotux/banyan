#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The rows of the sidebar as the user has them under the hand, against docs/interface.md ("The sidebar"): in a
# session of its own (tests/session.sh), with a mouse that can hold its button (tests/pointer.c). Of a folder
# that is in two sections the clicked row is marked; a click counts once, and not at all when it is let go
# beside the row; what a folder is asked to be twice it is where it was, and where it is dragged it goes; the
# focus and the place in the list stay when something in it changes; what fails is said in one window; and a disk
# that is asked for is waited for though a link that was selected before that opens meanwhile.
#
# Usage: tests/rows.sh BANYAN FAKE_DISKS POINTER SLOW_DISK   BANYAN: the program to test; the others: built from
#        tests/fake-disks.c, tests/pointer.c and tests/slow-disk.c
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 4 ] && [ -x "$1" ] && [ -f "$2" ] && [ -x "$3" ] && [ -f "$4" ] || { echo "rows.sh: usage: tests/rows.sh BANYAN FAKE_DISKS POINTER SLOW_DISK" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
fake=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
hand=$(cd "$(dirname "$3")" && pwd)/$(basename "$3")
slow=$(cd "$(dirname "$4")" && pwd)/$(basename "$4")
export fake hand slow
me=rows.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-rows.XXXXXX") || { echo "rows.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
export FAKE_DISKS="$work/disks"
mkdir -p "$home/one" "$home/two" "$home/.config/labwc" "$home/.config/gtk-3.0"
for i in $(seq 1 40); do mkdir -p "$home/many/f$i"; done
printf 'file://%s/one\nfile://%s/two\n' "$home" "$home" >"$home/.config/gtk-3.0/bookmarks"
printf 'b No u3 refused /x\n' >"$FAKE_DISKS"
# Super+1: the window in the corner of the screen, where the pointer finds its rows.
cat >"$home/.config/labwc/rc.xml" <<'XML'
<labwc_config>
  <keyboard>
    <default/>
    <keybind key="W-1"><action name="ResizeTo" width="960" height="600"/><action name="MoveTo" x="0" y="0"/></keybind>
  </keyboard>
</labwc_config>
XML


cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
# shellcheck source=tests/side-steps.sh
. "$here/side-steps.sh"
h=$w/home
marks=$h/.config/gtk-3.0/bookmarks
# As other programs write them: a file that is written over is empty for a moment, and may be read just then.
new_marks() { cat >"$marks.new" && mv "$marks.new" "$marks"; }
hand() { "$hand" 1280 720 "$@" || fail "the pointer"; }
back_tab() { wtype -s 50 -M shift -k ISO_Left_Tab -m shift -s 30; sleep 0.1; }
said_times() { tail -n "+$((mark + 1))" "$w/out" | grep -cF -- "$1"; }
once() { sleep 0.5; [ "$(said_times "$2")" = 1 ] || fail "$1: $(said_times "$2") times"; echo "PASS $1" >>"$w/results"; }

start env LD_PRELOAD="$slow:$fake" ASAN_OPTIONS=verify_asan_link_order=0 "$bin"
expect "the sidebar" "sidebar [places] Home [favorites] one two [devices] System% No!" "folder 'home' ready: 3 files"
super 1; sleep 0.4
# The rows of the first column: 33 + 28 + 4, each 24 high.
one=101 two=125

from_here; hand to 260 $two wait 60 down wait 60 to 60 $(($(row Home) + 9)) wait 150 up wait 100
expect "a folder is in two sections" "[places] Home two [favorites] one two"
visit two
expect "a click marks the row of the one" "columns 'two'" "here is 'two' [places]"
point 60 $(($(row one) + 26)); from_here; click
expect "or that of the other" "here is 'two' [favorites]"

point 60 "$(row No)"; from_here; click; click
expect "a disk that is refused" "message 'Cannot connect"
once "is asked once by two clicks" "message 'Connecting"
mkdir "$h/way"; ln -s ../one "$h/way/lnk.slowstat"; printf 'b No u3 refused /x\nd Mute u4 silent /y\n' >"$FAKE_DISKS"
expect "a disk that never answers" "[devices] System% No! Mute!"
go "~/way"; expect "a link that takes its time" "folder 'way' ready"
sleep 0.3; from_here; type "lnk"; expect "is selected" "selected 'lnk.slowstat'"
# It may open while the message is still looked for: what was said since the click counts.
visit Mute; expect "and then a disk is asked for" "message 'Connecting"
expect "the link opens" "path 'Home/way/lnk.slowstat'"
sleep 0.3; refuse "and the disk is still waited for" "message gone"
visit one; expect "until something else is" "message gone"
rm -r "$h/way"; printf 'b No u3 refused /x\n' >"$FAKE_DISKS"
expect "as before" "[devices] System% No!"; sleep 0.3
point 60 "$(row one)"; from_here
hand to 60 $(($(row one) + 11)) wait 60 down wait 60 to 60 $(($(row one) + 16)) wait 60 up wait 100; sleep 0.4
refuse "a click that is let go beside its row is none" "columns '"

go "~"
expect "the home folder" "path 'Home'"
from_here; hand to 260 $one wait 60 down wait 60 to 60 $(($(row one) + 35)) wait 150 up wait 100
expect "a favorite that is dragged from its folder goes where it is let go" "[favorites] two one [devices]"
key Home Down Down; sleep 0.3; from_here; ctrl d; sleep 0.5
refuse "and by the key it stays where it is" "sidebar ["

key Home; sleep 0.3; from_here; wtype -s 50 -M shift -k F10 -m shift -s 30
expect "a menu" "menu of 'many'"
sleep 0.3; key Escape; sleep 0.3; from_here; key Down
expect "gives the keys back to the files" "selected 'one'"

go "~"; expect "one column" "path 'Home'"; sleep 0.3; back_tab
point 260 $two; from_here; wlrctl pointer click right
expect "a menu while the sidebar has the keys" "menu of 'two'"
sleep 0.3; key Escape; sleep 0.3; from_here; key Down
expect "gives them to the files it was for" "selected '"

# The focus is on a favorite, and one comes above it.
visit two; expect "a favorite with the focus" "here is 'two' [places]"
visit one; expect "of the open folder" "here is 'one' [favorites]"
back_tab; from_here; printf 'file://%s/many\nfile://%s/two\nfile://%s/one\n' "$h" "$h" "$h" | new_marks
expect "while another one comes" "[favorites] many two one [devices]"
from_here; key Up Return
expect "stays on it" "columns 'two'"
visit one; expect "the last one" "here is 'one' [favorites]"
back_tab; from_here; printf 'file://%s/many\nfile://%s/two\n' "$h" "$h" | new_marks
expect "is taken out" "[favorites] many two [devices]"
from_here; key Return
expect "and the row in its place has the focus" "sidebar [places] Home two [favorites] many two [devices-]"
key Return; sleep 0.3

i=1; while [ $i -le 40 ]; do echo "file://$h/many/f$i"; i=$((i + 1)); done | new_marks
expect "more than there is room for" "f39 f40 [devices]"
go "~/many/f30"; expect "one that is not in sight" "here is 'f30' [favorites]"
# Column by column, and then the sidebar.
back_tab; back_tab; back_tab; sleep 0.4; point 60 300; from_here; click; sleep 0.5
seen=$(tail -n "+$((mark + 1))" "$w/out" | sed -n "s/.*columns 'f\([0-9]*\)'.*/\1/p")
[ -n "$seen" ] && [ "$seen" -gt 10 ] || fail "the sidebar is scrolled: '$seen'"
back_tab; from_here; { cat "$marks"; echo "file:///usr Usr"; } | new_marks
expect "one more" "f39 f40 Usr [devices]"
sleep 0.3; point 60 326; from_here; click
expect "and it is where it was" "columns 'f$((seen + 1))'"

env LD_PRELOAD="$slow:$fake" ASAN_OPTIONS=verify_asan_link_order=0 "$bin" "$h/one"; sleep 0.8
chmod 500 "$h/.config/gtk-3.0"; from_here; ctrl d
[ "$(id -u)" = 0 ] || once "what cannot be written one window says, not both" "message 'Cannot change the favorites: "
chmod 700 "$h/.config/gtk-3.0"
finish 2
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
