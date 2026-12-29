#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Runs shellcheck over every shell script in the repository. This script owns the list: the pre-commit
# hook and CI both call it, so they never lint different sets of files.
#
# Usage: tools/shellcheck-all.sh          lint every script; exit 0 clean, 1 findings, 2 could not lint
#        tools/shellcheck-all.sh --list   print the list and exit
# A shell script is a tracked file named *.sh or one whose first line is a sh, bash or dash shebang.
# Settings shared by every script are in .shellcheckrc. In a repository with foreign history (checks.conf
# foreign-branch, docs/checks.md) a script whose bytes are those of the same path on the foreign branch or
# on the foreign version the work stands on is the other project's and is left out; a script we changed
# is linted whole.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"

list() {
	git ls-files -z | tr '\0' '\n' | while IFS= read -r f; do
		[ -f "$f" ] || continue
		if [ -n "$base" ]; then
			mine=$(git hash-object --no-filters -- "$f") || mine=
			if [ -n "$mine" ] && { [ "$(git rev-parse -q --verify "$F:$f")" = "$mine" ] ||
				[ "$(git rev-parse -q --verify "$base:$f")" = "$mine" ]; }; then continue; fi
		fi
		case $f in
		*.sh) echo "$f" ;;
		*) head -n 1 "$f" 2>/dev/null | grep -Eq '^#!.*(/|env (-S )?)(ba|da)?sh( |$)' && echo "$f" || true ;;
		esac
	done
}

command -v git >/dev/null || { echo "shellcheck-all: git is missing: could not list the scripts" >&2; exit 2; }
base=
# A checks.conf that cannot be read leaves nothing out: every script is linted, as without the keys (the
# text check refuses that checks.conf and says why).
foreign=$(sh tools/checks-conf.sh foreign-branch 2>/dev/null) || foreign=
F=
if [ -n "$foreign" ]; then
	F=$(sh tools/foreign-history.sh ref) || { echo "shellcheck-all: could not tell the foreign history (above): checked nothing" >&2; exit 2; }
	base=$(sh tools/foreign-history.sh base) || { echo "shellcheck-all: could not tell the foreign history (above): checked nothing" >&2; exit 2; }
fi
files=$(list)
if [ "${1:-}" = --list ]; then printf '%s\n' "$files"; exit 0; fi
[ -n "$files" ] || { echo "shellcheck-all: found no shell scripts: checked nothing" >&2; exit 2; }
# Named through a variable so tools/test-hooks.sh can point it at a missing binary; a replacement says so.
shellcheck=${DODOTUX_SHELLCHECK:-shellcheck}
[ -z "${DODOTUX_SHELLCHECK:-}" ] || echo "shellcheck-all: shellcheck is replaced by '$DODOTUX_SHELLCHECK' (DODOTUX_SHELLCHECK)" >&2
if ! command -v "$shellcheck" >/dev/null; then
	echo "shellcheck-all: shellcheck is missing: checked NOTHING. Install it (Debian: apt install shellcheck)." >&2
	exit 2
fi
n=$(printf '%s\n' "$files" | wc -l | tr -d ' ')
version=$("$shellcheck" --version | sed -n 's/^version: //p')
# xargs is the last command of the pipe, so its status (123 when shellcheck found something) is the pipe's.
if printf '%s\n' "$files" | tr '\n' '\0' | xargs -0 "$shellcheck" -x --severity=style; then
	echo "shellcheck-all: $n scripts clean (shellcheck $version)"
else
	echo "shellcheck-all: findings above in $n scripts (shellcheck $version)" >&2
	exit 1
fi
