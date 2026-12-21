#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Tests tools/sync-core.sh and tools/check-core.sh: a throwaway source repository holding exactly the
# core of this tree, with a remote of its own, brings its core into throwaway target repositories,
# whose hooks are on.
#
# Usage: tools/test-sync-core.sh       exit 0 when every case behaves, 1 otherwise
# Needs git, shellcheck, gitleaks (the target's hooks run).
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
for t in git shellcheck gitleaks; do
	command -v "$t" >/dev/null || { echo "test-sync-core: $t is missing: tested nothing" >&2; exit 2; }
done
work=$(mktemp -d "${TMPDIR:-/tmp}/test-sync-core.XXXXXX")
trap 'rm -rf "$work"' EXIT
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_PREFIX GIT_OBJECT_DIRECTORY GIT_CONFIG_PARAMETERS GIT_CONFIG_COUNT
# The hooks the targets run must not start these tests or the hook tests again.
export DODOTUX_HOOK_TEST=1
export DODOTUX_IN_TEST="${DODOTUX_IN_TEST:-} tools/test-sync-core.sh"
gc() { d=$1; shift; git -C "$d" -c user.name=test -c user.email=test@example.org -c commit.gpgsign=false "$@"; }
# <dir>: a throwaway repository with a committer of its own: tools/sync-core.sh commits in it with plain
# git, and CI has no identity of its own.
init() {
	git init -q "$1"
	git -C "$1" config user.name test
	git -C "$1" config user.email test@example.org
	git -C "$1" config commit.gpgsign false
}

# The source: the core of this tree and checks.conf saying it is the source; its remote's dev holds it.
src=$work/src
init "$src"
grep -v -e '^#' -e '^[[:space:]]*$' "$root/tools/core-files" | while IFS= read -r f; do
	mkdir -p "$src/$(dirname "$f")" && cp -p "$root/$f" "$src/$f"
done
printf 'core-source yes\n' >"$src/checks.conf"
cp "$root/.shellcheckrc" "$src/" 2>/dev/null || true
gc "$src" add -A
gc "$src" commit -q --no-verify -m "chore: the core"
git init -q --bare "$work/origin.git"
gc "$src" remote add origin "$work/origin.git"
gc "$src" push -q origin HEAD:dev
gc "$src" fetch -q origin

n=0
# A new target with its hooks on and a word list: its path in $t.
target() {
	n=$((n + 1))
	t=$work/target$n
	init "$t"
	printf 'zebrafinch\n' >"$t/.git/info/forbidden-words"
	printf '# the target\n' >"$t/checks.conf"
	printf 'a target\n' >"$t/README"
	gc "$t" add -A
	gc "$t" commit -q --no-verify -m "chore: start"
}
sync() { out=$(sh "$src/tools/sync-core.sh" "$t" 2>&1) && rc=0 || rc=$?; }
check() { out=$(sh "$t/tools/check-core.sh" "$@" 2>&1) && rc=0 || rc=$?; }
said() { printf '%s\n' "$out" | grep -qF -- "$1"; }
# <label> <want: pass|fail> <message> [text]: commit what is staged in the target; undone either way.
commit() {
	before=$(git -C "$t" rev-parse HEAD)
	out=$(gc "$t" commit -q -m "$3" 2>&1) && rc=0 || rc=$?
	if { { [ "$2" = pass ] && [ "$rc" = 0 ]; } || { [ "$2" = fail ] && [ "$rc" != 0 ]; }; } &&
		{ [ -z "${4:-}" ] || said "$4"; }; then ok "$1"
	else bad "$1 (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
	git -C "$t" reset -q --hard "$before"
}

target
sync
subject=$(git -C "$t" log -1 --format=%s)
if [ "$rc" = 0 ] && [ "$subject" = "chore(checks): take the check core from dodotux $(git -C "$src" rev-parse --short HEAD)" ]; then
	ok "the core comes in one commit that names its source"
else bad "the core comes in one commit that names its source (exit $rc): $subject $out"; fi
same=1
grep -v -e '^#' -e '^[[:space:]]*$' "$src/tools/core-files" >"$work/list"
while IFS= read -r f; do cmp -s "$src/$f" "$t/$f" || same=; done <"$work/list"
if [ -n "$same" ] && [ -x "$t/.githooks/pre-commit" ] && [ ! -x "$t/docs/checks.md" ]; then ok "every core file comes byte for byte, its mode kept"
else bad "every core file comes byte for byte, its mode kept"; fi
check
if [ "$rc" = 0 ]; then ok "the pinned copy matches .core/source"; else bad "the pinned copy matches .core/source (exit $rc): $out"; fi
check --against "$src"
if [ "$rc" = 0 ]; then ok "the copy matches its source at the pinned commit"; else bad "the copy matches its source at the pinned commit (exit $rc): $out"; fi
sync
if [ "$rc" = 0 ] && said "already has the core"; then ok "nothing new: no commit"; else bad "nothing new: no commit (exit $rc): $out"; fi

# The copy judged by the source's script (--copy), as its CI and the source's watch judge it.
sum256() { if command -v sha256sum >/dev/null; then sha256sum <"$1"; else shasum -a 256 <"$1"; fi | cut -d' ' -f1; }
copycheck() { out=$(sh "$src/tools/check-core.sh" --copy "$t" 2>&1) && rc=0 || rc=$?; }
# <label> <want exit> [text]: what --copy says once the copy's changes are committed (it judges the
# commit, never the working tree); the commit is undone after.
copyexpect() {
	before=$(git -C "$t" rev-parse HEAD)
	gc "$t" add -A && gc "$t" commit -q --no-verify --allow-empty -m "test: the copy as judged"
	copycheck
	if [ "$rc" = "$2" ] && { [ -z "${3:-}" ] || said "$3"; }; then ok "$1"
	else bad "$1 (exit $rc, want $2): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
	git -C "$t" reset -q --hard "$before"
}
copyexpect "the source judges its copy: it holds the core of its pin" 0 "holds the core of"
# As the copy's CI calls it: from the top of the copy, the copy named relatively.
out=$(cd "$t" && sh "$src/tools/check-core.sh" --copy . 2>&1) && rc=0 || rc=$?
if [ "$rc" = 0 ] && said "holds the core of"; then ok "the copy named as . from its own top: judged, not the source"
else bad "the copy named as . from its own top: judged, not the source (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
printf '# an edit\n' >>"$t/tools/check-text.sh"
copycheck
if [ "$rc" = 0 ]; then ok "an edit in the copy's working tree only: its commit is judged, and holds"
else bad "an edit in the copy's working tree only: its commit is judged, and holds (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
git -C "$t" checkout -q -- .
rm "$t/tools/check-text.sh" && ln -s "$src/tools/check-text.sh" "$t/tools/check-text.sh"
copyexpect "a core file committed as a link to the source's: refused" 1 "tools/check-text.sh is pinned and not a file in the commit"
rm -r "$t/tools" && ln -s "$src/tools" "$t/tools"
copyexpect "a core directory committed as a link to the source's: refused" 1 "tools/check-text.sh is pinned and not in the commit"
chmod -x "$t/.githooks/pre-commit"
copyexpect "a hook committed without its mode: refused, both modes named" 1 ".githooks/pre-commit in $t has the mode 100644, the core's"
printf '%s' "$(cat "$t/.core/source")" >"$work/no-newline" && cp "$work/no-newline" "$t/.core/source"
copyexpect "a copy's .core/source without its last newline: refused, not read short" 1 ".core/source does not end with a newline"
rm "$t/checks.conf" && ln -s "$work/nowhere" "$t/checks.conf"
copyexpect "a copy's checks.conf committed as a link: refused" 1 "checks.conf is not a plain file in its commit"
cp "$t/.core/source" "$work/pin-outside" && rm "$t/.core/source" && ln -s "$work/pin-outside" "$t/.core/source"
copyexpect "a copy's .core/source committed as a link: refused" 1 ".core/source is not a plain file in its commit"
mkdir "$work/plain"
out=$(sh "$src/tools/check-core.sh" --copy "$work/plain" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && said "is not a clone with a working tree"; then ok "a directory that is no clone: could not check"
else bad "a directory that is no clone: could not check (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
git init -q "$work/unborn"
out=$(sh "$src/tools/check-core.sh" --copy "$work/unborn" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && said "has no commit to judge"; then ok "a clone with no commit yet: could not check"
else bad "a clone with no commit yet: could not check (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
out=$(sh "$src/tools/check-core.sh" --copy "$t/tools" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && said "is not the top of its clone"; then ok "a directory inside a copy: could not check"
else bad "a directory inside a copy: could not check (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
printf '# an edit\n' >>"$t/tools/check-text.sh"
copyexpect "a copy whose file differs from the source at its pin: refused, named" 1 "tools/check-text.sh in $t is not the core's"
# A copy that certifies itself: an edited file and its own sum written into .core/source.
printf '# an edit\n' >>"$t/tools/check-text.sh"
sed "s|^[0-9a-f]*  tools/check-text.sh\$|$(sum256 "$t/tools/check-text.sh")  tools/check-text.sh|" "$t/.core/source" >"$work/self"
cp "$work/self" "$t/.core/source"
copyexpect "a copy that pins its own edit: refused by the source" 1 "tools/check-text.sh at"
sed '$d' "$t/.core/source" >"$work/short" && cp "$work/short" "$t/.core/source"
copyexpect "a copy that pins fewer files than the core at its pin: refused" 1 "not pinned in"
printf 'core-source yes\n' >>"$t/checks.conf"
copyexpect "a copy that calls itself the source: refused by the source" 1 "says core-source"
sed "1s/.*/source $(printf '%040d' 7)/" "$t/.core/source" >"$work/unknown" && cp "$work/unknown" "$t/.core/source"
copyexpect "a pin the source does not hold: refused" 1 "is not a commit of the source"
pushed=$(git -C "$src" rev-parse HEAD)
gc "$src" commit -q --allow-empty --no-verify -m "chore: not pushed"
sed "1s/.*/source $(git -C "$src" rev-parse HEAD)/" "$t/.core/source" >"$work/local" && cp "$work/local" "$t/.core/source"
copyexpect "a pin on neither origin/dev nor origin/main of the source: refused" 1 "on neither origin/dev nor origin/main"
gc "$src" reset -q --hard "$pushed"
# The source moved on (CI fetches its newest commit, not the pin): an older pin still holds.
gc "$src" commit -q --allow-empty --no-verify -m "chore: the source moves on" && gc "$src" push -q origin HEAD:dev && gc "$src" fetch -q origin
copyexpect "the source at a later commit judges an older pin" 0 "holds the core of $pushed"
git -C "$src" update-ref -d refs/remotes/origin/dev
copyexpect "a source without origin/dev and origin/main: could not check" 2 "neither origin/dev nor origin/main (fetch"
gc "$src" fetch -q origin
# The core's own hook tests, in a repository that holds a copy and no part of its own. Inside them the
# tests of bringing the core are stand-ins, so they may run with no mark of this test.
out=$(cd "$t" && env -u DODOTUX_HOOK_TEST -u DODOTUX_IN_TEST sh tools/test-hooks.sh 2>&1) && rc=0 || rc=$?
if [ "$rc" = 0 ] && said "== 0 failed"; then ok "the hook tests pass in a copy of the core"
else bad "the hook tests pass in a copy of the core (exit $rc): $(printf '%s\n' "$out" | grep '^FAIL' | head -n 3 | tr '\n' ' ')"; fi

git -C "$t" config core.hooksPath .githooks
printf '# an edit\n' >>"$t/tools/check-text.sh" && git -C "$t" add tools/check-text.sh
commit "an edited core file staged in a copy: refused, named" fail "chore: edit the core" "tools/check-text.sh is not the core's"
printf 'more\n' >>"$t/README" && git -C "$t" add README
printf '# an edit\n' >>"$t/tools/check-text.sh"
commit "an edit of a core file in the working tree only: a commit goes through" pass "docs: more"
printf 'core-source yes\n' >>"$t/checks.conf" && git -C "$t" add checks.conf
commit "a copy that calls itself the source: refused" fail "chore: call it the source" ".core/source is in the source"
git -C "$t" rm -q --cached .core/source
commit "a copy without .core/source: refused" fail "chore: unpin the core" "no .core/source"
git -C "$t" config --unset core.hooksPath

cp "$t/.core/source" "$work/source"
printf '%s  tools/gone.sh\n' "$(sed -n 2p "$work/source" | cut -c1-64)" >>"$t/.core/source"
check
if [ "$rc" = 1 ] && said "tools/gone.sh is pinned in .core/source and not in tools/core-files"; then ok "a file pinned and not listed: refused"
else bad "a file pinned and not listed: refused (exit $rc): $out"; fi
grep -v ' tools/needles.py$' "$work/source" >"$t/.core/source"
check
if [ "$rc" = 1 ] && said "tools/needles.py is in tools/core-files and not pinned"; then ok "a file listed and not pinned: refused"
else bad "a file listed and not pinned: refused (exit $rc): $out"; fi
printf '%s' "$(cat "$work/source")" >"$t/.core/source"
check
if [ "$rc" = 1 ] && said ".core/source does not end with a newline"; then ok "a pin without its last newline: refused, not read short"
else bad "a pin without its last newline: refused, not read short (exit $rc): $out"; fi
sed '1s/.*/source nothing/' "$work/source" >"$t/.core/source"
check
if [ "$rc" = 1 ] && said "does not start with 'source <commit>'"; then ok "a pin without its commit: refused"
else bad "a pin without its commit: refused (exit $rc): $out"; fi
cp "$work/source" "$t/.core/source"
printf '# an edit\n' >>"$t/docs/shell.md"
check --against "$src"
if [ "$rc" = 1 ] && said "docs/shell.md differs from the source's"; then ok "a byte that differs from the source: refused, named"
else bad "a byte that differs from the source: refused, named (exit $rc): $out"; fi
git -C "$t" checkout -q -- docs/shell.md
printf 'x\n' >"$src/later.txt" && gc "$src" add later.txt && gc "$src" commit -q --no-verify -m "chore: later"
check --against "$src"
if [ "$rc" = 1 ] && said "not at the pinned"; then ok "the source at another commit than the pin: refused"
else bad "the source at another commit than the pin: refused (exit $rc): $out"; fi

sync
if [ "$rc" = 1 ] && said "on neither origin/dev nor origin/main"; then ok "a source commit its remote lacks: refused"
else bad "a source commit its remote lacks: refused (exit $rc): $out"; fi
gc "$src" push -q origin HEAD:dev && gc "$src" fetch -q origin
printf '# an edit\n' >>"$src/docs/shell.md"
sync
if [ "$rc" = 1 ] && said "core files differ from HEAD"; then ok "an uncommitted edit of a core file in the source: refused"
else bad "an uncommitted edit of a core file in the source: refused (exit $rc): $out"; fi
git -C "$src" checkout -q -- docs/shell.md
printf 'staged\n' >>"$t/README" && git -C "$t" add README
sync
if [ "$rc" = 1 ] && said "has staged changes"; then ok "a target with staged changes: refused"
else bad "a target with staged changes: refused (exit $rc): $out"; fi
git -C "$t" reset -q --hard HEAD

grep -v '^tools/test-needles.sh$' "$src/tools/core-files" >"$work/cf" && cat "$work/cf" >"$src/tools/core-files"
gc "$src" rm -q tools/test-needles.sh
gc "$src" commit -q -a --no-verify -m "chore: a smaller core"
gc "$src" push -q origin HEAD:dev && gc "$src" fetch -q origin
sync
if [ "$rc" = 0 ] && [ ! -e "$t/tools/test-needles.sh" ] && sh "$t/tools/check-core.sh" >/dev/null 2>&1; then
	ok "a file the core no longer lists leaves the copy"
else bad "a file the core no longer lists leaves the copy (exit $rc): $out"; fi

target
ln -s "$t" "$work/link$n"
out=$(sh "$src/tools/sync-core.sh" "$work/link$n" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 0 ] && [ -f "$t/.core/source" ]; then ok "a target reached through a symbolic link takes the core"
else bad "a target reached through a symbolic link takes the core (exit $rc): $out"; fi

target
mkdir -p "$t/docs" && printf 'notes of mine\n' >"$t/docs/shell.md"
sync
if [ "$rc" = 1 ] && said "is there and not tracked" && [ "$(cat "$t/docs/shell.md")" = "notes of mine" ]; then
	ok "an untracked file at a core path in the target: refused, kept"
else bad "an untracked file at a core path in the target: refused, kept (exit $rc): $out"; fi
rm -f "$t/docs/shell.md"
sync
printf '# mine\n' >>"$t/docs/shell.md"
gc "$src" commit -q --allow-empty --no-verify -m "chore: nothing" && gc "$src" push -q origin HEAD:dev && gc "$src" fetch -q origin
sync
if [ "$rc" = 1 ] && said "has uncommitted changes" && tail -n 1 "$t/docs/shell.md" | grep -qx '# mine'; then
	ok "an edited core file in the target: refused, kept"
else bad "an edited core file in the target: refused, kept (exit $rc): $out"; fi
git -C "$t" checkout -q -- docs/shell.md
cp "$src/checks.conf" "$work/conf" && printf 'core-source maybe\n' >"$src/checks.conf"
sync
if [ "$rc" = 2 ] && said "could not read checks.conf"; then ok "a source whose checks.conf cannot be read: could not, not refused"
else bad "a source whose checks.conf cannot be read: could not, not refused (exit $rc): $out"; fi
cp "$work/conf" "$src/checks.conf"

target
printf 'core-source yes\n' >"$t/checks.conf"
mkdir -p "$t/tools" && cp "$src/tools/check-core.sh" "$src/tools/checks-conf.sh" "$src/tools/core-files" "$t/tools/"
check
if [ "$rc" = 1 ] && said "is in tools/core-files and not in this tree"; then ok "the source missing a file of its list: refused"
else bad "the source missing a file of its list: refused (exit $rc): $out"; fi
printf '# the target\n' >"$t/checks.conf"
check
if [ "$rc" = 1 ] && said "no .core/source"; then ok "a repository that is not the source, without .core/source: refused"
else bad "a repository that is not the source, without .core/source: refused (exit $rc): $out"; fi

echo "== $failures failed"
[ "$failures" = 0 ]
