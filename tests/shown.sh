#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The preview window alone, against docs/interface.md (org.dodotux.Preview1, "The preview window"): asked for over the session bus
# by a program that does as Banyan does (tests/ask-preview.c), in a session of its own (tests/session.sh), by its debug lines. It is as large as what it shows
# until the user says otherwise; the next picture is ready before it is wanted; of many files that pass by the last one is shown; what cannot
# be read has its icon, and what is made to do harm does none; arrows and Enter are told to who asked; it goes with that one, and its process some time later.
#
# Usage: tests/shown.sh PREVIEW ASK_PREVIEW NEW_PNG POINTER ODD_FILES SLOW_DISK   PREVIEW: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 6 ] && [ -x "$1" ] && [ -x "$2" ] && [ -x "$3" ] && [ -x "$4" ] && [ -x "$5" ] && [ -e "$6" ] || { echo "shown.sh: usage: tests/shown.sh PREVIEW ASK_PREVIEW NEW_PNG POINTER ODD_FILES SLOW_DISK" >&2; exit 2; }
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
ask=$(full "$2")
new_png=$(full "$3")
pointer=$(full "$4")
odd_files=$(full "$5")
slow=$(full "$6")
export ask pointer new_png odd_files slow
me=shown.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-shown.XXXXXX") || { echo "shown.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

h=$work/home
mkdir -p "$h/f/isles"
for picture in wide:400:250 tall:300:420 large:3000:1500 dot:16:16 the-swirl-of-the-lagoon-at-dusk:16:16; do
	size=${picture#*:}
	"$new_png" "$h/f/${picture%%:*}.png" "${size%:*}" "${size#*:}" || { echo "shown.sh: cannot make a picture" >&2; exit 2; }
done
echo "no picture at all" >"$h/f/spoilt.png"
printf '<svg xmlns="http://www.w3.org/2000/svg" width="20000" height="14000"><rect width="100%%" height="100%%" fill="teal"/></svg>' | gzip >"$h/f/poster.svgz"
echo x >"$h/f/isles/one"
printf '\001\002\377\000' >"$h/f/thing.unknown"
printf 'Boat leaves 07:40\nPier 3\n' >"$h/f/words.txt"
seq 1 400 >"$h/f/long.txt"
seq 1 300000 >"$h/f/endless.txt"
printf 'caf\351 au lait\n' >"$h/f/latin.txt"
printf 'a\000b\n' >"$h/f/zero.txt"
# Eight seconds of nothing in a WAV file: 8000 samples a second of 8 bits.
{ printf 'RIFF\044\372\000\000WAVEfmt \020\000\000\000\001\000\001\000\100\037\000\000\100\037\000\000\001\000\010\000data\000\372\000\000'
	head -c 64000 /dev/zero | tr '\000' '\200'; } >"$h/f/still.wav"
printf 'no sound \001\000 at all' >"$h/f/spoilt.wav"
# Names of sounds and films in the list of types, and texts all the same.
printf 'module isles\n' >"$h/f/go.mod"
printf 'export const pier = 3;\n' >"$h/f/pier.mts"
{ printf '{"boats":['; seq -s, 1 200000; } | tr -d '\n' >"$h/f/one-line.json"
printf 'Boat leaves 07:40\n' >"$h/f/note.slowstat"
mkdir -p "$h/f/late.slowstat"
mkdir -p "$h/.config/labwc" "$h/.local/share/applications"
# The default application for text: writes down what it was asked to open.
# shellcheck disable=SC2016 # $1 is the opener's own
printf '#!/bin/sh\necho "$1" >>"%s/opened"\n' "$work" >"$work/opener"
chmod +x "$work/opener"
printf '[Desktop Entry]\nType=Application\nName=Opener\nExec=%s %%f\nMimeType=text/plain;\n' "$work/opener" >"$h/.local/share/applications/opener.desktop"
# And one for pictures, whose name takes half of a narrow bar.
printf '[Desktop Entry]\nType=Application\nName=Viewer of Pictures\nExec=true %%f\nMimeType=image/png;\n' >"$h/.local/share/applications/viewer.desktop"
printf '[Default Applications]\ntext/plain=opener.desktop\nimage/png=viewer.desktop\n' >"$h/.config/mimeapps.list"
cat >"$h/.config/labwc/rc.xml" <<'XML'
<labwc_config><keyboard><default/>
<keybind key="W-7"><action name="SnapToEdge" direction="left"/></keybind>
<keybind key="W-8"><action name="UnSnap"/></keybind>
<keybind key="W-9"><action name="MoveToOutput" output="HEADLESS-2"/></keybind>
</keyboard></labwc_config>
XML
# The second screen is off until it is wanted.
export WLR_HEADLESS_OUTPUTS=2
for i in 1 2 3 4 5 6 7 8 9; do "$new_png" "$h/f/p$i.png" 41$i 300; done
# shellcheck source=tests/preview-service.sh
. "$here/preview-service.sh"

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
f=$w/home/f
wlr-randr --output HEADLESS-2 --off --output HEADLESS-1 --pos 0,0
# A disk that takes its time with some names; a sanitizer wants to be the first library, here it need not be.
{ echo "WAYLAND_DISPLAY=$WAYLAND_DISPLAY"; echo "export LD_PRELOAD='$slow' ASAN_OPTIONS=verify_asan_link_order=0"; } >"$w/display"
mkfifo "$w/in" "$w/odd-in"
"$odd_files" "$f" <"$w/odd-in" >>"$w/out" 2>&1 &
exec 4>"$w/odd-in"
"$ask" <"$w/in" >>"$w/out" 2>&1 &
pid=$!
exec 3>"$w/in"
show() { from_here; echo "show file://$f/$1" >&3; }
is_there() { "$here/preview-pid.sh"; }

show wide.png
expect "a picture: its window comes with it" "visible yes" "picture of 'wide.png'" "preview mapped"
expect "as large as the picture, and the bar" "window of 400 by 286"
sleep 0.4
show tall.png
expect "another one: the window is as large as that" "picture of 'tall.png'" "window of 360 by 456"
show large.png
expect "one larger than the screen: 85 % of that" "window of 1088 by 580" "of 3000 by 1500"
sleep 0.4; refuse "in as many pixels as are to be seen" "picture has 3000"
show dot.png
expect "a small one: the least there is" "window of 360 by 256" "opener says 'Open with Viewer of Pictures'"
show the-swirl-of-the-lagoon-at-dusk.png
expect "one with a long name in a narrow window: that has the room" "picture of 'the-swirl-of-the-lagoon-at-dusk.png'" "opener says 'Open'"
sleep 0.2; from_here; key f
expect "on the whole screen there is enough for both" "opener says 'Open with Viewer of Pictures'"
key Escape; sleep 0.3
show spoilt.png
expect "one that is none: its icon" "no picture" "card of 'spoilt.png'" "window of 620 by 376"
show nowhere.png
expect "a file that is not there" "card of 'nowhere.png'"
show thing.unknown
expect "a file of no kind" "card of 'thing.unknown'"

show words.txt
expect "a text" "text of 'words.txt'" "3 lines"
show long.txt
expect "a long one" "text of 'long.txt'" "401 lines" "window of 860 by 633"
sleep 0.3; from_here; key Page_Down
expect "goes on with a key" "scrolled to 5"
from_here; key End
expect "to its end" "scrolled to "
from_here; key Up
expect "an arrow up or down is for the text" "scrolled to "
sleep 0.2; refuse "and leads to no other file" "step "
from_here; key Right
expect "that to the side does" "step 5"
show endless.txt
expect "a very long one: the first of it" "text of 'endless.txt'" "lines, and there are more"
show one-line.json
expect "one in a single line: the first of that" "text of 'one-line.json'" "1 lines, and there are more, some of them cut"
show go.mod
expect "one by the name of a sound" "text of 'go.mod'"
show pier.mts
expect "and by that of a film" "text of 'pier.mts'"
show latin.txt
expect "one in letters nobody told us of: its icon" "card of 'latin.txt'"
show zero.txt
expect "and one that is none" "card of 'zero.txt'"
show still.wav
expect "a sound: it is played, below its icon" "plays a sound" "card of 'still.wav'"
sleep 0.3; from_here; key p
expect "a key stops it" "paused"
from_here; key p
expect "and lets it go on" "goes on"
show isles
expect "a folder after it: it is not heard any more" "plays no more" "card of 'isles'"
show still.wav; expect "it is played once more" "plays a sound"
show spoilt.wav
expect "one that is none: it is not heard any more" "plays no more" "card of 'spoilt.wav'"
show many.png
expect "a small file with more pixels than any camera has: its icon" "no picture: The picture has too many pixels" "card of 'many.png'"
show poster.svgz
expect "a drawing that says it is larger is none of those, packed or not" "of 20000 by 14000" "picture of 'poster.svgz'"
show list.mp4
expect "a list of addresses under the name of a film is a text" "text of 'list.mp4'"
show parts.mp4
expect "one in other letters has its icon" "card of 'parts.mp4'"
sleep 1; show away.mov
expect "so has a film that is somewhere else" "card of 'away.mov'"
sleep 2
# On a busy machine GStreamer loses an error now and then: to hear none is no fault. Another one is: then it has tried to go there.
if said "cannot be played" && ! said "This is somewhere else"; then fail "and it does not go there"; fi
echo "PASS and it does not go there" >>"$w/results"
mark=0; refuse "and nobody was asked for them" "asked for"
exec 4>&-
show wide.png; expect "a picture after it" "picture of 'wide.png'"
from_here; key Right
expect "an arrow is told to who asked" "step 5"
from_here; key Up
expect "each as it is" "step 2"

show p1.png; expect "a picture" "picture of 'p1.png'"
echo "prepare file://$f/p2.png" >&3
expect "the next one is read before it is wanted" "reads 'p2.png'" "has the next one ready"
show p2.png
expect "and is there at once" "picture of 'p2.png'"
sleep 0.3; refuse "not read again" "reads 'p2.png'"
from_here; echo "prepare file://$f/p3.png" >&3
expect "one more is ready" "has the next one ready"
"$new_png" "$f/p3.png" 500 300; show p3.png
expect "it has been written anew since then: so is the picture" "picture of 'p3.png'" "window of 500 by 336"
from_here
for i in 1 2 3 4 5 6 7 8 9; do echo "show file://$f/p$i.png" >&3; done
expect "of many that pass by the last one is shown" "picture of 'p9.png'"
n=$(tail -n "+$((mark + 1))" "$w/out" | grep -c "reads ")
[ "$n" -le 4 ] || fail "and not each of them is read: $n"

show wide.png; expect "a picture of 400 by 250" "window of 400 by 286"; sleep 0.4
# In the middle of the screen, of 1280 by 720.
from_here; "$pointer" 1280 720 to 700 360 wait 60 to 841 360 wait 60 down to 901 360 up wait 60
expect "its edge is dragged" "window sized by the user"
show tall.png
expect "it stays so with the next file" "picture of 'tall.png'"
sleep 0.3; refuse "as large as it was" "window of"
from_here; key F11
expect "the whole screen" "on the whole screen"
from_here; key Escape
expect "Escape: back to the window" "in a window"
from_here; key Escape
expect "once more: it is closed" "visible no"
sleep 0.3
show wide.png
expect "a new one has a size of its own again" "visible yes" "window of 400 by 286"
sleep 0.3; from_here; key space
expect "Space closes it" "visible no"
sleep 0.3
show wide.png; expect "it is shown" "preview mapped"
from_here; echo "toggle file://$f/tall.png" >&3
expect "asked for another file it shows that" "picture of 'tall.png'"
refuse "and stays" "visible no"
from_here; echo "toggle file://$f/tall.png" >&3
expect "asked for the same one it is closed" "visible no"
sleep 0.3
# What the mouse does with the bar: the picture stands from 440 to 840 and from 217 to 503.
show wide.png; expect "a picture with its bar" "preview mapped"; sleep 0.4
from_here; "$pointer" 1280 720 to 768 234 wait 60 down up wait 60
expect "a click on a button of the bar: the whole screen" "on the whole screen"
sleep 0.4; from_here; "$pointer" 1280 720 to 640 300 wait 60 to 1208 18 wait 300 down up wait 60
expect "and one there: back to the window" "in a window"
sleep 0.4; "$pointer" 1280 720 to 600 234 wait 60 down to 500 334 up wait 60
from_here; "$pointer" 1280 720 to 716 334 wait 60 down up wait 60
expect "the bar moves the window, and closes it where it is then" "visible no"
sleep 0.3
show wide.png
expect "the same one again is there at once" "has it still" "picture of 'wide.png'" "preview mapped"
sleep 0.4; refuse "it is not read" "reads 'wide.png'"
from_here; key space; expect "it is closed" "visible no"
"$new_png" "$f/wide.png" 410 250; sleep 0.3
show wide.png
expect "it has been written anew: so is the picture" "reads 'wide.png'" "window of 410 by 286"
"$new_png" "$f/wide.png" 400 250
from_here; key space; expect "and closed" "visible no"
sleep 0.3
show words.txt; expect "a text with a program" "text of 'words.txt'"
sleep 0.4; from_here; key Return
expect "Enter opens it in that, and nobody is asked" "opens 'words.txt' with 'opener.desktop'" "visible no"
expect_file "which gets the file" "$w/opened" "$f/words.txt"
sleep 0.3
show large.png
expect "a large one, with room for the shadow around it, and further from the edges of the screen" "has 1152 by 697, with 47 beside it for the shadow" "picture of 'large.png'"
sleep 0.4; from_here; super 7
expect "on one half of the screen it has all of that" "has all of its place" "reads 'large.png' for 640 by 684"
sleep 0.4; from_here; super 8
expect "and then its own size again" "has a size of its own" "reads 'large.png' for 1088 by 597"
show dense.png; expect "one that takes a while to read" "picture of 'dense.png'"
sleep 0.4; from_here; super 7; expect "it is read for the half of a screen" "reads 'dense.png' for 640 by 684"
super 8; expect "that is taken away before it is there" "has a size of its own"
refuse "the window keeps the size of the picture" "window of 620 by 376"
show large.png; expect "the large one again" "picture of 'large.png'"
wlr-randr --output HEADLESS-2 --on --custom-mode 2560x1600 --pos 1280,0; sleep 0.4
from_here; super 9; sleep 0.4
show tall.png; expect "on a larger screen it learns of that with the next one" "picture of 'tall.png'"
show large.png
expect "and is as large as it can get there, without anything beside the picture" "window of 1280 by 676"
sleep 0.3; from_here; key space; expect "it is closed there" "visible no"
wlr-randr --output HEADLESS-2 --off; sleep 0.3
show isles
expect "a folder" "card of 'isles'"
sleep 0.3; from_here; key Return
expect "Enter leads into it" "enter file://$f/isles" "visible no"
sleep 0.3
show isles; expect "it is shown again" "card of 'isles'"
sleep 0.3; show note.slowstat; key Return
expect "Enter before the disk has told what the next one is waits for that" "opens 'note.slowstat' with 'opener.desktop'" "visible no"
refuse "it is no folder" "enter "
sleep 0.3
show words.txt; expect "a text again" "text of 'words.txt'"
sleep 0.3; show late.slowstat; key Return
expect "and a folder is none for a program" "enter file://$f/late.slowstat" "visible no"
refuse "nor is it given to one" "opens "
sleep 0.3
show wide.png; expect "it is shown once more" "preview mapped"
from_here; exec 3>&-
sleep 1
n=0
until ! wlrctl window find title:wide.png >/dev/null 2>&1; do
	n=$((n + 1)); [ "$n" -le 30 ] || fail "it goes with who asked"
	sleep 0.1
done
echo "PASS it goes with who asked" >>"$w/results"
[ -n "$(is_there)" ] || fail "its process stays for a while"
sleep 11
[ -z "$(is_there)" ] || fail "and ends when nobody asks any more"
echo "PASS its process stays for a while, and ends when nobody asks any more" >>"$w/results"
# Drawn with GL, as on a machine without Vulkan, where there is any.
echo "export GSK_RENDERER=gl" >>"$w/display"
# With no graphics card the processor compiles the shaders of the first frame, and the window waits for 4 to 7 s.
patience=250
mkfifo "$w/in-gl"
"$ask" <"$w/in-gl" >>"$w/out" 2>&1 &
pid=$!
exec 3>"$w/in-gl"
show still.wav; expect "drawn with GL: a sound" "plays a sound" "preview mapped"
sleep 0.3; show wide.png; expect "a picture after it" "plays no more" "picture of 'wide.png'"
sleep 0.3; its=$(is_there); from_here; echo close >&3; expect "it is closed" "visible no"
sleep 0.5; show tall.png; expect "and shown again" "preview mapped"
[ "$(is_there)" = "$its" ] || fail "by the process that was there"
echo "PASS by the process that was there" >>"$w/results"
# It may still be writing what GL has compiled, into the place that is cleared away next.
kill "$its"
n=0; while [ -n "$(is_there)" ] && [ "$n" -lt 50 ]; do n=$((n + 1)); sleep 0.1; done
: >"$w/done"
labwc --exit
SESSION

run_session 110 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of the output"; tail -n "${TAIL:-14}" "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
