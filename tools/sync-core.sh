#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Brings the check core from its source, this repository, into another one (docs/checks.md, "How the
# core reaches another repository"): copies every file of tools/core-files as committed at this
# repository's HEAD, writes .core/source (the commit and the sha256 of every file), removes the files
# an older core had and this one does not, and makes one commit there,
# "chore(checks): take the check core from dodotux <commit>", which that repository's hooks check.
# HEAD must be on origin/dev or origin/main, which the other repository's CI fetches to compare the
# bytes; the core files must have no uncommitted changes here, and the other repository nothing staged.
#
# Usage: tools/sync-core.sh TARGET   TARGET: the top of the other repository's clone
# Exit: 0 committed (or nothing to bring), 1 refused (said why), 2 could not.
set -eu
export LC_ALL=C
die() { echo "sync-core: $*" >&2; exit 2; }
# Only the two repositories named here: none of the caller's git variables may point at a third.
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_PREFIX GIT_OBJECT_DIRECTORY GIT_CONFIG_PARAMETERS GIT_CONFIG_COUNT
no() { echo "sync-core: $*" >&2; exit 1; }
# -P: git names the top by its physical path (on macOS $TMPDIR is under /var, a link to /private/var).
root=$(cd "$(dirname "$0")/.." && pwd -P)
cd "$root"
[ "$#" = 1 ] || die "usage: tools/sync-core.sh TARGET"
command -v git >/dev/null || die "git is missing: brought nothing"
if command -v sha256sum >/dev/null; then sum() { sha256sum <"$1" | cut -d' ' -f1; }
elif command -v shasum >/dev/null; then sum() { shasum -a 256 <"$1" | cut -d' ' -f1; }
else die "neither sha256sum nor shasum is installed: brought nothing"; fi
src=$("$root/tools/checks-conf.sh" core-source) || die "could not read checks.conf (above): brought nothing"
[ "$src" = yes ] || no "this repository is not the source of the core (checks.conf: core-source yes): run it from the monorepo"
target=$(cd "$1" 2>/dev/null && pwd -P) || die "no directory $1"
[ "$(git -C "$target" rev-parse --show-toplevel 2>/dev/null)" = "$target" ] || die "$target is not the top of a git clone"
[ "$target" != "$root" ] || no "the target is this repository"

head=$(git rev-parse HEAD) || die "this repository has no HEAD"
short=$(git rev-parse --short HEAD)
on=
for b in origin/dev origin/main; do
	if git rev-parse -q --verify "$b^{commit}" >/dev/null && git merge-base --is-ancestor "$head" "$b"; then on=$b; break; fi
done
[ -n "$on" ] || no "HEAD ($short) is on neither origin/dev nor origin/main: push the core's change to dev first (and fetch), or the other repository's CI cannot fetch it"
work=$(mktemp -d "${TMPDIR:-/tmp}/sync-core.XXXXXX") || die "cannot make a work directory"
trap 'rm -rf "$work"' EXIT
git show HEAD:tools/core-files >"$work/core-files" || die "HEAD holds no tools/core-files"
grep -v -e '^#' -e '^[[:space:]]*$' "$work/core-files" | sort -u >"$work/list" || die "tools/core-files lists nothing"
# shellcheck disable=SC2046 # plain paths, one per line, checked by tools/check-core.sh
git diff --quiet HEAD -- $(cat "$work/list") || no "core files differ from HEAD here (above: git status): commit them, push, and run this again"
git -C "$target" diff --cached --quiet || no "$target has staged changes: commit or unstage them first"
# A core path in the target that is not as its last commit has it (edited, or untracked) would be lost.
while IFS= read -r f; do
	if git -C "$target" ls-files --error-unmatch -- "$f" >/dev/null 2>&1; then
		git -C "$target" diff --quiet -- "$f" || no "$target/$f has uncommitted changes, which the core would overwrite: commit or drop them first"
	elif [ -e "$target/$f" ] || [ -L "$target/$f" ]; then
		no "$target/$f is there and not tracked, and the core would overwrite it: move it away first"
	fi
done <"$work/list"

{ echo "source $head"; } >"$work/source"
while IFS= read -r f; do
	mode=$(git ls-tree HEAD -- "$f" | cut -d' ' -f1)
	[ -n "$mode" ] || die "HEAD holds no $f, which tools/core-files lists"
	mkdir -p "$target/$(dirname "$f")" || die "could not make $(dirname "$f") in $target"
	git show "HEAD:$f" >"$target/$f" || die "could not write $f into $target"
	case $mode in 100755) chmod +x "$target/$f" ;; *) chmod -x "$target/$f" ;; esac
	printf '%s  %s\n' "$(sum "$target/$f")" "$f" >>"$work/source"
done <"$work/list"
# Files an older core pinned and this one does not list leave with it.
if [ -f "$target/.core/source" ]; then
	sed 1d "$target/.core/source" | cut -c67- | sort >"$work/old"
	comm -23 "$work/old" "$work/list" | while IFS= read -r f; do
		git -C "$target" rm -q --ignore-unmatch -- "$f" || exit 2
	done || die "could not remove a file the older core had"
fi
mkdir -p "$target/.core" || die "could not make .core in $target"
cp "$work/source" "$target/.core/source" || die "could not write .core/source into $target"
# shellcheck disable=SC2046 # plain paths, as above
git -C "$target" add -- .core/source $(cat "$work/list") || die "could not stage the core in $target"
if git -C "$target" diff --cached --quiet; then
	echo "sync-core: $target already has the core of $short"
	exit 0
fi
git -C "$target" commit -q -m "chore(checks): take the check core from dodotux $short" ||
	no "the commit in $target was refused (above); the core is staged there"
echo "sync-core: $target takes the check core from dodotux $short ($on)"
