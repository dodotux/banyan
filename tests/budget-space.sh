#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# What the preview window weighs, against tests/budget.tsv: the anonymous memory of its process, what that itself has written, as
# tests/budget.sh does with the window of Banyan, and why; under the cairo renderer, on a screen of 1280 by 720, three times over, the median counts:
#   space-card     the window with an icon
#   space-text     with a text of 200 KiB
#   space-picture  with a picture of 3600 by 2400, and the next one ready: both as large as their place, and no more
#   space-pages    with a document, of which two pages are ready: with these, which are memory the plugin has handed over
#   space-plugin   the plugin beside it, which has drawn them
#   space-closed   what is left when the window is closed
#   after-space    what Banyan itself keeps after that, beyond what it had before the first Space
# Also: with a picture shown no CPU tick in 5 s of the thread that draws the window, and no more than one of all threads: libglycin
# keeps the program that has read the picture for up to half a minute, and a thread of its own looks twice a second, for 0.04 ms. And no process some time after the window is closed.
# What is refused, and how a growth is accepted: tests/budget.sh.
#
# Usage: tests/budget-space.sh BANYAN PREVIEW NEW_PNG PREVIEW_PDF [NUMBERS]
#        NUMBERS: the file to compare with (default: tests/budget.tsv)
# Exit: 0 within the budget, 1 over it, 2 could not measure, 77 skipped (a tool is missing, outside CI).
set -eu
export LC_ALL=C
export GLIBC_TUNABLES=glibc.malloc.hugetlb=0
SLACK=600
usage() { echo "budget-space.sh: usage: tests/budget-space.sh BANYAN PREVIEW NEW_PNG PREVIEW_PDF [NUMBERS]" >&2; exit 2; }
[ "$#" = 4 ] || [ "$#" = 5 ] || usage
for p in "$1" "$2" "$3" "$4"; do [ -x "$p" ] || usage; done
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
preview=$(full "$2")
new_png=$(full "$3")
preview_pdf=$(full "$4")
me=budget-space.sh
here=$(cd "$(dirname "$0")" && pwd)
numbers=${5:-$here/budget.tsv}
[ -f "$numbers" ] || { echo "budget-space.sh: no file $numbers" >&2; exit 2; }
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-budget-space.XXXXXX") || { echo "budget-space.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

h=$work/home
mkdir -p "$h/p/isle"
"$new_png" "$h/p/large.png" 3600 2400 || { echo "budget-space.sh: cannot make a picture" >&2; exit 2; }
cp "$h/p/large.png" "$h/p/next.png"
seq -f 'Boat %g leaves the pier at a quarter to eight, and is back before the wind' 2700 >"$h/p/words.txt"
{
	printf '%%PDF-1.4\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n2 0 obj\n<< /Type /Pages /Count 9 /Kids [%s] >>\nendobj\n' "$(printf '3 0 R %.0s' 1 2 3 4 5 6 7 8 9)"
	printf '3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Contents 5 0 R /Resources << /Font << /F 4 0 R >> >> >>\nendobj\n'
	printf '4 0 obj\n<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n'
	lines=$(seq -f '(Boat %g leaves the pier at a quarter to eight, and is back before the wind) Tj T*' 50)
	printf '5 0 obj\n<< /Length %s >>\nstream\nBT /F 11 Tf 14 TL 60 780 Td\n%s\nET\nendstream\nendobj\n' $((${#lines} + 34)) "$lines"
	printf 'trailer\n<< /Size 6 /Root 1 0 R >>\n%%%%EOF\n'
} >"$h/p/paper.pdf"
mkdir -p "$h/.local/share/dodo/previewers"
printf '[Previewer Entry]\nExec=%s %%i\nMimeType=application/pdf;\n' "$preview_pdf" >"$h/.local/share/dodo/previewers/pdf.previewer"
# shellcheck source=tests/plugin-box.sh
. "$here/plugin-box.sh"
# shellcheck source=tests/preview-service.sh
. "$here/preview-service.sh"

cat >"$work/session.sh" <<'SESSION'
set -u
: >"$w/numbers"
{ echo "WAYLAND_DISPLAY=$WAYLAND_DISPLAY"; echo "export PATH='$w/box-bin:$PATH' BWRAP_LOG='$w/box'"; } >"$w/display"
gsettings set org.dodotux.banyan sidebar false
gsettings set org.dodotux.banyan view list
fail() { echo "$1" >"$w/failed"; kill "$pid" 2>/dev/null; labwc --exit; exit 0; }
own() {
	awk -v s="$1" '/^[0-9a-f]+-[0-9a-f]+ / { frame = /memfd:gdk-wayland/; page = /memfd:page/ }
		/^Rss:/ { if (page) own += $2 }
		/^Anonymous:/ { if (!frame && !page) own += $2 }
		END { if (own == 0) exit 1; print s, own }' "/proc/$2/smaps" >>"$w/numbers" || fail "cannot read the memory of $2"
}
wait_for() {
	n=0
	until grep -qF -- "$1" "$w/out"; do
		n=$((n + 1))
		[ "$n" -le 200 ] && kill -0 "$pid" 2>/dev/null || fail "nobody said: $1"
		sleep 0.05
	done
}
key() { : >"$w/out"; wtype -s 50 -k "$1" -s 30; }
# The first thread's, then those of all.
ticks() { awk '{ print $14 + $15 }' "/proc/$1/task/$1/stat"; }
all_ticks() { awk '{ print $14 + $15 }' "/proc/$1/stat"; }
for run in 1 2 3; do
	: >"$w/out"
	G_MESSAGES_DEBUG=banyan "$bin" "$w/home/p/isle" >>"$w/out" 2>&1 & pid=$!
	wait_for "folder 'isle' ready"; sleep 0.3
	key BackSpace; wait_for "selected 'isle'"; sleep 1.5; own before "$pid"
	key space; wait_for "card of 'isle'"; sleep 1
	shows=$("$here/preview-pid.sh"); own space-card "$shows"
	key Down; wait_for "has the next one ready"; sleep 1; own space-picture "$shows"
	if [ "$run" = 1 ]; then sleep 1.5; t=$(ticks "$shows") a=$(all_ticks "$shows"); sleep 5
		echo "ticks $(($(ticks "$shows") - t))" >>"$w/numbers"; echo "all-ticks $(($(all_ticks "$shows") - a))" >>"$w/numbers"
	fi
	key Down; wait_for "picture of 'next.png'"; sleep 0.5
	key Down; wait_for "page 2 has"; sleep 1; own space-pages "$shows"
	plugin=$(grep -lz "^$w/home/p/paper.pdf" $(grep -lz 'dodo-preview-pdf$' /proc/[0-9]*/cmdline 2>/dev/null) 2>/dev/null | head -n 1)
	[ -n "$plugin" ] || fail "no plugin beside the window"
	plugin=${plugin#/proc/}; own space-plugin "${plugin%/cmdline}"
	key Right; wait_for "text of 'words.txt'"; sleep 1; own space-text "$shows"
	key space; wait_for "preview window gone"; sleep 1; own space-closed "$shows"; own after "$pid"
	kill "$pid"; wait "$pid" 2>/dev/null
	if [ "$run" = 1 ]; then sleep 11; [ -z "$("$here/preview-pid.sh")" ] || echo stays >"$w/stays"; else kill "$shows" 2>/dev/null; sleep 0.3; fi
done
: >"$w/done"
labwc --exit
SESSION

run_session 110 "$work/session.sh" && lrc=0 || lrc=$?
if [ ! -f "$work/done" ]; then
	echo "budget-space.sh: measured nothing: $(cat "$work/failed" 2>/dev/null || echo "the session did not finish (labwc exit $lrc)")" >&2
	tail -n 10 "$work/labwc.log" "$work/out" >&2
	exit 2
fi
arch=$(uname -m)
# shellcheck source=tests/judge.sh
. "$here/judge.sh"
judge space-card "$(median space-card)" 20480
judge space-text "$(median space-text)" 40960
judge space-picture "$(median space-picture)" 40960
judge space-pages "$(median space-pages)" 40960
judge space-plugin "$(median space-plugin)" 40960
judge space-closed "$(median space-closed)" 20480
judge after-space $(($(median after) - $(median before))) 1024
t=$(median ticks)
if [ "$t" = 0 ]; then ok "nothing happens, the window does not run: 0 ticks in 5 s"; else bad "nothing happens, the window does not run: $t ticks in 5 s"; fi
t=$(median all-ticks)
if [ "$t" -le 1 ]; then ok "nor does anything else of its process: 1 tick at most"; else bad "nor does anything else of its process: $t ticks"; fi
if [ -e "$work/stays" ]; then bad "its process ends some time after the window is closed"; else ok "its process ends some time after the window is closed"; fi
say_record
echo "== $failures failed"
[ "$failures" = 0 ]
