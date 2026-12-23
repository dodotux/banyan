#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Runs tests/test-style.c, the check of the colours, in a session of its own (tests/session.sh).
#
# Usage: tests/style.sh TEST_STYLE   TEST_STYLE: the program built from tests/test-style.c
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "style.sh: usage: tests/style.sh TEST_STYLE (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=style.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-style.XXXXXX") || { echo "style.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
cat >"$work/session.sh" <<'SESSION'
timeout 30 "$bin" --tap >"$w/out" 2>&1
echo $? >"$w/exit"
labwc --exit
SESSION
run_session 60 "$work/session.sh" || true
[ -f "$work/exit" ] || { echo "style.sh: the session did not finish" >&2; tail -n 15 "$work/labwc.log" >&2; exit 2; }
cat "$work/out"
[ "$(cat "$work/exit")" = 0 ]
