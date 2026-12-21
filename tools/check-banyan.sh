#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Banyan's own checks of its files, the ones that take seconds and need no build. The pre-commit hook
# (.githooks/pre-commit-repo) runs them on what a commit changes, read from the snapshot of the index;
# lint.yml runs them on every file of the tree:
#   - a file of the program carries an SPDX line (SPDX-License-Identifier:) in its first 12 lines: under
#     src/, tests/ and data/ every C source and header, meson file, script (by its #! line or by .sh,
#     .py), XML, template (.in), desktop entry and D-Bus service file, and the top meson.build and
#     meson_options.txt. tools/, .githooks/ and the workflows are left out: most of them are the check
#     core, whose own tests commit files without the line;
#   - every .xml file is well-formed (xmllint --noout): the D-Bus interfaces and the schemas;
#   - the settings schemas (*.gschema.xml, with every *.enums.xml beside them in the tree) compile with
#     glib-compile-schemas --strict, as a distribution compiles them on install.
# The paths come on stdin, one a line, relative to ROOT; a path that is not there was deleted and is
# skipped. A name git quotes (it starts with ") is refused: name files in plain ASCII.
#
# Usage: git ls-files | tools/check-banyan.sh ROOT
# Exit: 0 passed, 1 refused (said why on stderr), 2 could not check (a tool is missing, bad usage).
set -eu
export LC_ALL=C
die() { echo "check-banyan: $*" >&2; exit 2; }
[ "$#" = 1 ] || die "usage: tools/check-banyan.sh ROOT, the paths on stdin"
root=$1
[ -d "$root" ] || die "no directory $root"
bad=0
refuse() { echo "check-banyan: $*" >&2; bad=1; }
work=$(mktemp -d "${TMPDIR:-/tmp}/check-banyan.XXXXXX") || die "cannot make a work directory"
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
: >"$work/xml"
schemas=
while IFS= read -r f; do
	case $f in
	'') continue ;;
	'"'*) die "a file name git quotes ($f): name files in plain ASCII; checked nothing" ;;
	esac
	p=$root/$f
	[ -f "$p" ] || continue
	kind=
	case $f in
	meson.build | meson_options.txt | meson.options) kind=source ;;
	src/* | tests/* | data/*)
		case $f in
		*.c | *.h | *.sh | *.py | *.xml | *.in | *.desktop | *.service | */meson.build) kind=source ;;
		*) if head -c 2 "$p" | grep -q '^#!'; then kind=source; fi ;;
		esac
		;;
	esac
	if [ "$kind" = source ] && ! head -n 12 "$p" | grep -q 'SPDX-License-Identifier: '; then
		refuse "$f: no SPDX-License-Identifier line in its first 12 lines"
	fi
	case $f in *.xml) printf '%s\n' "$f" >>"$work/xml" ;; esac
	case $f in *.gschema.xml | *.enums.xml) schemas=1 ;; esac
done

if [ -s "$work/xml" ]; then
	command -v xmllint >/dev/null || die "xmllint is missing: the XML was NOT checked. Install it (Debian: apt install libxml2-utils)"
	while IFS= read -r f; do
		xmllint --noout "$root/$f" >"$work/out" 2>&1 && rc=0 || rc=$?
		[ "$rc" = 0 ] || { cat "$work/out" >&2; refuse "$f: not well-formed XML (above)"; }
	done <"$work/xml"
fi

if [ -n "$schemas" ]; then
	command -v glib-compile-schemas >/dev/null ||
		die "glib-compile-schemas is missing: the schemas were NOT checked. Install it (Debian: apt install libglib2.0-bin)"
	# Every schema and enum file of the tree, not only the changed ones: a schema may use another's enum.
	# ROOT is a snapshot of the index or a checkout: nothing else is there but .git and a build/.
	mkdir "$work/schemas"
	find "$root" \( -path "$root/.git" -o -path "$root/build" \) -prune -o \
		-type f \( -name '*.gschema.xml' -o -name '*.enums.xml' \) -print >"$work/schema-list" ||
		die "could not list the schemas of $root: they were NOT checked"
	while IFS= read -r s; do cp "$s" "$work/schemas/" || die "could not copy $s: the schemas were NOT checked"; done <"$work/schema-list"
	glib-compile-schemas --strict --dry-run "$work/schemas" >"$work/out" 2>&1 && rc=0 || rc=$?
	[ "$rc" = 0 ] || { cat "$work/out" >&2; refuse "the settings schemas do not compile (above): glib-compile-schemas --strict"; }
fi
[ "$bad" = 0 ]
