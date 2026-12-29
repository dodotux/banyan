# shellcheck shell=sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Read (with .) by the script a test runs inside its session (run_session of tests/session.sh): keys, and
# what banyan said to its debug lines. Each step is one line in $w/results; the test prints them with
# report_steps. Needs $w and $bin.
#
#   start ARGS...                 banyan, its pid in $pid, what it says in $w/out
#   key KEY...   ctrl KEY         press them one after another
#   super KEY   type TEXT         a key of labwc's, given in the test's rc.xml; TEXT letter by letter
#   point X Y   click             the pointer goes there, from the corner of the screen; its left button
#   from_here                     what was said before is not looked at any more
#   expect LABEL TEXT...          within 5 s, or $patience tenths of one, banyan says each TEXT
#   expect_file LABEL FILE TEXT   within 5 s FILE holds the line TEXT
#   refuse LABEL TEXT             banyan has not said TEXT
#   fail LABEL                    ends the session
#   finish WINDOWS                close so many windows: banyan has to exit with 0

: "${w:?}" "${bin:?}"
: >"$w/out"
: >"$w/results"
mark=0
start() {
	mark=$(wc -l <"$w/out")
	G_MESSAGES_DEBUG=banyan "$@" >>"$w/out" 2>&1 &
	pid=$!
}
# Each wtype plugs in a keyboard of its own (-s: milliseconds): a key typed at once may come before
# banyan has learned of that keyboard, and one unplugged at once may take its key along.
key() { for k in "$@"; do wtype -s 50 -k "$k" -s 30; done; }
ctrl() { wtype -s 50 -M ctrl -k "$1" -m ctrl -s 30; }
super() { wtype -s 50 -M logo -k "$1" -m logo -s 30; }
type() { wtype -s 50 -d 10 "$1" -s 30; }
point() { wlrctl pointer move -9999 -9999; wlrctl pointer move "$1" "$2"; sleep 0.1; }
click() { wlrctl pointer click left; }
# Everything said from now on is an answer to what comes next.
from_here() { mark=$(wc -l <"$w/out"); }
said() { tail -n "+$((mark + 1))" "$w/out" | grep -qF -- "$1"; }
# Each step starts where the last one ended, so the first that fails is the last.
fail() {
	echo "FAIL $1" >>"$w/results"
	tail -n "+$((mark + 1))" "$w/out" | head -n 12 | sed 's/^/     | /' >>"$w/results"
	kill "$pid" 2>/dev/null
	: >"$w/done"
	labwc --exit
	exit 0
}
# LABEL TEXT...: within 5 s, or $patience tenths of one, banyan says each TEXT.
expect() {
	label=$1
	shift
	for text in "$@"; do
		n=0
		until said "$text"; do
			n=$((n + 1))
			if [ "$n" -gt "${patience:-50}" ] || ! kill -0 "$pid" 2>/dev/null; then
				fail "$label: banyan did not say: $text"
			fi
			sleep 0.1
		done
	done
	echo "PASS $label" >>"$w/results"
}
# LABEL FILE TEXT: within 5 s FILE holds the line TEXT.
expect_file() {
	n=0
	until grep -qxF -- "$3" "$2" 2>/dev/null; do
		n=$((n + 1))
		[ "$n" -le 50 ] || fail "$1: $(cat "$2" 2>&1)"
		sleep 0.1
	done
	echo "PASS $1" >>"$w/results"
}
refuse() {
	if said "$2"; then fail "$1: banyan said: $2"; fi
	echo "PASS $1" >>"$w/results"
}
finish() {
	while [ "$1" -gt 0 ]; do
		sleep 0.3
		wtype -M alt -k F4 -m alt
		set -- $(($1 - 1))
	done
	n=0
	while kill -0 "$pid" 2>/dev/null && [ "$n" -le 100 ]; do n=$((n + 1)); sleep 0.1; done
	if kill -0 "$pid" 2>/dev/null; then
		echo "FAIL the process exits with its last window: it is still there" >>"$w/results"
		kill "$pid"
		wait "$pid" || true
	else
		wait "$pid" && rc=0 || rc=$?
		if [ "$rc" = 0 ]; then echo "PASS the process exits with its last window" >>"$w/results"
		else echo "FAIL the process exits with its last window: exit $rc" >>"$w/results"; fi
	fi
	: >"$w/done"
	labwc --exit
}
