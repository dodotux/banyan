#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Thumbnails in the window, against docs/interface.md ("Thumbnails"): in a session of its own (tests/session.sh), by
# banyan's debug lines and by what the thumbnailer was asked for (tests/fake-thumbnailer.sh, in the sandbox that
# tests/fake-bwrap is). Of a folder of a thousand pictures those in sight have one made and no others; on the way back
# they are there; a picture that is written anew has a new one; they go with the folder. In the list from a row of 36
# pixels on, in the columns never; and as the settings say.
#
# Usage: tests/pictures.sh BANYAN NEW_PNG   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 2 ] && [ -x "$1" ] && [ -x "$2" ] || { echo "pictures.sh: usage: tests/pictures.sh BANYAN NEW_PNG" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
new_png=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
me=pictures.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlr-randr
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-pictures.XXXXXX") || { echo "pictures.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/pics" "$home/texts" "$home/.local/share/thumbnailers" "$work/tmp"
for i in $(seq -w 1 1000); do echo "good p$i" >"$home/pics/p$i.jpg"; done
for i in $(seq 1 60); do echo "good text" >"$home/texts/t$i.txt"; done
touch -d 2026-01-02 "$home"/pics/* "$home"/texts/*
ln -s pics/p0001.jpg "$home/link"
printf '[Thumbnailer Entry]\nExec=%s/fake-thumbnailer.sh %%i %%o %%s\nMimeType=image/jpeg;text/plain;\n' "$here" \
	>"$home/.local/share/thumbnailers/a-fake.thumbnailer"
export BWRAP_LOG="$work/log" FAKE_PNG="$work/fake.png" TMPDIR="$work/tmp" PATH="$here/fake-bwrap:$PATH"
: >"$BWRAP_LOG"
"$new_png" "$FAKE_PNG" 128 96 || { echo "pictures.sh: cannot make a picture" >&2; exit 2; }

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
view=org.dodotux.banyan.view:/org/dodotux/banyan/views
runs() { grep -c '^run' "$BWRAP_LOG"; }
# Until no thumbnail was made for a while; the number of all in $n_runs.
settle() {
	n_runs=-1
	while [ "$n_runs" != "$(runs)" ]; do n_runs=$(runs); sleep 0.7; done
}
# LABEL LEAST MOST: so many were made since $before.
made() {
	settle
	n=$((n_runs - before))
	before=$n_runs
	[ "$n" -ge "$2" ] && [ "$n" -le "$3" ] || fail "$1: $n made, not $2 to $3"
	echo "PASS $1" >>"$w/results"
}
go() { from_here; ctrl l; wtype -s 80 "$1" -k Return -s 30; }
gsettings set org.dodotux.banyan sidebar false
gsettings set org.dodotux.banyan view icons
# Large ones: a thumbnailer for each of many small ones would take the processors from the tests beside this one.
gsettings set $view/icons/ icon-size 128
before=0

start "$bin" "$h/texts"
expect "a folder of texts" "folder 'texts' ready"
made "asks nobody" 0 0
go "~/pics"
expect "a folder of pictures: the first one has a thumbnail" "thumbnail of '$h/pics/p0001.jpg'"
# Five in a row, and three or four rows in the window.
made "those in sight are made, and no others" 12 25
from_here; key End
expect "at its end the last one has" "thumbnail of '$h/pics/p1000.jpg'"
made "with those beside it, and none on the way" 11 25
from_here; key Home; sleep 0.6
refuse "back at the beginning they are there" "thumbnail of"
made "without being made again" 0 0
from_here; echo "good anew" >"$h/pics/p0002.jpg"
expect "a picture that is written has a new one" "thumbnail of '$h/pics/p0002.jpg'"
made "once" 1 1
grep -q '^begin anew' "$BWRAP_LOG" || fail "and that is of the new picture"
grep '^begin' "$BWRAP_LOG" | grep -qv ' 256$' && fail "each of them 256 pixels large"
# As a browser does it: under another name until it is whole.
from_here; echo "good whole" >"$h/pics/p0000.crdownload"
expect "a file that nobody makes a thumbnail of" "status '1001 items'"
sleep 2.5; from_here; mv "$h/pics/p0000.crdownload" "$h/pics/p0000.jpg"
expect "has one when it is called a picture" "thumbnail of '$h/pics/p0000.jpg'"
from_here; mv "$h/pics/p0000.jpg" "$h/pics/p0000b.jpg"
expect "one that is called something else keeps its picture" "'p0000b.jpg' as it was" "thumbnail of '$h/pics/p0000b.jpg'"
rm "$h/pics/p0000b.jpg"; made "both made once" 2 2
# Two of one moment, as from an archive: only their sizes differ.
from_here; echo "good early" >"$h/pics/p0000c.jpg"; echo "good much-later" >"$h/pics/p0000d.jpg"
touch -d 2026-01-02 "$h/pics/p0000c.jpg" "$h/pics/p0000d.jpg"
expect "two pictures" "thumbnail of '$h/pics/p0000c.jpg'" "thumbnail of '$h/pics/p0000d.jpg'"
sleep 0.4; from_here; mv "$h/pics/p0000d.jpg" "$h/pics/p0000c.jpg"
expect "one that takes the place of the other is not shown with its picture" "thumbnail of '$h/pics/p0000c.jpg'"
rm "$h/pics/p0000c.jpg"; made "each made once, and the one again by its new name" 3 3
from_here; gsettings set $view/icons/ icon-size 256
expect "the smaller picture stays until the larger one has come" "'p0001.jpg' as it was"
expect "among the largest icons" "thumbnail of '$h/pics/p0001.jpg'"
settle; before=$n_runs
grep -q '^begin p0001 512$' "$BWRAP_LOG" || fail "they are made larger"
gsettings set $view/icons/ icon-size 128; sleep 0.4

# On a screen of another scale, without anything done to the files: 176 pixels are 264 then.
gsettings set $view/icons/ icon-size 176; gsettings set org.dodotux.banyan preview-pane true; settle; sleep 0.4
from_here; wlr-randr --output HEADLESS-1 --scale 1.5
expect "on another screen they are made for that, whichever are in sight" "jpg' as it was" "thumbnail of '$h/pics/p000" "preview wants a picture"
wlr-randr --output HEADLESS-1 --scale 1; sleep 0.4
gsettings set org.dodotux.banyan preview-pane false
gsettings set $view/icons/ icon-size 128; sleep 0.4; settle

from_here; key BackSpace
expect "they go with the folder" "path 'Home'" "thumbnails forgotten, 0 KiB in all"
expect "a link has that of what it leads to" "thumbnail of '$h/link'"
before=$(runs)
gsettings set org.dodotux.banyan thumbnails never; sleep 0.2
go "~/pics"; expect "the settings say never" "folder 'pics' ready"
sleep 0.8; refuse "and there are none" "thumbnail of"
from_here; gsettings set org.dodotux.banyan thumbnails local
expect "until they say so again" "thumbnail of '$h/pics/p0001.jpg'"

settle; from_here; ctrl 2
expect "the list" "list 'pics'" "folder 'pics' ready"
sleep 0.8; refuse "with small icons has none" "thumbnail of"
from_here; gsettings set $view/list/ row-height 35; sleep 0.8
refuse "nor in a row of 35" "thumbnail of"
from_here; gsettings set $view/list/ row-height 36
expect "but in one of 36" "thumbnail of '$h/pics/p0001.jpg'"
gsettings set $view/columns/ row-height 56; sleep 0.6
from_here; ctrl 3
expect "the columns" "folder 'pics' ready"
sleep 0.8; refuse "have none in any" "thumbnail of"
settle

# Closed while they are being made: nothing goes on without the window.
for i in $(seq 1 60); do echo "hang h$i" >"$h/texts/h$i.jpg"; done
touch -d 2026-01-02 "$h"/texts/h*
go "~/texts"; expect "a folder of pictures that take for ever" "folder 'texts' ready"
from_here; ctrl 1
n=0; until grep -q '^pid' "$BWRAP_LOG" || [ "$n" -gt 50 ]; do n=$((n + 1)); sleep 0.1; done
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
pids=$(sed -n 's/^pid //p' "$BWRAP_LOG")
still=''
for p in $pids; do if kill -0 "$p" 2>/dev/null; then still="$still $p"; kill "$p"; fi; done
if [ -n "$pids" ] && [ -z "$still" ]; then ok "no thumbnailer goes on without the window"
else bad "no thumbnailer goes on without the window: there were '$pids', and there are '$still'"; fi
if [ -z "$(ls -A "$work/tmp")" ]; then ok "nothing is left in the folder for temporary files"
else bad "nothing is left in the folder for temporary files: $(ls -A "$work/tmp")"; fi
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
