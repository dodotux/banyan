#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The budget of Banyan: memory is a condition of its design (CONTRIBUTING.md), so what it costs is
# measured on every build and compared with what is written down in tests/budget.tsv. In a session of its
# own (tests/session.sh), under the cairo renderer, one program at a time, three times over:
#   window       what a window on a small folder adds to an empty GTK window (budget-empty)
#   sidebar      what the sidebar adds to it, with the standard folders and five favorites. Everything else
#                is measured without it. Of these two only memory of their own counts (see below)
#   rows         what one more column adds with a folder of 250 files: the rows GTK makes for a list, 200
#                at most, are its part of every column. The folders below are measured from there
#   columns      what five more columns add, each with 250 files
#   folder-10k   what a column with 10 000 files adds, beyond one with 250
#   after-10k    what is left of it once that column has closed, beyond what the small one left
#   folder-100k  the same for 100 000 files
#   after-100k   what is left after the third visit to that folder
#   list, icons  what a window on a folder of 250 files adds in these views, as "window" and "rows" do
#                together in the columns
#   gallery      the same in the gallery, whose files are in a strip below a large picture
#   list-100k, icons-100k, gallery-100k   the same with 100 000 files, beyond that
#   switched     what is left after the view of a window has changed sixty times
#   thumbs       what the thumbnails add of the pictures in sight, 256 by 192 pixels each, to a window with icons
#   after-thumbs   what is left of them, and of all it took to have them, once the user has gone to another folder:
#                beyond what the same way from a folder of texts leaves
#   preview      what the preview pane adds, with a picture
#   after-preview  what is left of it when it was hidden again
#   gallery-picture  what the pictures add to a window with the gallery: those in the strip, and the large one,
#                the sixth: what the others took is not to stay
#   after-gallery  what is left of them when another view is shown after six files, beyond what the same way through the
#                icons leaves: one large picture that stays each time would be over the goal
#   again        what malloc has given out more after the fifteenth visit to 100 000 files than after the fifth
#                (in-use.c): a leak shows here, as each visit adds to it. What a process weighs still grows then
#                by the holes in its heap. Not in budget.tsv: AGAIN_KB at most
# in KiB of USS, the memory that would come free if the process ended; the median of the three counts.
# Only what Banyan adds is judged: a new GTK that weighs more is not our growth. Also: CPU ticks in 10 s
# with nothing happening, how long the window stands still while 100 000 files are read (budget-stall) in each view,
# and the time to the first folder on the screen.
#
# The pictures of the window that GTK hands to the compositor are not judged either, for Banyan or for the
# empty window: a renderer without a graphics card keeps one or two of them in shared memory, each as large
# as the window, and how many there are is up to the last frame. They are printed on a line of their own.
#
# Of the window and the sidebar only anonymous memory is judged, what the program itself has written: the heap,
# the stacks, the changed data of libraries. The pages of libraries and other files count as USS while nobody
# else has them and as shared once somebody has, and what these two add is small beside that: the same sidebar
# gave 360 to 2056 KiB of USS, and 292 to 404 of anonymous memory; and a window without a sidebar gave 290 more
# for a library that every window with one has.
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
# Usage: tests/budget.sh BANYAN BUDGET_EMPTY BUDGET_STALL IN_USE NEW_PNG [NUMBERS]
#        NUMBERS: the file to compare with (default: tests/budget.tsv)
# Exit: 0 within the budget, 1 over it, 2 could not measure, 77 skipped (a tool is missing, outside CI).
set -eu
export LC_ALL=C
export GLIBC_TUNABLES=glibc.malloc.hugetlb=0
SLACK=600
STALL_MS=100
AGAIN_KB=200
usage() { echo "budget.sh: usage: tests/budget.sh BANYAN BUDGET_EMPTY BUDGET_STALL IN_USE NEW_PNG [NUMBERS]" >&2; exit 2; }
[ "$#" = 5 ] || [ "$#" = 6 ] || usage
for p in "$1" "$2" "$3" "$4" "$5"; do [ -x "$p" ] || usage; done
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
empty=$(full "$2")
stall=$(full "$3")
in_use=$(full "$4")
new_png=$(full "$5")
export empty stall in_use
me=budget.sh
here=$(cd "$(dirname "$0")" && pwd)
numbers=${6:-$here/budget.tsv}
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

# The home folder, so that it is the first column and the only one there when the window opens.
home=$work/home
mkdir -p "$home/xdg/Desktop" "$home/xdg/Documents" "$home/xdg/Downloads" "$home/xdg/Music" "$home/xdg/Pictures" "$home/xdg/Videos" \
	"$home/.config/gtk-3.0"
for d in DESKTOP:Desktop DOCUMENTS:Documents DOWNLOAD:Downloads MUSIC:Music PICTURES:Pictures VIDEOS:Videos; do
	# shellcheck disable=SC2016 # $HOME is xdg-user-dirs' own
	printf 'XDG_%s_DIR="$HOME/xdg/%s"\n' "${d%%:*}" "${d#*:}"
done >"$home/.config/user-dirs.dirs"
for d in 9 10k 100k five xdg; do echo "file://$home/$d"; done >"$home/.config/gtk-3.0/bookmarks"
mkdir -p "$home/9" "$home/10k" "$home/100k" "$home/five/1/2/3/4"
: >"$home/readme.txt"
: >"$home/photo.png"
fill() { (cd "$1" && seq -f 'Document number %g.txt' "$2" | tr '\n' '\0' | xargs -0 touch); }
fill "$home/9" 250
for d in five five/1 five/1/2 five/1/2/3 five/1/2/3/4; do fill "$home/$d" 250; done
fill "$home/10k" 10000
fill "$home/100k" 100000
# The one that is visited again and again, with nothing on the way to it.
mkdir -p "$home/xdg/again/100k"
: >"$home/xdg/again/last"
fill "$home/xdg/again/100k" 100000

# Pictures, whose thumbnails tests/fake-thumbnailer.sh makes before anything is measured.
mkdir -p "$home/xdg/pics" "$home/.local/share/thumbnailers"
for i in $(seq -w 1 250); do echo "good p$i" >"$home/xdg/pics/p$i.jpg"; done
touch -d 2026-01-02 "$home"/xdg/pics/*
printf '[Thumbnailer Entry]\nExec=%s/fake-thumbnailer.sh %%i %%o %%s\nMimeType=image/jpeg;\n' "$here" \
	>"$home/.local/share/thumbnailers/a-fake.thumbnailer"
export BWRAP_LOG="$work/thumbs.log" FAKE_PNG="$work/fake.png" PATH="$here/fake-bwrap:$PATH"
if ! "$new_png" "$FAKE_PNG" 256 192 || ! "$new_png" "$FAKE_PNG.large" 1024 768; then echo "budget.sh: cannot make a picture" >&2; exit 2; fi

# What runs inside the session: "STATE NUMBER" lines in $w/numbers.
cat >"$work/session.sh" <<'SESSION'
set -u
: >"$w/numbers"
gsettings set org.dodotux.banyan sidebar false
fail() { echo "$1" >"$w/failed"; kill "$pid" 2>/dev/null; labwc --exit; exit 0; }
uss() {
	awk -v s="$1" '/^[0-9a-f]+-[0-9a-f]+ / { frame = /memfd:gdk-wayland/ }
		/^Private_/ { if (frame) frames += $2; else sum += $2 }
		/^Anonymous:/ { if (!frame) own += $2 }
		END { if (sum == 0 || own == 0) exit 1; print s, sum; print s "-frames", frames + 0; print s "-own", own }' "/proc/$pid/smaps" >>"$w/numbers" ||
		fail "cannot read the memory of $pid"
}
pss() { awk -v s="$1" '/^Pss:/ { print s, $2 }' "/proc/$pid/smaps_rollup" >>"$w/numbers"; }
# A window comes to rest 2.8 s after its folder is shown: until then it moves twice more, for less than 0.1 ms, which now and then
# is a tick. What runs again and again shows after that too.
rest() { sleep 2.5; }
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
# KEY FOLDER SECONDS: the key selects FOLDER, which opens in a column more.
go() { : >"$w/out"; key "$1"; wait_for "folder '$2' ready"; sleep "$3"; }
# SECONDS: the last file is selected, and only the first column stays.
back() { : >"$w/out"; key End; wait_for "columns 'Home'"; sleep "$1"; }
# Before any key is pressed: from the first one on some windows get the focus and others do not, and a window
# that has had it weighs 150 KiB more.
for run in 1 2 3; do
	start "$empty"; wait_for "window mapped"; sleep 1.5; uss bare
	stop
	start "$bin"; wait_for "folder 'home' ready"; sleep 1.5; uss no-sidebar
	stop
	gsettings set org.dodotux.banyan sidebar true
	start "$bin"; wait_for "folder 'home' ready"; wait_for "[favorites] 9"; sleep 1.5; uss with-sidebar
	stop
	gsettings set org.dodotux.banyan sidebar false
done
for run in 1 2 3; do
	start "$empty"; wait_for "window mapped"; sleep 1.5; uss empty; stop
	t=$(date +%s%N)
	start "$bin"
	until grep -qF "folder 'home' ready" "$w/out" || ! kill -0 "$pid"; do sleep 0.005; done
	echo "start-ms $((($(date +%s%N) - t) / 1000000))" >>"$w/numbers"
	wait_for "folder 'home' ready"; sleep 1.5; uss home; pss home-pss
	if [ "$run" = 1 ]; then rest; before=$(ticks); sleep 10; echo "ticks $(($(ticks) - before))" >>"$w/numbers"; fi
	go Home 9 1; uss in-9; back 1; uss out-9
	key Home; go Down 10k 1.5; uss in-10k; back 1; uss out-10k
	key Home; key Down; go Down 100k 1.5; uss in-100k
	back 0.5; key Home; key Down; go Down 100k 0.5
	back 0.5; key Home; key Down; go Down 100k 0.5
	back 1; uss out-100k
	stop
	# A window of its own: what the large folders left is not to be filled by the columns.
	start "$bin"; wait_for "folder 'home' ready"; sleep 0.5
	key Home; key Down; key Down; go Down five 0
	for d in 1 2 3 4; do go Right "$d" 0; done
	sleep 1.5; uss in-five
	stop
	for view in columns list icons gallery; do
		timeout 30 "$stall" "$w/home/100k" "$view" >"$w/stall" 2>&1 || fail "budget-stall: $(tail -n 3 "$w/stall")"
		awk -v v="$view" '$1 == "stall" { print v "-stall-ms", $2 / 1000; print v "-read-ms", $4 / 1000 }' "$w/stall" >>"$w/numbers"
	done
	for view in list icons gallery; do
		gsettings set org.dodotux.banyan view "$view"
		start "$bin" "$w/home/9"; wait_for "folder '9' ready"; sleep 1.5; uss "in-$view"
		if [ "$run" = 1 ]; then rest; before=$(ticks); sleep 5; echo "$view-ticks $(($(ticks) - before))" >>"$w/numbers"; fi
		stop
		start "$bin" "$w/home/100k"; wait_for "folder '100k' ready"; sleep 1.5; uss "in-$view-100k"
		stop
	done
	start "$bin" "$w/home/9"; wait_for "folder '9' ready"
	switch() { for i in $1; do for k in 1 2 3; do wtype -M ctrl -k $k -m ctrl -s 20; sleep 0.05; done; done; sleep 1.5; }
	switch "1 2 3"; uss unswitched
	switch "1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20"; uss switched
	stop
	gsettings reset org.dodotux.banyan view
done
pics=$w/home/xdg/pics
gsettings set org.dodotux.banyan.view:/org/dodotux/banyan/views/icons/ icon-size 128
leave() {
	: >"$w/out"; wtype -s 50 -M ctrl -k l -m ctrl -s 50; wtype -s 80 "~/9" -k Return -s 30
	wait_for "folder '9' ready"; sleep 1.5
}
for run in 0 1 2 3; do
	gsettings set org.dodotux.banyan view icons
	start "$bin" "$w/home/five/1/2/3/4"; wait_for "folder '4' ready"; sleep 1.5; [ "$run" = 0 ] || uss no-thumbs
	leave; [ "$run" = 0 ] || uss out-texts
	stop
	start "$bin" "$pics"; wait_for "thumbnail of '$pics/p001.jpg'"; sleep 1.5
	if [ "$run" = 0 ]; then sleep 1.5; else uss in-thumbs; fi
	leave; [ "$run" = 0 ] || uss out-thumbs
	stop
	gsettings set org.dodotux.banyan view gallery
	start "$bin" "$w/home/five/1/2/3/4"; wait_for "folder '4' ready"; sleep 1.5; [ "$run" = 0 ] || uss no-gallery
	stop
	for first in icons gallery; do
		gsettings set org.dodotux.banyan view $first
		start env FAKE_PNG="$FAKE_PNG.large" "$bin" "$pics"; wait_for "thumbnail of '$pics/p001.jpg'"; sleep 1.5
		for i in 1 2 3 4 5; do key Right; sleep 0.6; done
		sleep 0.5; [ "$run" = 0 ] || [ $first = icons ] || uss in-gallery-picture
		: >"$w/out"; wtype -s 50 -M ctrl -k 2 -m ctrl -s 30; wait_for "list 'pics'"; sleep 1.5; [ "$run" = 0 ] || uss "out-of-$first"
		stop
	done
	gsettings reset org.dodotux.banyan view
	start "$bin" "$pics/p001.jpg"; wait_for "selected 'p001.jpg'"; sleep 1.5; [ "$run" = 0 ] || uss no-preview
	gsettings set org.dodotux.banyan preview-pane true; wait_for "preview has a picture"; sleep 1.5; [ "$run" = 0 ] || uss in-preview
	gsettings set org.dodotux.banyan preview-pane false; wait_for "preview gone"; sleep 1.5; [ "$run" = 0 ] || uss out-preview
	stop
done
: >"$w/in-use"
start env LD_PRELOAD="$in_use" BANYAN_IN_USE="$w/in-use" "$bin" "$w/home/xdg/again"
wait_for "folder 'again' ready"; sleep 0.5
for visit in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
	go Home 100k 0.5
	: >"$w/out"; key End; wait_for "columns 'Home/xdg/again'"; sleep 0.7
	case $visit in 5 | 15) kill -USR1 "$pid"; sleep 0.3 ;; esac
done
[ "$(wc -l <"$w/in-use")" = 2 ] || fail "malloc did not say what is in use"
echo "again $(($(tail -n 1 "$w/in-use") - $(head -n 1 "$w/in-use")))" >>"$w/numbers"
stop
: >"$w/done"
labwc --exit
SESSION

run_session 540 "$work/session.sh" && lrc=0 || lrc=$?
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
window=$(median home)
rows=$(median in-9)
left=$(median out-9)
arch=$(uname -m)
thp=$(sed 's/.*\[\(.*\)\].*/\1/' /sys/kernel/mm/transparent_hugepage/enabled 2>/dev/null || echo unknown)
echo "$arch, renderer ${GSK_RENDERER:-cairo}, transparent huge pages: $thp"
echo "an empty GTK window $empty_kb KiB USS; Banyan $window KiB USS, $(median home-pss) KiB PSS; first folder after $(median start-ms) ms"
echo "not judged, frames for the compositor: the empty window $(median empty-frames) KiB, Banyan $(median home-frames) KiB"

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
judge window $(($(median no-sidebar-own) - $(median bare-own))) 2048
judge sidebar $(($(median with-sidebar-own) - $(median no-sidebar-own))) 512
judge rows $((rows - window)) 1536
judge columns $(($(median in-five) - window)) 8192
judge folder-10k $(($(median in-10k) - rows)) 4096
judge after-10k $(($(median out-10k) - left)) 1024
judge folder-100k $(($(median in-100k) - rows)) 35840
judge after-100k $(($(median out-100k) - left)) 5120
judge list $(($(median in-list) - empty_kb)) 6144
judge icons $(($(median in-icons) - empty_kb)) 6144
judge gallery $(($(median in-gallery) - empty_kb)) 6144
judge list-100k $(($(median in-list-100k) - $(median in-list))) 35840
judge icons-100k $(($(median in-icons-100k) - $(median in-icons))) 35840
judge gallery-100k $(($(median in-gallery-100k) - $(median in-gallery))) 35840
judge switched $(($(median switched) - $(median unswitched))) 1024
judge thumbs $(($(median in-thumbs) - $(median no-thumbs))) 12288
judge after-thumbs $(($(median out-thumbs) - $(median out-texts))) 1024
judge gallery-picture $(($(median in-gallery-picture) - $(median no-gallery))) 12288
judge after-gallery $(($(median out-of-gallery) - $(median out-of-icons))) 1024
judge preview $(($(median in-preview) - $(median no-preview))) 8192
# The widgets, and what the first picture takes once: its threads and the reader of PNG. Shown and hidden again it stays there.
judge after-preview $(($(median out-preview) - $(median no-preview))) 1536
t=$(awk '$1 == "again" { print $2 }' "$work/numbers")
case $t in '' | *[!0-9-]*) echo "budget.sh: no number for again" >&2; exit 2 ;; esac
if [ "$t" -le "$AGAIN_KB" ]; then ok "again: $t KiB more in use after ten more visits to 100 000 files, limit $AGAIN_KB"
else bad "again: $t KiB more in use after ten more visits to 100 000 files, limit $AGAIN_KB: a leak"; fi
t=$(median ticks)
t=$((t + $(median list-ticks) + $(median icons-ticks) + $(median gallery-ticks)))
if [ "$t" = 0 ]; then ok "nothing happens, nothing runs: 0 ticks in 10 s, and in 5 s more in each other view"; else bad "$t CPU ticks with nothing happening"; fi
for view in columns list icons gallery; do
	t=$(median "$view-stall-ms")
	if [ "$t" -lt "$STALL_MS" ]; then ok "$view: reading 100 000 files ($(median "$view-read-ms") ms) holds the window for $t ms at most, goal 50"
	else bad "$view: reading 100 000 files holds the window for $t ms, goal 50, limit $STALL_MS"; fi
done
if [ "$failures" -gt 0 ] || [ "$compared" = 0 ]; then
	echo "--- lines for tests/budget.tsv"
	cat "$work/record"
fi
echo "== $failures failed"
[ "$failures" = 0 ]
