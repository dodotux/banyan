#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Sets up a clone for the checks (docs/checks.md, "Setting up a clone"), in one step:
#   1. core.hooksPath = .githooks, relative, so the clone can move without losing its hooks;
#   2. .git/info/forbidden-words becomes a link to the machine's one list,
#      ${XDG_CONFIG_HOME:-~/.config}/dodotux/forbidden-words, so a word is added once for every clone. A
#      list the clone already has moves there when the machine has none, and is dropped when it is the
#      same; two lists that differ are refused and both are left as they are. With --no-word-list the
#      clone says it has no list on purpose (git config dodotux.forbiddenWords none) instead;
#   3. .git/info/exclude gets the lines of ${XDG_CONFIG_HOME:-~/.config}/dodotux/exclude it lacks: what a
#      maintainer keeps beside the repository, named only on the machine;
#   4. tools/test-hooks.sh, which must end with "0 failed".
# Running it again changes nothing that is already set up.
#
# Usage: tools/setup-clone.sh [--no-word-list]
# Exit: 0 set up, 1 refused (says what to do), 2 could not.
set -eu
export LC_ALL=C
die() { echo "setup-clone: $*" >&2; exit 2; }
no() { echo "setup-clone: $*" >&2; exit 1; }
# -P: git names the top by its physical path (on macOS $TMPDIR is under /var, a link to /private/var).
root=$(cd "$(dirname "$0")/.." && pwd -P)
cd "$root"
command -v git >/dev/null || die "git is missing: set up nothing"
listed=1
case ${1:-} in
'') ;;
--no-word-list) listed= ;;
*) die "usage: tools/setup-clone.sh [--no-word-list]" ;;
esac
[ "$(git rev-parse --show-toplevel 2>/dev/null)" = "$root" ] || die "$root is not the top of a git clone"
config=${XDG_CONFIG_HOME:-${HOME:?setup-clone: HOME is not set}/.config}/dodotux
# Named through a variable so tools/test-setup-clone.sh can stand in for the hook tests.
hook_tests=${DODOTUX_SETUP_HOOK_TESTS:-tools/test-hooks.sh}

git config core.hooksPath .githooks || die "could not set core.hooksPath"
echo "setup-clone: core.hooksPath = .githooks"

list=$(git rev-parse --git-path info/forbidden-words) || die "could not find .git/info"
case $list in /*) ;; *) list=$root/$list ;; esac
machine=$config/forbidden-words
if [ -z "$listed" ]; then
	git config dodotux.forbiddenWords none || die "could not set dodotux.forbiddenWords"
	echo "setup-clone: no word list on purpose (dodotux.forbiddenWords none): commits say that they skip the words"
elif [ -L "$list" ] && [ "$(readlink "$list")" = "$machine" ] && [ -f "$machine" ]; then
	echo "setup-clone: the word list is already the machine's: $machine"
else
	if [ -f "$list" ] && [ ! -L "$list" ]; then
		if [ ! -e "$machine" ]; then
			mkdir -p "$config" || die "could not make $config"
			cp "$list" "$machine" || die "could not copy the clone's list to $machine"
			echo "setup-clone: the clone's word list is now the machine's: $machine"
		elif ! cmp -s "$list" "$machine"; then
			no "this clone's word list ($list) and the machine's ($machine) differ: merge them into $machine by hand, remove $list, and run this again; nothing changed"
		fi
	elif [ ! -f "$machine" ]; then
		no "no word list on this machine: write the words that must never be published to $machine, one per line, and run this again; a clone that has no list on purpose: tools/setup-clone.sh --no-word-list"
	fi
	rm -f "$list" || die "could not remove $list"
	mkdir -p "$(dirname "$list")" || die "could not make $(dirname "$list")"
	ln -s "$machine" "$list" || die "could not link $list to $machine"
	echo "setup-clone: the word list links to $machine"
fi

extra=$config/exclude
if [ -f "$extra" ]; then
	exclude=$(git rev-parse --git-path info/exclude) || die "could not find .git/info/exclude"
	touch "$exclude" || die "could not write $exclude"
	n=0
	while IFS= read -r line || [ -n "$line" ]; do
		[ -n "$line" ] || continue
		grep -qxF -- "$line" "$exclude" && continue
		printf '%s\n' "$line" >>"$exclude" || die "could not write $exclude"
		n=$((n + 1))
	done <"$extra"
	echo "setup-clone: $n line(s) of $extra added to .git/info/exclude"
fi

log=$(mktemp "${TMPDIR:-/tmp}/setup-clone.XXXXXX") || die "cannot make a file for the log: the hook tests did NOT run"
trap 'rm -f "$log"' EXIT
"$hook_tests" >"$log" 2>&1 && rc=0 || rc=$?
tail -n 1 "$log"
if [ "$rc" != 0 ]; then
	grep '^FAIL' "$log" >&2 || true
	no "the hook tests failed (above, exit $rc): the hooks are on, but do not trust them until $hook_tests ends with 0 failed"
fi
echo "setup-clone: done"
