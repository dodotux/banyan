#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The order of a folder where the folder itself is told of nothing, against docs/interface.md ("The order of
# a folder"): in a session of its own (tests/session.sh), by banyan's debug lines. Sorted by time, a folder
# finds its new place as soon as something is put into it while it is open beside, and one that is not
# open when the user comes back to the window.
#
# Usage: tests/order.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "order.sh: usage: tests/order.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=order.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-order.XXXXXX") || { echo "order.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

mkdir -p "$work/home/all/a" "$work/home/all/b" "$work/home/all/c" "$work/home/all/d" "$work/home/other"
# The newest first: a, b, c, d.
touch -d 2020-01-04 "$work/home/all/a"
touch -d 2020-01-03 "$work/home/all/b"
touch -d 2020-01-02 "$work/home/all/c"
touch -d 2020-01-01 "$work/home/all/d"

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
gsettings set org.dodotux.banyan sidebar false
gsettings set org.dodotux.banyan sort-by modified
gsettings set org.dodotux.banyan sort-reversed true
start "$bin" "$w/home/all/c"
expect "a folder in one that goes by time" "folder 'all' ready" "folder 'c' ready"
sleep 0.3; key Left; sleep 0.3
from_here; key Down
expect "it is the last but one" "selected 'd'"
key Up; sleep 0.5
: >"$w/home/all/c/new"; sleep 0.8
from_here; key Down
expect "something put into it makes it the first" "selected 'a'"

: >"$w/home/all/d/new"; sleep 0.4
from_here; timeout 10 "$bin" "$w/home/other" >/dev/null 2>&1
expect "another window" "folder 'other' ready"
# A folder where much has changed just now is looked at every 2 s at most.
sleep 0.4; wtype -M alt -k F4 -m alt; sleep 2.5
from_here; key Home
expect "back in the first one a folder that is not open is where it belongs" "selected 'd'"
finish 1
SESSION

run_session 60 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
