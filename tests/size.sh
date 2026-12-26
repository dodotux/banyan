#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# How large a window is, against docs/interface.md ("The window", "Settings and state"): in sessions of its own
# (tests/session.sh), by banyan's debug lines. The first one is 1140 by 720; the next begins as large as the last one was
# made, while that is open and after it was closed, and maximized if that was; it has its size when it is no longer. A
# file that makes no sense, or that is of a larger screen, harms nothing.
#
# Usage: tests/size.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "size.sh: usage: tests/size.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=size.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-size.XXXXXX") || { echo "size.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

mkdir -p "$work/home/.config/labwc"
cat >"$work/home/.config/labwc/rc.xml" <<'XML'
<labwc_config>
  <keyboard>
    <default/>
    <keybind key="W-1"><action name="ResizeTo" width="900" height="500"/></keybind>
    <keybind key="W-2"><action name="ResizeTo" width="700" height="450"/></keybind>
    <keybind key="W-m"><action name="ToggleMaximize"/></keybind>
  </keyboard>
</labwc_config>
XML

# The columns tell how wide a window is: its frame takes a pixel on each side. The screen has 1280.
cat >"$work/start.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
state=$w/home/.local/state/dodo/banyan/state
gsettings set org.dodotux.banyan sidebar false
SESSION
{ cat "$work/start.sh"; cat <<'SESSION'
start "$bin"
expect "the first window" "room 1138:"
[ ! -e "$state" ] || fail "nothing is written while it is as it was"
sleep 0.4; from_here; super 1
expect "is made smaller" "window is 900 by 500" "room 898:"
from_here; "$bin"
expect "the next one is as large as that" "window mapped" "room 898:"
sleep 0.4; from_here; super 2
expect "and is made smaller still" "window is 700 by 450"
# The older one is closed.
wtype -M alt -k Tab -m alt; sleep 0.5; from_here; wtype -M alt -k F4 -m alt; sleep 0.6
from_here; "$bin"
expect "a window that is closed takes its size along" "window mapped" "room 698:"
finish 2
SESSION
} >"$work/first.sh"
{ cat "$work/start.sh"; cat <<'SESSION'
start "$bin"
expect "the next time it begins with that" "room $wide:"
sleep 0.4; from_here; super m
expect "it is maximized" "maximized" "room 1278:"
finish 1
SESSION
} >"$work/second.sh"
{ cat "$work/start.sh"; cat <<'SESSION'
start "$bin"
expect "and so it is the next time" "room 1278:"
sleep 0.4; from_here; super m
expect "with its size below that" "room $wide:"
finish 1
SESSION
} >"$work/third.sh"
{ cat "$work/start.sh"; cat <<'SESSION'
start "$bin"
expect "$what" "room $wide:"
finish 1
SESSION
} >"$work/other.sh"
: >"$work/all"
# SCRIPT WIDE: a session in which the columns have WIDE.
session() {
	export wide="$2"
	rm -rf "$work/run" "$work/done"
	run_session 60 "$work/$1.sh" || true
	report_steps
	cat "$work/out" >>"$work/all"
}
export own_state=yes what
state=$work/home/.local/state/dodo/banyan/state
is() { if grep -qx "$2" "$state"; then ok "$1"; else bad "$1: $(cat "$state")"; fi; }
session first 1138
is "the size is remembered that was given last" "width=700"
session second "$(($(sed -n 's/^width=//p' "$state") - 2))"
is "and that it was maximized" "maximized=true"
session third "$(($(sed -n 's/^width=//p' "$state") - 2))"
is "or not" "maximized=false"
printf '[window]\nwidth=-5\nheight=nonsense\nmaximized=7\n' >"$state"
what="a size that makes no sense is none" session other 1138
printf '[window]\nwidth=9000\nheight=8000\n' >"$state"
what="one of a larger screen is as large as this one" session other 1278
report_criticals "$work/all"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
