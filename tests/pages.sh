#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# A document in the preview window, against docs/interface.md ("The preview window", "Preview plugins"): in a session of its own
# (tests/session.sh), by the debug lines of the window and what the plugin writes down (tests/bad-provider.c, which shows files called *.epub and goes
# wrong as they say). Its pages are scrolled with keys and the wheel; only those near what is seen are asked for; a page that cannot be drawn takes
# no other with it; whatever becomes of the plugin the window stays; none is left when the document is out of sight. At the end a PDF file by
# the real plugin. No sandbox here: tests/fake-bwrap.
#
# Usage: tests/pages.sh PREVIEW ASK_PREVIEW NEW_PNG POINTER BAD_PROVIDER PREVIEW_PDF   PREVIEW: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 6 ] && [ -x "$1" ] && [ -x "$2" ] && [ -x "$3" ] && [ -x "$4" ] && [ -x "$5" ] && [ -x "$6" ] || { echo "pages.sh: usage: tests/pages.sh PREVIEW ASK_PREVIEW NEW_PNG POINTER BAD_PROVIDER PREVIEW_PDF" >&2; exit 2; }
full() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
bin=$(full "$1")
ask=$(full "$2")
new_png=$(full "$3")
hand=$(full "$4")
bad_provider=$(full "$5")
preview_pdf=$(full "$6")
export ask hand
me=pages.sh
also=wlrctl
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-pages.XXXXXX") || { echo "pages.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

h=$work/home
mkdir -p "$h/f"
"$new_png" "$h/f/wide.png" 400 250 || { echo "pages.sh: cannot make a picture" >&2; exit 2; }
# The zero says that it is no text.
for does in good brief long locked silent-open crash-open crash-page refuse-page silent-page slow cover long-crash long-silent crash-first low roll slow-sizes; do printf '%s \000' "$does" >"$h/f/$does.epub"; done
printf 'no plugin \000' >"$h/f/other.mobi"
# Six pages, and no list of where they are in the file: poppler finds them all the same.
{
	printf '%%PDF-1.4\n1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n2 0 obj\n<< /Type /Pages /Count 6 /Kids [3 0 R 3 0 R 3 0 R 3 0 R 3 0 R 3 0 R] >>\nendobj\n'
	printf '3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 640 360] >>\nendobj\ntrailer\n<< /Size 4 /Root 1 0 R >>\n%%%%EOF\n\000'
} >"$h/f/slides.pdf"
# shellcheck source=tests/preview-service.sh
. "$here/preview-service.sh"
mkdir -p "$h/.local/share/dodo/previewers"
printf '[Previewer Entry]\nExec=%s %%i\nMimeType=application/epub+zip;\n' "$bad_provider" >"$h/.local/share/dodo/previewers/bad.previewer"
printf '[Previewer Entry]\nExec=%s %%i\nMimeType=application/pdf;\n' "$preview_pdf" >"$h/.local/share/dodo/previewers/pdf.previewer"

# shellcheck source=tests/plugin-box.sh
. "$here/plugin-box.sh"

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
f=$w/home/f
{ echo "WAYLAND_DISPLAY=$WAYLAND_DISPLAY"; echo "export PATH='$w/box-bin:$PATH' BWRAP_LOG='$w/box' PLUGIN_LOG='$w/plugin'"; } >"$w/display"
mkfifo "$w/in"
"$ask" <"$w/in" >>"$w/out" 2>&1 &
pid=$!
exec 3>"$w/in"
: >"$w/plugin"
show() { from_here; echo "show file://$f/$1" >&3; }
# The plugin that was started last, and whether it is there (one that has ended may wait for its parent to hear of it).
plugin() { sed -n 's/^start //p' "$w/plugin" | tail -n 1; }
is_gone() {
	n=0
	while [ -e "/proc/$2/stat" ] && ! grep -q ') Z ' "/proc/$2/stat" 2>/dev/null; do
		n=$((n + 1)); [ "$n" -le 30 ] || fail "$1"
		sleep 0.1
	done
	echo "PASS $1" >>"$w/results"
}

show good.epub
expect "a document: its window comes with the first page" "plugin has 3 pages open" "pages of 'good.epub'" "preview mapped"
expect "as wide as a text, 85 % of the screen high" "window of 860 by 633"
expect "in the pixels it is seen with, and the next one ready" "page 2 has 828 by 1236"
sleep 0.3; refuse "the first is not drawn twice" "page 1 has"
if grep -q '^page 2' "$w/plugin"; then fail "the third is not asked for"; else echo "PASS the third is not asked for" >>"$w/results"; fi
from_here; key Down
expect "an arrow down scrolls it" "pages scrolled to 60"
sleep 0.2; refuse "and leads to no other file" "step "
from_here; key Up Up
expect "up as far as it goes" "pages scrolled to 0"
from_here; key Next
expect "Page Down goes to the next page" "pages scrolled to 1254" "at page 2 of 3" "page 3 has"
from_here; key Down Prior
expect "Page Up to the beginning of this one" "pages scrolled to 1254"
from_here; key Prior
expect "and then to the one before" "pages scrolled to 0" "at page 1 of 3"
from_here; key End
expect "End to the end" "at page 3 of 3" "pages scrolled to 3159"
from_here; key Next
expect "there Page Down stays at the end" "pages scrolled to 3159"
from_here; key Prior Next
expect "and on the last page it goes on by a screen" "pages scrolled to 2502" "pages scrolled to 3039"
key Next
from_here; key Home
expect "Home to the first" "at page 1 of 3" "pages scrolled to 0"
from_here; "$hand" 1280 720 to 640 360 wait 100 wheel 40 wait 200
expect "the wheel scrolls it" "at page 2 of 3"
from_here; key Right
expect "an arrow to the side leads to another file" "step 5"
from_here; key Home Next
expect "at the beginning of a page" "pages scrolled to 1254"
sleep 0.3; from_here; key f
expect "on the whole screen it is still that, and nothing of the one before" "on the whole screen" "pages stay at 708" "page 2 has 466 by 696"
key Escape; sleep 0.4
from_here; key Down Down; sleep 0.2; from_here; key f
expect "from the midst of a page it is all of that one" "on the whole screen" "pages stay at 708"
key Escape; sleep 0.4; key Home; sleep 0.3
from_here; key f
expect "on the whole screen a page is seen as a whole" "on the whole screen" "page 1 has 464 by 696"
from_here; key Next
expect "and the next one a key away" "at page 2 of 3" "pages scrolled to 708"
from_here; key Escape
expect "in the window again it is the page that was read" "in a window" "page 2 has 828 by 1236"
sleep 0.6; refuse "none in between" "at page"
n=$(tail -n "+$((mark + 1))" "$w/out" | grep -c 'page 2 has')
[ "$n" = 1 ] && echo "PASS and it is drawn once" >>"$w/results" || fail "and it is drawn once: $n times"

its=$(plugin)
show wide.png
expect "a picture after it" "picture of 'wide.png'" "pages gone"
is_gone "nothing of the plugin is left" "$its"
show long.epub
expect "a long one" "plugin has 600 pages open" "pages of 'long.epub'"
from_here; key End
expect "to its end at once" "at page 600 of 600" "page 600 has"
sleep 0.4
n=$(awk '/^start/ { n = 0 } /^page/ { n++ } END { print n }' "$w/plugin")
[ "$n" -le 8 ] && echo "PASS only those near what is seen are asked for" >>"$w/results" || fail "only those near what is seen are asked for: $n"
from_here; key Home
expect "and back" "at page 1 of 600" "page 1 has"

show cover.epub; expect "one whose first page is wider than the others" "page 2 has"
from_here; key End
expect "to its end, though the last pages are higher than was thought" "at page 600 of 600" "page 600 has"
sleep 0.3; at=$(grep -o 'pages stay at .*' "$w/out" | tail -n 1); from_here; key End
expect "it was there already" "pages scrolled to ${at##* }"
show low.epub; expect "one with low pages" "pages of 'low.epub'"
sleep 0.4; refuse "all of them are seen, and it is the first" "at page"
show roll.epub; expect "one page ten times as high as wide has the width of a text" "pages of 'roll.epub'" "window of 860 by 633"
from_here; key Next
expect "and Page Down goes on by a screen" "pages scrolled to 537"
from_here; key Next Prior
expect "and back by one" "pages scrolled to 1074" "pages scrolled to 537"
from_here; key f
expect "on the whole screen it is where it was read" "on the whole screen" "pages stay at 809"
key Escape; sleep 0.4
from_here; key End
expect "it is that long" "pages scrolled to 7707"
: >"$w/plugin"
show long-crash.epub; expect "a page the plugin falls over, among many" "page 2 cannot be shown"
for i in 1 2 3; do key End; sleep 0.3; key Home; sleep 0.3; done
refuse "passed again and again it does not take the others with it" "no more pages"
[ "$(grep -c '^page 1$' "$w/plugin")" = 1 ] && echo "PASS it was asked for once" >>"$w/results" || fail "it was asked for once"
: >"$w/plugin"
show crash-first.epub; expect "a first page the plugin falls over: the others are there" "pages of 'crash-first.epub'" "page 2 has"
[ "$(grep -c '^page 0$' "$w/plugin")" = 1 ] && echo "PASS that one was asked for once too" >>"$w/results" || fail "that one was asked for once too"
show long-silent.epub; expect "a page the plugin hangs over, among many" "pages of 'long-silent.epub'"
from_here; key Next Next Next Next
expect "is not waited for by who has gone past it" "page 2 is not waited for" "page 5 has"

show locked.epub
expect "one with a password: its icon, and why" "says 'This document has a password'" "card of 'locked.epub'"
show other.mobi
expect "one that no plugin takes" "no pages" "card of 'other.mobi'"
show crash-open.epub
expect "one the plugin falls over" "plugin fell" "card of 'crash-open.epub'"
show crash-page.epub
expect "one with a page it falls over" "pages of 'crash-page.epub'" "page 2 cannot be shown"
from_here; key End
expect "has the others" "page 3 has 828 by 1230"
from_here; key Home; sleep 0.2; key End; sleep 0.2; key Home
sleep 0.4; refuse "and is not tried again and again" "no more pages"
show refuse-page.epub
expect "one with a page it refuses" "page 2 cannot be shown"
from_here; key End
expect "has the others too" "page 3 has"

show good.epub; expect "a good one again" "page 2 has"
its=$(plugin)
kill -9 "$its"; sleep 0.3
from_here; key End
expect "its plugin is killed: another one draws the rest" "page 3 has"
[ "$(plugin)" != "$its" ] || fail "by a new process"
for i in 1 2; do kill -9 "$(plugin)"; sleep 0.3; from_here; key Home; sleep 0.4; key End; sleep 0.4; done
expect "three times, and then there is the icon" "no more pages" "card of 'good.epub'"

for i in good slow long silent-open good slow silent-open long; do echo "show file://$f/$i.epub" >&3; sleep 0.05; done
from_here; show wide.png
expect "many that pass by" "picture of 'wide.png'"
sleep 0.5; refuse "the last one stays" "pages of"
# Where the machine is slow a plugin is not there in time: it is enough that it comes once.
seen=
for i in 1 2 3 4 5 6 7 8 9 10; do
	from_here; echo "show file://$f/brief.epub" >&3; sleep 0.02; echo "show file://$f/silent-open.epub" >&3; sleep 0.6
	if tail -n "+$((mark + 1))" "$w/out" | grep -q "pages of 'brief.epub'"; then seen=yes; break; fi
done
[ -n "$seen" ] && echo "PASS one that passes by is seen when it is there soon" >>"$w/results" || fail "one that passes by is seen when it is there soon"
show good.epub; expect "one that hangs does not hold up the next" "pages of 'good.epub'"
show wide.png; expect "a picture again" "picture of 'wide.png'"
for i in $(sed -n 's/^start //p' "$w/plugin"); do is_gone "no plugin of them is left" "$i"; done 2>/dev/null
show silent-page.epub
expect "one that hangs over a page" "pages of 'silent-page.epub'"
its=$(plugin)
show wide.png
is_gone "it goes at once with its document" "$its"
show silent-page.epub
expect "when one stays with it the first page is there" "pages of 'silent-page.epub'"
its=$(plugin)
patience=130
expect "and after ten seconds it is given up" "page 2 cannot be shown: the plugin fell: no answer"
patience=50
is_gone "and killed" "$its"

show slides.pdf
expect "a PDF file by the real plugin" "plugin has 6 pages open" "pages of 'slides.pdf'"
expect "slides are seen as large as there is room for" "window of 1050 by 633" "page 2 has 1018 by 573"
# On the largest screen two of them are more than half of what all may take.
wlr-randr --output HEADLESS-1 --custom-mode 3840x2160; sleep 0.4
from_here; key f; expect "on a screen of 4K" "on the whole screen" "page 1 has 3797 by 2136"
from_here; key Next; expect "the next one is ready, in place of the one before" "page 3 has 3797 by 2136"
from_here; key Down Down Down; sleep 1.5
n=$(tail -n "+$((mark + 1))" "$w/out" | grep -c 'page [0-9]* has')
[ "$n" -le 3 ] && echo "PASS no page goes and comes again without end" >>"$w/results" || fail "no page goes and comes again without end: $n in a second"
key Escape; wlr-randr --output HEADLESS-1 --custom-mode 1280x720; sleep 0.4
show good.epub; expect "a good one" "page 2 has"
its=$(plugin)
key Next; sleep 0.2; from_here; wlrctl toplevel maximize app_id:org.dodotux.Preview
expect "in a wider place the page still begins at the edge" "pages stay at 1884"
from_here; key space
expect "it is closed" "visible no"
is_gone "and its plugin with it" "$its"
sleep 0.3; show wide.png; expect "a picture, for a window" "picture of 'wide.png'"; sleep 0.3
show slow-sizes.epub; expect "one that takes its time" "plugin has 3 pages open"
from_here; echo close >&3
expect "is closed before it has told of its pages, and nobody is asked for a window that is gone" "visible no"
sleep 0.6; show good.epub; expect "once more" "page 2 has"
its=$(plugin)
kill -9 "$("$here/preview-pid.sh")"
is_gone "the window is killed: the plugin ends by itself" "$its"
: >"$w/done"
labwc --exit
SESSION

run_session 130 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
if grep -v '^run ' "$work/box"; then bad "the sandbox is asked for as it should be"; else ok "the sandbox is asked for as it should be"; fi
[ "$failures" = 0 ] || { echo "--- the end of the output"; tail -n "${TAIL:-20}" "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
