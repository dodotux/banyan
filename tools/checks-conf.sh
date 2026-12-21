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
# Exit: 0 read, 2 could not: no checks.conf, a malformed line, an unknown key or value, a bad usage.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
conf=$root/checks.conf
# A line is named by its number, never quoted: it may hold a forbidden word, and readers of this
# script print what it says (pre-commit, CI).
die() { echo "checks-conf: $*" >&2; exit 2; }
[ "$#" = 1 ] || die "usage: tools/checks-conf.sh KEY"
case $1 in cyrillic-allowed | core-source | own-part) ;; *) die "no such key: $1" ;; esac
[ -f "$conf" ] || die "no checks.conf at the top of the repository: nothing that reads it was checked (docs/checks.md)"
tab=$(printf '\t')
n=0
out=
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
	*) die "checks.conf:$n: an unknown key (docs/checks.md lists the keys)" ;;
	esac
	if [ "$key" = "$1" ]; then out="$out$value
"; fi
done <"$conf"
printf '%s' "$out"
