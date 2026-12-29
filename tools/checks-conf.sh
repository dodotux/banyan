#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Reads checks.conf, the settings of the check core for this repository (docs/checks.md): data, never
# sourced as shell. One setting per line, "<key> <value>", a single space between them and none in the
# value; blank lines and lines starting with # are skipped. The whole file is checked on every read, so a
# typo anywhere refuses every check that reads it instead of weakening one.
#
# Usage: tools/checks-conf.sh KEY   print the values of KEY, one per line (none: prints nothing)
# Keys:  cyrillic-allowed <path prefix>   Cyrillic is allowed in files under it
#        core-source yes                  this repository is the source of the core
#        own-part yes                     this repository has a part of its own,
#                                         .githooks/pre-commit-repo: a commit without it is refused
#        foreign-branch <branch>          the branch that holds another project's history, which is
#                                         not ours to judge (tools/foreign-history.sh)
#        foreign-source <https address>   where that project publishes it: the foreign branch must be
#                                         reached from one of its branches or tags
#                                         Each of the two at most once, and only both together.
# Exit: 0 read, 2 could not: no checks.conf, a malformed line, an unknown key or value, a bad usage.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
conf=$root/checks.conf
# A line is named by its number, never quoted: it may hold a forbidden word, and readers of this
# script print what it says (pre-commit, CI).
die() { echo "checks-conf: $*" >&2; exit 2; }
[ "$#" = 1 ] || die "usage: tools/checks-conf.sh KEY"
case $1 in cyrillic-allowed | core-source | own-part | foreign-branch | foreign-source) ;; *) die "no such key: $1" ;; esac
[ -f "$conf" ] || die "no checks.conf at the top of the repository: nothing that reads it was checked (docs/checks.md)"
tab=$(printf '\t')
n=0
out=
branch=
source=
while IFS= read -r line || [ -n "$line" ]; do
	n=$((n + 1))
	case $line in '' | '#'*) continue ;; esac
	key=${line%% *}
	value=${line#* }
	case $key$value in *" "* | *"$tab"*) die "checks.conf:$n: not '<key> <value>' with one space" ;; esac
	[ "$key" != "$line" ] && [ -n "$value" ] || die "checks.conf:$n: not '<key> <value>'"
	case $key in
	cyrillic-allowed) ;;
	core-source | own-part) [ "$value" = yes ] || die "checks.conf:$n: $key takes only yes" ;;
	foreign-branch)
		[ -z "$branch" ] || die "checks.conf:$n: foreign-branch a second time (line $branch): one foreign branch"
		branch=$n
		# A plain branch name, read as written by every git that is asked about it.
		case $value in
		-* | /* | */ | *//* | *..* | *.lock | *[!A-Za-z0-9._/-]*) die "checks.conf:$n: foreign-branch is not a plain branch name (letters, digits, . _ / -)" ;;
		esac
		;;
	foreign-source)
		[ -z "$source" ] || die "checks.conf:$n: foreign-source a second time (line $source): one foreign source"
		source=$n
		case $value in
		https://?*) ;;
		*) die "checks.conf:$n: foreign-source is not an https address" ;;
		esac
		case ${value#https://} in *[!A-Za-z0-9._~/:@%+-]*) die "checks.conf:$n: foreign-source holds a character an address does not" ;; esac
		;;
	*) die "checks.conf:$n: an unknown key (docs/checks.md lists the keys)" ;;
	esac
	if [ "$key" = "$1" ]; then out="$out$value
"; fi
done <"$conf"
# The foreign branch is trusted only as far as its source vouches for it (tools/foreign-history.sh verify).
if [ -n "$branch" ] && [ -z "$source" ]; then die "checks.conf:$branch: foreign-branch without foreign-source: the branch could not be checked against its source"; fi
if [ -n "$source" ] && [ -z "$branch" ]; then die "checks.conf:$source: foreign-source without foreign-branch"; fi
printf '%s' "$out"
