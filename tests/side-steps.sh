# shellcheck shell=sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Read (with .) after tests/steps.sh by a session script that uses the sidebar of a window that stands in the
# corner of the screen, 960x600. A row is named as the debug line about them names it: "[places]" for a heading,
# "[places-]" for one that is folded; "top" for the name of the whole where that is a row for itself.
#
#   row NAME     prints how far down the middle of that row is
#   on NAME      the pointer goes there
#   visit NAME   a click on it;   menu NAME   its menu is open
#   go TEXT      types TEXT as the path

# The middle of the row of that name, by the last line about the rows: a heading is 28 high, a place 26.
# shellcheck disable=SC2154 # w is the test's
row() {
	awk -v want="$1" '/ sidebar (top )?\[/ { line = $0 }
		END { sub(/.* sidebar /, "", line); n = split(line, t, " "); y = 4
			for (i = 1; i <= n; i++) {
				high = t[i] ~ /^\[/ || t[i] == "top" ? 28 : 26; sub(/[!%]+$/, "", t[i])
				if (t[i] == want) { print int(y + high / 2); exit }
				y += high
			} }' "$w/out"
}
go() { from_here; ctrl l; type "$1"; key Return; }
on() { y=$(row "$1"); [ -n "$y" ] || fail "there is a row $1"; point 60 "$y"; }
visit() { on "$1"; from_here; click; }
menu() { on "$1"; from_here; wlrctl pointer click right; expect "a menu of $1" "sidebar menu of '"; sleep 0.3; }
