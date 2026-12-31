#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The preview window while nobody takes the sound, against docs/interface.md ("Sound and films"): a sound server of its own, that plays into nothing,
# is stopped (SIGSTOP), as headphones that are there and do not answer. What plays goes on and the window says that there is no sound; another file
# is shown at once, the window is closed and opened again by the same process; and when the server goes on the sound is there again. So it is
# after one server has gone and another has come. With a server that is well each film is heard, also one whose sound ends before its picture or begins
# after it, and the one that comes next.
#
# Usage: tests/silent.sh PREVIEW ASK_PREVIEW NEW_FILM   PREVIEW: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 3 ] && [ -x "$1" ] && [ -x "$2" ] && [ -x "$3" ] || { echo "silent.sh: usage: tests/silent.sh PREVIEW ASK_PREVIEW NEW_FILM" >&2; exit 2; }
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
ask=$(full "$2")
new_film=$(full "$3")
export ask
me=silent.sh
here=$(cd "$(dirname "$0")" && pwd)
also="pulseaudio parec"
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-silent.XXXXXX") || { echo "silent.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

mkdir -p "$work/home/f/isles"
# A minute of nothing in a WAV file: 480000 samples, 8000 a second, of 8 bits.
for name in tide surf; do
	{ printf 'RIFF\044\123\007\000WAVEfmt \020\000\000\000\001\000\001\000\100\037\000\000\100\037\000\000\001\000\010\000data\000\123\007\000'
		head -c 480000 /dev/zero | tr '\000' '\200'; } >"$work/home/f/$name.wav"
done
# The picture lasts for 20 s; the tone all the time, for the first two, or from the fifth on: one that begins sooner is not told of beforehand.
for film in "whole 0 20000" "short 0 2000" "late 5000 8000"; do
	# shellcheck disable=SC2086 # three words
	set -- $film
	"$new_film" "$work/home/f/$1.webm" 20000 "$2" "$3" || { echo "silent.sh: cannot make a film" >&2; exit 2; }
done
# shellcheck source=tests/preview-service.sh
. "$here/preview-service.sh"

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
f=$w/home/f
serve() {
	pulseaudio -n --daemonize=no --use-pid-file=no --exit-idle-time=-1 --realtime=no --high-priority=no \
		-L "module-native-protocol-unix auth-anonymous=1 socket=$w/pulse" -L "module-null-sink sink_name=nowhere norewinds=1" >"$w/pulse.log" 2>&1 &
	server=$!
}
serve
# Stopped or not, and wherever this ends.
trap 'kill -KILL "$server" 2>/dev/null' EXIT
{ echo "WAYLAND_DISPLAY=$WAYLAND_DISPLAY"; echo "export PULSE_SERVER=unix:$w/pulse"; } >"$w/display"
mkfifo "$w/in"
"$ask" <"$w/in" >>"$w/out" 2>&1 &
pid=$!
exec 3>"$w/in"
show() { from_here; echo "show file://$f/$1" >&3; }
is_there() { "$here/preview-pid.sh"; }
# LABEL: within 5 s there is something to hear.
expect_heard() {
	n=0
	until [ "$(PULSE_SERVER=unix:$w/pulse timeout 0.4 parec -d nowhere.monitor --raw --latency-msec=20 2>/dev/null | tr -d '\000' | head -c 1000 | wc -c)" = 1000 ]; do
		n=$((n + 1)); [ "$n" -le 12 ] || fail "$1: nothing is heard"
	done
	echo "PASS $1" >>"$w/results"
}
n=0
until [ -S "$w/pulse" ]; do
	n=$((n + 1)); [ "$n" -le 50 ] || fail "the sound server of the test: $(tail -n 3 "$w/pulse.log")"
	sleep 0.1
done

show short.webm
expect "a film whose sound is shorter than its picture" "plays a film"
expect_heard "is heard"
sleep 3; show whole.webm
expect "another one after its sound has ended" "plays a film"
expect_heard "is heard too"
show late.webm
expect "one whose sound begins later" "plays a film"
sleep 0.5; key p; sleep 0.3; key p; sleep 4.5
expect_heard "is heard then, though it stood still before"
show whole.webm
expect "and one more" "plays a film"
expect_heard "is heard"
from_here; kill -KILL "$server"; rm -f "$w/pulse"
expect "the server is gone: the window says so" "says there is no sound"
serve
expect "there is another one: the window says no more of it" "says no more of the sound"
expect_heard "the same film is heard again"
refuse "with nothing opened anew" "plays no more"
show tide.wav
expect "a sound is played" "plays a sound" "card of 'tide.wav'"
its=$(is_there)
sleep 3
refuse "and somebody takes it" "nobody takes the sound"
from_here; kill -STOP "$server"
expect "nobody takes it any more: the window says so" "says there is no sound"
patience=20
show isles
expect "another file is there at once" "plays no more" "card of 'isles'" "says no more of the sound"
show surf.wav
expect "another sound begins with nobody to take it" "plays a sound" "card of 'surf.wav'"
patience=50
expect "and the window says so again" "says there is no sound"
patience=20
from_here; echo close >&3
expect "it is closed at once" "visible no"
show tide.wav
expect "and opened again" "plays a sound" "preview mapped"
patience=50
expect "with no sound still" "says there is no sound"
[ "$(is_there)" = "$its" ] || fail "by the process that was there"
echo "PASS by the process that was there" >>"$w/results"
from_here; kill -CONT "$server"
expect "the sound is taken again: the window says no more of it" "says no more of the sound"
sleep 2.5
refuse "and it stays so" "says there is no sound"
from_here; kill -STOP "$server"; sleep 3; kill -CONT "$server"
expect "once more in the middle" "says there is no sound" "says no more of the sound"
sleep 2.5
[ "$(tail -n "+$((mark + 1))" "$w/out" | grep -cF "says there is no sound")" = 1 ] || fail "it comes back once and for all"
echo "PASS it comes back once and for all" >>"$w/results"
from_here; echo close >&3
expect "it is closed" "visible no"
exec 3>&-
kill "$server"
n=0; while [ -n "$(is_there)" ] && [ "$n" -lt 150 ]; do n=$((n + 1)); sleep 0.1; done
[ -z "$(is_there)" ] || fail "its process ends"
echo "PASS its process ends" >>"$w/results"
: >"$w/done"
labwc --exit
SESSION

run_session 110 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of the output"; tail -n "${TAIL:-14}" "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
