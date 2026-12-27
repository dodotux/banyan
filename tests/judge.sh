# shellcheck shell=sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Read (with .) by the tests of what the programs weigh (tests/budget.sh, tests/budget-space.sh). The caller sets $work, where the
# file "numbers" has a line "STATE NUMBER" for each time it was measured, $numbers, the file to compare with, $me, $arch and $SLACK, and has ok and
# bad to report with.
#
#   median STATE           the middle one of its numbers
#   judge STATE KIB GOAL   a check: no more than the goal, and than 10 % over what is written down, or $SLACK KiB
#   say_record             the lines for tests/budget.tsv, when a check has failed or nothing could be compared
: "${work:?}" "${numbers:?}" "${me:?}" "${arch:?}" "${SLACK:?}"
compared=0
median() {
	v=$(awk -v s="$1" '$1 == s { print $2 }' "$work/numbers" | sort -n | awk '{ a[NR] = $1 } END { printf "%d", a[int((NR + 1) / 2)] }')
	case $v in '' | *[!0-9]*) echo "$me: no number for $1" >&2; exit 2 ;; esac
	echo "$v"
}
judge() {
	was=$(awk -F '\t' -v a="$arch" -v s="$1" '$1 == a && $2 == s { print $3 }' "$numbers")
	printf '%s\t%s\t%s\n' "$arch" "$1" "$2" >>"$work/record"
	if [ "$2" -gt "$3" ]; then bad "$1: $2 KiB, over the goal of $3"; return 0; fi
	case $was in
	'') echo "     $1: $2 KiB, goal $3; NOT compared: no number for $arch"; return 0 ;;
	*[!0-9-]*) echo "$me: $numbers: '$was' is not a number" >&2; exit 2 ;;
	esac
	compared=1
	limit=$((was + was / 10))
	[ "$limit" -ge $((was + SLACK)) ] || limit=$((was + SLACK))
	if [ "$2" -gt "$limit" ]; then bad "$1: $2 KiB, was $was: over the limit of $limit"
	else ok "$1: $2 KiB, was $was, limit $limit, goal $3"; fi
}
say_record() {
	[ "${failures:?}" -gt 0 ] || [ "$compared" = 0 ] || return 0
	echo "--- lines for tests/budget.tsv"
	cat "$work/record"
}
