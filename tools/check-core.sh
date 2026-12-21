#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Checks the copy of the check core in this tree (docs/checks.md, "How the core reaches another
# repository"). The core is the list in tools/core-files.
#   - In the source of the core (checks.conf: core-source yes): every file of the list is there, and
#     there is no .core/source.
#   - In any other repository: .core/source pins the copy, "source <commit>" and then "<sha256>  <path>"
#     for every file of the list, no more and no fewer, and every file has those bytes.
# The pre-commit hook runs it on its snapshot of the index, so an edited copy of a core file cannot be
# committed; a change to the core is made in the source and brought by tools/sync-core.sh.
#
#   - With --copy DIR, run from a clone of the source (at any commit, with origin/dev and origin/main
#     fetched): DIR, the top of another repository's clone, is judged as committed (its HEAD, never its
#     working tree, so nothing is read through a link) by this script, not by its own. Its pin is a
#     commit of the source's origin/dev or origin/main; the list and the sums of every file at that
#     commit, read from the source's history, are what DIR's .core/source pins; every file of it is in
#     DIR's commit with the source's mode and the source's bytes (the same blob); and DIR does not call
#     itself the source. A copy's CI runs it so, and so does the source's watch.
# DIR is taken from where the script is run.
#
# Usage: tools/check-core.sh                 this tree
#        tools/check-core.sh --against DIR   also: DIR, the source at the pinned commit (CI fetches it),
#                                            holds the same list and the same bytes of every file
#        tools/check-core.sh --copy DIR      only DIR, as a copy of this source (above)
# Exit: 0 the copy is the core, 1 it is not (said where), 2 could not check.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
die() { echo "check-core: $*: checked nothing" >&2; exit 2; }
found=0
bad() { echo "check-core: $*" >&2; found=1; }
against='' copy=''
usage="usage: tools/check-core.sh [--against DIR | --copy DIR]"
case ${1:-} in
'') ;;
--against | --copy)
	[ "$#" = 2 ] && [ -n "$2" ] || die "$usage"
	[ -d "$2" ] || die "no directory $2"
	# Before this script enters its own tree: a relative DIR is the caller's.
	dir=$(CDPATH='' cd -- "$2" && pwd) || die "cannot enter $2"
	if [ "$1" = --copy ]; then copy=$dir; else against=$dir; fi ;;
*) die "$usage" ;;
esac
[ "$#" -le 2 ] || die "$usage"
cd "$root"
if command -v sha256sum >/dev/null; then sum() { sha256sum <"$1" | cut -d' ' -f1; }
elif command -v shasum >/dev/null; then sum() { shasum -a 256 <"$1" | cut -d' ' -f1; }
else die "neither sha256sum nor shasum is installed"; fi
work=$(mktemp -d "${TMPDIR:-/tmp}/check-core.XXXXXX") || die "cannot make a work directory"
trap 'rm -rf "$work"' EXIT

[ -f tools/core-files ] || die "no tools/core-files: this tree holds no check core"
# The list without comments and blank lines; a path is plain, from the top, without spaces.
grep -v -e '^#' -e '^[[:space:]]*$' tools/core-files >"$work/list" || die "tools/core-files lists nothing"
if grep -n -v -E '^[A-Za-z0-9._][A-Za-z0-9._/-]*$' "$work/list" >"$work/odd"; then
	die "tools/core-files holds a line that is not a plain path: $(head -n 1 "$work/odd")"
fi
sort -u "$work/list" >"$work/want"
source=$("$root/tools/checks-conf.sh" core-source) || die "could not read checks.conf (above)"

if [ -n "$copy" ]; then
	[ "$source" = yes ] || die "--copy runs from a clone of the source of the core (checks.conf: core-source yes)"
	command -v git >/dev/null || die "git is missing"
	[ "$copy" != "$root" ] || die "--copy names the source itself"
	cdup=$(git -C "$copy" rev-parse --show-cdup 2>/dev/null) || die "$copy is not a clone with a working tree"
	[ -z "$cdup" ] || die "$copy is not the top of its clone"
	git -C "$copy" rev-parse -q --verify 'HEAD^{commit}' >/dev/null || die "$copy has no commit to judge"
	# <dir> <commit> <path>: "<mode> <type> <id>" of the path in that commit, empty when it holds none.
	entry() { e=$(git -C "$1" ls-tree --full-tree "$2" -- "$3") || return 2; printf '%s' "${e%%	*}"; }
	cs=$(entry "$copy" HEAD .core/source) || die "git cannot list the commit of $copy"
	[ -n "$cs" ] || { bad "$copy has no .core/source in its commit: its copy of the core is not pinned"; exit 1; }
	case $cs in 100644\ blob\ *) ;; *) bad "$copy/.core/source is not a plain file in its commit (mode ${cs%% *})"; exit 1 ;; esac
	git -C "$copy" cat-file blob "${cs##* }" >"$work/source" || die "cannot read .core/source in the commit of $copy"
	# A last line without its newline would be listed by cut and never read by read: refused whole.
	[ -z "$(tail -c 1 "$work/source")" ] || { bad "$copy/.core/source does not end with a newline"; exit 1; }
	head -n 1 "$work/source" >"$work/head"
	pin=$(sed -n 's/^source \([0-9a-f]\{40\}\([0-9a-f]\{24\}\)\{0,1\}\)$/\1/p' "$work/head")
	[ -n "$pin" ] || { bad "$copy/.core/source does not start with 'source <commit>'"; exit 1; }
	# The pin must be a commit the source published: one only a fork or a local clone holds pins nothing.
	git -C "$root" cat-file -e "$pin^{commit}" 2>/dev/null ||
		{ bad "the pinned $pin is not a commit of the source"; exit 1; }
	refs=0 on=
	for b in origin/dev origin/main; do
		git -C "$root" rev-parse -q --verify "$b^{commit}" >/dev/null || continue
		refs=1
		if git -C "$root" merge-base --is-ancestor "$pin" "$b"; then on=$b; break; fi
	done
	[ "$refs" = 1 ] || die "the source here has neither origin/dev nor origin/main (fetch them)"
	[ -n "$on" ] || bad "the pinned $pin is on neither origin/dev nor origin/main of the source"
	git -C "$root" show "$pin:tools/core-files" >"$work/pin-files" 2>/dev/null ||
		{ bad "the pinned $pin holds no tools/core-files"; exit 1; }
	grep -v -e '^#' -e '^[[:space:]]*$' "$work/pin-files" | sort -u >"$work/pin-want" || true
	sed 1d "$work/source" >"$work/pinned"
	if grep -n -v -E '^[0-9a-f]{64}  [A-Za-z0-9._][A-Za-z0-9._/-]*$' "$work/pinned" >"$work/odd"; then
		bad "$copy/.core/source holds a line that is not '<sha256>  <path>': line $(($(cut -d: -f1 "$work/odd" | head -n 1) + 1))"
		exit 1
	fi
	cut -c67- "$work/pinned" | sort >"$work/have"
	if ! cmp -s "$work/pin-want" "$work/have"; then
		comm -23 "$work/pin-want" "$work/have" | while IFS= read -r f; do echo "check-core: $f is in the core at $pin and not pinned in $copy/.core/source" >&2; done
		comm -13 "$work/pin-want" "$work/have" | while IFS= read -r f; do echo "check-core: $f is pinned in $copy/.core/source and not in the core at $pin" >&2; done
		bad "the files $copy/.core/source pins are not the core's at $pin"
		exit 1
	fi
	# Every path is now one the source listed at the pin; both sides are read from their commits.
	while IFS= read -r line; do
		want=${line%%  *} f=${line#*  }
		theirs=$(entry "$root" "$pin" "$f") || die "git cannot list $f at $pin"
		case $theirs in 100644\ blob\ * | 100755\ blob\ *) ;; *) bad "the pinned $pin holds no file $f"; continue ;; esac
		git -C "$root" cat-file blob "${theirs##* }" >"$work/theirs" || die "cannot read $f at $pin"
		[ "$(sum "$work/theirs")" = "$want" ] || bad "$f at $pin is not what $copy/.core/source pins"
		ours=$(entry "$copy" HEAD "$f") || die "git cannot list $f in the commit of $copy"
		case $ours in
		'') bad "$f is pinned and not in the commit of $copy (gone, or a directory above it is a link)"; continue ;;
		100644\ blob\ * | 100755\ blob\ *) ;;
		*) bad "$f is pinned and not a file in the commit of $copy (mode ${ours%% *})"; continue ;;
		esac
		[ "${ours%% *}" = "${theirs%% *}" ] || bad "$f in $copy has the mode ${ours%% *}, the core's at $pin ${theirs%% *}"
		[ "${ours##* }" = "${theirs##* }" ] || bad "$f in $copy is not the core's: its bytes differ from the source at $pin"
	done <"$work/pinned"
	conf=$(entry "$copy" HEAD checks.conf) || die "git cannot list checks.conf in the commit of $copy"
	case $conf in
	'') ;;
	100644\ blob\ *)
		git -C "$copy" cat-file blob "${conf##* }" >"$work/conf" || die "cannot read checks.conf in the commit of $copy"
		if grep -q '^core-source ' "$work/conf"; then bad "$copy/checks.conf says core-source: only the source of the core may"; fi ;;
	*) bad "$copy/checks.conf is not a plain file in its commit (mode ${conf%% *})" ;;
	esac
	[ "$found" = 0 ] || { echo "check-core: $copy is not a copy of the core of its source (above)" >&2; exit 1; }
	echo "check-core: $copy holds the core of $pin (on $on)"
	exit 0
fi

while IFS= read -r f; do
	[ -f "$f" ] || bad "$f is in tools/core-files and not in this tree"
done <"$work/want"
if [ "$source" = yes ]; then
	[ ! -e .core/source ] || bad ".core/source is in the source of the core: the source pins nothing"
else
	[ -f .core/source ] || { bad "no .core/source: this repository's copy of the core is not pinned (tools/sync-core.sh)"; exit 1; }
	[ -z "$(tail -c 1 .core/source)" ] || { bad ".core/source does not end with a newline (tools/sync-core.sh writes it whole)"; exit 1; }
	head -n 1 .core/source >"$work/head"
	pin=$(sed -n 's/^source \([0-9a-f]\{40\}\([0-9a-f]\{24\}\)\{0,1\}\)$/\1/p' "$work/head")
	[ -n "$pin" ] || bad ".core/source does not start with 'source <commit>'"
	sed 1d .core/source >"$work/pinned"
	if grep -n -v -E '^[0-9a-f]{64}  [A-Za-z0-9._][A-Za-z0-9._/-]*$' "$work/pinned" >"$work/odd"; then
		bad ".core/source holds a line that is not '<sha256>  <path>': line $(($(cut -d: -f1 "$work/odd" | head -n 1) + 1))"
	fi
	cut -c67- "$work/pinned" | sort >"$work/have"
	comm -23 "$work/want" "$work/have" | while IFS= read -r f; do echo "check-core: $f is in tools/core-files and not pinned in .core/source" >&2; done
	comm -13 "$work/want" "$work/have" | while IFS= read -r f; do echo "check-core: $f is pinned in .core/source and not in tools/core-files" >&2; done
	cmp -s "$work/want" "$work/have" || found=1
	while IFS= read -r line; do
		want=${line%%  *} f=${line#*  }
		[ -f "$f" ] || continue
		[ "$(sum "$f")" = "$want" ] || bad "$f is not the core's: its bytes differ from .core/source (change the core in its source, then tools/sync-core.sh)"
	done <"$work/pinned"
fi

if [ -n "$against" ]; then
	if [ "$source" != yes ] && [ -n "${pin:-}" ]; then
		at=$(git -C "$against" rev-parse HEAD 2>/dev/null) || die "$against is not a clone of the source"
		[ "$at" = "$pin" ] || bad "$against is at $at, not at the pinned $pin"
	fi
	[ -f "$against/tools/core-files" ] || die "$against holds no tools/core-files"
	grep -v -e '^#' -e '^[[:space:]]*$' "$against/tools/core-files" | sort -u >"$work/theirs" || true
	cmp -s "$work/want" "$work/theirs" || bad "tools/core-files differs from the source's"
	while IFS= read -r f; do
		[ -f "$f" ] && [ -f "$against/$f" ] || continue
		cmp -s "$f" "$against/$f" || bad "$f differs from the source's"
	done <"$work/want"
fi

[ "$found" = 0 ] || { echo "check-core: this copy of the check core is not its source's (above)" >&2; exit 1; }
echo "check-core: the check core matches $( [ "$source" = yes ] && echo "its list (this is the source)" || echo "its source $pin")"
