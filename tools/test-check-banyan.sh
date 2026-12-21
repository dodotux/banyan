#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Tests of tools/check-banyan.sh: each case writes a few files into a throwaway tree, hands the script
# their names on stdin and expects its exit code (0 passed, 1 refused, 2 could not check) and, when
# given, a text in what it says. Needs xmllint and glib-compile-schemas, as the checks do; without them
# it says so and fails (docs/shell.md, rule 35).
#
# Usage: tools/test-check-banyan.sh
# Exit: 0 every case passed, 1 a case failed, 2 could not test.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
check=$root/tools/check-banyan.sh
for t in xmllint glib-compile-schemas; do
	command -v "$t" >/dev/null || { echo "test-check-banyan: $t is missing: tested nothing" >&2; exit 2; }
done
work=$(mktemp -d "${TMPDIR:-/tmp}/test-check-banyan.XXXXXX") || { echo "test-check-banyan: cannot make a work directory" >&2; exit 2; }
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
spdx='// SPDX-License-Identifier: GPL-2.0-or-later'
tree=
fresh() { tree=$(mktemp -d "$work/tree.XXXXXX"); }
put() { mkdir -p "$tree/$(dirname "$1")"; printf '%s\n' "$2" >"$tree/$1"; }
# <label> <want exit> <paths, one a line> [text the output must hold] [PATH to run with]
case_() {
	out=$(printf '%s\n' "$3" | PATH=${5:-$PATH} sh "$check" "$tree" 2>&1) && rc=0 || rc=$?
	if [ "$rc" = "$2" ] && { [ -z "${4:-}" ] || printf '%s\n' "$out" | grep -qF -- "$4"; }; then ok "$1"
	else bad "$1 (exit $rc, want $2): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
}

fresh
put src/a.c "$spdx
int a;"
put src/a.h "/* SPDX-License-Identifier: GPL-2.0-or-later */"
put meson.build "# SPDX-License-Identifier: GPL-2.0-or-later"
put README.md "no licence line in a document"
case_ "sources with their SPDX line and a document without one: pass" 0 "src/a.c
src/a.h
meson.build
README.md"
put src/b.c "int b;"
case_ "a C source without an SPDX line: refused" 1 "src/b.c" "src/b.c: no SPDX"
put src/b.h "#pragma once"
case_ "a header without one: refused" 1 "src/b.h" "src/b.h: no SPDX"
put src/manager/meson.build "executable('x', 'x.c')"
case_ "a meson.build in a subdirectory without one: refused" 1 "src/manager/meson.build" "no SPDX"
put meson_options.txt "option('x', type: 'boolean', value: true)"
case_ "meson_options.txt without one: refused" 1 "meson_options.txt" "no SPDX"
put tests/run "#!/bin/sh
exit 0"
case_ "a script known by its #! line, without one: refused" 1 "tests/run" "tests/run: no SPDX"
put tools/x.sh "#!/bin/sh"
put .github/workflows/x.yml "name: x"
put x.c "int x;"
case_ "outside src/, tests/ and data/, a script, a workflow and a C file without one: pass" 0 "tools/x.sh
.github/workflows/x.yml
x.c"
put tests/x.py "print(1)"
case_ "a Python file under tests/ without one: refused" 1 "tests/x.py" "no SPDX"
put data/x.desktop "[Desktop Entry]"
case_ "a desktop entry without one: refused" 1 "data/x.desktop" "no SPDX"
put data/x.service "[D-BUS Service]"
case_ "a D-Bus service file without one: refused" 1 "data/x.service" "no SPDX"
put data/x.desktop.in "[Desktop Entry]"
case_ "a template without one: refused" 1 "data/x.desktop.in" "no SPDX"
put src/late.c "$(printf '/*\n *\n *\n *\n *\n *\n *\n *\n *\n *\n *\n *\n */\n%s' "$spdx")"
case_ "the SPDX line below the first 12 lines: refused" 1 "src/late.c" "no SPDX"
case_ "a path that is not there (deleted): skipped" 0 "src/gone.c"
case_ "nothing on stdin: passes" 0 ""
case_ "a quoted name: could not check" 2 '"src/\303\251.c"' "plain ASCII"

fresh
put data/dbus/org.x.I.xml "<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
<node><interface name=\"org.x.I\"/></node>"
case_ "well-formed D-Bus XML: passes" 0 "data/dbus/org.x.I.xml"
put data/dbus/org.x.J.xml "<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
<node><interface name=\"org.x.J\"></node>"
case_ "XML that is not well-formed: refused" 1 "data/dbus/org.x.J.xml" "not well-formed"
mkdir "$work/bin"
for t in sh find mktemp rm cp cat head grep printf mkdir; do
	p=$(command -v "$t") || { echo "test-check-banyan: $t is missing: could not build a PATH without xmllint" >&2; exit 2; }
	ln -s "$p" "$work/bin/$t"
done
case_ "xmllint missing with XML to check: could not check" 2 "data/dbus/org.x.I.xml" "xmllint is missing" "$work/bin"
case_ "xmllint missing and no XML to check: passes" 0 "README.md" "" "$work/bin"

fresh
schema='<?xml version="1.0" encoding="UTF-8"?>
<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
<schemalist>
  <schema id="org.x.app" path="/org/x/app/">
    <key name="sort-by" enum="org.x.Sort"><default>'"'name'"'</default></key>
  </schema>
</schemalist>'
put data/org.x.app.gschema.xml "$schema"
put data/org.x.enums.xml '<?xml version="1.0" encoding="UTF-8"?>
<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
<schemalist>
  <enum id="org.x.Sort"><value nick="name" value="0"/><value nick="size" value="1"/></enum>
</schemalist>'
case_ "a schema whose enum lives in another file, only the schema changed: passes" 0 "data/org.x.app.gschema.xml"
put data/org.x.app.gschema.xml "$(printf '%s\n' "$schema" | sed "s/'name'/'colour'/")"
case_ "a default outside its enum: refused" 1 "data/org.x.app.gschema.xml" "do not compile"
put data/org.x.app.gschema.xml "$schema"
put data/org.x.enums.xml '<?xml version="1.0" encoding="UTF-8"?>
<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
<schemalist>
  <enum id="org.x.Sort"><value nick="size" value="1"/></enum>
</schemalist>'
case_ "only the enum file changed, and it breaks the schema beside it: refused" 1 "data/org.x.enums.xml" "do not compile"
put build/data/org.x.broken.gschema.xml '<schemalist><schema id="org.x.broken"><key name="k" type="q"/></schema></schemalist>'
put data/org.x.enums.xml '<?xml version="1.0" encoding="UTF-8"?>
<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
<schemalist>
  <enum id="org.x.Sort"><value nick="name" value="0"/><value nick="size" value="1"/></enum>
</schemalist>'
case_ "a copy of a schema under build/ is not read: passes" 0 "data/org.x.enums.xml"
ln -s "$(command -v xmllint)" "$work/bin/xmllint"
case_ "glib-compile-schemas missing with a schema to check: could not check" 2 "data/org.x.app.gschema.xml" "glib-compile-schemas is missing" "$work/bin"

echo "== $failures failed"
[ "$failures" = 0 ]
