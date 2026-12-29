#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Banyan's own cases of the hook tests (docs/checks.md, "The repository's part"): how
# .githooks/pre-commit-repo calls tools/check-banyan.sh and its tests. Read by tools/test-hooks.sh with
# `.` after the core's cases, in its throwaway repository and with its helpers (put, commit, ok, bad);
# not run on its own. The cases use only the check of the SPDX line, which needs no tool: the XML and
# schema checks are tested by tools/test-check-banyan.sh, which lint.yml runs with those tools.
command -v put >/dev/null || { echo "test-hooks-repo: read by tools/test-hooks.sh, not run on its own" >&2; exit 2; }
spdx='// SPDX-License-Identifier: GPL-2.0-or-later'
# A stand-in for the tests of the check, failing when tools/check-fail is next to it: the real tests need
# xmllint and glib-compile-schemas, which the core's job does not install.
# shellcheck disable=SC2016 # the stand-in is text; $0 must stay literal
put tools/test-check-banyan.sh '#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Test stand-in for the tests of tools/check-banyan.sh: fails when tools/check-fail is next to it.
[ ! -e "$(dirname "$0")/check-fail" ]'
git commit -q --no-verify -m "chore: a stand-in for the tests of the check"

put src/a.c "int a;"
commit "a C source without an SPDX line: refused" fail "feat: a source" "src/a.c: no SPDX"
put src/a.c "$spdx
int a;"
commit "a C source with its SPDX line: goes through" pass "feat: a source"
put src/b.c "int b;"
printf '%s\nint b;\n' "$spdx" >src/b.c
commit "the working tree has the line, the index does not: refused" fail "feat: another source" "src/b.c: no SPDX"
put src/b.c "$spdx
int b;"
printf 'int b;\n' >src/b.c
commit "the index has the line, the working tree does not: goes through" pass "feat: another source"
git rm -q --ignore-unmatch src/b.c
git commit -q --no-verify --allow-empty -m "chore: no b"
printf 'int b;\n' >src/b.c && git add src/b.c
git commit -q --no-verify -m "chore: a source without its line, past the hook"
git rm -q --ignore-unmatch src/b.c
commit "a source without its line, deleted: goes through" pass "chore: drop b"
put docs/n.md "a document needs no licence line"
commit "a document without an SPDX line: goes through" pass "docs: a note"

put tools/check-banyan.sh '#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
exit 3'
commit "the check cannot run (exit 3): refused" fail "chore: a broken check" "could not run"
git rm -q tools/check-banyan.sh
commit "the commit removes the check: refused" fail "chore: no check" "holds no tools/check-banyan.sh"

put tools/check-fail "x"
printf '# changed\n' >>tools/check-banyan.sh && git add tools/check-banyan.sh
commit "the check staged, its tests fail: refused" fail "chore: change the check" "tools/test-check-banyan.sh"
put tools/check-fail "x"
printf '# changed\n' >>tools/test-check-banyan.sh && git add tools/test-check-banyan.sh
commit "its tests staged, they fail: refused" fail "chore: change the tests of the check"
printf 'x\n' >tools/check-fail
printf '# again\n' >>tools/check-banyan.sh && git add tools/check-banyan.sh
commit "the working tree fails the tests, the index does not: goes through" pass "chore: the index decides"
put tools/check-fail "x"
put docs/m.md "another note"
commit "neither the check nor its tests staged: the tests do not run" pass "docs: another note"
git rm -q --ignore-unmatch tools/check-fail
git commit -q --no-verify --allow-empty -m "chore: the tests pass again"
git rm -q tools/test-check-banyan.sh
printf '# once more\n' >>tools/check-banyan.sh && git add tools/check-banyan.sh
commit "the check staged and its tests removed: refused" fail "chore: the check without tests" "did NOT run"

# The release script: a stand-in for it and for its tests, which fail when it says so.
put tools/release.sh '#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
echo works'
# shellcheck disable=SC2016 # the stand-in is text; $0 must stay literal
put tools/test-release.sh '#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
grep -q works "$(dirname "$0")/release.sh"'
commit "release.sh and its tests staged, they pass: goes through" pass "chore: release"
put tools/release.sh '#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
echo broken'
commit "release.sh staged, its tests fail: refused" fail "chore: break release" "tools/test-release.sh"
git reset -q --hard
