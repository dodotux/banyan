#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The preview pane, against docs/interface.md ("The preview pane"): in a session of its own (tests/session.sh), by
# banyan's debug lines. It is not there and asks nothing until it is shown; it tells of a file, a folder, a link and of
# several, with the pictures there are; an arrow that is held down asks about the last file; it follows a file that is
# written. Its place in a wide window, in one of the usual size, and over the files in a narrow one, where Escape sends
# it away and the setting stays as it was.
#
# Not seen here: how it looks, and its second key.
#
# Usage: tests/preview.sh BANYAN NEW_PNG   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 2 ] && [ -x "$1" ] && [ -x "$2" ] || { echo "preview.sh: usage: tests/preview.sh BANYAN NEW_PNG" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
new_png=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
me=preview.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
also=wlrctl
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-preview.XXXXXX") || { echo "preview.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/isles/a/deep" "$home/isles/b" "$home/isles/empty" "$home/.local/share/thumbnailers" "$home/.config/labwc" "$work/tmp"
(cd "$home/isles" && for i in 1 2 3; do echo "good a$i" >"a/$i.jpg"; done; : >a/.hidden; : >b/one)
echo "good photo" >"$home/isles/photo.jpg"
head -c 2500 /dev/zero >"$home/isles/plain"
ln -s photo.jpg "$home/isles/qlink.jpg"
printf 'Boat leaves 07:40\npier 3\n' >"$home/isles/words"
ln -s /no/where "$home/isles/rbroken"
for i in $(seq 1 40); do : >"$home/isles/s$i"; done
ln -s "$(printf 'x\nSize      12 KB')" "$home/isles/zlies"
touch -d 2026-01-02 "$home"/isles/* "$home"/isles/a/* 2>/dev/null || true
printf '[Thumbnailer Entry]\nExec=%s/fake-thumbnailer.sh %%i %%o %%s\nMimeType=image/jpeg;text/plain;\n' "$here" \
	>"$home/.local/share/thumbnailers/a-fake.thumbnailer"
export BWRAP_LOG="$work/log" FAKE_PNG="$work/fake.png" TMPDIR="$work/tmp" PATH="$here/fake-bwrap:$PATH"
"$new_png" "$FAKE_PNG" 256 192 || { echo "preview.sh: cannot make a picture" >&2; exit 2; }
size() { printf '<keybind key="W-%s"><action name="ResizeTo" width="%s" height="600"/><action name="MoveTo" x="0" y="0"/></keybind>' "$1" "$2"; }
echo "<labwc_config><keyboard><default/>$(size 1 1139)$(size 2 960)$(size 3 800)$(size 4 880)</keyboard></labwc_config>" >"$home/.config/labwc/rc.xml"

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
# What the button, F7 and Ctrl+Shift+P do. wtype has no Shift that makes another letter, and GTK does not know the key by it.
the_button() {
	gdbus call --session --dest org.dodotux.Banyan --object-path /org/dodotux/Banyan/window/1 \
		--method org.gtk.Actions.Activate preview '[]' '{}' >/dev/null || fail "the action is there"
}
go() { ctrl l; wtype -s 80 "$1" -k Return -s 30; sleep 0.4; }
n_said() { tail -n "+$((mark + 1))" "$w/out" | grep -cF -- "$1"; }

start "$bin" "$h/isles/photo.jpg"
expect "the columns, with a file selected" "selected 'photo.jpg'"
super 1; sleep 1
refuse "without the pane nothing is shown" "preview of"
refuse "and nothing asked" "preview asks"
from_here; the_button
expect "its button shows it beside the files" "preview of 'photo.jpg'" "panels stand: 190 260 0"
expect "a file: what it is" "preview Type 'JPEG image'" "preview Size '11 bytes'" "preview Modified '2 Jan"
expect "with its thumbnail" "preview has a picture"
[ "$(gsettings get org.dodotux.banyan preview-pane)" = true ] || fail "that is a setting"

from_here; key Down
expect "another one" "preview of 'plain'" "preview Size '2.5"
from_here; key Down
expect "a link: what it leads to, and where" "preview of 'qlink.jpg'" "preview Type 'JPEG image'" "preview Link to 'photo.jpg'"
from_here; key Down
expect "one that leads nowhere" "preview Type 'Broken link'" "preview Link to '/no/where'"
refuse "tells nothing of itself" "preview Size"
from_here; key Home
expect "a folder: how many files are in it" "preview of 'a'" "preview Type 'Folder'" "preview Inside '4 items'"
refuse "and not how large it is" "preview Size"
expect "with the pictures in it" "preview has a picture"
sleep 0.5; [ "$(n_said "preview has a picture")" -ge 3 ] || fail "with all three of them"
from_here; type "zlies"
expect "one that would say more than it is" "preview Link to 'x␤Size      12 KB'"
key Home; sleep 1.1
from_here; type "words"
expect "a text: its first lines" "preview of 'words'" "preview text 'Boat leaves 07:40'"
sleep 1.1; from_here; type "empty"
expect "one with nothing in it" "preview of 'empty'" "preview Inside 'nothing'"
sleep 1.1; type "photo"; sleep 0.5; from_here; wtype -s 50 -M shift -k Down -k Down -m shift -s 30
expect "several files" "preview of '3 items'" "preview Files '3'" "preview Size '2.5"

key End; sleep 0.6; from_here
wtype -s 50 -k Up -k Up -k Up -k Up -k Up -k Up -k Up -k Up -k Up -k Up -k Up -k Up -s 30; sleep 0.8
[ "$(n_said "preview of")" -ge 12 ] || fail "every file that is passed has its name shown"
n=$(n_said "preview asks")
[ "$n" -ge 1 ] && [ "$n" -le 3 ] || fail "but is not asked about: $n questions"
echo "PASS an arrow that is held down asks about the last file" >>"$w/results"

from_here; type "plain"; sleep 0.5; from_here; head -c 7000 /dev/zero >"$h/isles/plain"
expect "a file that is written is followed" "preview Size '7.0"
from_here; mv "$h/isles/plain" "$h/isles/plan"
expect "one that gets another name is called by it" "preview of 'plan'"
from_here; mv "$h/isles/plan" "$h/isles/$(printf 'pl\nSize      12 KB')"
expect "in one line, whatever is in it" "preview of 'pl␤Size      12 KB'"
from_here; mv "$h/isles/$(printf 'pl\nSize      12 KB')" "$h/isles/plain"
expect "and by the first one again" "preview of 'plain'"
from_here; ctrl 2
expect "another view" "list 'isles'" "preview of 'plain'"
ctrl 3; sleep 0.5

from_here; super 2
expect "in a window of 960 the sidebar gives way" "panels stand: 44 260 0"
from_here; super 3
expect "one of 800 has no room for it" "panels stand: 190 0 0" "preview gone"
sleep 0.3; from_here; the_button
expect "there it lies over the files" "panels stand: 190 0 260" "preview of 'plain'"
from_here; key Up
expect "and follows what is selected below it" "preview of 'photo.jpg'"
from_here; key Escape
expect "Escape sends it away" "preview gone" "panels stand: 190 0 0"
[ "$(gsettings get org.dodotux.banyan preview-pane)" = true ] || fail "and leaves the setting alone"
from_here; the_button; expect "once more" "panels stand: 190 0 260"
from_here; super 1
expect "with room again it is beside the files" "panels stand: 190 260 0"
from_here; the_button
expect "its button hides it" "preview gone"
[ "$(gsettings get org.dodotux.banyan preview-pane)" = false ] || fail "in the setting too"
from_here; key F7
expect "and its key shows and hides it too" "preview of 'photo.jpg'"
from_here; key F7
expect "either way" "preview gone"
sleep 0.4; from_here; key Down; key Up; sleep 0.6
refuse "and nothing is asked any more" "preview "
from_here; gsettings set org.dodotux.banyan preview-pane true
expect "the setting shows it" "preview of 'photo.jpg'"

# A pane that was made wider, the next time.
sleep 0.3; wtype -M alt -k F4 -m alt; wait "$pid"
mkdir -p "$h/.local/state/dodo/banyan"
printf '[window]\npreview-width=600\n' >"$h/.local/state/dodo/banyan/state"
start "$bin" "$h/isles/photo.jpg"
expect "the next window" "folder 'isles' ready"; sleep 0.3; super 1
expect "a wider pane" "window is 1139" "room 400:" "preview has a picture"
sleep 0.4; grep -qx "begin photo 1024" "$BWRAP_LOG" || fail "asks for a larger picture"
from_here; super 4
expect "and for a smaller one where it has to be narrower" "panels stand: 44 434 0" "preview wants a picture of 405" "preview has a picture"
sleep 0.4; from_here; super 1
expect "the larger one, which is in memory still, is shown again" "preview wants a picture of 518" "preview has a picture"
sleep 0.3

# One picture after another, which are among the icons already.
super 1; go "~/isles/a"
from_here; ctrl 1
# The pane has pictures of that folder too, before the icons have its files.
expect "among the icons" "icons 'a'" "folder 'a' ready" "thumbnail of '$h/isles/a/3.jpg'"
key End; sleep 0.8; from_here; key Left
expect "a picture that is in sight" "preview of '2.jpg'" "preview asks"
line_of() { tail -n "+$((mark + 1))" "$w/out" | grep -nF -- "$1" | head -n 1 | cut -d : -f 1; }
[ -n "$(line_of "preview has a picture")" ] && [ "$(line_of "preview has a picture")" -lt "$(line_of "preview asks")" ] || fail "is there before the disk is asked"
[ "$(line_of "preview Type")" ] && fail "its type is that of the one before, and stays"
sleep 0.5; refuse "no line goes and comes again" "preview without"
refuse "nor is an icon shown meanwhile" "preview shows an icon"
from_here; gsettings set org.dodotux.banyan thumbnails never
expect "the settings want none" "preview shows an icon"
from_here; gsettings set org.dodotux.banyan thumbnails local
expect "or have them again" "preview has a picture"
from_here; go "~/isles"
expect "a folder has an icon at once" "preview shows an icon"
finish 1
SESSION

run_session 100 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
