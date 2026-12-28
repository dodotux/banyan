#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Space, against docs/interface.md ("Keys", "The preview window"): Banyan and the preview window together, two processes on a session bus of
# their own (tests/session.sh), by the debug lines of both. Space shows the selected file, once however long it is held, and closes it; within a name that
# goes on it is a letter; an arrow in the preview moves the selection, and the picture with it; an arrow that is held down piles up no calls; Banyan
# goes on when the preview is killed, and closes it with its own window.
#
# Usage: tests/space.sh BANYAN PREVIEW NEW_PNG POINTER   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 4 ] && [ -x "$1" ] && [ -x "$2" ] && [ -x "$3" ] && [ -x "$4" ] || { echo "space.sh: usage: tests/space.sh BANYAN PREVIEW NEW_PNG POINTER" >&2; exit 2; }
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
preview=$(full "$2")
new_png=$(full "$3")
pointer=$(full "$4")
export pointer
me=space.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-space.XXXXXX") || { echo "space.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

h=$work/home
mkdir -p "$h/p/a reef/deep" "$h/many"
for n in "b.png" "my photo.png" "mypic.png" "z.png"; do "$new_png" "$h/p/$n" 400 300 || { echo "space.sh: cannot make a picture" >&2; exit 2; }; done
# Each takes longer to read than an arrow that is held down takes to go on.
"$new_png" "$h/many/m10.png" 3600 2400 || { echo "space.sh: cannot make a picture" >&2; exit 2; }
for i in $(seq 11 49); do cp "$h/many/m10.png" "$h/many/m$i.png"; done
# shellcheck source=tests/preview-service.sh
. "$here/preview-service.sh"

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
echo "WAYLAND_DISPLAY=$WAYLAND_DISPLAY" >"$w/display"
n_said() { tail -n "+$((mark + 1))" "$w/out" | grep -cF -- "$1"; }
gone() { expect "$1" "preview window gone"; sleep 0.4; }
gsettings set org.dodotux.banyan sidebar false
gsettings set org.dodotux.banyan view list

start "$bin" "$h/p/b.png"
expect "a window" "selected 'b.png'"
sleep 0.5; from_here; key space
expect "Space: the file in a window of its own" "preview window for" "picture of 'b.png'" "preview mapped"
expect "the next one is read ahead" "reads 'my photo.png'" "has the next one ready"
sleep 0.4; from_here; key Down
expect "an arrow there moves the selection here" "selected 'my photo.png'" "picture of 'my photo.png'"
from_here; key Right
expect "the one that points right too" "selected 'mypic.png'" "picture of 'mypic.png'"
from_here; key Up
expect "and back" "selected 'my photo.png'" "picture of 'my photo.png'" "reads 'b.png'"
# The window is larger than what is seen of it. That is 400 wide in the middle of the screen, over a window of 960 by 600; the row is left of it.
sleep 0.3; from_here; "$pointer" 1280 720 to 300 160 wait 60 to 260 162 wait 60 down up wait 60
expect "a click beside it is one on Banyan, and is followed" "selected 'b.png'" "picture of 'b.png'"
sleep 0.4; from_here; key space; gone "Space there closes it"
from_here; key space; expect "and once more opens it" "picture of 'b.png'" "preview mapped"
sleep 0.4; wlrctl window focus title:b.png; sleep 0.2; from_here; key Down
expect "with the keys there again" "selected 'my photo.png'" "picture of 'my photo.png'"
from_here; key space; gone "Space closes it"
from_here; key Up; sleep 0.4
expect "the keys are here again" "selected 'b.png'"
refuse "and nothing is shown for them" "preview window for"

from_here; wtype -s 50 -P space -s 1200 -p space -s 30; sleep 0.6
expect "Space that is held down" "preview mapped"
refuse "opens it once" "preview window gone"
[ "$(n_said "preview window for")" = 1 ] || fail "and asks once: $(n_said "preview window for")"
from_here; key Escape; gone "Escape closes it"

from_here; wtype -s 50 -d 10 "my " -s 30
expect "within a name it is a letter" "selected 'my photo.png'"
sleep 0.4; refuse "as long as a name goes on so" "preview window for"
sleep 1; from_here; wtype -s 50 -d 10 "myp " -s 30
expect "where none does it is Space" "selected 'mypic.png'" "picture of 'mypic.png'" "preview mapped"
sleep 0.4; from_here; key space; gone "and closes it"

sleep 1; from_here; key Home space
expect "a folder" "selected 'a reef'" "card of 'a reef'"
sleep 0.4; from_here; key Return
expect "Enter there goes into it here" "list 'a reef'" "selected 'deep'"
sleep 0.4; from_here; key Return; expect "a folder with nothing in it" "list 'deep'"
sleep 0.3; key space; sleep 0.3; key BackSpace; expect "Space there, and back" "selected 'deep'"
from_here; key space; expect "Space is Space again" "card of 'deep'" "preview mapped"
sleep 0.4; from_here; key space; gone "and closes it"
key BackSpace; sleep 0.4

from_here; key z space
expect "a file" "picture of 'z.png'"
sleep 0.4; from_here
kill -9 "$("$here/preview-pid.sh")"
gone "the preview is killed: Banyan hears of it"
kill -0 "$pid" 2>/dev/null || fail "and goes on"
# Until it is there the key is told here, again and again.
: >"$w/late"; from_here; wtype -s 50 -P space -s 1700 -p space -s 30
expect "and Space works as before" "picture of 'z.png'" "preview mapped"
rm "$w/late"; sleep 0.3; refuse "though it is held down until it comes" "preview window gone"
[ "$(n_said "preview window for")" = 1 ] || fail "and asked for once: $(n_said "preview window for")"
key space; sleep 0.5

ctrl 1; sleep 0.3; from_here; ctrl l; wtype -s 80 "$h/many" -k Return -s 30
expect "among icons" "in a row" "icons 'many'"
row=$(sed -n 's/.*DEBUG.* \([0-9]*\) in a row/\1/p' "$w/out" | tail -n 1)
sleep 0.5; key Home space; sleep 1; from_here; key Down
expect "the arrow down leads to the row below" "selected 'm$((10 + row)).png'" "picture of 'm$((10 + row)).png'"
from_here; key Right
expect "the one right to the next" "selected 'm$((11 + row)).png'"
sleep 0.4; key space; sleep 0.4; ctrl 2; sleep 0.4

key Home space; sleep 0.8; from_here
set --; for _ in $(seq 30); do set -- "$@" -k Down; done; wtype -s 50 "$@" -s 30
expect "an arrow that is held down: the one it stops at is shown" "picture of 'm40.png'"
# The one that was on its way, the last one, and the one after that.
n=$(tail -n "+$((mark + 1))" "$w/out" | sed "1,/selected 'm40.png'/d" | grep -c "reads 'm")
[ "$n" -le 3 ] || fail "and none waits behind it: $n"
sleep 0.4; from_here
gsettings set org.dodotux.banyan show-hidden true; sleep 0.4
refuse "what changes elsewhere asks for nothing" "preview window for"
key space; sleep 0.4
from_here; "$bin" "$h/p/z.png"
expect "a second window" "selected 'z.png'"
sleep 0.5; from_here; key space; expect "has the preview" "picture of 'z.png'" "preview mapped"
sleep 0.4; wlrctl window focus title:many; sleep 0.2; from_here; key space
expect "Space in the first one: it comes anew, over that" "another window asks" "picture of 'm40.png'" "preview mapped"
sleep 0.4; wlrctl window focus title:p; sleep 0.2; from_here; key space
expect "and back" "another window asks" "picture of 'z.png'" "preview mapped"
sleep 0.4; from_here; "$bin" "$h/p/z.png"; expect "a third window, at the same file" "selected 'z.png'"
sleep 0.5; from_here; key space
expect "Space there does not close it: it comes over that" "another window asks" "picture of 'z.png'" "preview mapped"
sleep 0.4; from_here; key space; sleep 0.6; refuse "once more, and it is closed" "preview mapped"
wlrctl window find title:z.png >/dev/null 2>&1 && fail "it is still there"
wtype -s 50 -M alt -k F4 -m alt -s 30; sleep 0.4
wlrctl window focus title:p; sleep 0.2; from_here; key space; expect "the one before has it again" "picture of 'z.png'" "preview mapped"
sleep 0.4; wlrctl window focus title:p; sleep 0.2; from_here; wtype -s 50 -M alt -k F4 -m alt -s 30; sleep 0.6
wlrctl window find title:z.png >/dev/null 2>&1 && fail "it is closed: the preview goes with it"
kill -0 "$pid" 2>/dev/null || fail "and the first window stays"
wlrctl window focus title:many; sleep 0.3; from_here; key space; expect "it has one too" "preview mapped"
sleep 0.4; wlrctl window focus title:many; sleep 0.2; wtype -s 50 -M alt -k F4 -m alt -s 30
n=0
while kill -0 "$pid" 2>/dev/null && [ "$n" -le 60 ]; do n=$((n + 1)); sleep 0.1; done
kill -0 "$pid" 2>/dev/null && fail "its window is closed: the process ends"
sleep 0.5; wlrctl window find title:m40.png >/dev/null 2>&1 && fail "and the preview with it"
echo "PASS its window is closed, and the preview with it" >>"$w/results"
: >"$w/done"
labwc --exit
SESSION

run_session 70 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of the output"; tail -n "${TAIL:-14}" "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
