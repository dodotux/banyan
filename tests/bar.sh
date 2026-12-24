#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# What stands around the columns, against docs/interface.md ("The window", "Keys", "Settings and state"): in
# a session of its own (tests/session.sh), keys typed with wtype, the pointer moved with wlrctl, and what
# banyan did read from its debug lines. The path follows the columns and leads back; Ctrl+L and a click on
# its empty part turn it into text, a double click there is the window's; a path that is typed is opened,
# one that is not there is refused and stays; a hidden file that is asked for is said to be one, and shown
# when hidden files are.
#
# Not seen here: how it looks.
#
# Usage: tests/bar.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "bar.sh: usage: tests/bar.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=bar.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-bar.XXXXXX") || { echo "bar.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/a/b/c" "$home/a/long name" "$home/.config/labwc"
: >"$home/.rc"
: >"$home/a/b/file"
: >"$home/z"
mkdir "$home/a/end "
ln -s nowhere "$home/lost"
# Super+1: the window in the corner of the screen, where the pointer finds its parts. Super+2: a small one.
cat >"$home/.config/labwc/rc.xml" <<'XML'
<labwc_config>
  <keyboard>
    <default/>
    <keybind key="W-1"><action name="ResizeTo" width="960" height="600"/><action name="MoveTo" x="0" y="0"/></keybind>
    <keybind key="W-2"><action name="ResizeTo" width="100" height="100"/></keybind>
  </keyboard>
</labwc_config>
XML

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
# The window without the sidebar: that has tests of its own (tests/sidebar.sh).
gsettings set org.dodotux.banyan sidebar false
h=$w/home

start "$bin" "$h/a/b/c"
expect "the path is the way of the columns" "path 'Home/a/b/c'" "folder 'c' ready"
super 1
expect "the status line: the files of the active column, and the disk" "status '0 items'" " free'"
from_here; key Left
expect "the active column changed: another number, one of them selected" "active 'b'" "status '2 items'" "status '1 selected'"
from_here; key Down
expect "a file ends the path before it" "selected 'file'" "path 'Home/a/b'"

from_here; ctrl l
expect "Ctrl+L turns the path into text" "path as text '$h/a/b'"
from_here; key Escape Up
expect "Escape gives it up, and the keys go to the files" "path as crumbs" "selected 'c'"
from_here; ctrl l; type "$h/a/none"; key Return
expect "a path that is not there is refused" "path refused: "
refuse "and stays to be put right" "path as crumbs"
from_here; type x
expect "until it is changed" "path no longer refused"
from_here; type y; sleep 0.2
refuse "once is enough" "path no longer refused"
from_here; ctrl a; type "~/a/long name"; key Return
expect "a path from the home folder" "path as crumbs" "path 'Home/a/long name'" "active 'long name'"
from_here; ctrl l; type "../b/c"; key Return
expect "a path from the open folder, not from where banyan was started" "path 'Home/a/b/c'"
from_here; ctrl l; type "file://$h/a/b/file"; key Return
expect "an address of a file: its folder, with it selected" "path 'Home/a/b'" "selected 'file'"

from_here; ctrl l; type "~/.rc"; key Return
expect "a hidden file: said so" "path 'Home'" "message '“.rc” is a hidden file'"
sleep 0.3
refuse "and what was selected there is not any more" "path 'Home/"
from_here; ctrl h
expect "Ctrl+H shows it, selected" "selected '.rc'"
ctrl h; sleep 0.3
from_here; key Home
expect "the first folder" "path 'Home/a'"
from_here; ctrl l; type "~/.rc"; key Return
expect "asked for once more" "message '“.rc” is a hidden file'"
sleep 0.3
refuse "with another folder open" "path 'Home/"
from_here; key Tab Return
expect "the button beside it does the same" "selected '.rc'"
expect_file "in the settings too" "$h/.config/glib-2.0/settings/keyfile" "show-hidden=true"

from_here; ctrl l; type "~/lost"; key Return
expect "a link whose target is missing is there" "selected 'lost'"
from_here; ctrl l; type "~/a/end "; key Return
expect "a name that ends with a space" "path 'Home/a/end '"
from_here; ctrl l; sleep 0.2; key Return; sleep 0.3
expect "is found again by the path it is given" "path as crumbs"
refuse "and not refused" "path refused"
long=$(printf '%0200d' 0); : >"$h/.$long"
gsettings set org.dodotux.banyan show-hidden false; sleep 0.3
from_here; ctrl l; type "~/.$long"; key Return
expect "one long word for a name" "message '“.0000"
sleep 0.4
refuse "does not make the window wider" "room 1"
from_here; key Down
expect "the message goes when the user goes on" "message gone"
finish_window() { sleep 0.2; wtype -M alt -k F4 -m alt; wait "$pid" 2>/dev/null; }
finish_window

start "$bin" "$h/a/b/c"
expect "another window" "path 'Home/a/b/c'" "folder 'c' ready"
super 1; sleep 0.3
# The first folder of the path, right of the two buttons.
from_here; point 88 17; click
expect "a click on a folder of the path goes there" "path 'Home'" "active 'Home'"
from_here; point 600 17; click
expect "a click on its empty part turns it into text" "path as text '$h'"
from_here; point 500 300; click
expect "a click beside gives that up" "path as crumbs"
from_here; point 600 17; click; click; sleep 0.6
expect "a double click there is the window's: it is maximized" "room 1278:"
refuse "and the path stays as it is" "path as text"
super 1; sleep 0.3

from_here; super 2
expect "the window does not get smaller than it can be used" "room 480: 240 240"
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
