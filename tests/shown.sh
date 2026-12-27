#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The preview window alone, against docs/interface.md (org.dodotux.Preview1, "The preview window"): asked for over the session bus
# by a program that does as Banyan does (tests/ask-preview.c), in a session of its own (tests/session.sh), by its debug lines. It is as large as what it shows
# until the user says otherwise; the next picture is ready before it is wanted; of many files that pass by the last one is shown; what cannot
# be read has its icon; arrows and Enter are told to who asked; it goes with that one, and its process some time later.
#
# Usage: tests/shown.sh PREVIEW ASK_PREVIEW NEW_PNG   PREVIEW: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 3 ] && [ -x "$1" ] && [ -x "$2" ] && [ -x "$3" ] || { echo "shown.sh: usage: tests/shown.sh PREVIEW ASK_PREVIEW NEW_PNG" >&2; exit 2; }
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
ask=$(full "$2")
new_png=$(full "$3")
export ask
me=shown.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-shown.XXXXXX") || { echo "shown.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

h=$work/home
mkdir -p "$h/f/isles" "$h/.config/labwc"
for picture in wide:400:250 tall:300:420 large:3000:1500 dot:16:16; do
	size=${picture#*:}
	"$new_png" "$h/f/${picture%%:*}.png" "${size%:*}" "${size#*:}" || { echo "shown.sh: cannot make a picture" >&2; exit 2; }
done
echo "no picture at all" >"$h/f/spoilt.png"
echo x >"$h/f/isles/one"
echo x >"$h/f/thing.unknown"
for i in 1 2 3 4 5 6 7 8 9; do "$new_png" "$h/f/p$i.png" 41$i 300; done
# shellcheck source=tests/preview-service.sh
. "$here/preview-service.sh"
cat >"$h/.config/labwc/rc.xml" <<'RC'
<labwc_config><keyboard><default/>
<keybind key="W-1"><action name="ResizeTo" width="700" height="500"/></keybind>
</keyboard></labwc_config>
RC

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
f=$w/home/f
echo "WAYLAND_DISPLAY=$WAYLAND_DISPLAY" >"$w/display"
mkfifo "$w/in"
"$ask" <"$w/in" >>"$w/out" 2>&1 &
pid=$!
exec 3>"$w/in"
show() { from_here; echo "show file://$f/$1" >&3; }
is_there() { "$here/preview-pid.sh"; }

show wide.png
expect "a picture: its window comes with it" "visible yes" "picture of 'wide.png'" "preview mapped"
expect "as large as the picture, and the bar" "window of 400 by 286"
sleep 0.4
show tall.png
expect "another one: the window is as large as that" "picture of 'tall.png'" "window of 360 by 456"
show large.png
expect "one larger than the screen: 85 % of that" "window of 1088 by 580" "of 3000 by 1500"
sleep 0.4; refuse "in as many pixels as are to be seen" "picture has 3000"
show dot.png
expect "a small one: the least there is" "window of 360 by 256"
show spoilt.png
expect "one that is none: its icon" "no picture" "card of 'spoilt.png'" "window of 620 by 376"
show nowhere.png
expect "a file that is not there" "card of 'nowhere.png'"
show thing.unknown
expect "a file of no kind" "card of 'thing.unknown'"

from_here; key Right
expect "an arrow is told to who asked" "step 5"
from_here; key Up
expect "each as it is" "step 2"

show p1.png; expect "a picture" "picture of 'p1.png'"
echo "prepare file://$f/p2.png" >&3
expect "the next one is read before it is wanted" "reads 'p2.png'" "has the next one ready"
show p2.png
expect "and is there at once" "picture of 'p2.png'"
sleep 0.3; refuse "not read again" "reads 'p2.png'"
from_here
for i in 1 2 3 4 5 6 7 8 9; do echo "show file://$f/p$i.png" >&3; done
expect "of many that pass by the last one is shown" "picture of 'p9.png'"
n=$(tail -n "+$((mark + 1))" "$w/out" | grep -c "reads ")
[ "$n" -le 4 ] || fail "and not each of them is read: $n"

from_here; super 1
expect "the user gives the window another size" "window sized by the user"
show wide.png
expect "it stays with the next file" "picture of 'wide.png'"
sleep 0.3; refuse "as large as it was" "window of"

from_here; key F11
expect "the whole screen" "on the whole screen"
from_here; key Escape
expect "Escape: back to the window" "in a window"
from_here; key Escape
expect "once more: it is closed" "visible no"
sleep 0.3
show wide.png
expect "a new one has a size of its own again" "visible yes" "window of 400 by 286"
sleep 0.3; from_here; key space
expect "Space closes it" "visible no"
sleep 0.3
show wide.png; expect "it is shown" "preview mapped"
from_here; echo "toggle file://$f/tall.png" >&3
expect "asked for another file it shows that" "picture of 'tall.png'"
refuse "and stays" "visible no"
from_here; echo "toggle file://$f/tall.png" >&3
expect "asked for the same one it is closed" "visible no"
sleep 0.3
show isles
expect "a folder" "card of 'isles'"
sleep 0.3; from_here; key Return
expect "Enter leads into it" "enter file://$f/isles" "visible no"
sleep 0.3
show wide.png; expect "it is shown once more" "preview mapped"
from_here; exec 3>&-
sleep 1
n=0
until ! wlrctl window find title:wide.png >/dev/null 2>&1; do
	n=$((n + 1)); [ "$n" -le 30 ] || fail "it goes with who asked"
	sleep 0.1
done
echo "PASS it goes with who asked" >>"$w/results"
[ -n "$(is_there)" ] || fail "its process stays for a while"
sleep 11
[ -z "$(is_there)" ] || fail "and ends when nobody asks any more"
echo "PASS its process stays for a while, and ends when nobody asks any more" >>"$w/results"
: >"$w/done"
labwc --exit
SESSION

run_session 58 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of the output"; tail -n "${TAIL:-14}" "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
