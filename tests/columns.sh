#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The columns, against docs/interface.md ("Keys", "Settings and state"): folders of its own in a session of
# its own (tests/session.sh), keys typed with wtype, and what banyan did read from its debug lines. The way
# to a folder is open from the home folder on, and only what is in sight is read; Left and Backspace go
# back, past the first column too; an empty, a closed and a missing folder say so, and "Try Again" looks
# once more; a folder that gets another name stays open under it, one that is deleted closes; an arrow held
# down over 300 folders reads few of them; there are never more than 16 columns; their widths follow the
# window; a click where no file is selects nothing, and the columns after it close; and the settings of the view are
# read by an open window.
#
# Not seen here: how it looks, and dragging an edge (the arithmetic is in tests/test-widths.c).
#
# Usage: tests/columns.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "columns.sh: usage: tests/columns.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=columns.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-columns.XXXXXX") || { echo "columns.sh: cannot make a work directory" >&2; exit 2; }
trap 'chmod -R u+rwx "$work"; rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/t/a/b/c" "$home/t/closed" "$home/t/empty" "$home/t/hidden-only" "$home/.hidden/in" "$home/many" \
	"$home/click/in" "$home/click/none" "$home/deep/1/2/3/4/5/6/7/8/9/10/11/12/13/14/15/16/17/18" "$home/.config/labwc"
: >"$home/t/hidden-only/.x"
: >"$home/t/a/b/file"
: >"$home/click/in/f1"
chmod 000 "$home/t/closed"
(cd "$home/many" && seq -f 'folder %03g' 300 | tr '\n' '\0' | xargs -0 mkdir)
# Super+1 and Super+2 make the window narrow and wide; Super+3 puts a wide one into the corner of the screen.
cat >"$home/.config/labwc/rc.xml" <<'XML'
<labwc_config>
  <keyboard>
    <default/>
    <keybind key="W-1"><action name="ResizeTo" width="500" height="400"/></keybind>
    <keybind key="W-2"><action name="ResizeTo" width="1200" height="600"/></keybind>
    <keybind key="W-3"><action name="ResizeTo" width="1200" height="600"/><action name="MoveTo" x="0" y="0"/></keybind>
  </keyboard>
</labwc_config>
XML
# Root may read any folder; without these two capabilities it is like everyone else.
# shellcheck disable=SC2016 # $@ is the wrapper's own
if [ "$(id -u)" = 0 ]; then
	printf '#!/bin/sh\nexec setpriv --bounding-set=-dac_override,-dac_read_search -- "%s" "$@"\n' "$bin" >"$work/plain-user"
else
	printf '#!/bin/sh\nexec "%s" "$@"\n' "$bin" >"$work/plain-user"
fi
chmod +x "$work/plain-user"

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
# The window without the sidebar: that has tests of its own (tests/sidebar.sh).
gsettings set org.dodotux.banyan sidebar false
view=org.dodotux.banyan.view:/org/dodotux/banyan/views/columns/

start "$w/plain-user" "$w/home/t/a/b"
expect "the way to a folder is open from the home folder on" "columns 'Home/t/a/b'" "active 'b'" "folder 'b' ready: 2 files"
sleep 0.5
refuse "a column out of sight is not read" "folder 'home' ready"
from_here; key Left BackSpace
expect "Left and Backspace go back" "active 'a'" "active 't'"
from_here; key Left
expect "a column that comes in sight is read, with the way selected" "active 'Home'" "selected 't'" "folder 'home' ready"
refuse "going back closes nothing" "columns '"
from_here; key Left
expect "before the first column comes the folder it is in" "/Home/t/a/b'"
from_here; key Right Right
expect "Right goes on along the way" "active 'Home'" "active 't'"

from_here; key Home Down
expect "a folder that may not be read says so" "folder 'closed' failed" "says 'You are not allowed to look into this folder'"
from_here; key Right
expect "it can be entered" "active 'closed'"
: >"$w/home/t/closed.note"
chmod 755 "$w/home/t/closed"
from_here; key Tab Return
expect "Try Again reads it" "folder 'closed' ready: 0 files" "says 'Folder is empty'"
from_here; key Left Down
expect "an empty folder says so" "folder 'empty' ready: 0 files" "says 'Folder is empty'"
from_here; key Down
expect "so does one with hidden files alone" "says 'Only hidden files here'"

from_here; key Home Right Right
expect "back on the way" "active 'a'" "active 'b'" "selected 'c'" "folder 'c' ready"
sleep 0.3; from_here
mv "$w/home/t/a" "$w/home/t/z"
expect "a folder with another name stays open under it, with those in it" "/Home/t/z/b/c'"
sleep 0.6
refuse "and does not call itself missing" "says 'This folder"
: >"$w/home/t/z/b/zz"
sleep 0.3
from_here; key End
expect "what comes to it is seen" "selected 'zz'"
from_here
rm -r "$w/home/t/z/b"
expect "a deleted folder closes" "/Home/t/z'" "active 'z'"
# The next window is not to be as large as this one was made.
finish_window() {
	sleep 0.2; wtype -M alt -k F4 -m alt; wait "$pid" 2>/dev/null
	printf '[window]\nwidth=960\nheight=600\n' >"$w/home/.local/state/dodo/banyan/state"
}
finish_window

mkdir -p "$w/home/t/z/b/c/d"
start "$w/plain-user" "$w/home/t/z/b/c/d"
expect "a deep folder" "folder 'd' ready"
super 1; sleep 0.5; key Left Left Left Left; sleep 0.3; key Right Right Right Right; sleep 0.5
from_here; : >"$w/home/t/new"; chmod 000 "$w/home/t"
expect "a folder on the way that may not be read any more: those after it close, and it is brought in sight" \
	"folder 't' failed" "active 't'" "row to "
chmod 755 "$w/home/t"
finish_window

start "$bin" "$w/home/gone"
expect "a folder that is not there says so" "folder 'gone' failed" "says 'This folder is no longer here'"
finish_window

start "$bin" "$w/home/.hidden/in"
expect "the way through a hidden folder stays open" "columns 'Home/.hidden/in'" "folder 'home' ready" "folder 'in' ready"
sleep 0.3
refuse "though the folder above does not list it" "columns 'Home'"
from_here; key Left Left
expect "and can be gone back" "active '.hidden'" "active 'Home'"
finish_window

start "$bin" "$w/home/many"
expect "300 folders" "folder 'many' ready: 300 files"
from_here
wtype -s 100 -P Down -s 3500 -p Down -s 50
sleep 0.5
passed=$(tail -n "+$((mark + 1))" "$w/out" | grep -c "selected 'folder ")
opened=$(tail -n "+$((mark + 1))" "$w/out" | grep -c "folder 'folder [0-9]*' ready")
last=$(tail -n "+$((mark + 1))" "$w/out" | grep "selected 'folder " | tail -n 1 | sed "s/.*selected '\(.*\)'/\1/")
if [ "$passed" -ge 30 ] && [ "$opened" -ge 1 ] && [ "$opened" -le 3 ]; then
	echo "PASS an arrow held down: $passed folders passed, $opened read" >>"$w/results"
else fail "an arrow held down: $passed folders passed, $opened read"; fi
expect "the last of them is open" "columns 'Home/many/$last'"

from_here; super 1
# Its frame takes a pixel on each side.
expect "a narrow window shows two columns" "room 498: 249 249"
from_here; super 2
expect "a wide one shows four" "room 1198: 300 300 299 299"
finish_window

# Columns of 300 pixels: Home, click, in, and nothing after 900.
one_click() { point "$1" "$2"; click; sleep 0.3; }
click_with() { wtype -M "$1" -s 900 -m "$1" & sleep 0.3; one_click "$2" "$3"; wait $!; }
start "$bin" "$w/home/click/in/f1"
expect "three columns" "columns 'Home/click/in'" "selected 'f1'"
super 3; sleep 0.5
from_here; one_click 1050 400
expect "a click after the last column selects nothing in that" "selected nothing" "status ''"
refuse "and closes none" "columns '"
key Home; sleep 0.2
from_here; click_with ctrl 450 500; click_with shift 450 500; one_click 450 47
refuse "below the files of a column, with Ctrl or Shift, or on its heading nothing is changed" "columns '"
refuse "nor selected" "selected"
from_here; one_click 450 500
expect "without them those after it close" "columns 'Home/click'" "selected nothing" "active 'click'"
from_here; wtype -s 50 -M alt -k Left -m alt -s 30
expect "back opens them" "columns 'Home/click/in'"
sleep 0.4; from_here; key Down
expect "and the keys are where the click was; a folder with nothing in it" "columns 'Home/click/none'" "says 'Folder is empty'"
sleep 0.3; from_here; one_click 750 300
expect "a click there brings the keys" "active 'none'"
from_here; one_click 150 500
expect "in the first column" "columns 'Home'" "active 'Home'"
finish_window

start "$bin" "$w/home/deep/1/2/3/4/5/6/7/8/9/10/11/12/13/14/15/16/17/18"
expect "no more than 16 columns, the last ones" "columns '3/4/5/6/7/8/9/10/11/12/13/14/15/16/17/18'"
from_here; mkdir "$w/home/deep/1/2/3/4/5/6/7/8/9/10/11/12/13/14/15/16/17/18/19"; sleep 0.4; key Home
expect "one more, and the first goes" "columns '4/5/6/7/8/9/10/11/12/13/14/15/16/17/18/19'"
gsettings set "$view" row-height 32
gsettings set "$view" striped-rows true
gsettings set "$view" column-headings false
sleep 0.5
ctrl minus; sleep 0.3; [ "$(gsettings get "$view" row-height)" = 28 ] || fail "Ctrl with - makes the rows of the columns smaller"
ctrl plus; sleep 0.3; ctrl plus; sleep 0.3; [ "$(gsettings get "$view" row-height)" = 32 ] || fail "and + larger, to 32"
from_here; key Left
expect "the settings of the view reach an open window" "active '17'"
if gsettings set "$view" row-height 57 2>/dev/null; then fail "a row of 57 is refused"; fi
finish 1
SESSION

run_session 150 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
