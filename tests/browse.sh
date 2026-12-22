#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Browsing with the keyboard, against docs/interface.md ("Keys", "Settings and state", "Package and
# command"): a sample tree in a session of its own (tests/session.sh), keys typed with wtype, and what
# banyan did read from its debug lines. Right and Enter open a folder and Left leaves it with that folder
# selected; Ctrl+H shows hidden files and hides them again; gsettings changes the order of an open window;
# Enter opens a file with the default application and never runs it; a file with no application is said
# to have none; a second banyan hands a file to the first, which selects it in its folder; the process
# exits with its last window.
#
# Usage: tests/browse.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "browse.sh: usage: tests/browse.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=browse.sh
# shellcheck source=tests/session.sh
. "$(dirname "$0")/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-browse.XXXXXX") || { echo "browse.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

tree=$work/tree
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
: >"$w/out"
: >"$w/results"
mark=0
# Each wtype plugs in a keyboard of its own (-s: milliseconds): a key typed at once may come before
# banyan has learned of that keyboard, and one unplugged at once may take its key along.
key() { for k in "$@"; do wtype -s 50 -k "$k" -s 30; done; }
ctrl() { wtype -s 50 -M ctrl -k "$1" -m ctrl -s 30; }
# Everything said from now on is an answer to what comes next.
from_here() { mark=$(wc -l <"$w/out"); }
said() { tail -n "+$((mark + 1))" "$w/out" | grep -qF -- "$1"; }
# Each step starts where the last one ended, so the first that fails is the last.
fail() {
	echo "FAIL $1" >>"$w/results"
	tail -n "+$((mark + 1))" "$w/out" | head -n 12 | sed 's/^/     | /' >>"$w/results"
	kill "$pid" 2>/dev/null
	: >"$w/done"
	labwc --exit
	exit 0
}
# LABEL TEXT...: within 5 s banyan says each TEXT.
expect() {
	label=$1
	shift
	for text in "$@"; do
		n=0
		until said "$text"; do
			n=$((n + 1))
			if [ "$n" -gt 50 ] || ! kill -0 "$pid" 2>/dev/null; then
				fail "$label: banyan did not say: $text"
			fi
			sleep 0.1
		done
	done
	echo "PASS $label" >>"$w/results"
}
# LABEL FILE TEXT: within 5 s FILE holds the line TEXT.
expect_file() {
	n=0
	until grep -qxF -- "$3" "$2" 2>/dev/null; do
		n=$((n + 1))
		[ "$n" -le 50 ] || fail "$1: $(cat "$2" 2>&1)"
		sleep 0.1
	done
	echo "PASS $1" >>"$w/results"
}

G_MESSAGES_DEBUG=banyan "$bin" "$w/tree" >"$w/out" 2>&1 &
pid=$!
expect "a folder on the command line is shown" "window mapped" "folder 'tree' ready: 8 files"
sleep 0.5

from_here; key Home
expect "the first file is a folder" "selected 'empty'"
from_here; key Right
expect "Right enters a folder" "folder 'empty' ready: 0 files"
from_here; key Left
expect "Left leaves an empty folder, which is then selected" "folder 'tree' ready: 8 files" "selected 'empty'"
from_here; key Down Return
expect "Enter enters a folder" "selected 'sub'" "folder 'sub' ready: 1 files"
from_here; key Left
expect "Left leaves it, and it is selected" "selected 'sub'"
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
expect "a file with no application: said so" "cannot open 'zz.nothing-opens-this'"
from_here; key Down Return
expect "the next smallest" "selected 'b.txt'"
expect_file "Enter opens a file with the default application" "$w/opened" "$w/tree/b.txt"
gsettings reset org.dodotux.banyan sort-by
n=0
from_here
until said "selected 'run.sh'" || [ "$n" -gt 20 ]; do n=$((n + 1)); key End Up; sleep 0.2; done
key Return
expect_file "Enter on a script opens it" "$w/opened" "$w/tree/run.sh"

from_here
timeout 10 "$bin" "$w/tree/file10.txt" >"$w/second" 2>&1 && rc=0 || rc=$?
if [ "$rc" = 0 ]; then echo "PASS a second banyan exits 0" >>"$w/results"
else fail "a second banyan exits 0: $rc $(tail -n 3 "$w/second")"; fi
expect "a file on the command line is selected in its folder, in a window of its own" \
	"window mapped" "folder 'tree' ready: 8 files" "selected 'file10.txt'"

from_here
timeout 10 "$bin" "$w/tree/missing" >>"$w/second" 2>&1
expect "a path that is not there: said so" "folder 'missing' failed"

for i in 1 2 3; do sleep 0.3; wtype -M alt -k F4 -m alt; done
n=0
while kill -0 "$pid" 2>/dev/null && [ "$n" -le 100 ]; do n=$((n + 1)); sleep 0.1; done
if kill -0 "$pid" 2>/dev/null; then
	echo "FAIL the process exits with its last window: it is still there" >>"$w/results"
	kill "$pid"
	wait "$pid" || true
else
	wait "$pid" && rc=0 || rc=$?
	if [ "$rc" = 0 ]; then echo "PASS the process exits with its last window" >>"$w/results"
	else echo "FAIL the process exits with its last window: exit $rc" >>"$w/results"; fi
fi
: >"$w/done"
labwc --exit
SESSION

run_session 150 "$work/session.sh" && lrc=0 || lrc=$?
while IFS= read -r line; do
	case $line in
	FAIL*) failures=$((failures + 1)) ;;
	esac
	printf '%s\n' "$line"
done <"$work/results"
[ -f "$work/done" ] || { bad "the session did not finish (labwc exit $lrc)"; tail -n 15 "$work/labwc.log"; }
if [ -f "$work/script-ran" ]; then bad "Enter never runs a file: the script ran"; else ok "Enter never runs a file"; fi
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
