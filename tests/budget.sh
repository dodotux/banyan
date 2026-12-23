#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The budget of Banyan: memory is a condition of its design (CONTRIBUTING.md), so what it costs is
# measured on every build and compared with what is written down in tests/budget.tsv. In a session of its
# own (tests/session.sh), under the cairo renderer, one program at a time, three times over:
#   window       what a window on a small folder adds to an empty GTK window (budget-empty)
#   rows         what stays with the window once a list has had all the rows GTK makes for one (200, for
#                a folder of 250 files) and the window has gone back to the small folder: GTK's part of
#                every larger folder, paid once. The folders below are measured from there
#   folder-10k   what a folder of 10 000 files adds while it is open
#   after-10k    what is left of it once the window has gone back to the small folder
#   folder-100k  the same for 100 000 files
#   after-100k   what is left after the third visit to that folder: a leak would show here
# in KiB of USS, the memory that would come free if the process ended; the median of the three counts.
# Only what Banyan adds is judged: a new GTK that weighs more is not our growth. Also: CPU ticks in 10 s
# with nothing happening, how long the window stands still while 100 000 files are read (budget-stall),
# and the time to the first folder on the screen.
#
# malloc is told to ask for no huge pages. On AArch64 glibc asks for them by itself (since 2.43), and the
# kernel then fills 2 MiB where a few KiB are in use, at a moment of its own: the same Banyan weighed up
# to 2 MiB more or less from one second to the next. What the kernel adds that way is not judged here.
#
# Refused: more than 10 % over the number written down, or than SLACK KiB where 10 % is less (the same
# code measured again differs by up to that much); more than the goal, written down or not; any idle tick;
# a window that stands still for STALL_MS. An architecture with no numbers is said to be NOT compared.
# To accept a growth, put the printed lines into tests/budget.tsv and say in the commit what it buys.
#
# Usage: tests/budget.sh BANYAN BUDGET_EMPTY BUDGET_STALL [NUMBERS]
#        NUMBERS: the file to compare with (default: tests/budget.tsv)
# Exit: 0 within the budget, 1 over it, 2 could not measure, 77 skipped (a tool is missing, outside CI).
set -eu
export LC_ALL=C
export GLIBC_TUNABLES=glibc.malloc.hugetlb=0
SLACK=600
STALL_MS=100
usage() { echo "budget.sh: usage: tests/budget.sh BANYAN BUDGET_EMPTY BUDGET_STALL [NUMBERS]" >&2; exit 2; }
[ "$#" = 3 ] || [ "$#" = 4 ] || usage
for p in "$1" "$2" "$3"; do [ -x "$p" ] || usage; done
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
empty=$(full "$2")
stall=$(full "$3")
export empty stall
me=budget.sh
here=$(cd "$(dirname "$0")" && pwd)
numbers=${4:-$here/budget.tsv}
[ -f "$numbers" ] || { echo "budget.sh: no file $numbers" >&2; exit 2; }
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-budget.XXXXXX") || { echo "budget.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

mkdir -p "$work/root/9" "$work/root/10k" "$work/root/100k"
: >"$work/root/readme.txt"
: >"$work/root/photo.png"
fill() { (cd "$1" && seq -f 'Document number %g.txt' "$2" | tr '\n' '\0' | xargs -0 touch); }
fill "$work/root/9" 250
fill "$work/root/10k" 10000
fill "$work/root/100k" 100000

# What runs inside the session: "STATE NUMBER" lines in $w/numbers.
cat >"$work/session.sh" <<'SESSION'
set -u
: >"$w/numbers"
fail() { echo "$1" >"$w/failed"; kill "$pid" 2>/dev/null; labwc --exit; exit 0; }
uss() {
	n=$(awk '/^Private_/ { sum += $2 } END { print sum }' "/proc/$pid/smaps_rollup") || fail "cannot read the memory of $pid"
	echo "$1 $n" >>"$w/numbers"
}
pss() { awk -v s="$1" '/^Pss:/ { print s, $2 }' "/proc/$pid/smaps_rollup" >>"$w/numbers"; }
ticks() { awk '{ print $14 + $15 }' "/proc/$pid/stat"; }
# Starts from an empty log each time it is called.
start() { : >"$w/out"; G_MESSAGES_DEBUG=banyan "$@" >>"$w/out" 2>&1 & pid=$!; }
stop() { kill "$pid"; wait "$pid" 2>/dev/null; }
wait_for() {
	n=0
	until grep -qF -- "$1" "$w/out"; do
		n=$((n + 1))
		[ "$n" -le 400 ] && kill -0 "$pid" 2>/dev/null || fail "banyan did not say: $1"
		sleep 0.05
	done
}
key() { wtype -s 50 -k "$1" -s 30; }
go() { : >"$w/out"; key "$1"; wait_for "folder '$2' ready"; sleep "$3"; }
for run in 1 2 3; do
	start "$empty"; wait_for "window mapped"; sleep 1.5; uss empty; stop
	t=$(date +%s%N)
	start "$bin" "$w/root"
	until grep -qF "folder 'root' ready" "$w/out" || ! kill -0 "$pid"; do sleep 0.005; done
	echo "start-ms $((($(date +%s%N) - t) / 1000000))" >>"$w/numbers"
	wait_for "folder 'root' ready"; sleep 1.5; uss home; pss home-pss
	if [ "$run" = 1 ]; then before=$(ticks); sleep 10; echo "ticks $(($(ticks) - before))" >>"$w/numbers"; fi
	key Home
	go Right 9 1; go Left root 1; uss rows
	key Down
	go Right 10k 1.5; uss in-10k
	go Left root 1; uss out-10k
	key Down
	go Right 100k 1.5; uss in-100k
	go Left root 0.5; go Right 100k 0.5; go Left root 0.5; go Right 100k 0.5
	go Left root 1; uss out-100k
	stop
	timeout 30 "$stall" "$w/root/100k" >"$w/stall" 2>&1 || fail "budget-stall: $(tail -n 3 "$w/stall")"
	awk '$1 == "stall" { print "stall-ms", $2 / 1000; print "read-ms", $4 / 1000 }' "$w/stall" >>"$w/numbers"
done
: >"$w/done"
labwc --exit
SESSION

run_session 170 "$work/session.sh" && lrc=0 || lrc=$?
if [ ! -f "$work/done" ]; then
	echo "budget.sh: measured nothing: $(cat "$work/failed" 2>/dev/null || echo "the session did not finish (labwc exit $lrc)")" >&2
	tail -n 10 "$work/labwc.log" "$work/out" >&2
	exit 2
fi

# The middle one of the numbers of a state.
median() {
	v=$(awk -v s="$1" '$1 == s { print $2 }' "$work/numbers" | sort -n | awk '{ a[NR] = $1 } END { printf "%d", a[int((NR + 1) / 2)] }')
	case $v in '' | *[!0-9]*) echo "budget.sh: no number for $1" >&2; exit 2 ;; esac
	echo "$v"
}
empty_kb=$(median empty)
home=$(median home)
rows=$(median rows)
arch=$(uname -m)
thp=$(sed 's/.*\[\(.*\)\].*/\1/' /sys/kernel/mm/transparent_hugepage/enabled 2>/dev/null || echo unknown)
echo "$arch, renderer ${GSK_RENDERER:-cairo}, transparent huge pages: $thp"
echo "an empty GTK window $empty_kb KiB USS; Banyan $home KiB USS, $(median home-pss) KiB PSS; first folder after $(median start-ms) ms"

compared=0
# STATE KIB GOAL
judge() {
	was=$(awk -F '\t' -v a="$arch" -v s="$1" '$1 == a && $2 == s { print $3 }' "$numbers")
	printf '%s\t%s\t%s\n' "$arch" "$1" "$2" >>"$work/record"
	if [ "$2" -gt "$3" ]; then bad "$1: $2 KiB, over the goal of $3"; return 0; fi
	case $was in
	'') echo "     $1: $2 KiB, goal $3; NOT compared: no number for $arch"; return 0 ;;
	*[!0-9-]*) echo "budget.sh: $numbers: '$was' is not a number" >&2; exit 2 ;;
	esac
	compared=1
	limit=$((was + was / 10))
	[ "$limit" -ge $((was + SLACK)) ] || limit=$((was + SLACK))
	if [ "$2" -gt "$limit" ]; then bad "$1: $2 KiB, was $was: over the limit of $limit"
	else ok "$1: $2 KiB, was $was, limit $limit, goal $3"; fi
}
judge window $((home - empty_kb)) 4096
judge rows $((rows - home)) 1536
judge folder-10k $(($(median in-10k) - rows)) 4096
judge after-10k $(($(median out-10k) - rows)) 1024
judge folder-100k $(($(median in-100k) - rows)) 35840
judge after-100k $(($(median out-100k) - rows)) 5120
t=$(median ticks)
if [ "$t" = 0 ]; then ok "nothing happens, nothing runs: 0 ticks in 10 s"; else bad "$t CPU ticks in 10 s with nothing happening"; fi
t=$(median stall-ms)
if [ "$t" -lt "$STALL_MS" ]; then ok "reading 100 000 files ($(median read-ms) ms) holds the window for $t ms at most, goal 50"
else bad "reading 100 000 files holds the window for $t ms, goal 50, limit $STALL_MS"; fi
if [ "$failures" -gt 0 ] || [ "$compared" = 0 ]; then
	echo "--- lines for tests/budget.tsv"
	cat "$work/record"
fi
echo "== $failures failed"
[ "$failures" = 0 ]
