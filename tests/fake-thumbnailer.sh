#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# A thumbnailer that does what the first word in the file says; the second one is what it calls the file in
# $BWRAP_LOG. The picture it makes is $FAKE_PNG. "pid" there is the process Banyan has begun, the shell around this one, and
# "own" this one itself.
#
# Usage: fake-thumbnailer.sh INPUT OUTPUT SIZE
set -eu
read -r what name <"$1" || true
echo "begin $name $3" >>"$BWRAP_LOG"
case $what in
good) cp "$FAKE_PNG" "$2" ;;
slower) sleep 1; cp "$FAKE_PNG" "$2" ;;
slow) sleep 0.3; cp "$FAKE_PNG" "$2" ;;
large) cp "$FAKE_PNG.big" "$2" ;; # as large as asked for
small) [ "$3" -le 1024 ] || exit 1; cp "$FAKE_PNG" "$2" ;;
big) cp "$FAKE_PNG.big" "$2" ;;
garbage) echo garbage >"$2" ;;
nothing) ;;
limits) sed -n 's/^Max \(address space\|data size\|file size\|core file size\)  *\([^ ]*\) .*/limit \1 \2/p' /proc/self/limits >>"$BWRAP_LOG"
	cp "$FAKE_PNG" "$2" ;;
pipe) mkfifo "$2" ;;
folder) mkdir -p "$2/below" ;;
litter) echo part >"$2.part"; mkdir -p "${2%/*}/a/b"; echo part >"${2%/*}/a/b/part"; cp "$FAKE_PNG" "$2" ;;
shut) mkdir -p "${2%/*}/a/b"; echo part >"${2%/*}/a/b/part"; chmod 500 "${2%/*}/a/b"; cp "$FAKE_PNG" "$2" ;;
late) cp "$FAKE_PNG" "$2"; exit 1 ;;
trickle) # it holds on to its output, and what it has begun does so when it is killed itself
	printf "own %s\npid %s\n" $$ "$PPID" >>"$BWRAP_LOG"; { echo part; exec sleep 5; } >"/proc/$PPID/fd/1" ;;
flood) # past its own output, and with no end
	printf "own %s\npid %s\n" $$ "$PPID" >>"$BWRAP_LOG"; exec cat /dev/zero >"/proc/$PPID/fd/1" ;;
litterhang) echo part >"$2.part"; exec sleep 5 ;;
crash) kill -s KILL $$ ;;
hang) printf "own %s\npid %s\n" $$ "$PPID" >>"$BWRAP_LOG"; exec sleep 5 ;;
esac
echo "end $name" >>"$BWRAP_LOG"
