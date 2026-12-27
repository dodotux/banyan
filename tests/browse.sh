#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Browsing with the keyboard, against docs/interface.md ("Keys", "Settings and state", "Package and
# command"): a sample tree in a session of its own (tests/session.sh), keys typed with wtype, and what
# banyan did read from its debug lines. A folder opens beside the one it is in as it is selected, Right
# and Enter go there and Left comes back; Ctrl+H shows hidden files and hides them again; gsettings
# changes the order of an open window; Enter opens a file with the default application and never runs it;
# a file with no application is said to have none; the first letters of a name lead to it; a second banyan hands a file to the first, which
# selects it in its folder; the process exits with its last window. The columns: tests/columns.sh.
#
# Usage: tests/browse.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "browse.sh: usage: tests/browse.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=browse.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-browse.XXXXXX") || { echo "browse.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

tree=$work/home/tree
mkdir -p "$work/home/names/Mango" "$work/home/names/mint"
touch "$work/home/names/mint 2" "$work/home/names/apple" "$work/home/names/x"
mkdir -p "$tree/empty" "$tree/sub" "$work/home/.local/share/applications" "$work/home/.config"
: >"$tree/sub/inside"
head -c 30 /dev/zero | tr '\0' a >"$tree/a.txt"
head -c 10 /dev/zero | tr '\0' b >"$tree/b.txt"
head -c 20 /dev/zero | tr '\0' c >"$tree/file2.txt"
head -c 40 /dev/zero | tr '\0' d >"$tree/file10.txt"
: >"$tree/.hidden"
# A script with its execute bit on: Enter opens it, it must not run.
printf '#!/bin/sh\n: >"%s/script-ran"\n' "$work" >"$tree/run.sh"
printf '\001\002\003' >"$tree/zz.nothing-opens-this"
chmod +x "$tree/run.sh"
# The default application for text: writes down what it was asked to open.
# shellcheck disable=SC2016 # $1 is the opener's own
printf '#!/bin/sh\necho "$1" >>"%s/opened"\n' "$work" >"$work/opener"
chmod +x "$work/opener"
printf '[Desktop Entry]\nType=Application\nName=Opener\nExec=%s %%f\nMimeType=text/plain;application/x-shellscript;\n' \
	"$work/opener" >"$work/home/.local/share/applications/opener.desktop"
printf '[Default Applications]\ntext/plain=opener.desktop\napplication/x-shellscript=opener.desktop\n' \
	>"$work/home/.config/mimeapps.list"

# What runs inside the session. Each step is one line in $w/results.
cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"

start "$bin" "$w/home/tree"
expect "a folder on the command line is shown" "window mapped" "folder 'tree' ready: 8 files"
sleep 0.5

from_here; key Home
expect "the first file is a folder, which opens beside it" "selected 'empty'" "folder 'empty' ready: 0 files"
from_here; key Right
expect "Right enters a folder" "active 'empty'"
from_here; key Left
expect "Left leaves an empty folder" "active 'tree'"
from_here; key Down Return
expect "Enter enters a folder and selects its first file" "selected 'sub'" "active 'sub'" "selected 'inside'"
from_here; key Left
expect "Left leaves it" "active 'tree'"
from_here; key Down Down Down
expect "names are in their order, numbers as numbers" "selected 'a.txt'" "selected 'b.txt'" "selected 'file2.txt'"

from_here; ctrl h; sleep 0.3; key Home Down Down
expect "Ctrl+H shows hidden files" "selected '.hidden'"
expect_file "Ctrl+H writes the setting" "$w/home/.config/glib-2.0/settings/keyfile" "show-hidden=true"
ctrl h; sleep 0.3
from_here; key Home Down Down
expect "Ctrl+H hides them again" "selected 'a.txt'"

# The order arrives through a file, a thread and the disk: asked until it is there.
gsettings set org.dodotux.banyan sort-by size
n=0
from_here
until said "selected 'zz.nothing-opens-this'" || [ "$n" -gt 20 ]; do n=$((n + 1)); key Home Down Down; sleep 0.2; done
expect "gsettings changes the order of an open window: the smallest file is first" "selected 'zz.nothing-opens-this'"

from_here; key Return
expect "a file with no application: said so" "message 'Cannot open “zz.nothing-opens-this”: "
from_here; key Down Return
expect "the next smallest" "selected 'b.txt'"
expect "that one is opened by the default application itself, nobody is asked" "opens 'b.txt' with 'opener.desktop'"
expect_file "Enter opens a file with the default application" "$w/opened" "$w/home/tree/b.txt"
gsettings reset org.dodotux.banyan sort-by
n=0
from_here
# While the old order is still there run.sh is only come by: the last one selected counts.
selected() { tail -n "+$((mark + 1))" "$w/out" | grep -F "selected '" | tail -n 1 | grep -qF -- "selected '$1'"; }
until selected run.sh || [ "$n" -gt 20 ]; do n=$((n + 1)); key End Up; sleep 0.2; done
key Return
expect_file "Enter on a script opens it" "$w/opened" "$w/home/tree/run.sh"

from_here
timeout 10 "$bin" "$w/home/tree/file10.txt" >"$w/second" 2>&1 && rc=0 || rc=$?
if [ "$rc" = 0 ]; then echo "PASS a second banyan exits 0" >>"$w/results"
else fail "a second banyan exits 0: $rc $(tail -n 3 "$w/second")"; fi
expect "a file on the command line is selected in its folder, in a window of its own" \
	"window mapped" "folder 'tree' ready: 8 files" "selected 'file10.txt'"

from_here
timeout 10 "$bin" "$w/home/tree/missing" >>"$w/second" 2>&1
expect "a path that is not there: said so" "folder 'missing' failed"

from_here
timeout 10 "$bin" "$w/home/names" >>"$w/second" 2>&1
expect "a folder with names" "folder 'names' ready: 5 files"
sleep 0.4
from_here; type mi
expect "letters lead to the name they begin, in any case, on the way to it too" "selected 'mint'" "columns 'Home/names/mint'"
sleep 1.1
from_here; type "MINT 2"
expect "a space belongs to a name that was begun" "selected 'mint 2'"
sleep 1.1
from_here; type m; sleep 0.2; type m; sleep 0.2; type m
expect "the same letter goes from name to name and round" "selected 'Mango'" "selected 'mint'" "selected 'mint 2'"
sleep 1.1
from_here; type min; sleep 0.3
last=$(tail -n "+$((mark + 1))" "$w/out" | sed -n "s/.*selected '\(.*\)'$/\1/p" | tail -n 1)
if [ "$last" = mint ]; then echo "PASS a name that is typed leads to the first one, wherever the user was" >>"$w/results"
else fail "a name that is typed leads to the first one, wherever the user was: $last"; fi
from_here; type a
refuse "letters that begin no name lead nowhere" "selected 'apple'"
from_here; key Up; type a
expect "after another key a name begins anew" "selected 'apple'"

finish 4
SESSION

run_session 150 "$work/session.sh" || true
report_steps
if [ -f "$work/script-ran" ]; then bad "Enter never runs a file: the script ran"; else ok "Enter never runs a file"; fi
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
