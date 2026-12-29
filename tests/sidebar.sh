#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The sidebar, against docs/interface.md ("The sidebar", "Settings and state", "Keys"): in a session of its
# own (tests/session.sh), with tests/fake-disks.c in place of the disks of the machine, and what banyan did
# read from its debug lines. A place is a click away and the way begins there; the row of the nearest one is
# marked; sections fold and rows are hidden, shown again and moved, and the settings remember it; bookmarks
# are followed; a disk is connected by a click, or the window says why not; it goes by its name
# everywhere, not by the folder it is connected at; one that goes away is said to be gone, and is there again
# when it comes back; the sidebar goes and comes with F9.
#
# Not seen here: how it looks.
#
# Usage: tests/sidebar.sh BANYAN FAKE_DISKS   BANYAN: the program to test; FAKE_DISKS: the library built from
#        tests/fake-disks.c
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 2 ] && [ -x "$1" ] && [ -f "$2" ] || { echo "sidebar.sh: usage: tests/sidebar.sh BANYAN FAKE_DISKS" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
fake=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
export fake
me=sidebar.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-sidebar.XXXXXX") || { echo "sidebar.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
export FAKE_DISKS="$work/disks"
mkdir -p "$home/Documents/deep/er" "$home/Downloads/in" "$home/late/one" "$home/.config/labwc" "$home/.config/gtk-3.0" \
	"$work/away/a/b" "$work/data/x/y" "$work/1f3d5-code/in"
# shellcheck disable=SC2016 # $HOME is xdg-user-dirs' own
printf 'XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_DOWNLOAD_DIR="$HOME/Downloads"\nXDG_MUSIC_DIR="$HOME/Music"\n' >"$home/.config/user-dirs.dirs"
printf 'file://%s/Documents/deep Deep\n' "$home" >"$home/.config/gtk-3.0/bookmarks"
printf 'a Data u1 connected %s\nb Away u2 apart %s\nc No u3 refused /x\nd Mute u4 silent /y\n' "$work/data" "$work/away" >"$FAKE_DISKS"
# Super+1: the window in the corner of the screen, where the pointer finds its rows.
cat >"$home/.config/labwc/rc.xml" <<'XML'
<labwc_config>
  <keyboard>
    <default/>
    <keybind key="W-1"><action name="ResizeTo" width="960" height="600"/><action name="MoveTo" x="0" y="0"/></keybind>
    <keybind key="W-u"><action name="Unfocus"/></keybind>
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
keys=$h/.config/glib-2.0/settings/keyfile
start env LD_PRELOAD="$fake" ASAN_OPTIONS=verify_asan_link_order=0 "$bin"
expect "three sections, without the folders that are not there" "here is 'Home'" \
	"sidebar [places] Home Documents Downloads [favorites] Deep [devices] System% Data% Away! No! Mute!"
super 1; sleep 0.3
visit Documents
expect "a click on a place goes there, and the way begins there" "columns 'Documents'" "path 'Documents'" "here is 'Documents'"
from_here; key Down
expect "the keys are with the files, and the nearest place is marked" "columns 'Documents/deep'" "here is 'Deep'"
go "~/Documents/deep/er"
expect "a path below goes on from there" "path 'Documents/deep/er'"
visit Deep
expect "a bookmark is a place too" "columns 'deep'"
from_here; mv "$h/Documents" "$h/Papers"
expect "a folder above it gets another name" "columns 'deep'"
from_here; ctrl l
expect "and it goes on there" "path as text '$h/Papers/deep'"
key Escape; sleep 0.3; from_here; super u; sleep 0.3; visit Deep
expect "a place that is not there is not shown, once the user comes back" "[places] Home Downloads [favorites] Deep"
super u; sleep 0.3; mv "$h/Papers" "$h/Documents"
visit Downloads
expect "places that were not there for a while are back" "[places] Home Documents Downloads [favorites] Deep [devices]"
go "$w/data/x/y"
expect "on another disk the way begins at its top" "path 'Data/x/y'" "here is 'Data'"
go "~/Downloads/in"
expect "at home it begins at home" "path 'Home/Downloads/in'" "here is 'Downloads'"

visit "[favorites]"
expect "a click on a heading folds its section" "Downloads [favorites-] [devices]"
expect_file "which is remembered" "$keys" "sidebar-folded=['favorites']"
visit "[favorites-]"
expect "and another unfolds it" "[favorites] Deep [devices]"

menu "[devices]"
from_here; key space; key Tab space; sleep 0.2
expect "what is in a section is hidden from its heading, one after the other" "[devices] Away! No! Mute!"
expect_file "as the settings say" "$keys" "sidebar-hidden=['system', 'uuid:u1']"
from_here; key space
expect "and shown again there" "[devices] Data% Away! No! Mute!"
key Escape; sleep 0.2
gsettings reset org.dodotux.banyan sidebar-hidden; sleep 0.2
menu Mute
from_here; key Tab Return
expect "a disk is moved" "[devices] System% Data% Away! Mute! No!"
menu Home
from_here; key Tab Return
expect "so is a place" "[places] Documents Home Downloads"
menu Home
from_here; key Tab Tab Tab Return
expect "and taken out" "[places] Documents Downloads"
menu "[places]"
key Tab Tab; from_here; key space
expect "and brought back where it is by default" "[places] Home Documents Downloads"
key Escape; sleep 0.2
menu "[places]"
from_here; key Tab Tab Tab Return
expect "a section is moved" "[favorites] Deep [places]"
gsettings set org.dodotux.banyan sidebar-sections "['devices', 'places']"
expect "the settings are followed while the window is open" "sidebar top [devices] System% Data% Away! Mute! No! [places]"
from_here; on top; click; sleep 0.3
refuse "the name of the whole is no heading then" "sidebar "
from_here; wlrctl pointer click right
expect "and has the menu of the sections" "sidebar menu of 'all'"
key Escape; sleep 0.2
gsettings reset org.dodotux.banyan sidebar-sections; gsettings reset org.dodotux.banyan sidebar-devices; sleep 0.3
point 60 580; from_here; wlrctl pointer click right
expect "beside the rows there is a menu of the sections" "sidebar menu of 'all'"
sleep 0.3; from_here; key Tab space
expect "which hides one" "Downloads [devices]"
from_here; key space
expect "and brings it back" "Downloads [favorites] Deep [devices]"
key Escape; sleep 0.2

from_here; printf 'file://%s/late Late\n' "$h" >>"$h/.config/gtk-3.0/bookmarks"
expect "a bookmark another program makes is there" "[favorites] Deep Late [devices]"
from_here; rm -r "$h/late"; : >"$h/.config/gtk-3.0/bookmarks.new"
timeout 10 "$bin" >/dev/null 2>&1; sleep 0.5; wtype -M alt -k F4 -m alt; sleep 0.3
expect "one whose folder is gone is seen to be, once the user comes back" "[favorites] Deep Late! [devices]"

visit No
expect "a disk that cannot be connected: the window says why" "message 'Connecting “No”…'" "message 'Cannot connect “No”: not today'"
visit Mute
expect "one that does not answer" "message 'Connecting “Mute”…'"
visit Downloads
expect "holds nobody" "columns 'Downloads'" "message gone"
visit Away
expect "a click connects a disk and goes there" "message 'Connecting “Away”…'" "columns 'Away'" "here is 'Away'"
from_here; key Down Right
expect "into it" "columns 'Away/a/b'"
cp "$FAKE_DISKS" "$w/disks.all"
from_here; grep -v Away "$w/disks.all" >"$FAKE_DISKS"
expect "a disk that goes away is said to be gone" "says '“Away” is not connected'" "columns 'Away'"
from_here; sed 's/apart/connected/' "$w/disks.all" >"$FAKE_DISKS"
expect "and when it is back it is as it was" "here is 'Away'" "columns 'Away/a'"
# "Try Again" stands at 320, 347: what is found by then is not the disk.
sed 's/apart/connected/' "$w/disks.all" >"$w/disks.back"
from_here; grep -v Away "$w/disks.all" >"$FAKE_DISKS"
expect "it goes and leaves an empty folder" "says '“Away” is not connected'"
rm -r "$w/away/a"; from_here; point 320 347; click
expect "whoever tries again finds that" "says 'Folder is empty'"
sleep 0.5; refuse "which is read, and done" "says 'Reading"
from_here; mkdir -p "$w/away/a/b"; cp "$w/disks.back" "$FAKE_DISKS"
expect "it is back" "here is 'Away'" "status '1 item"
from_here; grep -v Away "$w/disks.all" >"$FAKE_DISKS"
expect "it goes and leaves nothing" "says '“Away” is not connected'"
rm -r "$w/away"; from_here; point 320 347; click
expect "which is said too" "says 'This folder is no longer here'"
from_here; mkdir -p "$w/away/a/b"; cp "$w/disks.back" "$FAKE_DISKS"
expect "and that it is back is seen after all" "here is 'Away'" "folder 'away' ready: 1 files"
key Home; expect "what is in it" "columns 'Away/a'"
grep -v Away "$w/disks.all" >"$FAKE_DISKS"
expect "goes with it" "says '“Away” is not connected'"
from_here; key Left; sleep 0.8
refuse "and is not opened from the folder above" "/Away/a'"
cp "$w/disks.back" "$FAKE_DISKS"; sleep 0.3

visit Away
expect "the disk once more" "columns 'Away'"
sleep 0.3; from_here; ctrl 2; sleep 0.4; key Home
expect "in the list" "list 'Away'" "selected 'a'"
from_here; grep -v Away "$w/disks.all" >"$FAKE_DISKS"
expect "it goes" "says '“Away” is not connected'"
from_here; ctrl 1
expect "another view says so too" "icons 'Away'" "says '“Away” is not connected'"
from_here; ctrl 3
expect "and the columns" "columns 'Away'" "says '“Away” is not connected'"
from_here; ctrl 2
expect "and the first one" "list 'Away'" "says '“Away” is not connected'"
sleep 0.5; refuse "nothing is read in its place" "folder 'away' ready"
from_here; cp "$w/disks.back" "$FAKE_DISKS"
expect "back again, with what was selected there" "folder 'away' ready: 1 files" "selected 'a'"
from_here; ctrl 1; sleep 0.4; grep -v Away "$w/disks.all" >"$FAKE_DISKS"
expect "gone among the icons" "says '“Away” is not connected'"
from_here; ctrl 3; sleep 0.5; point 320 347; click
expect "trying again in a view that has read nothing yet" "folder 'away' ready: 1 files"
cp "$w/disks.back" "$FAKE_DISKS"; sleep 0.5

step() { from_here; wtype -s 50 -M alt -k "$1" -m alt -s 30; }
from_here; grep -v Away "$w/disks.all" >"$FAKE_DISKS"
expect "a folder of it is open when it goes" "says '“Away” is not connected'"
visit Downloads
expect "the user leaves" "path 'Downloads'"
cp "$w/disks.back" "$FAKE_DISKS"; sleep 0.5; step Left
expect "and it is back: so is the user" "path 'Away'"
sleep 0.5; refuse "without going further than that" "path 'Away/a'"
step Right
expect "and forward again" "path 'Downloads'"
grep -v Away "$w/disks.all" >"$FAKE_DISKS"; sleep 0.3; rm -r "$w/away"; step Left
expect "back to a disk that is not there" "path 'Away'" "says 'This folder is no longer here'"
sleep 0.3; step Left; sleep 0.3
mkdir -p "$w/away/a/b"; cp "$w/disks.back" "$FAKE_DISKS"; sleep 0.5; step Right
expect "which is no deleted folder: once it is there it is a step as before" "path 'Away'"
sleep 0.3
from_here; ctrl 2; sleep 0.3; key Home Return
expect "a folder of it in the list" "path 'Away/a'"
sleep 0.3; from_here; rm -r "$w/away/a"
expect "deleted while the disk is there" "says 'This folder is no longer here'"
step Left
expect "back once more" "path 'Away'"
sleep 0.3; refuse "that one is no step" "steps: back, forward"
mkdir -p "$w/away/a/b"; ctrl 3; sleep 0.3

# The system tells of a disk a moment after it is connected, and the folder is open by then.
{ cat "$w/disks.back"; printf 'e Slow u5 late %s\nf Locked u6 denied /z\n' "$w/1f3d5-code"; } >"$FAKE_DISKS"
expect "two more disks" "Mute! Slow! Locked!"
visit Slow
expect "a disk whose name comes late" "columns '1f3d5-code'" "columns 'Slow'" "path 'Slow'" "here is 'Slow'"
wlrctl toplevel find title:Slow || fail "the window is called by it too"
from_here; key Down Right
expect "and so is the way on" "path 'Slow/in'"
visit Locked
expect "the password was not given: no more is said than that" "message '“Locked” was not connected'"

from_here; key F9
expect "F9 takes the sidebar away" "panels stand: 0 0 0"
from_here; key F9
expect "and brings it back" "panels stand: 190 0 0"
visit Downloads
expect "a place again" "columns 'Downloads'"
wtype -s 50 -M shift -k ISO_Left_Tab -m shift -s 30; from_here; key Up Return
expect "Shift+Tab goes from the files to the row the user is in, the arrows from there" "columns 'Documents'"
wtype -s 50 -M shift -k ISO_Left_Tab -m shift -s 30
from_here; key F9; sleep 0.4; key Home Down
expect "the keys go to the files when the sidebar goes" "selected 'deep'"
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
