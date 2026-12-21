#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The command line of docs/interface.md, with no display: --version prints "banyan <version>" and
# exits 0; --help exits 0; an unknown option exits 2; with no display to open, banyan exits 2 and says
# so. Run by meson test on the build tree and by tools/ci-build.sh on the installed program.
#
# Usage: tests/cli.sh BANYAN   BANYAN: the program to test
# Exit: 0 every check passed, 1 a check failed, 2 could not test.
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "cli.sh: usage: tests/cli.sh BANYAN (an executable)" >&2; exit 2; }
bin=$1
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-cli.XXXXXX") || { echo "cli.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
# Nothing to connect to: an empty runtime directory and no display variables.
mkdir -m 700 "$work/run"
nodisplay() { env -u WAYLAND_DISPLAY -u DISPLAY -u GDK_BACKEND XDG_RUNTIME_DIR="$work/run" "$@"; }

nodisplay "$bin" --version >"$work/out" 2>"$work/err" && rc=0 || rc=$?
if [ "$rc" = 0 ] && grep -Eqx 'banyan [0-9]+\.[0-9]+\.[0-9]+' "$work/out" && [ ! -s "$work/err" ]; then
	ok "--version prints the version, needs no display, exits 0"
else bad "--version (exit $rc): $(head -c 200 "$work/out" "$work/err" | tr '\n' ' ')"; fi

nodisplay "$bin" --help >"$work/out" 2>"$work/err" && rc=0 || rc=$?
if [ "$rc" = 0 ] && grep -q '^Usage:' "$work/out" && grep -q -- '--version' "$work/out"; then
	ok "--help prints the usage and the options, exits 0"
else bad "--help (exit $rc): $(head -c 200 "$work/out" "$work/err" | tr '\n' ' ')"; fi

nodisplay "$bin" --no-such-option >"$work/out" 2>"$work/err" && rc=0 || rc=$?
if [ "$rc" = 2 ] && grep -q 'no-such-option' "$work/err"; then
	ok "an unknown option is named and exits 2"
else bad "an unknown option (exit $rc): $(head -c 200 "$work/err" | tr '\n' ' ')"; fi

nodisplay "$bin" >"$work/out" 2>"$work/err" && rc=0 || rc=$?
if [ "$rc" = 2 ] && grep -q 'cannot open a display' "$work/err"; then
	ok "no display: says so and exits 2"
else bad "no display (exit $rc): $(head -c 300 "$work/err" | tr '\n' ' ')"; fi

echo "== $failures failed"
[ "$failures" = 0 ]
