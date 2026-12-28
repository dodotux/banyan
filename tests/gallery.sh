#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The gallery, against docs/interface.md ("The views", "The gallery"): what it has beside what tests/views.sh asks of every
# view of one folder. In a session of its own (tests/session.sh), by banyan's debug lines, with a mouse (tests/pointer.c) and a
# thumbnailer that does as the file says (tests/fake-thumbnailer.sh): the first file is shown when a folder is opened; the
# arrows go from file to file, and one that is held down makes no picture on its way; a picture is made for its place, a large one of
# a kind others make after one half way, and nothing is kept of it; what has none has its icon; a text, a folder, several files; a folder with nothing in it has
# no strip; the keys bring the file that is selected to the middle and a click does not; the wheel over the picture and over the strip;
# the preview pane beside it has no picture of its own.
#
# Usage: tests/gallery.sh BANYAN NEW_PNG POINTER   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 3 ] && [ -x "$1" ] && [ -x "$2" ] && [ -x "$3" ] || { echo "gallery.sh: usage: tests/gallery.sh BANYAN NEW_PNG POINTER" >&2; exit 2; }
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
new_png=$(full "$2")
pointer=$(full "$3")
export pointer
me=gallery.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlr-randr
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-gallery.XXXXXX") || { echo "gallery.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

h=$work/home
mkdir -p "$h/isles/a/deep" "$h/isles/empty" "$h/row" "$h/.local/share/thumbnailers" "$h/.config/labwc" "$work/tmp"
echo "good inside" >"$h/isles/a/one.jpg"
echo "good photo" >"$h/isles/photo.jpg"
echo "good screen" >"$h/isles/screen.png"
mkdir "$h/sizes" "$h/turn" "$h/busy"
echo "slower one" >"$h/busy/1.jpg"
echo first >"$h/turn/1.txt"
{ echo "good turned"; head -c 600000 /dev/zero; } >"$h/turn/2.jpg"
echo "good little" >"$h/sizes/1.jpg"
for i in 2 3 4; do { echo "good much"; head -c 600000 /dev/zero; } >"$h/sizes/$i.jpg"; done
echo "crash bad" >"$h/isles/spoilt.jpg"
printf 'Boat leaves 07:40\nPier 3\n' >"$h/isles/words.txt"
for i in $(seq -w 1 60); do echo "good r$i" >"$h/row/r$i.jpg"; done
touch -d 2026-01-02 "$h"/isles/* "$h/isles/a/one.jpg" "$h"/row/* "$h"/sizes/* "$h"/turn/* "$h"/busy/*
# Before the one of Banyan itself, where that is installed.
printf '[Thumbnailer Entry]\nExec=%s/fake-thumbnailer.sh %%i %%o %%s\nMimeType=image/jpeg;image/png;\n' "$here" \
	>"$h/.local/share/thumbnailers/a-fake.thumbnailer"
export BWRAP_LOG="$work/log" FAKE_PNG="$work/fake.png" TMPDIR="$work/tmp" PATH="$here/fake-bwrap:$PATH"
: >"$BWRAP_LOG"
"$new_png" "$FAKE_PNG" 256 192 || { echo "gallery.sh: cannot make a picture" >&2; exit 2; }
# The window in the corner of the screen, and as large as that.
cat >"$h/.config/labwc/rc.xml" <<'RC'
<labwc_config><keyboard><default/>
<keybind key="W-1"><action name="MoveTo" x="0" y="0"/></keybind>
<keybind key="W-2"><action name="Maximize"/></keybind>
<keybind key="W-3"><action name="UnMaximize"/><action name="ResizeTo" width="480" height="420"/><action name="MoveTo" x="0" y="0"/></keybind>
</keyboard></labwc_config>
RC

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
go() { from_here; ctrl l; wtype -s 80 "$1" -k Return -s 30; }
n_made() { grep -c "^begin $1" "$BWRAP_LOG"; }
n_said() { tail -n "+$((mark + 1))" "$w/out" | grep -cF -- "$1"; }
line_of() { tail -n "+$((mark + 1))" "$w/out" | grep -nF -- "$1" | head -n 1 | cut -d : -f 1; }
# The last number after TEXT.
last() { tail -n "+$((mark + 1))" "$w/out" | sed -n "s/.*$1 \([0-9]*\).*/\1/p" | tail -n 1; }
one_click() { "$pointer" 1280 720 to "$1" "$2" wait 60 down up wait 60; }
two_clicks() { "$pointer" 1280 720 to "$1" "$2" wait 60 down up wait 40 down up wait 60; }
wheel() { "$pointer" 1280 720 to "$1" "$2" wait 60 wheel "$3" wait 60; }
gsettings set org.dodotux.banyan sidebar false
gsettings set org.dodotux.banyan view gallery

start "$bin" "$h/isles"
expect "a folder is shown with its first file" "gallery 'isles'" "selected 'a'" "gallery asks about 1"
expect "a folder: the pictures in it" "gallery has a picture of 256 by 192"
super 1; sleep 0.3
from_here; key Right
expect "the next one, with nothing in it: its icon" "selected 'empty'" "gallery shows an icon"
sleep 0.4; from_here; key Down
expect "an arrow that points down leads on too" "selected 'photo.jpg'" "gallery has a picture of 256 by 192"
sleep 0.4
# 960 less 28 is wider than a photo that is as high as there is room for.
side=$(sed -n 's/^begin photo //p' "$BWRAP_LOG" | grep -vx 256 | head -n 1)
[ "${side:-0}" -gt 400 ] && [ "$side" -lt 640 ] || fail "its picture is made for its place, not ${side:-at all}"
[ -z "$(find "$h/.cache/thumbnails" -path '*/x*' -name '*.png')" ] || fail "and nothing larger than a thumbnail is kept"
echo "PASS its picture is made for its place, and not kept" >>"$w/results"
from_here; key Up
expect "up leads back" "selected 'empty'"
type "spo"; sleep 0.8
[ "$(n_made bad)" -ge 1 ] || fail "one that cannot be made is tried"
from_here; key Left; sleep 0.6; key Right
expect "one that has no picture has its icon" "selected 'spoilt.jpg'" "gallery shows an icon"
sleep 0.4; refuse "and no other" "gallery has a picture of 0"
from_here; key Right
expect "a text: its first lines" "gallery text 'Boat leaves 07:40'"
from_here; key Right; sleep 0.3
refuse "the last one is the last" "selected"
from_here; wtype -M shift -k Left -k Left -m shift; sleep 0.6
expect "several files" "status '3 selected"
from_here; key Home Return
expect "Enter goes into a folder" "path 'Home/isles/a'" "selected 'deep'"
sleep 0.3; from_here; key BackSpace; sleep 0.3; key Right; from_here; key Return
expect "one with nothing in it says so, and has no picture" "says 'Folder is empty'" "gallery without a picture"
from_here; key BackSpace
expect "and the way back" "path 'Home/isles'" "selected 'empty'" "gallery asks about 1"

from_here; key Home; sleep 0.5; from_here; two_clicks 480 200
expect "a double click on the picture is one on the file" "path 'Home/isles/a'"

go "~/row"; expect "a long row" "folder 'row' ready: 60 files" "selected 'r01.jpg'"
sleep 1; before=$(wc -l <"$BWRAP_LOG")
from_here; for i in 1 2 3 4 5 6 7 8 9 10; do wtype -k Right; done
expect "an arrow that is held down" "selected 'r11.jpg'" "strip at "
sleep 0.5
[ "$(n_said "gallery asks")" -le 2 ] || fail "asks about every file it passes: $(n_said "gallery asks")"
# 112 from one to the next, 54 to the middle of one; of the strip 942 are for the files: 960 less its ends and the frame.
at=$(last "strip at")
[ "$at" -ge $((10 * 112 + 54 - 471 - 1)) ] && [ "$at" -le $((10 * 112 + 54 - 471 + 1)) ] || fail "the keys bring the file to the middle: at $at"
echo "PASS brings the file it stops at to the middle, and asks about that alone" >>"$w/results"
# The middle of the file two on is at 704.
from_here; one_click 700 505
expect "a click on another one" "selected 'r13.jpg'"
sleep 0.5; refuse "leaves the strip where it is" "strip at"
from_here; one_click 700 505; sleep 0.3
refuse "so that the same place is the same file" "selected 'r14.jpg'"
from_here; wheel 480 200 1
expect "the wheel over the picture leads to the next one" "selected 'r14.jpg'"
from_here; wheel 480 200 -2
expect "and back" "selected 'r12.jpg'"
sleep 0.6; from_here; wheel 480 505 3; sleep 0.4
refuse "over the strip it selects nothing" "selected"
from_here; one_click 480 505
expect "but moves it" "selected '"
said "selected 'r12.jpg'" && fail "the strip has not moved"
# On a busy machine a key right after a click is lost now and then, with the keyboard it came from; this one may be pressed again.
from_here; for _ in 1 2 3 4; do key End; sleep 0.5; if said "selected 'r60.jpg'"; then break; fi; done
expect "to the end" "selected 'r60.jpg'" "strip at $((60 * 112 - 4 - 942))"

# A picture for the place has more than 256 pixels, a thumbnail has not.
go "~/row"; expect "the row once more" "selected 'r01.jpg'" "gallery has the next one ready"
sleep 0.5; made=$(grep -c "^begin r02 [3-9]" "$BWRAP_LOG"); from_here; key Right
expect "the next picture is made before it is wanted" "selected 'r02.jpg'" "gallery has a picture" "gallery has the next one ready"
[ "$(grep -c "^begin r02 [3-9]" "$BWRAP_LOG")" = "$made" ] || fail "and not made again"
refuse "nor asked for" "gallery wants"
key Right Right; sleep 0.8; from_here; key Left
expect "on the way back" "selected 'r03.jpg'" "gallery has the next one ready"
sleep 0.3; made=$(grep -c "^begin r02 [3-9]" "$BWRAP_LOG"); from_here; key Left
expect "it is the one before" "selected 'r02.jpg'"
sleep 0.5; [ "$(grep -c "^begin r02 [3-9]" "$BWRAP_LOG")" = "$made" ] || fail "that is ready"
echo "PASS that is ready" >>"$w/results"

go "~/sizes"; expect "a small file and large ones" "selected '1.jpg'" "gallery has a picture"
sleep 1; from_here; key End
expect "of a large one its thumbnail" "selected '4.jpg'" "gallery asks" "gallery has a picture"
[ "$(line_of "gallery has a picture")" -lt "$(line_of "gallery asks")" ] || fail "is there before the disk is asked"
sleep 1; from_here; key Home
expect "of the small one" "selected '1.jpg'" "gallery asks" "gallery has a picture"
[ "$(line_of "gallery has a picture")" -gt "$(line_of "gallery asks")" ] || fail "no thumbnail stands in: it would fill the place, and shrink"
echo "PASS nothing stands in that would fill the place, and shrink" >>"$w/results"
sleep 0.3; refuse "nor its icon" "gallery shows an icon"

go "~/sizes/2.jpg"; expect "a photo" "selected '2.jpg'" "gallery has the next one ready"
sleep 0.5; from_here; mv "$h/sizes/2.jpg" "$h/sizes/2b.jpg"
expect "that gets another name" "gallery asks"
sleep 0.6; refuse "is not made once more" "gallery wants"
mv "$h/sizes/2b.jpg" "$h/sizes/2.jpg"; sleep 0.3

go "~/busy"; expect "a photo that takes a while" "selected '1.jpg'" "gallery wants"
from_here; mv "$h/busy/1.jpg" "$h/busy/2.jpg"
expect "gets another name meanwhile: it is made by that" "gallery wants" "gallery has a picture"

go "~/isles/photo.jpg"; expect "a file asked for" "selected 'photo.jpg'"
from_here; gsettings set org.dodotux.banyan preview-pane true
expect "the pane beside it has the words" "preview of 'photo.jpg'" "preview Type 'JPEG image'"
sleep 0.6; refuse "and no picture" "preview has a picture"
from_here; key Right
expect "of the next one too" "preview of 'screen.png'"
sleep 0.5; refuse "still none" "preview has a picture"
from_here; ctrl 1
expect "beside another view it has one" "icons 'isles'" "preview has a picture"
from_here; ctrl 4
expect "and here again none" "gallery 'isles'" "gallery has a picture"
sleep 0.5; from_here; key Left; sleep 0.6; refuse "of any" "preview has a picture"
gsettings set org.dodotux.banyan preview-pane false; sleep 0.5

gsettings set org.dodotux.banyan thumbnails never; from_here; key Right; sleep 0.6
refuse "where no thumbnails are wanted there is no picture" "gallery wants"
gsettings reset org.dodotux.banyan thumbnails

# A screen as large as they come.
go "~/turn"; expect "a text, with a photo after it" "selected '1.txt'" "gallery has the next one ready"
from_here; wlr-randr --output HEADLESS-1 --custom-mode 3840x2160 --scale 1.5; sleep 0.5; super 2
expect "a large screen: the next one is made anew" "gallery has the next one ready"
sleep 1; from_here; key Right
expect "for that" "selected '2.jpg'" "gallery has a picture"
sleep 0.5; refuse "and there before it is wanted" "gallery wants"
go "~/isles/screen.png"; expect "of a kind that takes long" "gallery wants a picture of 1024"
sleep 1; from_here; key Left; sleep 0.5; key Right
expect "of a kind that takes long there is one half way first" "selected 'screen.png'" "gallery wants a picture of 1024" "gallery wants a picture of 2"
from_here; key Left
expect "of a photo there is not" "selected 'photo.jpg'" "gallery wants a picture of 2"
refuse "but the large one at once" "gallery wants a picture of 1024"
go "~/row/r30.jpg"; expect "a file far on" "selected 'r30.jpg'" "strip at "
sleep 0.3; from_here; super 3
expect "in a window that gets narrow" "window is 482 by 420"
sleep 0.5; from_here; "$pointer" 2560 1440 to 240 330 wait 60 down up wait 60
sleep 0.3; near=$(tail -n "+$((mark + 1))" "$w/out" | sed -n "s/.*selected 'r\([0-9]*\).*/\1/p" | tail -n 1)
[ "${near:-30}" -ge 28 ] && [ "${near:-30}" -le 32 ] || fail "is still in sight: r${near:-} is there instead"
echo "PASS is still in sight" >>"$w/results"
finish 1
SESSION

run_session 110 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
