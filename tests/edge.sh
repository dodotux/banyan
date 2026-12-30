#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The width of the sidebar and of the preview pane, against docs/interface.md ("The window", "Settings and state"): in a session of its
# own (tests/session.sh), with a mouse that holds its button (tests/pointer.c), and what banyan did read from its
# debug lines. Its edge is dragged between the least and the most, to its icons and back; a double click undoes
# that; a narrow window only borrows the width; it is kept for other windows and the next time, and a file that
# makes no sense or cannot be written harms nothing. The same of the pane, beside the files and over them. The buttons
# of both in the status line, which stay under the pointer; and the free place beside the buttons of the window.
#
# Not seen here: how it looks, and the pointer over the edge.
#
# Usage: tests/edge.sh BANYAN POINTER   BANYAN: the program to test; POINTER: the one built from tests/pointer.c
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 2 ] && [ -x "$1" ] && [ -x "$2" ] || { echo "edge.sh: usage: tests/edge.sh BANYAN POINTER" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
hand=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
export hand
me=edge.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
export own_state=yes
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-edge.XXXXXX") || { echo "edge.sh: cannot make a work directory" >&2; exit 2; }
trap 'chmod -R u+w "$work"; rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/one" "$home/.config/labwc"
# Super+1: the window in the corner of the screen; Super+2: beside it; Super+3, Super+4: narrow, and wide again.
cat >"$home/.config/labwc/rc.xml" <<'XML'
<labwc_config>
  <keyboard>
    <default/>
    <keybind key="W-1"><action name="ResizeTo" width="960" height="600"/><action name="MoveTo" x="0" y="0"/></keybind>
    <keybind key="W-2"><action name="ResizeTo" width="960" height="600"/><action name="MoveTo" x="300" y="110"/></keybind>
    <keybind key="W-3"><action name="ResizeTo" width="500" height="600"/></keybind>
    <keybind key="W-4"><action name="ResizeTo" width="960" height="600"/></keybind>
  </keyboard>
</labwc_config>
XML

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
state=$w/home/.local/state/dodo/banyan/state
hand() { "$hand" 1280 720 "$@" || fail "the pointer"; }
# FROM TO: the edge that is at FROM is dragged to TO, over the files.
drag() { from_here; hand to "$1" 300 wait 60 down wait 60 to "$2" 300 wait 100 up wait 100; }

# LABEL TEXT: banyan has said TEXT one time.
once() {
	n=$(tail -n "+$((mark + 1))" "$w/out" | grep -cF -- "$2")
	[ "$n" = 1 ] || fail "$1: said $n times: $2"
	echo "PASS $1" >>"$w/results"
}

start "$bin"
expect "the usual width" "folder 'home' ready"
super 1; sleep 0.4
# The frame of the window takes a pixel on each side: 958 for the sidebar and the columns.
[ ! -e "$state" ] || fail "nothing is written before it is asked for"
drag 191 291
expect "the edge is dragged" "sidebar is 290 wide" "room 668:"
expect_file "which is remembered" "$state" "sidebar-width=290"
refuse "it goes with the pointer, and does not slide after it" "panels stand"
once "the columns stand still until it is let go" "room "
drag 300 400
sleep 0.3; refuse "beside the edge there is nothing to drag" "sidebar is"
drag 291 292
sleep 0.3; refuse "a click on it is no drag" "sidebar is"
drag 291 170
expect "narrower than usual" "sidebar is 169 wide"
drag 170 100
expect "with names it has 140 at least" "sidebar is 140 wide"
drag 141 900
expect "three columns of 200 stay" "sidebar is 358 wide" "room 600:"

from_here; super 3
expect "in a narrow window it has its icons" "panels stand: 44 0 0"
drag 45 300
sleep 0.3; refuse "and no room for more" "sidebar is"
from_here; key F9
expect "a panel with a short way to go" "panels stand: 0 0 0"
sleep 0.2; said "room " || fail "leaves the columns where they belong in the end"
from_here; key F9
expect "either way" "panels stand: 44 0 0"
sleep 0.2; said "room " || fail "too"
from_here; super 4
expect "but is as wide as before once there is room" "panels stand: 358 0 0"
from_here; key F9
expect "F9 takes it away" "panels stand: 0 0 0"
from_here; key F9
expect "and brings it back as it was" "panels stand: 358 0 0"

drag 359 60
expect "it is dragged to its icons" "sidebar is 44 wide" "room 914:"
expect_file "which is remembered too" "$state" "sidebar-width=44"
drag 45 241
expect "and out of them" "sidebar is 240 wide"
from_here; hand to 241 300 wait 60 down up down up wait 100
expect "a double click on the edge: as it was at first" "sidebar is 190 wide" "panels stand: 190 0 0"
expect_file "from now on" "$state" "sidebar-width=190"

# The pane: 698 is where it begins in this window, whose sidebar has its icons then.
from_here; gsettings set org.dodotux.banyan preview-pane true
expect "the preview pane" "panels stand: 44 260 0"
drag 700 720
expect "its edge is dragged" "preview is 240 wide" "room 674:"
expect_file "which is remembered" "$state" "preview-width=240"
refuse "it goes with the pointer too" "panels stand"
once "and over the files, which stand still" "room "
drag 716 600
sleep 0.3; refuse "on the side of the files there is nothing to drag" "preview is"
from_here; hand to 721 590 wait 60 down wait 60 to 600 590 wait 60 up wait 100; sleep 0.2
refuse "nor beside the status line" "preview is"
drag 720 300
expect "400 pixels of the files stay" "preview is 514 wide" "room 400:"
drag 446 900
expect "it has 200 at least" "preview is 200 wide" "room 714:"
drag 760 730
expect "wider" "preview is 230 wide"
from_here; super 3
expect "in a narrow window it is gone" "panels stand: 44 0 0"
from_here; gdbus call --session --dest org.dodotux.Banyan --object-path /org/dodotux/Banyan/window/1 \
	--method org.gtk.Actions.Activate preview '[]' '{}' >/dev/null
expect "and lies over the files as wide" "panels stand: 44 0 230"
drag 270 100
expect "where its edge is dragged as well" "preview is 260 wide"
from_here; key Escape
expect "Escape sends it away" "panels stand: 44 0 0"
over() {
	gdbus call --session --dest org.dodotux.Banyan --object-path /org/dodotux/Banyan/window/1 \
		--method org.gtk.Actions.Activate preview '[]' '{}' >/dev/null
}
# Whether it is there beside the files in a wide window or not.
for setting in true false; do
	gsettings set org.dodotux.banyan preview-pane $setting; sleep 0.3
	from_here; over; expect "once more, $setting" "panels stand: 44 0 260"
	from_here; hand to 240 300 wait 60 down wait 60 to 260 300 wait 700 to 280 300 up wait 100 & sleep 0.6; key Escape
	expect "even while its edge is held" "preview gone"
	wait $!; sleep 0.2; refuse "which gives it no width" "preview is"
	from_here; over; expect "it comes back as wide" "panels stand: 44 0 260"
	from_here; key Escape; expect "and goes" "panels stand: 44 0 0"
done
gsettings set org.dodotux.banyan preview-pane true
from_here; super 4
expect "beside the files it is as wide" "panels stand: 44 260 0"
drag 700 660; sleep 0.3
from_here; hand to 660 300 wait 60 down up down up wait 100
expect "a double click on its edge: as it was at first" "preview is 260 wide"
expect_file "from now on" "$state" "preview-width=260"
drag 700 680
expect "and dragged once more" "preview is 280 wide"
ctrl 1; sleep 0.4
from_here; hand to 679 300 wait 60 down wait 60 to 500 300 to 700 300 to 480 300 wait 60 up wait 100
expect "among icons" "preview is 479 wide"
once "they stand still as well, and are laid out once" "in a row"
drag 480 679; ctrl 3; sleep 0.4
from_here; gsettings set org.dodotux.banyan preview-pane false
expect "without it the sidebar has its names" "panels stand: 190 0 0"

# The buttons at the ends of the status line, by the mouse: the window goes to 960, 600, and the line is 26 high.
for x in 20 940; do
	[ "$x" = 20 ] && gone="0 0 0" back="190 0 0" || gone="44 280 0" back="190 0 0"
	from_here; hand to $x 586 wait 60 down up
	expect "a click at $x in the status line" "panels stand: $gone"
	from_here; hand down up
	expect "and another one, with the pointer where it was" "panels stand: $back"
done
from_here; hand to 190 586 wait 60 down wait 60 to 300 586 wait 60 up wait 100; sleep 0.2
refuse "below the sidebar there is no edge to drag" "sidebar is"
# Nothing is beside the buttons of the window, which take 135 in GTK's own theme: that place moves it, by 60 and 40.
free=808
from_here; hand to $free 17 wait 60 down up down up wait 200
expect "a double click there maximizes it: no button is there" "room 1088:"
from_here; hand to 1128 17 wait 60 down up down up wait 200
expect "and another one brings it back" "room 768:"
from_here; hand to $free 17 wait 60 down wait 60 to $((free + 60)) 57 wait 60 up wait 100 to 80 626 wait 60 down up
expect "the free place beside the buttons of the window moves it" "panels stand: 0 0 0"
from_here; hand down up; expect "with all that is in it" "panels stand: 190 0 0"
super 1; sleep 0.4
from_here; hand to 962 602 wait 60 down wait 60 to 1062 602 wait 100 up wait 100
expect "the corner beside a button is still one to drag" "room 868:"
super 1; sleep 0.4

# The other window stands at 300, 110.
"$bin"; sleep 0.8; super 2; sleep 0.4
from_here; hand to 491 400 wait 60 down wait 60 to 541 400 wait 100 up wait 100
expect "in another window" "sidebar is 240 wide"
expect "the first one follows" "panels stand: 240 0 0"
from_here; "$bin"
expect "and a third one begins so" "room 718:"
finish 3
SESSION
cat >"$work/again.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
state=$w/home/.local/state/dodo/banyan/state
start "$bin"
expect "the next time it is as wide" "room $first:"
super 1; sleep 0.4
from_here; chmod 500 "$(dirname "$state")"; "$hand" 1280 720 to "$edge" 300 wait 60 down wait 60 to 261 300 wait 100 up wait 100
expect "with a file that cannot be written it is dragged all the same" "sidebar is 260 wide" "room 698:"
chmod 700 "$(dirname "$state")"
from_here; gsettings set org.dodotux.banyan preview-pane true
expect "and the pane is as wide as it was left, or as at first" "panels stand: 44 $pane 0"
gsettings set org.dodotux.banyan preview-pane false; sleep 0.4
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
cp "$work/out" "$work/all"
# ROOM EDGE PANE: another session, in which the columns have ROOM at first and the edge of the sidebar is at EDGE; the
# pane is PANE wide.
again() {
	export first="$1" edge="$2" pane="$3"
	rm -rf "$work/run" "$work/done"
	run_session 60 "$work/again.sh" || true
	report_steps
	cat "$work/out" >>"$work/all"
}
again 718 241 280
printf '[window\n\377 sidebar-width=nonsense' >"$home/.local/state/dodo/banyan/state"
again 948 191 260
report_criticals "$work/all"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
