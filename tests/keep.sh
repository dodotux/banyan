#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# What the user keeps in the sidebar, against docs/interface.md ("The sidebar", "What it writes"): in a
# session of its own (tests/session.sh), with a mouse that can hold its button (tests/pointer.c), and what
# banyan did read from its debug lines, from its settings and from the bookmarks. A folder becomes a favorite
# or a place by its menu, by Ctrl+D and by dragging it; rows and headings are dragged to where they are to
# stand; a favorite is hidden here alone, or taken out for every program; a drag that ends nowhere changes nothing.
#
# Not seen here: how it looks.
#
# Usage: tests/keep.sh BANYAN FAKE_DISKS POINTER   BANYAN: the program to test; FAKE_DISKS, POINTER: built from
#        tests/fake-disks.c and tests/pointer.c
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 3 ] && [ -x "$1" ] && [ -f "$2" ] && [ -x "$3" ] || { echo "keep.sh: usage: tests/keep.sh BANYAN FAKE_DISKS POINTER" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
fake=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
hand=$(cd "$(dirname "$3")" && pwd)/$(basename "$3")
export fake hand
me=keep.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-keep.XXXXXX") || { echo "keep.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
export FAKE_DISKS="$work/disks"
mkdir -p "$home/one" "$home/two" "$home/odd#" "$home/.config/labwc" "$home/.config/gtk-3.0" "$work/data"
: >"$home/zfile"
printf 'file:///usr Usr\nno address\n' >"$home/.config/gtk-3.0/bookmarks"
printf 'a Data u1 connected %s\nb No u3 apart /x\n' "$work/data" >"$FAKE_DISKS"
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
keys=$h/.config/glib-2.0/settings/keyfile
marks=$h/.config/gtk-3.0/bookmarks
# The screen of the headless session.
hand() { "$hand" 1280 720 "$@" || fail "the pointer"; }
# X Y TO: what is at X, Y is dragged to TO down the sidebar.
drag() { from_here; hand to "$1" "$2" wait 60 down wait 60 to 60 "$3" wait 150 up wait 100; }
upper() { echo $(($(row "$1") - 9)); }
lower() { echo $(($(row "$1") + 9)); }

start env LD_PRELOAD="$fake" ASAN_OPTIONS=verify_asan_link_order=0 "$bin"
expect "the sidebar" "sidebar [places] Home [favorites] Usr [devices] System% Data% No!" "folder 'home' ready: 4 files"
super 1; sleep 0.4

# The rows of the first column: 33 + 28 + 4, each 24 high.
odd=77 one=101 two=125 file=149
point 260 $two; from_here; wlrctl pointer click right
expect "a folder has a menu" "menu of 'two'"
sleep 0.3; from_here; key Return
expect "which makes it a favorite" "[favorites] Usr two [devices]"
expect_file "after those there are" "$marks" "file://$h/two"
expect_file "and what is not understood there stays" "$marks" "no address"
point 260 $file; from_here; wlrctl pointer click right; sleep 0.4
refuse "a file has none yet" "menu of"
key Home; sleep 0.2; from_here; wtype -s 50 -M shift -k F10 -m shift -s 30
expect "the key opens it for the row with the focus" "menu of 'odd#'"
sleep 0.3; from_here; key Tab Return
expect "a folder can be a place too" "[places] Home odd# [favorites]"
sleep 0.2; key Home Down; sleep 0.3; from_here; ctrl d
expect "Ctrl+D makes the selected folder a favorite" "[favorites] Usr two one [devices]"

drag 260 $odd "$(upper Usr)"
expect "a folder is dragged to where it is to stand" "dropped: taken" "[favorites] odd# Usr"
expect_file "with its address written as addresses are" "$marks" "file://$h/odd%23"
from_here; menu odd#
from_here; key Tab Tab Return
expect "a place is taken out" "[places] Home [favorites]"
drag 60 "$(row one)" "$(upper two)"
expect "a favorite is dragged among them" "Usr one two [devices]"
drag 60 "$(row one)" "$(lower two)"
expect "and to the end" "Usr two one [devices]"
drag 60 "$(row two)" "$(upper Home)"
expect "one that is dragged to the places is there too" "[places] two Home [favorites]" "dropped: taken"
drag 60 "$(row Data)" "$(upper System)"
expect "a disk is dragged before another" "[devices] Data% System% No!"
expect_file "and stays so" "$keys" "sidebar-devices=['uuid:u1', 'system', 'uuid:u3']"
cp "$marks" "$w/marks"
drag 60 "$(row No)" "$(row Home)"
sleep 0.3; refuse "a disk that is not connected is no place" "dropped: taken"
drag 260 $one "$(row Data)"
sleep 0.3; refuse "and a folder no disk" "dropped: taken"
from_here; hand to 260 $one wait 60 down wait 60 to 700 400 wait 100 up wait 100
sleep 0.3
refuse "a folder let go over the files goes nowhere" "sidebar ["
cmp -s "$marks" "$w/marks" || fail "nor were the bookmarks written"
drag 60 "$(row "[devices]")" 6
expect "a heading takes its section along" "sidebar [devices] Data% System% No! [places]"
expect_file "which is remembered" "$keys" "sidebar-sections=['devices', 'places', 'favorites']"

menu Usr
from_here; key Tab Tab Tab Return
expect "a favorite is hidden" "[favorites] odd# two one"
expect_file "here alone" "$marks" "file:///usr Usr"
menu one
from_here; key Tab Tab Tab Return
expect "or taken out" "[favorites] odd# two"
sleep 0.2; if grep -q "/one\$" "$marks"; then fail "of the bookmarks: $(cat "$marks")"; fi
chmod 500 "$h/.config/gtk-3.0"; chmod 400 "$marks"
from_here; key Home Down; sleep 0.2; ctrl d; sleep 0.3
[ "$(id -u)" = 0 ] || expect "the window says when they cannot be written" "message 'Cannot change the favorites: "
chmod 700 "$h/.config/gtk-3.0"; chmod 600 "$marks"

# What was asked for last, and then the window is closed.
kill -STOP "$pid"; wtype -s 80 -M ctrl -k d -m ctrl -s 30 -M alt -k F4 -m alt -s 80; kill -CONT "$pid"
wait "$pid" 2>/dev/null
if grep -qx "file://$h/one" "$marks"; then echo "PASS what is asked for last is written before the program ends" >>"$w/results"
else fail "what is asked for last is written before the program ends: $(cat "$marks")"; fi
start env LD_PRELOAD="$fake" ASAN_OPTIONS=verify_asan_link_order=0 "$bin"
expect "a new window has it all" "sidebar [devices] Data% System% No! [places] two Home [favorites] odd# two one"
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
