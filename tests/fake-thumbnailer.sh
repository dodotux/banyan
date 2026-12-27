#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# A thumbnailer that does what the first word in the file says; the second one is what it calls the file in
# $BWRAP_LOG. The picture it makes is $FAKE_PNG.
#
# Usage: fake-thumbnailer.sh INPUT OUTPUT SIZE
set -eu
read -r what name <"$1" || true
echo "begin $name $3" >>"$BWRAP_LOG"
case $what in
good) cp "$FAKE_PNG" "$2" ;;
slow) sleep 0.3; cp "$FAKE_PNG" "$2" ;;
big) cp "$FAKE_PNG.big" "$2" ;;
garbage) echo garbage >"$2" ;;
nothing) ;;
limits) sed -n 's/^Max \(address space\|data size\|file size\|core file size\)  *\([^ ]*\) .*/limit \1 \2/p' /proc/self/limits >>"$BWRAP_LOG"
	cp "$FAKE_PNG" "$2" ;;
pipe) mkfifo "$2" ;;
link) ln -s "$FAKE_PNG" "$2" ;;
folder) mkdir -p "$2/below" ;;
litter) echo part >"$2.part"; mkdir -p "${2%/*}/a/b"; echo part >"${2%/*}/a/b/part"; cp "$FAKE_PNG" "$2" ;;
litterhang) echo part >"$2.part"; exec sleep 60 ;;
goeson) # what it has begun writes on for a while when it is killed itself
	(i=0; while [ "$i" -lt 300 ]; do echo part >"$2.$i"; i=$((i + 1)); done) 2>/dev/null &
	echo "pid $$" >>"$BWRAP_LOG"; exec sleep 60 ;;
crash) kill -s KILL $$ ;;
hang) echo "pid $$" >>"$BWRAP_LOG"; exec sleep 60 ;;
esac
echo "end $name" >>"$BWRAP_LOG"
