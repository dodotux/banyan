#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The toolbar and its settings, against docs/interface.md ("The window", "Settings and state"): in a session
# of its own (tests/session.sh), and what banyan did read from its debug lines. The toolbar follows
# `toolbar-items` and `toolbar-style` while the window is open, without what it does not know; a path that is
# being typed survives that; without the path in it Ctrl+L still takes one. The view options open with a
# click and write the settings.
#
# Not seen here: how it looks.
#
# Usage: tests/toolbar.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "toolbar.sh: usage: tests/toolbar.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=toolbar.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-toolbar.XXXXXX") || { echo "toolbar.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/a/b/c" "$home/a/long name" "$home/.config/labwc"
: >"$home/a/b/file"
# Super+1: the window in the corner of the screen, where the pointer finds its parts.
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
# The window without the sidebar: that has tests of its own (tests/sidebar.sh).
gsettings set org.dodotux.banyan sidebar false
h=$w/home

start "$bin" "$h/a/b/c"
expect "a toolbar at first" "toolbar icons back forward path views view-options" "folder 'c' ready"
refuse "the panels have their buttons elsewhere" "view-options preview"
super 1; sleep 0.3
set_bar() { gsettings set org.dodotux.banyan "$@"; }
from_here; set_bar toolbar-items "['show-hidden', 'later', 'path', 'space', 'path', 'space', 'back']"
expect "the toolbar is built from the settings, without what it does not know and without doubles" \
	"toolbar icons show-hidden path space space back"
from_here; set_bar toolbar-style text
expect "and shown as they say" "toolbar text show-hidden"
key Home; sleep 0.2
from_here; ctrl l; type "~/a/"; sleep 0.2
set_bar toolbar-style both
expect "while a path is being typed" "toolbar both "
sleep 0.2; type "b"; key Return
expect "it stays, with the keys" "path 'Home/a/b'"
from_here; set_bar toolbar-items "['view-options']"
expect "a toolbar without the path" "toolbar both view-options"
from_here; ctrl l; type "~/a"; key Return
expect "still takes one that is typed" "path as text '$h/a/b'" "path 'Home/a'"
set_bar toolbar-style icons; sleep 0.3
point 20 17; click; sleep 0.5
key Tab Return
expect_file "the view options are a click away, and write the settings" "$h/.config/glib-2.0/settings/keyfile" "sort-by='size'"
key Escape
from_here; key Home
expect "and once closed the keys go to the files" "selected 'b'"
set_bar toolbar-items "[]"
from_here; ctrl l; type "~"; key Return
expect "so they do with an empty toolbar" "path 'Home'"
gsettings reset org.dodotux.banyan toolbar-items

finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
