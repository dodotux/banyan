#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# A view that shows one folder at a time, against docs/interface.md ("The views", "Keys"): in a session of its
# own (tests/session.sh), by banyan's debug lines and with a mouse (tests/pointer.c). For either of them: it is
# chosen by its key and by its button in the toolbar, keeps the open folder and the selected file, and the columns
# after it are as they were; a click selects, one where
# no file is selects nothing, a double click and Enter go into a folder and open a file, Backspace
# goes to the folder above; "back" goes past a change of the view; a folder that gets another name goes on under
# it, one that cannot be read says why; hidden files, a link to a folder, a large folder. The view belongs to its
# window, and the next window begins with it. Of the list, the names of its fields: a click sorts, an edge is
# dragged. Of the icons, their size and what is left between them, and the arrows.
#
# Usage: tests/views.sh BANYAN POINTER VIEW   BANYAN: the program to test; VIEW: list, icons or gallery
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 3 ] && [ -x "$1" ] && [ -x "$2" ] || { echo "views.sh: usage: tests/views.sh BANYAN POINTER list|icons|gallery" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
pointer=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
view=$3
case $view in list | icons | gallery) ;; *) echo "views.sh: no view '$view'" >&2; exit 2 ;; esac
export pointer view
me=views.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-views.XXXXXX") || { echo "views.sh: cannot make a work directory" >&2; exit 2; }
trap 'chmod -R u+rwx "$work"; rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

mkdir -p "$work/home/isles/a/deep" "$work/home/isles/b" "$work/home/shut" "$work/home/many"
(cd "$work/home/isles" && touch .hidden one.nothing-opens-this two && ln -s b link)
: >"$work/home/isles/a/f1"
: >"$work/home/isles/a/f2"
(cd "$work/home/many" && seq -f 'file %g' 100000 | tr '\n' '\0' | xargs -0 touch)
chmod 000 "$work/home/shut"
# Widths nobody can have chosen.
mkdir -p "$work/home/.local/state/dodo/banyan"
printf '[window]\nwidth=960\nheight=600\n[list]\nmodified-width=99999\nsize-width=nonsense\ntype-width=-1\n' >"$work/home/.local/state/dodo/banyan/state"
# The window in the corner of the screen, 1280 by 720 without a compositor's frame.
mkdir -p "$work/home/.config/labwc"
cat >"$work/home/.config/labwc/rc.xml" <<'RC'
<labwc_config><keyboard><default/>
<keybind key="W-1"><action name="MoveTo" x="0" y="0"/></keybind>
<keybind key="W-n"><action name="NextWindow"/></keybind>
</keyboard></labwc_config>
RC

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
views=org.dodotux.banyan.view:/org/dodotux/banyan/views
go() { from_here; ctrl l; wtype -s 80 "$1" -k Return -s 30; }
back() { wtype -s 50 -M alt -k Left -m alt -s 30; }
at() { "$pointer" 1280 720 to "$1" "$2" wait 60; }
one_click() { "$pointer" 1280 720 to "$1" "$2" wait 60 down up wait 60; }
# MODIFIER X Y: a click with that key held.
click_with() { wtype -M "$1" -s 900 -m "$1" & sleep 0.3; one_click "$2" "$3"; wait $!; }
two_clicks() { "$pointer" 1280 720 to "$1" "$2" wait 60 down up wait 40 down up wait 60; }
gsettings set org.dodotux.banyan sidebar false

start "$bin" "$h/isles/one.nothing-opens-this"
expect "the columns to begin with" "columns 'Home/isles'" "selected 'one.nothing-opens-this'" \
	"toolbar icons back forward path views view-options preview"
sleep 0.3; super 1; sleep 0.3
key Left; sleep 0.2
expect "with the keys in the first of them" "active 'Home'"

# KEY SIZE WHAT: Ctrl with the key makes the view so large.
zoom() {
	ctrl "$2"; n=0
	until [ "$(gsettings get "$view_settings" "$key_of_size")" = "$3" ]; do
		n=$((n + 1)); [ "$n" -le 30 ] || fail "$1: $(gsettings get "$view_settings" "$key_of_size"), not $3"
		sleep 0.05
	done
	echo "PASS $1" >>"$w/results"
}
wheel() { "$pointer" 1280 720 to 400 300 wait 60 wheel "$1" wait 60; }
wheel_with() { wtype -M "$1" -s 900 -m "$1" & sleep 0.3; wheel "$2"; wait $!; }
size_is() { sleep 0.2; [ "$(gsettings get "$view_settings" "$key_of_size")" = "$2" ] || fail "$1: $(gsettings get "$view_settings" "$key_of_size"), not $2"; echo "PASS $1" >>"$w/results"; }
# Away and back: how far the list was scrolled, in $far.
left_at() {
	from_here; go "~/isles"; expect "it is left" "left, scrolled to " "path 'Home/isles'"
	far=$(tail -n "+$((mark + 1))" "$w/out" | sed -n 's/.*left, scrolled to //p' | head -n 1)
	sleep 0.3; from_here; back; expect "and opened again" "folder 'many' ready: 100000 files"; sleep 0.6
}
# To the largest icons as fast as the key goes: three in a row, the file in row 1666. How high a row is, its end tells.
of_largest() {
	for i in 1 2 3 4 5 6; do wtype -M ctrl -k plus -m ctrl; done
	sleep 0.7; left_at; was=$far
	key End; sleep 0.4; left_at; high=$(((far + 520 + 16667) / 33334)); y=$((1666 * high))
	[ "$was" -le $((y + high)) ] && [ "$was" -ge $((y - 520)) ] || fail "at the largest icons the file is out of sight: scrolled to $was, and it is at $y"
	echo "PASS at the largest icons too" >>"$w/results"
	ctrl 0
}
# FIRST NEXT THIRD: the sizes from the usual one on.
of_size() {
	view_settings=$views/$view/
	gsettings reset "$view_settings" "$key_of_size"; sleep 0.2
	zoom "Ctrl with + makes the files larger" plus "$2"
	zoom "= does it too" equal "$3"
	zoom "- smaller" minus "$2"
	zoom "0 as they were" 0 "$1"
	zoom "the keys of the other block" KP_Add "$2"
	zoom "smaller" KP_Subtract "$1"
	wheel_with ctrl -2; size_is "Ctrl with the wheel, two clicks up" "$3"
	wheel_with ctrl 1; size_is "and one down" "$2"
	wheel 1; wheel_with shift 1; size_is "without Ctrl it only scrolls" "$2"
	zoom "and as they were" KP_0 "$1"
}
# And where the files are then.
of_place() {
	from_here; go "~/many"; expect "a long list" "folder 'many' ready: 100000 files"
	from_here; type "file 5000"; expect "and a file far down in it" "selected 'file 5000'"
	sleep 0.4; left_at; was=$far
	ctrl plus; sleep 0.2; ctrl plus; sleep 0.5; left_at
	# The place of a row in the list is known: 4 pixels above them all, and at most 520 in sight.
	[ "$view" = icons ] || { [ "$far" -le $((4999 * 32 + 4)) ] && [ "$far" -ge $((5000 * 32 - 520)) ]; } || fail "larger, with the file out of sight: scrolled to $far"
	ctrl 0; sleep 0.5; left_at
	[ "$far" -le $((was + 520)) ] && [ "$far" -ge $((was - 520)) ] || fail "with the file out of sight: scrolled to $far, not about $was"
	echo "PASS which stays in sight" >>"$w/results"
	[ "$view" = list ] || of_largest
	go "~/isles/one.nothing-opens-this"
	sleep 0.4
}

# KEY X Y: what holds for both. X, Y: where the second file is.
of_view() {
	number=$1 x=$2 y=$3
	from_here; ctrl "$number"
	expect "$view: its key shows it, with the same folder" "$view 'isles'" "folder 'isles' ready: 5 files"
	sleep 0.4
	refuse "$view: that is no other place" "path 'Home'"
	expect "$view: and the same file" "selected 'one.nothing-opens-this'"
	from_here; ctrl 3
	expect "$view: the columns after it" "columns 'Home/isles'" "folder 'isles' ready"
	refuse "$view: with the keys where they were" "active 'isles'"
	sleep 0.3; ctrl "$number"; sleep 0.5
	expect "$view: and it again" "$view 'isles'"

	from_here; one_click "$x" "$y"
	expect "$view: a click selects" "selected 'b'"
	sleep 0.6
	refuse "$view: and opens nothing" "path 'Home/isles/b'"
	from_here; click_with ctrl "$none_x" 500; click_with shift "$none_x" 500
	refuse "$view: a click below the files changes nothing with Ctrl or Shift" "selected"
	from_here; one_click "$none_x" 500
	expect "$view: without them it selects nothing" "selected nothing" "status ''"
	refuse "$view: and leads nowhere" "path '"
	from_here; key Down
	expect "$view: the keys go on from the file that was selected" "selected '"
	key Home; sleep 0.2
	from_here; two_clicks "$x" "$y"
	expect "$view: a double click goes into a folder" "path 'Home/isles/b'" "says 'Folder is empty'"
	sleep 0.2; from_here; key BackSpace
	expect "$view: Backspace goes to the one above, where it is selected" "path 'Home/isles'" "selected 'b'"
	sleep 0.3; from_here; ctrl 3
	expect "$view: the columns open the folder that is selected" "path 'Home/isles/b'"
	sleep 0.4; from_here; ctrl "$number"
	expect "$view: which it was not here" "path 'Home/isles'" "selected 'b'"
	from_here; ctrl 3; sleep 0.4; back
	expect "$view: back in the columns" "path 'Home/isles/b'"
	sleep 0.4; from_here; back
	expect "$view: and to the folder that one was opened from" "path 'Home/isles'"
	sleep 0.6; refuse "$view: which does not open it again" "path 'Home/isles/b'"
	from_here; ctrl "$number"; sleep 0.4; go "~/isles/b"; sleep 0.3; from_here; key BackSpace; sleep 0.4
	from_here; key Home
	expect "$view: Home selects the first" "selected 'a'"
	from_here; key Return
	expect "$view: Enter goes into a folder, to its first file" "path 'Home/isles/a'" "selected 'deep'"
	sleep 0.2; from_here; type "f2"
	expect "$view: the letters of a name lead to it" "selected 'f2'"
	from_here; ctrl 3
	expect "$view: the columns have the file" "columns 'Home/isles/a'"
	sleep 0.5; from_here; key Up
	expect "$view: that was selected" "selected 'f1'"
	from_here; ctrl "$number"; sleep 0.3; back
	expect "$view: back goes past the change of the view" "path 'Home/isles'"
	sleep 0.4; from_here; key Return
	expect "$view: with what was selected there" "path 'Home/isles/a'"
	sleep 0.3; from_here; key BackSpace; sleep 0.3; type "li"; sleep 0.1; key Return
	expect "$view: Enter follows a link to a folder" "path 'Home/isles/link'"
	sleep 0.3; from_here; key BackSpace; sleep 0.3; type "one"; sleep 0.1; key Return
	expect "$view: Enter opens a file" "message 'Cannot open “one.nothing-opens-this”"
	from_here; ctrl h
	expect "$view: hidden files" "status '6 items'"
	ctrl h; sleep 0.2

	from_here; key Home; sleep 0.2; key Return
	expect "$view: into a folder" "path 'Home/isles/a'"
	from_here; mv "$h/isles" "$h/isles2"
	expect "$view: the folder above it gets another name" "path 'Home/isles2/a'"
	# The folder above is watched by its new name a moment after that is known: longer on a busy machine.
	sleep 0.3; from_here; mv "$h/isles2/a" "$h/isles2/z"
	expect "$view: and it does itself" "path 'Home/isles2/z'"
	sleep 0.3; from_here; key End
	expect "$view: it goes on" "selected 'f2'"
	mv "$h/isles2/z" "$h/isles2/a"; sleep 0.4; mv "$h/isles2" "$h/isles"
	expect "$view: and back" "path 'Home/isles/a'"
	sleep 0.3
	mkdir "$h/brief"; go "~/brief"
	expect "$view: one more folder" "path 'Home/brief'" "says 'Folder is empty'"
	sleep 0.3; from_here; rmdir "$h/brief"
	expect "$view: which is deleted" "says 'This folder is no longer here'"
	from_here; back
	expect "$view: back leads to the one before" "path 'Home/isles/a'"
	sleep 0.3; refuse "$view: and the deleted one is no step" "steps: back, forward"
	go "~/shut"
	# Nothing is closed to root, who runs this in CI.
	if [ -r "$h/shut" ]; then expect "$view: a folder with nothing in it says so" "says 'Folder is empty'"
	else expect "$view: a folder nobody may look into says so" "says 'You are not allowed to look into this folder'"; fi
	sleep 0.2; from_here; key BackSpace
	expect "$view: and can be left" "path 'Home'" "selected 'shut'"
	go "~/many"
	expect "$view: a large folder" "folder 'many' ready: 100000 files"
	from_here; key End
	expect "$view: to its end" "selected 'file 100000'"
	sleep 0.3; from_here; one_click "$gap_x" "$gap_y"
	expect "$view: a click between the files of a long list" "$gap_says"
	sleep 0.2; from_here; go "~/isles"
	expect "$view: which leaves it" "left, scrolled to "
	far=$(tail -n "+$((mark + 1))" "$w/out" | sed -n 's/.*left, scrolled to //p' | head -n 1)
	[ "$far" -gt 100000 ] || fail "$view: and does not scroll it: $far"
	# 11112 rows of icons of 64, each with a name of one line: 80 pixels and that line.
	[ "$view" != icons ] || [ $(((far + 520) / 11112)) -le 100 ] || fail "a row of short names is as high as one of long ones: $(((far + 520) / 11112))"
	go "~/many"
	expect "$view: back there" "folder 'many' ready: 100000 files"
	from_here; key End
	expect "$view: at its end" "selected 'file 100000'"
	from_here; ctrl 3
	expect "$view: which the columns show" "folder 'many' ready"
	sleep 0.6; from_here; ctrl "$number"
	expect "$view: and it does" "$view 'many'" "folder 'many' ready" "selected 'file 100000'"
	go "~/isles/one.nothing-opens-this"
	expect "$view: where it began" "path 'Home/isles'" "selected 'one.nothing-opens-this'"
	sleep 0.3
}

# Below the bar (33): the names of the fields (28) and rows of 24, or nine icons in a row.
# Between two icons 4 pixels are left; between the rows of a list nothing is, and the click selects.
case $view in
gallery) none_x=700 gap_x=400 gap_y=520 gap_says="selected 'file "; of_view 4 174 505 ;;
list) none_x=400 gap_x=400 gap_y=300 gap_says="selected 'file "; of_view 2 60 101 ;;
icons) none_x=400 gap_x=112 gap_y=300 gap_says="selected nothing"; of_view 1 180 90 ;;
esac

of_list() {
key_of_size=row-height
of_size 24 28 32; of_place
from_here; ctrl 3; sleep 0.3; from_here; ctrl 2; expect "the list once more" "fields 550 150 88 150"
grep -qF "fields 550 150 88 150" "$w/out" || fail "widths that make no sense are not taken"

from_here; gsettings set org.dodotux.banyan toolbar-items "['views']"
expect "a toolbar of the views alone" "toolbar icons views"
sleep 0.3; from_here; one_click 78 17
expect "its button shows a view" "columns 'Home/isles'"
sleep 0.3; from_here; one_click 52 17
expect "and another one" "list 'isles'"
sleep 0.3

from_here; one_click 60 47
expect_file "a click on the name of the field it goes by turns the order round" \
	"$h/.config/glib-2.0/settings/keyfile" "sort-reversed=true"
sleep 0.3; from_here; key Home
expect "the last folder is the first" "selected 'link'"
one_click 760 47; sleep 0.3
expect_file "a click on another field sorts by that" "$h/.config/glib-2.0/settings/keyfile" "sort-by='size'"
from_here; key Home
expect "from the smallest" "selected 'a'"
gsettings reset org.dodotux.banyan sort-by
sleep 0.3

# The fields are at 550 (the name before them), 700 and 788, from 10 on.
drag() { from_here; "$pointer" 1280 720 to "$1" 47 wait 60 down wait 60 to "$2" 47 wait 60 up wait 100; }
state=$h/.local/state/dodo/banyan/state
drag 561 461
expect "the edge of a field is dragged" "fields 450 250 88 150"
expect_file "which is remembered" "$state" "modified-width=250"
[ "$(gsettings get org.dodotux.banyan sort-by)" = "'name'" ] || fail "and sorts nothing"
drag 711 900
expect "one between two others: that before it goes along" "fields 482 250 56 150"
drag 799 100
expect "no wider than 400" "fields 232 250 56 400"
drag 243 20
expect "and the name keeps 160" "fields 160 322 56 400"
from_here; "$pointer" 1280 720 to 171 47 wait 60 down up down up wait 100
expect "a double click: as it was at first" "fields 332 150 56 400"
expect_file "from now on" "$state" "modified-width=150"
sleep 0.5; from_here; "$pointer" 1280 720 to 548 47 wait 60 down up wait 40 down to 549 47 up wait 100
expect "a hand that is not quite still does it too" "fields 582 150 56 150"
sleep 0.3; refuse "and it stays so" "fields 332 150 56 400"

}

of_icons() {
expect "a row of icons" "9 in a row"
sleep 0.3; from_here; one_click 800 90
expect "a click after the last one selects nothing" "selected nothing"
sleep 0.3; from_here; key Home Right
expect "the arrows lead to the icon beside" "selected 'b'"
from_here; key Left
expect "either way" "selected 'a'"
from_here; gsettings set $views/icons/ icon-size 128
expect "larger icons" "5 in a row"
from_here; gsettings set $views/icons/ icon-size 256
expect "the largest" "3 in a row"
gsettings set $views/icons/ icon-size 257 2>/dev/null && fail "and none beyond that"
gsettings set $views/icons/ icon-size 128
from_here; gsettings set $views/icons/ grid-spacing 48
expect "with more between them" "4 in a row"
sleep 0.3; from_here; key Home; key Down
expect "and the arrows go by that" "selected 'two'"
gsettings reset $views/icons/ icon-size; gsettings reset $views/icons/ grid-spacing
from_here; gsettings set org.dodotux.banyan toolbar-items "['view-options']"
sleep 0.4; one_click 20 17; sleep 0.5; key Tab Tab Tab Tab Right
expect_file "the view options have a slider for them" "$h/.config/glib-2.0/settings/keyfile" "icon-size=72"
key Escape; sleep 0.3
}
of_gallery() {
key_of_size=icon-size
of_size 64 96 128
zoom "as large as the strip goes" plus 96; ctrl plus; sleep 0.2; ctrl plus; size_is "and no larger" 128
ctrl 0
from_here; gsettings set org.dodotux.banyan toolbar-items "['view-options']"
sleep 0.4; one_click 20 17; sleep 0.5; key Tab Tab Tab Tab Right
expect_file "the view options have a slider for the strip" "$h/.config/glib-2.0/settings/keyfile" "icon-size=72"
key Tab Return
expect_file "and a switch for the names" "$h/.config/glib-2.0/settings/keyfile" "file-names=false"
key Escape; sleep 0.3
}
"of_$view"
[ "$view" != icons ] || { key_of_size=icon-size; of_size 64 96 128; of_place; }

timeout 10 "$bin" "$h/isles/a" >/dev/null 2>&1
expect "the next window begins with the view chosen last" "$view 'a'"
from_here; ctrl 3
expect "another one there" "columns 'Home/isles/a'"
sleep 0.3; super n; sleep 0.4
from_here; key Home Return
expect "stays there" "$view 'a'"
finish 2
SESSION

run_session 170 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
