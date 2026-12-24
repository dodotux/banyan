#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Back and forward, against docs/interface.md ("Keys"): in a session of its own (tests/session.sh), keys typed
# with wtype, the side buttons of a mouse with wlrctl, and what banyan did read from its debug lines. Alt+Left
# leads to the folder before, with what was selected there and as far down the list as it was, Alt+Right to
# the next; folders passed with the arrows are one step; a folder that got another name meanwhile is found
# under it, and one that was deleted while it was open is no step.
#
# Usage: tests/history.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "history.sh: usage: tests/history.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=history.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-history.XXXXXX") || { echo "history.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/long/deep" "$home/walk/1" "$home/walk/2" "$home/walk/3" "$home/walk/4" "$home/z" "$home/.config/labwc"
(cd "$home/long" && seq -f 'file %03g' 300 | tr '\n' '\0' | xargs -0 touch)
# Super+1: the window in the corner of the screen, where the pointer finds it.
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
alt() { wtype -s 50 -M alt -k "$1" -m alt -s 30; }
# So a step is seen to change nothing: the path is said only when it is another one.
go() { from_here; ctrl l; type "$1"; key Return; }

start "$bin" "$h/long"
expect "a long folder" "folder 'long' ready: 301 files"
super 1; sleep 0.3
from_here; alt Left; sleep 0.3
refuse "there is nothing before the first folder" "path '"
from_here; key End; sleep 0.2; key Up Up
expect "a file at its end" "selected 'file 298'"
go "~/z"
expect "another folder" "path 'Home/z'"
from_here; alt Left
expect "Alt+Left leads back" "path 'Home/long'"
sleep 0.5
from_here; key Down
expect "to the file that was selected" "selected 'file 299'"
from_here; alt Right
expect "Alt+Right leads forward" "path 'Home/z'"
from_here; alt Right; sleep 0.3
refuse "and no further than the last" "path '"

# The list scrolled away from what is selected in it: that is how it is found again.
from_here; alt Left
expect "back in the long folder" "path 'Home/long'"
sleep 0.5; from_here; key Home
expect "at its beginning" "selected 'deep'" "says 'Folder is empty'"
sleep 0.5; point 500 300; n=0
while [ "$n" -lt 20 ]; do wlrctl pointer scroll 60 0; n=$((n + 1)); done
sleep 0.3
# The text of the path takes the keys and gives them back: the list stays where it is.
ctrl l; sleep 0.3; key Escape; sleep 0.3
go "~/z"
expect "and away from it once more" "path 'Home/z'"
from_here; point 500 300; wlrctl pointer click side
expect "the side button of the mouse leads back too" "path 'Home/long" "folder 'long' ready"
sleep 0.5
# Each column says so; how far a wheel goes is GTK's affair.
far=$(tail -n "+$((mark + 1))" "$w/out" | sed -n 's/.*scrolled back to \([0-9]*\)$/\1/p' | sort -n | tail -n 1)
if [ "${far:-0}" -ge 1000 ]; then echo "PASS as far down the list as it was" >>"$w/results"
else fail "as far down the list as it was: ${far:-not at all}"; fi
from_here; wlrctl pointer click extra
expect "and the other one forward" "path 'Home/z'"

go "~/walk"
expect "four folders" "path 'Home/walk'" "folder 'walk' ready: 4 files"
from_here; key Home Down Down Down
expect "passed with the arrows" "path 'Home/walk/1'" "path 'Home/walk/4'"
sleep 0.3
from_here; alt Left
expect "are one step" "path 'Home/walk'"
refuse "none of them comes back" "path 'Home/walk/"

mv "$h/z" "$h/zoo"
sleep 0.5
from_here; alt Left
expect "a folder with another name is found under it" "path 'Home/zoo'"
go "~/walk/3"
expect "a folder is open" "path 'Home/walk/3'"
from_here; rmdir "$h/walk/3"
expect "and is deleted" "path 'Home/walk'"
from_here; alt Left
expect "that is no step" "path 'Home/zoo'"
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
