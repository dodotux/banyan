#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Tests tools/setup-clone.sh in throwaway clones, with a home of its own (XDG_CONFIG_HOME) and a
# stand-in for the hook tests. Each case sets up a clone and looks at what it became.
#
# Usage: tools/test-setup-clone.sh       exit 0 when every case behaves, 1 otherwise
# Needs git.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
command -v git >/dev/null || { echo "test-setup-clone: git is missing: tested nothing" >&2; exit 2; }
work=$(mktemp -d "${TMPDIR:-/tmp}/test-setup-clone.XXXXXX")
trap 'rm -rf "$work"' EXIT
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
# None of the caller's git variables may point the throwaway clones at another repository.
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_PREFIX GIT_OBJECT_DIRECTORY GIT_CONFIG_PARAMETERS GIT_CONFIG_COUNT
export XDG_CONFIG_HOME="$work/config"
machine=$XDG_CONFIG_HOME/dodotux/forbidden-words
# A stand-in for the hook tests: passes unless the file it names exists.
printf '#!/bin/sh\necho "== 0 failed"\n[ ! -e "%s" ]\n' "$work/hooks-fail" >"$work/hook-tests"
chmod +x "$work/hook-tests"
export DODOTUX_SETUP_HOOK_TESTS="$work/hook-tests"

n=0
# A new clone, its path in $c, its list path in $list, and a clean machine.
fresh() {
	n=$((n + 1))
	c=$work/clone$n
	git init -q "$c"
	mkdir -p "$c/tools"
	cp "$root/tools/setup-clone.sh" "$c/tools/"
	list=$c/.git/info/forbidden-words
	rm -rf "$XDG_CONFIG_HOME" "$work/hooks-fail"
}
run() { out=$(sh "$c/tools/setup-clone.sh" "$@" 2>&1) && rc=0 || rc=$?; }
machine_list() { mkdir -p "$(dirname "$machine")" && printf '%s\n' "$@" >"$machine"; }
linked() { [ -L "$list" ] && [ "$(readlink "$list")" = "$machine" ]; }
said() { printf '%s\n' "$out" | grep -qF -- "$1"; }

fresh; machine_list zebrafinch
git -C "$c" config core.hooksPath "$c/.githooks"
run
if [ "$rc" = 0 ] && [ "$(git -C "$c" config core.hooksPath)" = .githooks ]; then ok "core.hooksPath becomes .githooks, relative"
else bad "core.hooksPath becomes .githooks, relative (exit $rc): $(git -C "$c" config core.hooksPath)"; fi
if linked; then ok "a clone without a list links to the machine's"; else bad "a clone without a list links to the machine's: $out"; fi

fresh; printf 'zebrafinch\n' >"$list"
run
if [ "$rc" = 0 ] && linked && [ "$(cat "$machine")" = zebrafinch ]; then ok "the clone's list moves to a machine that has none"
else bad "the clone's list moves to a machine that has none (exit $rc): $out"; fi

fresh; machine_list zebrafinch; printf 'zebrafinch\n' >"$list"
run
if [ "$rc" = 0 ] && linked; then ok "the clone's list, the same as the machine's, becomes a link"
else bad "the clone's list, the same as the machine's, becomes a link (exit $rc): $out"; fi

fresh; machine_list zebrafinch; printf 'zebrafinch\nlyrebird\n' >"$list"
run
if [ "$rc" = 1 ] && [ ! -L "$list" ] && [ "$(wc -l <"$list" | tr -d ' ')" = 2 ] && [ "$(cat "$machine")" = zebrafinch ] && said "differ"; then
	ok "two lists that differ: refused, both kept"
else bad "two lists that differ: refused, both kept (exit $rc): $out"; fi

fresh
run
if [ "$rc" = 1 ] && [ ! -e "$list" ] && said "no word list on this machine"; then ok "no list anywhere: refused, says what to do"
else bad "no list anywhere: refused, says what to do (exit $rc): $out"; fi

fresh; machine_list zebrafinch; ln -s "$work/no-such-list" "$list"
run
if [ "$rc" = 0 ] && linked; then ok "a link to no list is linked again to the machine's"
else bad "a link to no list is linked again to the machine's (exit $rc): $out"; fi

fresh
run --no-word-list
if [ "$rc" = 0 ] && [ "$(git -C "$c" config dodotux.forbiddenWords)" = none ] && [ ! -e "$list" ]; then
	ok "--no-word-list: the clone says it has no list on purpose"
else bad "--no-word-list: the clone says it has no list on purpose (exit $rc): $out"; fi

fresh; machine_list zebrafinch
printf 'notes/\nscratch.txt\n' >"$XDG_CONFIG_HOME/dodotux/exclude"
printf 'scratch.txt\n' >>"$c/.git/info/exclude"
run
run
if [ "$rc" = 0 ] && [ "$(grep -cxF notes/ "$c/.git/info/exclude")" = 1 ] && [ "$(grep -cxF scratch.txt "$c/.git/info/exclude")" = 1 ]; then
	ok "the machine's exclude lines are added once, run after run"
else bad "the machine's exclude lines are added once, run after run (exit $rc): $(tr '\n' '|' <"$c/.git/info/exclude")"; fi

fresh; machine_list zebrafinch
cp "$c/.git/info/exclude" "$work/exclude-before"
run
if [ "$rc" = 0 ] && cmp -s "$c/.git/info/exclude" "$work/exclude-before"; then ok "no exclude file on the machine: .git/info/exclude unchanged"
else bad "no exclude file on the machine: .git/info/exclude unchanged (exit $rc)"; fi

fresh; machine_list zebrafinch; : >"$work/hooks-fail"
run
if [ "$rc" = 1 ] && said "the hook tests failed"; then ok "hook tests that fail: refused"
else bad "hook tests that fail: refused (exit $rc): $out"; fi

fresh; machine_list zebrafinch
mkdir -p "$c/sub/tools" && cp "$root/tools/setup-clone.sh" "$c/sub/tools/"
out=$(sh "$c/sub/tools/setup-clone.sh" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && [ -z "$(git -C "$c" config core.hooksPath)" ] && [ ! -e "$list" ]; then
	ok "not at the top of a clone: could not, and changed nothing in the clone around it"
else bad "not at the top of a clone: could not, and changed nothing in the clone around it (exit $rc): $out"; fi

fresh; machine_list zebrafinch
ln -s "$c" "$work/link$n"
out=$(sh "$work/link$n/tools/setup-clone.sh" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 0 ] && linked; then ok "a clone reached through a symbolic link is set up"
else bad "a clone reached through a symbolic link is set up (exit $rc): $out"; fi

echo "== $failures failed"
[ "$failures" = 0 ]
