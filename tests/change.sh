#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2027 The Dodotux authors
#
# Files get another name and go to the trash from the window, against docs/interface.md ("Keys", "What is done to files"): in
# a session of its own (tests/session.sh), with the keys and with the menu, in every view. After each step all that is in the
# folder is compared, the names and what is in the files, and what is in the trash.
#
# Not seen here: how it looks; what a disk may do to it (tests/test-deed.c).
#
# Usage: tests/change.sh BANYAN SLOW_DISK   BANYAN: the program to test; SLOW_DISK: built from tests/slow-disk.c
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 2 ] && [ -x "$1" ] && [ -f "$2" ] || { echo "change.sh: usage: tests/change.sh BANYAN SLOW_DISK" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
slow=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
export slow
me=change.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-change.XXXXXX") || { echo "change.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/box/sub" "$home/.config/labwc"
for f in a b c d; do printf '%s' "$f" | tr a-d A-D >"$home/box/$f.txt"; done
printf X >"$home/box/sub/x"
mkdir "$home/far"
printf E >"$home/far/e.slowstat"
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
h=$w/home
trash=$h/.local/share/Trash/files
# "a.txt=A sub/x=X": every file in DIR and what is in it.
in_dir() { [ ! -d "$1" ] || (cd "$1" && find . -type f | sort | while read -r f; do printf '%s=%s ' "${f#./}" "$(cat "$f")"; done); }
# LABEL BOX TRASH: within 5 s that is in the folder, and that in the trash.
holds() {
	n=0
	until [ "$(in_dir "$h/box")" = "$2" ] && [ "$(in_dir "$trash")" = "$3" ]; do
		n=$((n + 1))
		[ "$n" -le 50 ] || fail "$1: in the folder $(in_dir "$h/box"), in the trash $(in_dir "$trash")"
		sleep 0.1
	done
	echo "PASS $1" >>"$w/results"
}
# The same, and it is so still when all that might happen has happened.
still() { sleep 0.5; holds "$@"; }
all="a.txt=A b.txt=B c.txt=C d.txt=D sub/x=X "

# A disk that takes its time: the window goes on, and when it is closed the file goes all the same.
start env LD_PRELOAD="$slow" ASAN_OPTIONS=verify_asan_link_order=0 "$bin" "$h/far/e.slowstat"
expect "a file on a slow disk" "selected 'e.slowstat'"
sleep 2.5; from_here; key Delete; wtype -M alt -k F4 -m alt
wait "$pid" || fail "the process exits with its last window"
[ "$(in_dir "$trash")" = "e.slowstat=E " ] && [ -z "$(in_dir "$h/far")" ] || fail "what was asked for last is done: $(in_dir "$h/far")"
echo "PASS what was asked for last is done, though the window is closed" >>"$w/results"
mark=0; refuse "and the window does not ask the disk itself" "the main thread asks the disk: $h/far"
rm -r "$h/.local/share/Trash" "$h/far"

start "$bin" "$h/box/a.txt"
expect "a file to begin with" "selected 'a.txt'"
super 1; sleep 0.4

# The name.
from_here; key F2
expect "F2: the name can be typed" "name of 'a.txt' to be typed"
type "z"; key Return
expect "Enter: it has the new one, and keeps its ending" "message 'Renamed to “z.txt”'" "name of 'a.txt' let go"
holds "so it has on the disk, and it is the same file" "b.txt=B c.txt=C d.txt=D sub/x=X z.txt=A " ""
sleep 0.3; from_here; ctrl z
expect "Ctrl+Z" "'a.txt' is back"
holds "gives it the old one" "$all" ""
sleep 0.3; from_here; key F2; expect "and the file is still the one that is selected" "name of 'a.txt' to be typed"
type "b"
expect "a name another file has is refused" "name refused '“b.txt” is there already'"
key Return
still "by Enter too" "$all" ""
refuse "and the field stays" "let go"
key Escape
expect "Escape gives it up" "name of 'a.txt' let go"
still "nothing has changed" "$all" ""
from_here; key F2; expect "the text is the field's" "to be typed"
key Delete
still "Delete is, while it is typed" "$all" ""
refuse "the field is still there" "let go"
key Escape; expect "until Escape" "let go"
from_here; key F2; expect "a name" "to be typed"
type "q"; point 600 400; click
expect "a click beside saves it" "message 'Renamed to “q.txt”'"
holds "on the disk" "b.txt=B c.txt=C d.txt=D q.txt=A sub/x=X " ""
SESSION
cat >>"$work/session.sh" <<'SESSION'
sleep 0.3; refuse "and nothing is selected, as that click is" "selected 'q.txt'"
from_here; key Home; expect "a step to another file" "selected 'sub'" "message gone"; sleep 0.3
from_here; key F2; expect "a name with something to undo" "name of 'sub' to be typed"; type "w"; ctrl z
still "Ctrl+Z is the field's too" "b.txt=B c.txt=C d.txt=D q.txt=A sub/x=X " ""
key Escape; expect "until it is given up" "let go"; sleep 0.3; from_here; ctrl z
expect "and it is undone all the same" "'a.txt' is back" "selected 'a.txt'"
holds "it is as it was" "$all" ""
sleep 0.3
from_here; key F2; expect "a name refused" "to be typed"; type "b"
expect "as another file has it" "name refused"; point 600 400; click
expect "is given up by a click beside" "let go"
still "and the file keeps its own" "$all" ""

# A name that is not shown.
ctrl l; type "~/box/a.txt"; key Return; expect "the file again" "selected 'a.txt'"
from_here; key F2; expect "it is typed" "to be typed"; ctrl a; type ".a"; key Return
expect "a hidden name" "message '“.a” is a hidden file'"
holds "is one as any other" ".a=A b.txt=B c.txt=C d.txt=D sub/x=X " ""
point 600 400; click; sleep 0.2; from_here; ctrl z; expect "and undone" "'a.txt' is back"

# The trash.
ctrl l; type "~/box/b.txt"; key Return; expect "another file" "selected 'b.txt'"
from_here; key Delete
expect "Delete" "message 'Moved “b.txt” to the Trash'"
holds "it is in the trash, and nowhere else" "a.txt=A c.txt=C d.txt=D sub/x=X " "b.txt=B "
expect "the next one is selected" "selected 'c.txt'"
sleep 0.4; from_here; ctrl z
expect "Ctrl+Z brings it back" "'b.txt' is back" "selected 'b.txt'"
holds "as it was, and out of the trash" "$all" ""
# The key is told again and again: 25 times a second, 0.6 s after it went down.
sleep 0.4; from_here; wtype -s 50 -P Delete -s 1500 -p Delete -s 30
expect "Delete held down" "message 'Moved “b.txt” to the Trash'"
still "takes one file" "a.txt=A c.txt=C d.txt=D sub/x=X " "b.txt=B "
from_here; key Delete
expect "pressed again" "message 'Moved “c.txt” to the Trash'"
holds "the next one" "a.txt=A d.txt=D sub/x=X " "b.txt=B c.txt=C "
sleep 0.4; ctrl z
holds "only the last is undone" "a.txt=A c.txt=C d.txt=D sub/x=X " "b.txt=B "
sleep 0.4; from_here; ctrl z
still "and that once" "a.txt=A c.txt=C d.txt=D sub/x=X " "b.txt=B "
refuse "without a word" "message '"
mv "$trash/b.txt" "$h/box/b.txt"; rm "$h/.local/share/Trash/info/b.txt.trashinfo"; sleep 0.5
ctrl l; sleep 0.3; key Delete; sleep 0.3; key Escape
still "Delete in the text of the path takes no file" "$all" ""

# Several, and the last ones.
ctrl l; type "~/box/c.txt"; key Return; sleep 0.5; from_here
wtype -s 50 -M shift -k Down -m shift -s 30
key Delete
expect "two files" "message 'Moved 2 items to the Trash'"
holds "go" "a.txt=A b.txt=B sub/x=X " "c.txt=C d.txt=D "
expect "and the one before them is selected" "selected 'b.txt'"
sleep 0.4; ctrl z
holds "and come back" "$all" ""

# A folder that is open in the column after it.
sleep 0.4; ctrl l; type "~/box/sub"; key Return; expect "a folder" "columns 'Home/box/sub'"
key Left; sleep 0.3; from_here; key Delete
expect "goes as a whole" "message 'Moved “sub” to the Trash'"
holds "with what is in it" "a.txt=A b.txt=B c.txt=C d.txt=D " "sub/x=X "
expect "and closes" "columns 'Home/box'"
sleep 0.4; from_here; ctrl z
holds "it is back" "$all" ""
expect "and open" "columns 'Home/box/sub'"

# The menu: a file that is not selected, under the pointer. Rows of the second column: 33 + 28 + 4, each 24 high.
ctrl l; type "~/box/a.txt"; key Return; expect "the files" "selected 'a.txt'"; sleep 0.4
col=560 b=125 c=149
point $col $c; from_here; wlrctl pointer click right
expect "the right button on a file" "menu of 'c.txt'"
refuse "does not select it" "selected 'c.txt'"
sleep 0.3; key Down Down Down Return
expect "its menu" "message 'Moved “c.txt” to the Trash'"
holds "takes that one" "a.txt=A b.txt=B d.txt=D sub/x=X " "c.txt=C "
refuse "and what is selected stays" "selected 'd.txt'"
sleep 0.4; ctrl z; holds "undone" "$all" ""
ctrl l; type "~/box/a.txt"; key Return; sleep 0.5; from_here
wtype -s 50 -M shift -k Down -m shift -s 30
point $col $b; wlrctl pointer click right
expect "on one of several that are selected" "menu of 2 items"
sleep 0.3; key Escape; sleep 0.3
still "a menu that is closed does nothing" "$all" ""
point $col $c; from_here; wlrctl pointer click right
expect "on another one" "menu of 'c.txt'"
sleep 0.3; key Down Down Return
expect "Rename in the menu" "name of 'c.txt' to be typed"
type "y"; key Return
expect "names that one" "message 'Renamed to “y.txt”'"
holds "alone" "a.txt=A b.txt=B d.txt=D sub/x=X y.txt=C " ""
expect "and selects it" "selected 'y.txt'"
sleep 0.4; ctrl z; holds "undone too" "$all" ""

# The home folder.
sleep 0.4; ctrl l; type "~/.."; key Return; sleep 0.6; type "home"; sleep 0.4; from_here; key Delete
expect "the home folder does not go" "message 'Cannot move “home” to the Trash: your home folder is in it'"
still "nor anything in it" "$all" ""

# By the buttons of the toolbar: the first one begins 8 right of the sidebar. And what tells of the program.
act() { gdbus call --session --dest org.dodotux.Banyan --object-path /org/dodotux/Banyan/window/1 --method org.gtk.Actions.Activate "$1" '[]' '{}' >/dev/null || fail "the action $1"; }
ctrl l; type "~/box/c.txt"; key Return; expect "a file for the toolbar" "selected 'c.txt'"
gsettings set org.dodotux.banyan toolbar-items "['trash', 'rename', 'path']"
expect "the two in the toolbar" "toolbar icons trash rename path"; sleep 0.4
from_here; point 211 17; click
expect "a click on the first" "message 'Moved “c.txt” to the Trash'"
holds "is Delete" "a.txt=A b.txt=B d.txt=D sub/x=X " "c.txt=C "
sleep 0.4; point 600 400; ctrl z; holds "undone" "$all" ""
sleep 0.3; from_here; point 241 17; click
expect "and on the second F2" "to be typed"; key Escape
gsettings reset org.dodotux.banyan toolbar-items; sleep 0.3
from_here; act about; expect "About Banyan" "about Banyan "; sleep 0.5; key Escape; sleep 0.3

# The other views.
for v in 1:icons 2:list 4:gallery; do
	ctrl l; type "~/box/b.txt"; key Return; sleep 0.6; from_here
	ctrl "${v%:*}"; expect "${v#*:}" "${v#*:} 'box'"
	sleep 0.6; from_here; key F2
	expect "${v#*:}: a name" "name of 'b.txt' to be typed"
	type "x"; key Return
	expect "${v#*:}: is given" "message 'Renamed to “x.txt”'"
	holds "${v#*:}: on the disk" "a.txt=A c.txt=C d.txt=D sub/x=X x.txt=B " ""
	sleep 0.4; from_here; ctrl z; expect "${v#*:}: and back" "'b.txt' is back"
	sleep 0.4; from_here; key Delete
	expect "${v#*:}: a file goes" "message 'Moved “b.txt” to the Trash'" "selected 'c.txt'"
	holds "${v#*:}: to the trash" "a.txt=A c.txt=C d.txt=D sub/x=X " "b.txt=B "
	sleep 0.4; ctrl z; holds "${v#*:}: and comes back" "$all" ""
	sleep 0.4
done

finish 1
SESSION
run_session 150 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "change.sh: $failures failed"; exit 1; }
