#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The columns while the disk changes under them and keys come fast, against docs/interface.md ("Keys"): in
# a session of its own (tests/session.sh), by banyan's debug lines. A folder that gets another name stays
# open with those in it: at the same place of the list, in a column out of sight that was never read,
# right after a file came to it, in a folder where files come all the time. A file that becomes a folder
# opens, a folder that becomes a file closes. After the selected file is deleted Down goes to the next
# one. Enter goes where the focus is. What is open is what is selected, however fast the keys come. A
# folder made after it was asked for is one of its parent's like any other. A large folder can be entered
# and left while it is being read. Going back to a folder that is a file by now leads to the one it is in.
#
# Usage: tests/follow.sh BANYAN   BANYAN: the program to test
# Exit: 0 passed, 1 failed, 2 could not test, 77 skipped (a tool is missing, outside CI; in CI that fails).
set -eu
export LC_ALL=C
[ "$#" = 1 ] && [ -x "$1" ] || { echo "follow.sh: usage: tests/follow.sh BANYAN (an executable)" >&2; exit 2; }
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
me=follow.sh
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=tests/session.sh
. "$here/session.sh"
need_session
work=$(mktemp -d "${TMPDIR:-/tmp}/banyan-follow.XXXXXX") || { echo "follow.sh: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

home=$work/home
mkdir -p "$home/same/foo/in" "$home/same/zed" "$home/far/a/b/c/d" "$home/busy/a/b/c" "$home/kind/a" "$home/kind/z" \
	"$home/focus/a/in-a" "$home/focus/b/in-b" "$home/fast/a/in" "$home/fast/b/in" "$home/fast/c/in" "$home/later" \
	"$home/del" "$home/turned/one/two" "$home/open"
printf 'x' >"$home/open/file.nothing-opens-this"
: >"$home/kind/x"
: >"$home/far/a/b/c/d/f1"
(cd "$home/del" && touch f01 f02 f03 f04 f05)
mkdir "$home/held"
(cd "$home/held" && touch f01 f02 f03 f04 f05)
sizes="4000 8000 12000 20000"
for n in $sizes; do
	mkdir -p "$home/of-$n/0" "$home/of-$n/a" "$home/of-$n/b" "$home/of-$n/c"
	(cd "$home/of-$n/a" && seq "$n" | xargs touch)
done
export sizes

cat >"$work/session.sh" <<'SESSION'
set -u
# shellcheck source=tests/steps.sh
. "$here/steps.sh"
h=$w/home
# The next window; the one before it is closed.
next() {
	if [ -n "${pid:-}" ]; then sleep 0.2; wtype -M alt -k F4 -m alt; wait "$pid" 2>/dev/null; fi
	start "$bin" "$1"
	expect "$2" "folder '$(basename "$1")' ready"
	sleep 0.4
}

go() { from_here; wtype -s 50 -M ctrl -k l -m ctrl -s 50 "$1" -k Return -s 30; }
back() { from_here; wtype -s 50 -M alt -k Left -m alt -s 30; }

next "$h/same/foo" "a folder"
from_here; mv "$h/same/foo" "$h/same/foo2"
expect "another name at the same place of the list" "columns 'Home/same/foo2'"
sleep 0.6
refuse "it does not call itself missing" "says 'This"
from_here; key Down
expect "and is what the keys go to" "selected 'in'"

next "$h/far/a/b/c/d" "a deep folder"
from_here; mv "$h/far" "$h/away"
expect "a folder out of sight gets another name" "columns 'Home/away/a/b/c/d'"
: >"$h/away/a/b/c/d/f9"
sleep 0.4
key End Up
expect "and what comes to the deepest is seen, what was there stays" "selected 'f9'" "selected 'f1'"

next "$h/busy/a/b/c" "a folder in a busy one"
: >"$h/busy/a/new"
from_here; mv "$h/busy/a" "$h/busy/z"
expect "another name right after a file came" "columns 'Home/busy/z/b/c'"
n=0
while [ "$n" -lt 25 ]; do n=$((n + 1)); : >"$h/busy/f$n"; sleep 0.05; done
mv "$h/busy/z" "$h/busy/y"
expect "another name while files keep coming" "columns 'Home/busy/y/b/c'"
sleep 0.8
refuse "nothing closed on the way" "columns 'Home/busy/z'"
refuse "nothing was called missing" "says 'This"

next "$h/kind" "a folder with a file in it"
key Home Down Down
expect "the file is selected" "selected 'x'"
from_here; rm "$h/kind/x"; mkdir "$h/kind/x"
expect "a selected file that becomes a folder opens" "columns 'Home/kind/x'"
key Home End
from_here; key Up Down; sleep 0.3
from_here; rmdir "$h/kind/z"; : >"$h/kind/z"
expect "an open folder that becomes a file closes" "columns 'Home/kind'"

next "$h/del" "five files"
key Home Down Down
expect "the third is selected" "selected 'f03'"
from_here; rm "$h/del/f03"; sleep 0.4; key Down
expect "after it is deleted Down goes to the next one" "selected 'f04'"

next "$h/focus" "two folders"
key Home
from_here; wtype -s 50 -M ctrl -k Down -m ctrl -s 50 -k Return -s 30
expect "Enter goes to the folder with the focus" "columns 'Home/focus/b" "active 'b'"

next "$h/fast" "three folders"
key Home; sleep 0.3
from_here; wtype -s 80 -k Down -s 60 -k Down -s 15 -k Tab -s 15 -k Down -s 60
expect "keys that leave a column before it rested: what is selected there is open" "selected 'c'" "columns 'Home/fast/c'"

next "$h/later" "where the way begins"
go "~/turned/one/two"
expect "a folder to come back to" "path 'Home/turned/one/two'"
# With the folder it is in still open, and with that read anew.
for there in "~/turned/one" "~/turned" "/"; do
	go "$there"
	expect "from there to $there" "path '"
	sleep 0.3
	rmdir "$h/turned/one/two"; : >"$h/turned/one/two"
	sleep 1.6; back
	# At once, not when the folder is looked at again a second later.
	sleep 0.6
	said "path 'Home/turned/one'" || fail "back from $there to what is a file by now: the folder it is in opens"
	echo "PASS back from $there to what is a file by now: the folder it is in opens" >>"$w/results"
	sleep 0.4; from_here; rm "$h/turned/one/two"; mkdir "$h/turned/one/two"
	expect "it is a folder again" "path 'Home/turned/one/two'"
done
go "/"
expect "away once more" "path 'System'"
rmdir "$h/turned/one/two"; : >"$h/turned/one/two"; back; sleep 0.5; back
expect "and back goes on from there, not to the same place" "path 'Home/later'"

# The large folder is ready while the key has not rested; which size takes that long depends on the machine.
for size in $sizes; do
	next "$h/of-$size" "a folder with one of $size files"
	key Home; sleep 0.2
	from_here; wtype -s 80 -k Down -s 8 -k Right -s 8 -k Left -s 8 -k Down -s 30 -k Down -s 60
	expect "that is entered and left while it is read" "selected 'c'" "columns 'Home/of-$size/c'"
done

# A write in the folder while an arrow has not rested: what is selected in the end is what is found again.
next "$h/held" "files, and a write among them"
key Home; sleep 0.3
(sleep 0.1; echo x >>"$h/held/f05") &
wtype -s 50 -k Down -s 25 -k Down -s 25 -k Down -s 300; sleep 0.4
go "~/later"
expect "away from them" "path 'Home/later'"
back; sleep 0.8
expect "the last one was remembered" "selected 'f04'"

# Another name for the selected file, and a key before the list has learned of it.
next "$h/held" "files, and one of them gets another name"
key Home Down; sleep 0.3
(sleep 0.07; mv "$h/held/f02" "$h/held/g02") &
wtype -s 100 -k Left -s 30; sleep 0.6
go "~/later"
expect "away once more" "path 'Home/later'"
back; sleep 0.8
expect "it is selected under its new name" "selected 'g02'"

# The program is held for a moment, as a busy one is: it gets both keys at once.
next "$h/open" "a file to open"
key Home; sleep 0.2
timeout 10 "$bin" "$h/del" >/dev/null 2>&1; sleep 0.8; wtype -M alt -k Tab -m alt; sleep 0.4
kill -STOP "$pid"; wtype -s 100 -k Return -s 30 -M alt -k F4 -m alt -s 100; kill -CONT "$pid"; sleep 1
if kill -0 "$pid" 2>/dev/null; then echo "PASS a window that closes right after a file was opened leaves the others" >>"$w/results"
else fail "a window that closes right after a file was opened leaves the others"; fi

start_gone() { sleep 0.2; wtype -M alt -k F4 -m alt; wait "$pid" 2>/dev/null; start "$bin" "$h/later/gone"; }
start_gone
expect "a folder that is not there" "folder 'gone' failed"
sleep 0.4
mkdir "$h/later/gone"
expect "is shown once it is made" "folder 'gone' ready"
from_here; mv "$h/later/gone" "$h/later/here"
expect "and followed like any other" "columns 'Home/later/here'"
finish 1
SESSION

run_session 120 "$work/session.sh" || true
report_steps
report_criticals "$work/out"
[ "$failures" = 0 ] || { echo "--- the end of banyan's output"; tail -n 12 "$work/out"; }
echo "== $failures failed"
[ "$failures" = 0 ]
