#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The folders above the first column, against docs/interface.md ("Keys"): in a session of its own
# (tests/session.sh), and what banyan did read from its debug lines. With 17 folders open the first ones
# are in no column, and still, when one of them gets another name, everything open goes on under it: the
# path, what comes to the disk, the way back; a stranger that takes the old name is none of it.
#
# Usage: tests/above.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "above.sh: usage: tests/above.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=above.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-above.XXXXXX") || { echo "above.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
d=1/2/3/4/5/6/7/8/9/10/11/12/13/14/15/16/17/18
mkdir -p "$home/top/$d" "$home/else"
export d

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
go() { from_here; wtype -s 50 -M ctrl -k l -m ctrl -s 50 "$1" -k Return -s 30; }

start "$bin" "$h/top/$d"
expect "a folder deeper than there are columns" "folder '18' ready"
sleep 0.3; from_here; mv "$h/top/1" "$h/top/one"
expect "a folder above the first column gets another name" "columns '"
mkdir -p "$h/top/$d"; : >"$h/top/$d/stranger"
: >"$h/top/one/${d#1/}/ours"
sleep 0.6; key End
expect "what comes to it is seen" "selected 'ours'"
refuse "what comes to a stranger of the old name is not" "stranger"
from_here; ctrl l
expect "and the path is the new one" "path as text '$h/top/one/${d#1/}'"
key Escape
from_here; mv "$h/top" "$h/upper"
expect "the same for one above that" "columns '"
go "~/else"
expect "away" "path 'Home/else'"
from_here; mv "$h/upper" "$h/uppermost"; sleep 0.3
wtype -s 50 -M alt -k Left -m alt -s 30
sleep 0.5; ctrl l
expect "and back to where it is by now" "path as text '$h/uppermost/one/${d#1/}'"
key Escape
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
