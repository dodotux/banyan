#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Tests the git hooks (.githooks/) by committing in a throwaway repository that holds exactly the
# hooks and tools of this working tree. Each case is a commit that must go through or be refused. The
# core's cases come first; then the repository's own, tools/test-hooks-repo.sh, read with `.` so they
# use the helpers below (docs/checks.md).
#
# Usage: tools/test-hooks.sh       exit 0 when every case behaves, 1 otherwise
# Needs git, shellcheck, gitleaks, python3.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
for t in git shellcheck gitleaks python3; do
	command -v "$t" >/dev/null || { echo "test-hooks: $t is missing: tested nothing" >&2; exit 2; }
done
work=$(mktemp -d "${TMPDIR:-/tmp}/test-hooks.XXXXXX")
trap 'rm -rf "$work"' EXIT
# CI sets GITHUB_REPOSITORY, which makes tools/foreign-history.sh verify ask GitHub: the cases here are a
# clone's.
unset GITHUB_REPOSITORY DODOTUX_GH
r=$work/repo
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }

git init -q "$r"
cp -r "$root/.githooks" "$root/tools" "$r/"
cp "$root/.shellcheckrc" "$r/" 2>/dev/null || true
# The repository's own checks.conf, with the throwaway repository as the source of the core in every
# repository: its cases put stand-ins in place of core files, which a copy's pin would refuse. How a copy
# keeps its pin is tested by tools/test-sync-core.sh.
# The core's cases also expect Cyrillic allowed under site/ru/, as the monorepo has it. They are a
# repository without foreign history: the throwaway repository has no branch of the repository's own
# foreign-branch, and the cases of foreign history below write keys of their own.
{
	grep -v -e '^core-source ' -e '^cyrillic-allowed site/ru/$' -e '^foreign-branch ' -e '^foreign-source ' \
		"$root/checks.conf" || true
	echo 'core-source yes'
	echo 'cyrillic-allowed site/ru/'
} >"$r/checks.conf"
# The rest of the check core, which the pre-commit hook asks for (tools/check-core.sh).
grep -v -e '^#' -e '^[[:space:]]*$' "$root/tools/core-files" | while IFS= read -r f; do
	[ -e "$r/$f" ] || { mkdir -p "$r/$(dirname "$f")" && cp -p "$root/$f" "$r/$f"; }
done
cd "$r"
git config user.name test
git config user.email test@example.org
git config commit.gpgsign false
git add -A
git commit -q --no-verify --allow-empty -m "chore: start"
start=$(git rev-parse HEAD)
git config core.hooksPath .githooks
printf '# test list\nzebrafinch\n' >"$(git rev-parse --git-path info/forbidden-words)"
# The pre-commit hook runs these tests when tools/ changes; inside them it must not start them again.
export DODOTUX_HOOK_TEST=1
# A shellcheck that remembers what it passed: every commit below runs shellcheck over every script, and
# checking the same unchanged scripts again took nine tenths of the run. A script passed once is not
# checked again while its path, its bytes, the options and .shellcheckrc stay the same; anything new or
# changed is checked by the real shellcheck, as in a real commit. A script that sources a changed file is
# not checked again for that (shellcheck -x): no case here depends on it.
mkdir "$work/shellcheck-passed"
cat >"$work/shellcheck" <<EOF
#!/usr/bin/env python3
# Test stand-in for shellcheck (tools/test-hooks.sh): the real one, on the scripts it has not passed.
import hashlib, os, subprocess, sys
passed = "$work/shellcheck-passed"
args = sys.argv[1:]
if "--version" in args:
    os.execvp("shellcheck", ["shellcheck"] + args)
opts = [a for a in args if a.startswith("-")]
try:
    with open(".shellcheckrc", "rb") as rc:
        settings = rc.read()
except FileNotFoundError:
    settings = b""
todo, keys = [], []
for f in (a for a in args if not a.startswith("-")):
    with open(f, "rb") as script:
        key = hashlib.sha256(repr((opts, f, settings)).encode() + script.read()).hexdigest()
    if not os.path.exists(os.path.join(passed, key)):
        todo.append(f)
        keys.append(key)
if not todo:
    sys.exit(0)
rc = subprocess.call(["shellcheck"] + opts + todo)
if rc == 0:
    for key in keys:
        open(os.path.join(passed, key), "w").close()
sys.exit(rc)
EOF
chmod +x "$work/shellcheck"
export DODOTUX_SHELLCHECK="$work/shellcheck"
cyr=$(printf '\320\224\320\276\320\264\320\276')

# <label> <want: pass|fail> <message> [text the hook's output must hold]: commit what is staged; a
# refused commit is unstaged again, and a commit that should have been refused is undone too, so a case
# that fails leaves the next ones the repository they expect.
commit() {
	before=$(git rev-parse HEAD)
	out=$(git commit -q -m "$3" 2>&1) && rc=0 || rc=$?
	if { { [ "$2" = pass ] && [ "$rc" = 0 ]; } || { [ "$2" = fail ] && [ "$rc" != 0 ]; }; } &&
		{ [ -z "${4:-}" ] || printf '%s\n' "$out" | grep -qF -- "$4"; }; then ok "$1"
	else bad "$1 (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
	if [ "$2" = fail ]; then git reset -q --hard "$before"; else git reset -q --hard HEAD; fi
	git clean -qfd
}
put() { mkdir -p "$(dirname "$1")"; printf '%s\n' "$2" >"$1"; git add "$1"; }
# Setup steps that cannot stop the run when an earlier case went wrong: commits made past the hooks
# may be empty, removals ignore what is not there, so every case still reports.

echo "== pre-commit"
put docs/a.md "plain English"
commit "clean text goes through" pass "docs: add a"
put docs/b.md "text with $cyr"
commit "Cyrillic outside site/ru/ refused" fail "docs: add b"
put site/ru/b.md "text with $cyr"
commit "Cyrillic in site/ru/ goes through" pass "docs: add b"
# The repository's own checks.conf and one more prefix, so a copy stays a copy and the source the source.
put checks.conf "$(cat checks.conf; printf 'cyrillic-allowed po/\n')"
put po/ru.po "msgstr $cyr"
commit "a second prefix in checks.conf allows Cyrillic there" pass "chore: a translation"
put checks.conf "$(printf '# settings\ncyrillic-alowed site/ru/\n')"
commit "an unknown key in checks.conf refused" fail "chore: a misspelt key" "checks.conf:2: an unknown key"
put checks.conf "cyrillic-allowed site/ru/ po/"
commit "a line of checks.conf with two values refused" fail "chore: two values on a line" "with one space"
put checks.conf "cyrillic-allowed"
commit "a key without a value in checks.conf refused" fail "chore: a key alone" "not '<key> <value>'"
put checks.conf "core-source no"
out=$(sh tools/check-text.sh 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && printf '%s' "$out" | grep -q 'could not read checks.conf'; then ok "check-text with a checks.conf it cannot read: checked nothing (exit 2)"
else bad "check-text with a checks.conf it cannot read: checked nothing (exit 2) (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
commit "core-source other than yes refused" fail "chore: core-source no" "core-source takes only yes"
git rm -q --ignore-unmatch checks.conf
put docs/i.md "plain"
commit "no checks.conf refused" fail "chore: no checks.conf" "no checks.conf"
put docs/c.md "a ZebraFinch here"
commit "a forbidden word, any case, refused" fail "docs: add c"
put docs/d.md "clean in the index"
printf 'zebrafinch\n' >>docs/d.md
commit "the index is checked, not the working tree (clean index)" pass "docs: add d"
put docs/e.md "zebrafinch in the index"
printf 'clean\n' >docs/e.md
commit "the index is checked, not the working tree (dirty index)" fail "docs: add e"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
put tools/bad.sh "$(printf '#!/bin/sh\necho $1\n')"
commit "a shell warning refused" fail "chore: add bad"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
put tools/good.sh "$(printf '#!/bin/sh\necho "$1"\n')"
commit "a clean shell script goes through" pass "chore: add good"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
put tools/env-s "$(printf '#!/usr/bin/env -S bash -e\necho $1\n')"
commit "a script started by env -S with a warning: refused" fail "chore: add env-s"
token=$(printf 'gh%s_%s' p "$(printf '%s' "Q7mK2vR9xT4nB8cW1zL6yH3jF5sD0aP" | cut -c1-30)abCDef")
put config/f.txt "token = $token"
commit "a secret refused" fail "chore: add f"
put docs/g.md "fine"
export DODOTUX_GITLEAKS=no-such-gitleaks
commit "gitleaks missing: refused" fail "docs: add g"
unset DODOTUX_GITLEAKS
put docs/g.md "fine"
export DODOTUX_SHELLCHECK=no-such-shellcheck
commit "shellcheck missing: refused" fail "docs: add g"
export DODOTUX_SHELLCHECK="$work/shellcheck"
echo "== the text rules: what review round 1 found"
ln -s a.md docs/link.md && git add docs/link.md && git commit -q --no-verify -m "docs: a link"
rm docs/link.md && put docs/link.md "a zebrafinch"
commit "a link that becomes a file with a word: refused" fail "docs: the link becomes a file"
printf 'plain\nzebrafinch\0tail\n' >docs/nul.txt && git add docs/nul.txt
commit "a word in a file with a NUL byte: refused" fail "docs: add nul"
put "$(printf 'docs/two\nlines.md')" "plain"
commit "a file name with a newline: could not check, refused" fail "docs: add two lines" "a file name holds a newline"
put x.md "plain"
git commit -q --no-verify -m "docs: add x"
put "0:x.md" "a zebrafinch"
commit "a name that reads as a revision (0:path) is read as itself: refused" fail "docs: add a colon"
put "docs/:(glob)y.md" "a zebrafinch"
commit "a name that reads as a pathspec is read as itself: refused" fail "docs: add a glob"
put "docs/zebrafinch-notes.md" "plain"
out=$(git commit -q -m "docs: add notes" 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -q 'a file whose name holds a forbidden word' && ! printf '%s' "$out" | grep -qi zebrafinch; then
	ok "a name with a forbidden word: refused, the name not printed"
else bad "a name with a forbidden word: refused, the name not printed (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git reset -q --hard HEAD && git clean -qfd
# A staged blob git cannot read: git names the path in its error, and the name holds the word.
git update-index --add --cacheinfo "100644,$(printf '1%.0s' $(seq 40)),docs/zebrafinch-lost.md"
out=$(sh tools/check-text.sh --staged 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && printf '%s' "$out" | grep -q 'not shown' && ! printf '%s' "$out" | grep -qi zebrafinch; then
	ok "git's own error about a name with a forbidden word: not shown"
else bad "git's own error about a name with a forbidden word: not shown (exit $rc): $(printf '%s' "$out" | grep -vi zebrafinch | tail -n 1)"; fi
git update-index --force-remove docs/zebrafinch-lost.md
# A tracked file grep cannot read: grep names the path in its error.
put docs/zebrafinch-locked.md "plain" && chmod 000 docs/zebrafinch-locked.md
out=$(sh tools/check-text.sh 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && ! printf '%s' "$out" | grep -qi zebrafinch; then ok "grep's own error about a name with a forbidden word: not shown"
else bad "grep's own error about a name with a forbidden word: not shown (exit $rc): $(printf '%s' "$out" | grep -vi zebrafinch | tail -n 1)"; fi
chmod 644 docs/zebrafinch-locked.md && git rm -q -f docs/zebrafinch-locked.md
# The filter itself fails (an awk that cannot run it): nothing that was printed is shown.
mkdir -p "$work/awk-fails"
printf '#!/bin/sh\ncase "$*" in *tolower*) exit 2 ;; esac\nexec %s "$@"\n' "$(command -v awk)" >"$work/awk-fails/awk"
chmod +x "$work/awk-fails/awk"
printf 'docs: a zebrafinch\n' >"$work/msg"
out=$(PATH="$work/awk-fails:$PATH" sh tools/check-text.sh --message "$work/msg" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 1 ] && printf '%s' "$out" | grep -q 'held back' && ! printf '%s' "$out" | grep -q 'commit message:'; then
	ok "the output filter fails: nothing printed is shown"
else bad "the output filter fails: nothing printed is shown (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
printf 'docs: plain\n' >"$work/msg"
out=$(PATH="$work/awk-fails:$PATH" sh tools/check-text.sh --message "$work/msg" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ]; then ok "the output filter fails on a clean check: could not check (exit 2)"
else bad "the output filter fails on a clean check: could not check (exit 2) (exit $rc)"; fi
# --commits: a revision that names no commit lists nothing, and must not pass as clean.
for rev in 'HEAD^{tree}' "HEAD..HEAD^{tree}" --all; do
	out=$(sh tools/check-text.sh --commits "$rev" 2>&1) && rc=0 || rc=$?
	if [ "$rc" = 2 ]; then ok "--commits $rev: names no commit, checked nothing (exit 2)"
	else bad "--commits $rev: names no commit, checked nothing (exit 2) (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
done
out=$(sh tools/check-text.sh --commits HEAD..HEAD 2>&1) && rc=0 || rc=$?
if [ "$rc" = 0 ]; then ok "--commits of an empty range: clean"; else bad "--commits of an empty range: clean (exit $rc): $out"; fi
out=$(sh tools/check-text.sh --commits ^HEAD 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ]; then ok "--commits with only commits to leave out: nothing to check (exit 2)"
else bad "--commits with only commits to leave out: nothing to check (exit 2) (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
# checks.conf is read after the word list: what checks-conf.sh says about a line passes the filter.
cp checks.conf "$work/conf"
printf 'cyrillic-allowed docs/zebrafinch/ x\n' >checks.conf
out=$(sh tools/check-text.sh --message "$work/msg" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && ! printf '%s' "$out" | grep -qi zebrafinch; then ok "a line of checks.conf with a forbidden word, quoted in an error: not shown"
else bad "a line of checks.conf with a forbidden word, quoted in an error: not shown (exit $rc): $(printf '%s' "$out" | grep -vi zebrafinch | tail -n 1)"; fi
cp "$work/conf" checks.conf
# The same line in a commit: no reader of checks.conf quotes it (check-core.sh, the repository part).
put checks.conf "cyrillic-allowed docs/zebrafinch/ x"
out=$(git commit -q -m "chore: a bad line" 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && ! printf '%s' "$out" | grep -qi zebrafinch; then ok "a line of checks.conf with a forbidden word, in a commit: refused, not quoted"
else bad "a line of checks.conf with a forbidden word, in a commit: refused, not quoted (exit $rc): $(printf '%s' "$out" | grep -vi zebrafinch | tail -n 1)"; git reset -q --hard HEAD~1; fi
git reset -q --hard HEAD && git clean -qfd
# A signal during the check: not passed (130), never "clean". An awk that takes a while to read the list.
mkdir -p "$work/awk-slow"
printf '#!/bin/sh\ncase "$*" in *"holds #"*) sleep 2 ;; esac\nexec %s "$@"\n' "$(command -v awk)" >"$work/awk-slow/awk"
chmod +x "$work/awk-slow/awk"
PATH="$work/awk-slow:$PATH" sh tools/check-text.sh --message "$work/msg" >/dev/null 2>&1 &
pid=$!
sleep 1
kill -TERM "$pid"
wait "$pid" && rc=0 || rc=$?
if [ "$rc" = 130 ]; then ok "a check stopped by a signal: not passed (exit 130)"
else bad "a check stopped by a signal: not passed (exit 130) (exit $rc)"; fi
# A second signal while the exit handler filters the output: the handler still removes its directory,
# which holds a copy of the word list. A grep that takes a while to search the words, an awk that takes a
# while to filter.
mkdir -p "$work/slow" "$work/tmp-signal"
printf '#!/bin/sh\ncase "$*" in *-F*) sleep 2 ;; esac\nexec %s "$@"\n' "$(command -v grep)" >"$work/slow/grep"
printf '#!/bin/sh\ncase "$*" in *tolower*) sleep 3 ;; esac\nexec %s "$@"\n' "$(command -v awk)" >"$work/slow/awk"
chmod +x "$work/slow/grep" "$work/slow/awk"
TMPDIR=$work/tmp-signal PATH="$work/slow:$PATH" sh tools/check-text.sh --message "$work/msg" >/dev/null 2>&1 &
pid=$!
sleep 0.5
kill -TERM "$pid"
sleep 2.5
kill -TERM "$pid" 2>/dev/null || true
wait "$pid" || true
if [ -z "$(ls "$work/tmp-signal")" ]; then ok "a second signal while the check cleans up: its directory still removed"
else bad "a second signal while the check cleans up: its directory still removed"; fi
# Cyrillic, not a word: the output filter would hide a line with a word, but no line is printed at all.
put "docs/a&b.md" "here $cyr"
out=$(git commit -q -m "docs: add ampersand" 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && ! printf '%s' "$out" | grep -qF "$cyr"; then ok "a name with & in it: refused, no line printed"
else bad "a name with & in it: refused, no line printed (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git reset -q --hard HEAD && git clean -qfd
# Put into a sed script as the replacement, this name runs "printf RAN%s 42" (the e flag) and prints
# what it printed, RAN42, which the name itself does not hold.
put "printf RAN%s 42|e;#" "a zebrafinch"
out=$(git commit -q -m "docs: add sed" 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ]; then ok "a name that would be a sed command: refused"
else bad "a name that would be a sed command: refused (exit $rc)"; fi
if printf '%s' "$out" | grep -q RAN42; then bad "a name that would be a sed command runs nothing"
else ok "a name that would be a sed command runs nothing"; fi
git reset -q --hard HEAD && git clean -qfd
list=$(git rev-parse --git-path info/forbidden-words)
cp "$list" "$work/list"
printf 'zebrafinch\r\n' >"$list"
put docs/s.md "a zebrafinch"
commit "a word list saved with CRLF still matches: refused" fail "docs: add s" "a word from the local forbidden list"
printf '  zebrafinch  \n' >"$list"
put docs/s.md "a zebrafinch"
commit "a word with blanks around it still matches: refused" fail "docs: add s" "a word from the local forbidden list"
printf 'zebrafinch   # a decoy\n' >"$list"
put docs/s.md "plain"
commit "a comment after a word in the list: could not check, refused" fail "docs: add s" "only a line that starts with # is a comment"
printf 'zebrafinch\nwren\n' >"$list"
put docs/s.md "plain"
commit "a word shorter than 5 characters in the list: could not check, refused" fail "docs: add s" "shorter than 5 characters"
printf 'zebrafinch\n%s\n' "$cyr" >"$list"
put docs/s.md "plain"
commit "a word outside ASCII in the list: could not check, refused" fail "docs: add s" "outside ASCII"
cp "$work/list" "$list"
echo "== the forbidden-word list: no list, no commit"
list=$(git rev-parse --git-path info/forbidden-words)
cp "$list" "$work/list"
rm -f "$list"
put docs/o.md "plain"
commit "no word list: refused" fail "docs: add o" "no forbidden-word list"
printf '# only a comment\n' >"$list"
put docs/o.md "plain"
commit "a word list of comments only: refused" fail "docs: add o"
rm -f "$list" && ln -s "$work/no-such-list" "$list"
put docs/o.md "plain"
commit "a word list that links to nothing: refused" fail "docs: add o"
printf 'docs: add o\n' >"$work/msg"
out=$(sh .githooks/commit-msg "$work/msg" 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "no forbidden-word list"; then ok "commit-msg without a word list: refused"
else bad "commit-msg without a word list: refused (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git config dodotux.forbiddenWords none
put docs/o.md "plain"
commit "no word list on purpose (dodotux.forbiddenWords none): goes through, saying so" pass "docs: add o" "SKIPPED the forbidden words"
git config dodotux.forbiddenWords off
put docs/p.md "plain"
commit "dodotux.forbiddenWords other than none: refused" fail "docs: add p" "dodotux.forbiddenWords"
git config --unset dodotux.forbiddenWords
rm -f "$list" && cp "$work/list" "$list"
echo "== the check core"
git rm -q --cached docs/shell.md
put docs/r.md "plain"
commit "a file of the core removed from its source: refused" fail "docs: drop the shell rules" "docs/shell.md is in tools/core-files and not in this tree"
mkdir -p .core && printf 'source %s\n' "$(git rev-parse HEAD)" >.core/source && git add .core/source
commit "a pin in the source of the core: refused" fail "chore: pin the source" ".core/source is in the source"
echo "== pre-commit and commit-msg: run from the index"
# An unstaged edit of a core tool, of checks.conf or of a hook below its first lines does not judge.
put docs/j.md "a zebrafinch"
printf '#!/bin/sh\nexit 0\n' >tools/check-text.sh
commit "the text check being committed judges, not an unstaged edit of it" fail "docs: add j"
put docs/j.md "a zebrafinch"
# shellcheck disable=SC2016 # the hook's text; $snap must stay literal
grep -qF 'sh "$snap/tools/check-text.sh" --staged' .githooks/pre-commit || bad "setup: pre-commit runs no text check to edit"
# shellcheck disable=SC2016 # the hook's text; $snap must stay literal
sed 's|sh "$snap/tools/check-text.sh" --staged|true|' .githooks/pre-commit >"$work/hook"
cat "$work/hook" >.githooks/pre-commit
commit "the hook being committed judges, not an unstaged edit below its first lines" fail "docs: add j"
put docs/k.md "plain"
printf '#!/bin/sh\nexit 0\n' >tools/check-text.sh
commit "the message check being committed judges, not an unstaged edit of it" fail "docs: add k for zebrafinch"
put docs/k.md "plain"
# shellcheck disable=SC2016 # the hook's text; $snap must stay literal
grep -qF 'sh "$snap/tools/check-text.sh" --message' .githooks/commit-msg || bad "setup: commit-msg runs no text check to edit"
# shellcheck disable=SC2016 # the hook's text; $snap must stay literal
sed 's|sh "$snap/tools/check-text.sh" --message "$msg"|true|' .githooks/commit-msg >"$work/hook"
cat "$work/hook" >.githooks/commit-msg
commit "the message hook being committed judges, not an unstaged edit below its first lines" fail "docs: add k for zebrafinch"
put docs/l.md "text with $cyr"
printf 'cyrillic-allowed site/ru/\ncyrillic-allowed docs/\n' >checks.conf
commit "checks.conf as committed judges, not an unstaged edit of it" fail "docs: add l"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
put tools/staged-bad.sh "$(printf '#!/bin/sh\necho $1\n')"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
printf '#!/bin/sh\necho "$1"\n' >tools/staged-bad.sh
commit "a staged shell warning refused, though the working tree is clean" fail "chore: add staged-bad"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
put tools/staged-good.sh "$(printf '#!/bin/sh\necho "$1"\n')"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
printf '#!/bin/sh\necho $1\n' >tools/staged-good.sh
commit "a clean staged script goes through, though the working tree has a warning" pass "chore: add staged-good"
git rm -q --ignore-unmatch --cached .githooks/pre-commit
put docs/n.md "plain"
commit "a commit without .githooks/pre-commit refused" fail "chore: drop the hook" "holds no .githooks/pre-commit"
# gitleaks reads settings from the environment and from the top of the working tree.
printf 'title = "no rules"\n' >"$work/no-rules.toml"
put config/f2.txt "token = $token"
GITLEAKS_CONFIG=$work/no-rules.toml commit "a secret refused, whatever GITLEAKS_CONFIG says" fail "chore: add f2"
put docs/m.md "plain"
cp "$work/no-rules.toml" .gitleaks.toml
commit "gitleaks settings in the working tree not as committed: refused" fail "docs: add m" ".gitleaks.toml in the working tree"
put .gitleaks.toml '[extend]
useDefault = true'
git commit -q --no-verify -m "chore: gitleaks settings"
put docs/m.md "plain"
cp "$work/no-rules.toml" .gitleaks.toml
commit "committed gitleaks settings edited in the working tree: refused" fail "docs: add m" ".gitleaks.toml in the working tree"
git rm -q .gitleaks.toml && git commit -q --no-verify -m "chore: no gitleaks settings"
put config/f3.txt "token = $token"
GITLEAKS_CONFIG_TOML=$(cat "$work/no-rules.toml") commit "a secret refused, whatever GITLEAKS_CONFIG_TOML says" fail "chore: add f3"
put docs/m.md "plain"
DODOTUX_GITLEAKS=gitleaks commit "a replaced gitleaks is named" pass "docs: add m" "gitleaks is replaced by"
put docs/m2.md "plain"
DODOTUX_SHELLCHECK=shellcheck commit "a replaced shellcheck is named" pass "docs: add m2" "shellcheck is replaced by"
# git commit -a and git commit <path> commit through an index of their own (GIT_INDEX_FILE).
git cat-file -e HEAD:docs/a.md 2>/dev/null || bad "setup: docs/a.md is not in HEAD"
git cat-file -e HEAD:docs/a.md 2>/dev/null && for how in -a docs/a.md; do
	printf 'a zebrafinch\n' >>docs/a.md
	before=$(git rev-parse HEAD)
	if git commit -q -m "docs: change a" "$how" >/dev/null 2>&1; then
		bad "git commit $how: the hook sees what it commits"; git reset -q --hard "$before"
	else ok "git commit $how: the hook sees what it commits"; fi
	git reset -q --hard HEAD
	printf 'plain\n' >>docs/a.md
	if git commit -q -m "docs: change a" "$how" >/dev/null 2>&1; then ok "git commit $how: a clean change goes through"
	else bad "git commit $how: a clean change goes through"; fi
done
git cat-file -e HEAD:tools/good.sh 2>/dev/null || bad "setup: tools/good.sh is not in HEAD"
# shellcheck disable=SC2016 # the test scripts are text; $1 must stay literal
printf '#!/bin/sh\necho $1\n' >tools/good.sh
before=$(git rev-parse HEAD)
if git commit -q -a -m "chore: break good" >/dev/null 2>&1; then
	bad "git commit -a: shellcheck sees what it commits"; git reset -q --hard "$before"
else ok "git commit -a: shellcheck sees what it commits"; fi
git reset -q --hard HEAD
echo "== pre-merge-commit: merges git commits on its own"
trunk=$(git symbolic-ref --short HEAD)
# <label> <want: pass|fail> <branch> <text of its file> <merge message>: a branch with one commit made past
# the hooks, merged with a merge commit; the merge is undone either way.
merge() {
	git checkout -q -b "$3"
	put "docs/$3.md" "$4"
	git commit -q --no-verify -m "docs: add $3"
	git checkout -q "$trunk"
	put "docs/$3-trunk.md" "plain"
	git commit -q --no-verify -m "docs: add $3 on the trunk"
	before=$(git rev-parse HEAD)
	out=$(git merge -q --no-ff -m "$5" "$3" 2>&1) && rc=0 || rc=$?
	if { [ "$2" = pass ] && [ "$rc" = 0 ]; } || { [ "$2" = fail ] && [ "$rc" != 0 ]; }; then ok "$1"
	else bad "$1 (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
	git merge --abort 2>/dev/null || true
	git reset -q --hard "$before"
	git clean -qfd
}
merge "a merge that brings a forbidden word: refused" fail side-word "a zebrafinch" "Merge branch 'side-word'"
merge "a merge that brings a secret: refused" fail side-secret "token = $token" "Merge branch 'side-secret'"
merge "a clean merge goes through" pass side-clean "plain" "Merge branch 'side-clean'"
merge "a merge message with Cyrillic: refused" fail side-message "plain" "Merge branch 'side-message' $cyr"
put docs/zebrafinch.md "plain"
commit "a forbidden word in a file's name: refused" fail "docs: add a note"
echo "== pre-push: what a push publishes"
git init -q --bare "$work/remote.git"
git remote add origin "$work/remote.git"
# The history so far holds this test's own decoy word (its tools/), so it is published past the hook;
# the cases push only what comes after it.
git push -q --no-verify origin "$trunk"
# <label> <want: pass|fail> <refspec> [text the hook's output must hold]: push; a refused push leaves the
# trunk where the remote has it.
pushed() {
	out=$(git push -q origin "$3" 2>&1) && rc=0 || rc=$?
	if { { [ "$2" = pass ] && [ "$rc" = 0 ]; } || { [ "$2" = fail ] && [ "$rc" != 0 ]; }; } &&
		{ [ -z "${4:-}" ] || printf '%s\n' "$out" | grep -qF -- "$4"; }; then ok "$1"
	else bad "$1 (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
	git checkout -q "$trunk"
	git reset -q --hard "origin/$trunk" 2>/dev/null || git reset -q --hard "$(git ls-remote origin "refs/heads/$trunk" | cut -f1)"
}
# Commits made past the commit hooks, as a rebase or a cherry-pick would make them.
past() { put "$1" "$2"; git commit -q --no-verify -m "$3"; }
past docs/q1.md "plain" "docs: add q1"
pushed "a clean push goes through" pass "$trunk"
past docs/q2.md "plain" "docs: add q2 for zebrafinch"
pushed "a forbidden word in a message: refused" fail "$trunk"
past docs/q3.md "a zebrafinch" "docs: add q3"
git rm -q docs/q3.md && git commit -q --no-verify -m "docs: remove q3"
pushed "a forbidden word added and removed again before the push: refused" fail "$trunk"
put docs/q4.md "plain"
git -c user.name="Zebrafinch Fan" commit -q --no-verify -m "docs: add q4"
pushed "a forbidden word in an author's name: refused" fail "$trunk"
past docs/q5.md "plain" "docs: add q5 $cyr"
pushed "Cyrillic in a message: refused" fail "$trunk"
past docs/q6.md "text with $cyr" "docs: add q6"
pushed "Cyrillic added outside the allowed paths: refused" fail "$trunk"
past site/ru/q7.md "text with $cyr" "docs: add q7"
pushed "Cyrillic added in site/ru/: goes through" pass "$trunk"
past docs/zebrafinch-q.md "plain" "docs: add a note"
pushed "a forbidden word in a pushed file's name: refused" fail "$trunk"
# The commit holds one file; the hooks and tools stay in the index (pre-push runs from it), not in the commit.
git checkout -q --orphan lone
git rm -q -r --cached .
past docs/lone.md "a zebrafinch" "docs: start anew"
git checkout -q "$trunk" -- .
pushed "a commit with no parent adds its whole tree: a word in it refused" fail lone "commits to push break the text rules"
git checkout -q -f "$trunk"
git branch -q -D lone
git checkout -q -b feature
past docs/q8.md "plain" "docs: add q8"
pushed "a new branch: only the commits the remote lacks are checked" pass feature
pushed "a deleted branch publishes nothing: goes through" pass :feature
git branch -q -D feature
# Review round 1: what a push publishes besides branches of plain commits.
git -c user.name=test tag -a v1 -m "release for zebrafinch"
pushed "an annotated tag with a word in its message: refused" fail v1
git tag -d v1 >/dev/null
git -c user.name="Zebrafinch Fan" tag -a v2 -m "a release"
pushed "an annotated tag with a word in its tagger: refused" fail v2
git tag -d v2 >/dev/null
git tag v3 "$(printf 'a zebrafinch\n' | git hash-object -w --stdin)"
pushed "a tag of a blob: refused, nothing checks it" fail v3 "pushes a blob"
git tag -d v3 >/dev/null
git tag -a v4 -m "a release"
pushed "a clean annotated tag goes through" pass v4
ln -s q1.md docs/q-link.md && git add docs/q-link.md && git commit -q --no-verify -m "docs: a link"
rm docs/q-link.md && put docs/q-link.md "a zebrafinch" && git commit -q --no-verify -m "docs: the link becomes a file"
git rm -q docs/q-link.md && git commit -q --no-verify -m "docs: drop it"
pushed "a link that became a file with a word, then gone, in one push: refused" fail "$trunk"
past .gitattributes "*.md -diff" "chore: no diffs of markdown"
past docs/q10.md "a zebrafinch" "docs: add q10"
git rm -q docs/q10.md && git commit -q --no-verify -m "docs: drop q10"
pushed "a word in a file .gitattributes keeps out of diffs: refused" fail "$trunk"
# Pathspec magic is read only at the start of a path: the name is at the top, and added literally.
printf 'a zebrafinch\n' >":(glob)q11.md" && git --literal-pathspecs add -- ":(glob)q11.md" && git commit -q --no-verify -m "docs: add q11"
git --literal-pathspecs rm -q -- ":(glob)q11.md" && git commit -q --no-verify -m "docs: drop q11"
pushed "a name that reads as a pathspec, added and removed in one push: refused" fail "$trunk"
# A remote-tracking ref from another address: what the old remote had is not what the new one has.
git init -q --bare "$work/other.git"
past docs/q12.md "a zebrafinch" "docs: add q12"
git push -q --no-verify origin "$trunk:refs/heads/private"
git fetch -q origin
git remote set-url origin "$work/other.git"
out=$(git push -q origin "$trunk:refs/heads/fresh" 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ]; then ok "a stale remote-tracking ref counts for nothing at a new address: refused"
else bad "a stale remote-tracking ref counts for nothing at a new address: refused (exit $rc)"; fi
git remote set-url origin "$work/remote.git"
git reset -q --hard "origin/$trunk"
list=$(git rev-parse --git-path info/forbidden-words)
mv "$list" "$work/list"
past docs/q9.md "plain" "docs: add q9"
pushed "a push without a word list: refused" fail "$trunk"
mv "$work/list" "$list"
git remote remove origin
echo "== pre-commit: the core's tests on a snapshot of the index"
# shellcheck disable=SC2016 # the stand-in is text; $0 must stay literal
put tools/test-hooks.sh '#!/bin/sh
# Test stand-in for the hook tests: fails when tools/fail is next to it, or when the hook that started
# it passed on its mark of running from the index.
[ ! -e "$(dirname "$0")/fail" ] && [ -z "${DODOTUX_FROM_INDEX:-}" ]'
chmod +x tools/test-hooks.sh && git add tools/test-hooks.sh
git commit -q --no-verify --allow-empty -m "chore: a stand-in for the hook tests"
put tools/fail "x"
DODOTUX_HOOK_TEST='' commit "tools/ staged, the hook tests fail: refused" fail "chore: break the hook tests"
put tools/note.txt "x"
DODOTUX_HOOK_TEST='' commit "tools/ staged, the hook tests pass: goes through" pass "chore: a note in tools"
put tools/fail "x"
commit "inside the hook tests: they do not run themselves again" pass "chore: a note, from inside"
# The repository's own part (.githooks/pre-commit-repo), as the commit holds it: a stand-in that refuses
# when refuse-me is in the snapshot; the repository's real part comes back after these cases.
# shellcheck disable=SC2016 # the stand-in is text; the variable must stay literal
put .githooks/pre-commit-repo '#!/bin/sh
# Test stand-in for the repository part: refuses when refuse-me is in the snapshot.
[ ! -e "$DODOTUX_SNAPSHOT/refuse-me" ]'
git commit -q --no-verify --allow-empty -m "chore: a stand-in for the repository part"
put refuse-me "x"
commit "the repository's part refuses: refused" fail "chore: refused by the part" "the repository's own checks refused the commit"
put refuse-me "x"
printf '#!/bin/sh\nexit 0\n' >.githooks/pre-commit-repo
commit "the repository's part being committed judges, not an unstaged edit of it" fail "chore: past an edited part"
put docs/part.md "x"
commit "the repository's part passes: goes through" pass "docs: passed by the part"
printf '#!/bin/sh\nexit 3\n' >.githooks/pre-commit-repo && git add .githooks/pre-commit-repo
commit "the repository's part cannot run: refused" fail "chore: a broken repository part" "could not run (exit 3)"
git rm -q --ignore-unmatch .githooks/pre-commit-repo
grep -qx 'own-part yes' checks.conf || { printf 'own-part yes\n' >>checks.conf && git add checks.conf; }
commit "a commit without the repository part, which checks.conf says there is: refused" fail "chore: drop the part" "own-part yes"
git rm -q --ignore-unmatch .githooks/pre-commit-repo
grep -v '^own-part ' checks.conf >"$work/conf" && cat "$work/conf" >checks.conf && git add checks.conf
out=$(git commit -q -m "chore: no repository part" 2>&1) && rc=0 || rc=$?
if [ "$rc" = 0 ] && printf '%s' "$out" | grep -q 'has no checks of its own'; then
	ok "no repository part in the commit: goes through, saying so"
	git reset -q --hard HEAD~1
else bad "no repository part in the commit: goes through, saying so (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; git reset -q --hard HEAD; fi
if git cat-file -e "$start:.githooks/pre-commit-repo" 2>/dev/null; then
	git checkout -q "$start" -- .githooks/pre-commit-repo
else git rm -q .githooks/pre-commit-repo; fi
git commit -q --no-verify --allow-empty -m "chore: the repository part back"
# tools/fail is already committed (above), so the only staged path is the non-ASCII name.
git cat-file -e HEAD:tools/fail 2>/dev/null || bad "setup: tools/fail is not in HEAD"
put "tools/caf$(printf '\303\251').txt" "x"
DODOTUX_HOOK_TEST='' commit "a non-ASCII name in tools/: the hook tests run (and fail)" fail "chore: a note with an accent"
# A stand-in for the tests of setting up a clone that fails when tools/setup-fail is in the snapshot.
# shellcheck disable=SC2016 # the stand-in is text; $0 must stay literal
put tools/test-setup-clone.sh '#!/bin/sh
# Test stand-in for the tests of setting up a clone: fails when tools/setup-fail is next to it.
[ ! -e "$(dirname "$0")/setup-fail" ]'
chmod +x tools/test-setup-clone.sh && git add tools/test-setup-clone.sh
git commit -q --no-verify --allow-empty -m "chore: a stand-in for the tests of setting up a clone"
put tools/setup-fail "x"
put tools/setup-clone.sh "$(printf '#!/bin/sh\n# changed\n')"
commit "tools/setup-clone.sh staged, its tests fail: refused" fail "chore: break setting up a clone"
put tools/setup-clone.sh "$(printf '#!/bin/sh\n# changed\n')"
commit "tools/setup-clone.sh staged, its tests pass: goes through" pass "chore: change setting up a clone"
put tools/setup-fail "x"
put tools/beside-setup.txt "x"
commit "tools/ staged outside setting up a clone: its tests do not run" pass "chore: a note beside setting up"
# A stand-in for the tests of bringing the core that fails when tools/sync-fail is in the snapshot.
# shellcheck disable=SC2016 # the stand-in is text; $0 must stay literal
put tools/test-sync-core.sh '#!/bin/sh
# Test stand-in for the tests of bringing the core: fails when tools/sync-fail is next to it.
[ ! -e "$(dirname "$0")/sync-fail" ]'
chmod +x tools/test-sync-core.sh && git add tools/test-sync-core.sh
git commit -q --no-verify --allow-empty -m "chore: a stand-in for the tests of bringing the core"
put tools/sync-fail "x"
printf '# changed\n' >>tools/sync-core.sh && git add tools/sync-core.sh
commit "tools/sync-core.sh staged, its tests fail: refused" fail "chore: break bringing the core"
# A stand-in for the tests of the forbidden words in CI that fails when tools/ciwords-fail is in the snapshot.
# shellcheck disable=SC2016 # the stand-in is text; $0 must stay literal
put tools/test-ci-forbidden-words.sh '#!/bin/sh
# Test stand-in for the tests of the forbidden words in CI: fails when tools/ciwords-fail is next to it.
[ ! -e "$(dirname "$0")/ciwords-fail" ]'
chmod +x tools/test-ci-forbidden-words.sh && git add tools/test-ci-forbidden-words.sh
git commit -q --no-verify --allow-empty -m "chore: a stand-in for the tests of the forbidden words in CI"
put tools/ciwords-fail "x"
printf '# changed\n' >>tools/ci-forbidden-words.sh && git add tools/ci-forbidden-words.sh
commit "tools/ci-forbidden-words.sh staged, its tests fail: refused" fail "chore: break the words in CI"
# A stand-in for the needle runner tests that fails when tools/needles-fail is in the snapshot.
# shellcheck disable=SC2016 # the stand-in is text; $0 must stay literal
put tools/test-needles.sh '#!/bin/sh
# Test stand-in for the needle runner tests: fails when tools/needles-fail is next to it.
[ ! -e "$(dirname "$0")/needles-fail" ]'
chmod +x tools/test-needles.sh && git add tools/test-needles.sh
git commit -q --no-verify --allow-empty -m "chore: a stand-in for the needle runner tests"
put tools/needles-fail "x"
put tools/needles.py "# changed"
commit "tools/needles.py staged, its tests fail: refused" fail "chore: break the needle runner"
put tools/needles.py "# changed"
commit "tools/needles.py staged, its tests pass: goes through" pass "chore: change the needle runner"
put tools/needles-fail "x"
put tools/other.txt "x"
commit "tools/ staged outside the needle runner: its tests do not run" pass "chore: a note beside it"
echo "== commit-msg"
for m in "Add a file" "feat: Add a file" "feat: add a file." "feature: add a file" "feat(Scope): add a file" \
	"$(printf 'feat: add a file\n\nwhy %s' "$cyr")" "$(printf 'feat: add a file\n\nsee zebrafinch')" \
	"$(printf 'feat: add a file\n\n# a comment line that -m keeps, with %s' "$cyr")"; do
	put docs/h.md "fine"
	commit "refused: $(printf '%s' "$m" | tr '\n' ' ')" fail "$m"
done
for m in "feat: add a file" "fix(apt)!: refuse an empty target" "docs(site.ru): add a page" \
	"fixup! feat: add a file"; do
	put docs/h.md "fine $m"
	commit "goes through: $(printf '%s' "$m" | head -n 1)" pass "$m"
done

if [ -f "$root/tools/test-hooks-repo.sh" ]; then
	ok "the repository's part has cases of its own"
	echo "== the repository's own cases (tools/test-hooks-repo.sh)"
	# shellcheck source=/dev/null # each repository has cases of its own, or none
	. "$root/tools/test-hooks-repo.sh"
elif [ -f "$root/.githooks/pre-commit-repo" ]; then
	bad "the repository's part has cases of its own: .githooks/pre-commit-repo is in this tree, tools/test-hooks-repo.sh is not"
else
	echo "== no cases of the repository's own: neither .githooks/pre-commit-repo nor tools/test-hooks-repo.sh is in this tree"
fi
echo "== a repository with foreign history (checks.conf foreign-branch, foreign-source)"
# Another project's history, published at a made-up https address that git is told to read from a bare
# repository here: release v1, then v2. Each holds what our checks would refuse in our own work: a
# forbidden word in a file and in a file's name and in a commit message, Cyrillic, a script shellcheck
# finds fault with, a secret.
# The section stands on the helpers above alone (commit, put), so a needle may run it without the rest.
token=$(printf 'gh%s_%s' p "$(printf '%s' "Q7mK2vR9xT4nB8cW1zL6yH3jF5sD0aP" | cut -c1-30)abCDef")
fpast() { put "$1" "$2"; git commit -q --no-verify -m "$3"; }
fu=$work/foreign-up
git init -q "$fu"
fgc() { git -C "$fu" -c user.name=other -c user.email=other@example.org -c commit.gpgsign=false "$@"; }
mkdir -p "$fu/po" "$fu/scripts"
printf 'Rules\nbe kind to the zebrafinch\nend\n' >"$fu/CONTRIBUTING.md"
printf 'msgstr %s\n' "$cyr" >"$fu/po/ru.po"
printf 'plain\n' >"$fu/zebrafinch-notes.md"
printf 'plain\n' >"$fu/README"
# shellcheck disable=SC2016 # the script is text; $1 must stay literal
printf '#!/bin/sh\necho $1\n' >"$fu/scripts/check.sh"
printf 'key = %s\n' "$token" >"$fu/rc.conf"
printf 'finch\nz\n' >"$fu/glue.txt"
seq 1 12 | sed 's/^/line /' >"$fu/long.txt"
fgc add -A && fgc commit -q -m "docs: notes on the zebrafinch" && fgc tag v1
printf 'the zebrafinch sings\n' >>"$fu/README"
# A file both sides change: the release its first line, ours its end.
sed '1s/.*/Rules of the zebrafinch/' "$fu/CONTRIBUTING.md" >"$fu/c" && mv "$fu/c" "$fu/CONTRIBUTING.md"
printf 'news %s\nthe zebrafinch\n' "$cyr" >"$fu/NEWS.md"
# A version without its last newline, in the release; the old version starts where it would run on.
printf 'a\nzebra' >"$fu/glue.txt"
fgc add -A && fgc commit -q -m "docs: more zebrafinch" && fgc tag v2
git init -q --bare "$work/foreign-up.git"
fgc push -q "$work/foreign-up.git" master v1 v2
# Our repository: the foreign branch up at v1, our branch on it with the core and checks.conf naming both.
f=$work/foreign
git init -q "$f"
cd "$f"
git config user.name test
git config user.email test@example.org
git config commit.gpgsign false
git config url."file://$work/foreign-up.git".insteadOf https://example.invalid/up
git fetch -q https://example.invalid/up 'refs/tags/*:refs/tags/*'
git checkout -q -b up v1
git checkout -q -b trunk
cp -r "$root/.githooks" "$root/tools" .
rm -f .githooks/pre-commit-repo
# The tests of the core do not run here (their decoy words would be pushed), and a needle's copy of
# the hook tests is cut short (tools/needles.py trim).
for t in tools/test-*.sh; do
	printf '#!/bin/sh\n# A stand-in: the tests of the core do not run in this repository.\nexit 0\n' >"$t"
done
cp "$root/.shellcheckrc" . 2>/dev/null || true
grep -v -e '^#' -e '^[[:space:]]*$' "$root/tools/core-files" | while IFS= read -r p; do
	[ -e "$p" ] || { mkdir -p "$(dirname "$p")" && cp -p "$root/$p" "$p"; }
done
printf 'core-source yes\nforeign-branch up\nforeign-source https://example.invalid/up\n' >checks.conf
git add -A
git commit -q --no-verify -m "chore: take the core"
git config core.hooksPath .githooks
cp "$(git -C "$r" rev-parse --absolute-git-dir)/info/forbidden-words" "$(git rev-parse --git-path info/forbidden-words)"
# <label> <want exit> <text the output must hold> <command...>: a tool run directly.
run() {
	label=$1 want=$2 text=$3
	shift 3
	out=$("$@" 2>&1) && rc=0 || rc=$?
	if [ "$rc" = "$want" ] && { [ -z "$text" ] || printf '%s\n' "$out" | grep -qF -- "$text"; }; then ok "$label"
	else bad "$label (exit $rc, want $want): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
}
conf() { cp checks.conf "$work/conf.keep"; printf '%s\n' "$@" >checks.conf; }
unconf() { cp "$work/conf.keep" checks.conf; }
conf 'foreign-branch a..b' 'foreign-source https://example.invalid/up'
run "foreign-branch that is not a plain branch name: refused, by line" 2 "checks.conf:1: foreign-branch is not a plain branch name" sh tools/checks-conf.sh foreign-branch
unconf; conf 'foreign-branch up' 'foreign-source http://example.invalid/up'
run "foreign-source that is not https: refused, by line" 2 "checks.conf:2: foreign-source is not an https address" sh tools/checks-conf.sh foreign-branch
unconf; conf 'foreign-branch up' 'foreign-source https://example.invalid/up' 'foreign-branch up'
run "foreign-branch twice: refused" 2 "checks.conf:3: foreign-branch a second time" sh tools/checks-conf.sh foreign-branch
unconf; conf 'foreign-branch up' 'foreign-source https://example.invalid/up' 'foreign-source https://example.invalid/up'
run "foreign-source twice: refused" 2 "checks.conf:3: foreign-source a second time" sh tools/checks-conf.sh foreign-branch
unconf; conf 'foreign-branch up'
run "foreign-branch without foreign-source: refused" 2 "foreign-branch without foreign-source" sh tools/checks-conf.sh cyrillic-allowed
unconf; conf 'foreign-source https://example.invalid/up'
run "foreign-source without foreign-branch: refused" 2 "foreign-source without foreign-branch" sh tools/checks-conf.sh cyrillic-allowed
unconf; conf 'foreign-branch up' 'foreign-source https://example.invalid/u"p'
run "foreign-source with a character no address holds: refused" 2 "checks.conf:2: foreign-source holds a character" sh tools/checks-conf.sh foreign-branch
unconf
run "both keys: the branch is read" 0 "up" sh tools/checks-conf.sh foreign-branch
v1=$(git rev-parse 'v1^{commit}')
run "the foreign branch is the clone's own branch" 0 "$v1" sh tools/foreign-history.sh ref
git update-ref refs/remotes/origin/up "$(git rev-parse 'v2^{commit}')"
run "the clone's own branch comes before origin's" 0 "$v1" sh tools/foreign-history.sh ref
git branch -q -m up up-away
run "no branch of its own: origin's" 0 "$(git rev-parse 'v2^{commit}')" sh tools/foreign-history.sh ref
git update-ref -d refs/remotes/origin/up
run "neither branch: checked nothing" 2 "neither a branch of this clone nor of origin" sh tools/foreign-history.sh ref
put docs/a.md "plain"
commit "neither branch: a commit refused" fail "docs: add a" "could not tell the foreign history"
git branch -q -m up-away up
run "the base of the work: the foreign commit it stands on" 0 "$v1" sh tools/foreign-history.sh base
run "not: the foreign branch left out of a log" 0 "--not $v1" sh tools/foreign-history.sh not
run "verify: the foreign branch is its source's" 0 "is the foreign source's" sh tools/foreign-history.sh verify
put CONTRIBUTING.md "$(cat CONTRIBUTING.md; printf 'a line of ours')"
commit "a foreign file with a word in its foreign line, a clean line of ours added: goes through" pass "docs: a line of ours"
put CONTRIBUTING.md "$(printf 'Rules\nbe kind to the zebrafinch\nwatch the zebrafinch too\nend\na line of ours')"
commit "a word in a line of ours in a foreign file: refused, by the file's own line number" fail "docs: a word of ours" "CONTRIBUTING.md:3"
put docs/b.md "a zebrafinch"
commit "a word in a file of ours: refused" fail "docs: add b" "docs/b.md:1"
put docs/zebrafinch-b.md "plain"
commit "a word in the name of a file of ours: refused" fail "docs: add a note" "(its name):1"
put zebrafinch-notes.md "$(printf 'plain\nmore')"
commit "a foreign file whose name holds a word, changed: goes through" pass "docs: more notes"
put po/ru.po "$(cat po/ru.po; printf 'msgid plain')"
commit "a foreign file with foreign Cyrillic, a clean line added: goes through" pass "docs: a plain msgid"
put po/ru.po "$(cat po/ru.po; printf 'msgstr %s of ours' "$cyr")"
commit "Cyrillic in a line of ours in a foreign file: refused" fail "docs: a translation of ours" "po/ru.po:3"
put po/ru.po "$(cat po/ru.po; printf 'msgstr %s' "$cyr")"
commit "a line of ours equal to a foreign line of the same file: the other project's text, goes through" pass "docs: a repeated msgstr"
put scripts/check.sh "$(cat scripts/check.sh; printf '# a comment of ours')"
commit "a foreign script we changed: linted whole, refused" fail "chore: comment the script" "shellcheck found problems"
# A release merged: the foreign branch moved to it first, then merged.
before=$(git rev-parse HEAD)
git branch -q -f up v2
out=$(git merge -q --no-ff -m "chore: merge release v2" up 2>&1) && rc=0 || rc=$?
if [ "$rc" = 0 ]; then ok "a release merged after the foreign branch moved to it: goes through"
else bad "a release merged after the foreign branch moved to it: goes through (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git reset -q --hard "$before"
git branch -q -f up v1
out=$(git merge -q --no-ff -m "chore: merge release v2" v2 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "NEWS.md:"; then ok "a release merged before the foreign branch moved to it: its lines are judged as ours, refused"
else bad "a release merged before the foreign branch moved to it: its lines are judged as ours, refused (exit $rc)"; fi
git merge --abort 2>/dev/null || true
git reset -q --hard "$before"
git branch -q -f up v2
git merge -q --no-ff --no-commit up >/dev/null 2>&1 || true
put CONTRIBUTING.md "$(cat CONTRIBUTING.md; printf 'a zebrafinch of ours')"
commit "a merge of a release that adds a word of ours: refused" fail "chore: merge release v2" "CONTRIBUTING.md:5"
git merge --abort 2>/dev/null || true
git reset -q --hard "$before"
git merge -q --no-ff --no-commit up >/dev/null 2>&1 || true
put glue.txt "$(printf 'a\nzebra\nzebrafinch')"
commit "a word of ours that two foreign versions would make if joined: refused" fail "chore: merge release v2" "glue.txt:3"
git merge --abort 2>/dev/null || true
git reset -q --hard "$before"
git branch -q -f up v1
# What a push publishes, to a remote of ours.
git init -q --bare "$work/foreign-ours.git"
git remote add origin "$work/foreign-ours.git"
fpushed() {
	out=$(git push -q origin "$@" 2>&1) && rc=0 || rc=$?
}
fpushed up trunk
if [ "$rc" = 0 ]; then ok "the first push of the foreign branch and ours, with all the foreign history: goes through"
else bad "the first push of the foreign branch and ours, with all the foreign history: goes through (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
# A push that only deletes a ref publishes nothing and reads no checks.conf, as before the keys.
printf 'foreign-branch up\n' >checks.conf && git add checks.conf
fpushed :refs/heads/up
if [ "$rc" = 0 ]; then ok "a push that only deletes a ref asks nothing, a checks.conf it cannot read included"
else bad "a push that only deletes a ref asks nothing, a checks.conf it cannot read included (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git checkout -q HEAD -- checks.conf
# A clone whose origin is the other project, pushing to ours under another name, is no reason to refuse.
git remote set-url origin https://example.invalid/up
run "origin at the foreign source's address is no reason to refuse" 0 "is the foreign source's" sh tools/foreign-history.sh verify
git remote set-url origin "$work/foreign-ours.git"
# A checks.conf that cannot be read leaves no script out; with the keys the unchanged foreign one is out.
sh tools/shellcheck-all.sh --list >"$work/list-keys" 2>&1 || true
mv checks.conf "$work/conf.away"
sh tools/shellcheck-all.sh --list >"$work/list-none" 2>&1 && rc=0 || rc=$?
mv "$work/conf.away" checks.conf
if [ "$rc" = 0 ] && grep -qx scripts/check.sh "$work/list-none" && ! grep -qx scripts/check.sh "$work/list-keys"; then
	ok "shellcheck-all: no checks.conf lints every script, the keys leave the unchanged foreign one out"
else bad "shellcheck-all: no checks.conf lints every script, the keys leave the unchanged foreign one out (exit $rc)"; fi
git -c core.hooksPath=/dev/null merge -q --no-ff -m "chore: merge release v2" v2 >/dev/null
git branch -q -f up v2
fpushed up trunk
if [ "$rc" = 0 ]; then ok "a pushed merge of a release: its foreign lines are not judged"
else bad "a pushed merge of a release: its foreign lines are not judged (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
fpast CONTRIBUTING.md "$(cat CONTRIBUTING.md; printf 'a zebrafinch of ours')" "docs: a word of ours"
fpushed trunk
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "CONTRIBUTING.md (its lines that the foreign branch does not hold):5"; then ok "a pushed commit of ours with a word in a foreign file: refused, by line"
else bad "a pushed commit of ours with a word in a foreign file: refused, by line (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git reset -q --hard HEAD~1
# Two commits of ours change lines 5 and 9 of a foreign file; diffs asked with context (GIT_DIFF_OPTS, which
# outranks -U0, or diff.interHunkContext from a user's config) must not shift the line of the word.
fpast long.txt "$(sed '5s/.*/five of ours/' long.txt)" "docs: five of ours"
fpast long.txt "$(sed '9s/.*/a zebrafinch of ours/' long.txt)" "docs: nine of ours"
out=$(GIT_DIFF_OPTS=--unified=3 git push -q origin trunk 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "long.txt (its lines that the foreign branch does not hold):9"; then ok "GIT_DIFF_OPTS with context: a word of ours still refused, by line"
else bad "GIT_DIFF_OPTS with context: a word of ours still refused, by line (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
out=$(git -c diff.interHunkContext=10 push -q origin trunk 2>&1) && rc=0 || rc=$?
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "long.txt (its lines that the foreign branch does not hold):9"; then ok "diff.interHunkContext: a word of ours still refused, by line"
else bad "diff.interHunkContext: a word of ours still refused, by line (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git reset -q --hard HEAD~2
mark=$(git rev-parse HEAD)
git branch -q -f side trunk
git -c core.hooksPath=/dev/null checkout -q side
fpast docs/side.md "plain" "docs: a side"
git -c core.hooksPath=/dev/null checkout -q trunk
fpast docs/trunk.md "plain" "docs: a trunk"
git -c core.hooksPath=/dev/null merge -q --no-ff --no-commit side >/dev/null
put CONTRIBUTING.md "$(cat CONTRIBUTING.md; printf 'a zebrafinch in the merge')"
git commit -q --no-verify -m "chore: merge side"
# To a new ref: what an earlier case pushed cannot refuse it as not a fast-forward.
fpushed trunk:refs/heads/merged
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "break the text rules"; then ok "a pushed merge that adds a word of ours: refused"
else bad "a pushed merge that adds a word of ours: refused (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git reset -q --hard "$mark"
git branch -q -D side
own=$(git commit-tree "v2^{tree}" -p "$(git rev-parse 'v2^{commit}')" -m "chore: ours on the foreign branch")
git branch -q -f up "$own"
fpast docs/c.md "plain" "docs: add c"
fpushed trunk
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "which no branch or tag of the foreign source reaches"; then ok "a commit of ours on the foreign branch: the push refused"
else bad "a commit of ours on the foreign branch: the push refused (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
git branch -q -f up v2
# The made-up address itself, which no host answers: git's message names it, the hook must not.
git config --unset-all url."file://$work/foreign-up.git".insteadOf
fpushed trunk
if [ "$rc" != 0 ] && printf '%s' "$out" | grep -qF "could not ask whether the foreign branch"; then ok "a foreign source that does not answer: the push refused"
else bad "a foreign source that does not answer: the push refused (exit $rc): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
if printf '%s' "$out" | grep -qF "example.invalid"; then bad "the address of the source (a value of checks.conf) is not printed: $(printf '%s' "$out" | grep -F example.invalid | head -n 1)"
else ok "the address of the source (a value of checks.conf) is not printed"; fi
git config url."file://$work/foreign-up.git".insteadOf https://example.invalid/up
git reset -q --hard HEAD~1
# The history scan of CI, as checks.yml runs it with tools/foreign-history.sh not.
leaks() { out=$(gitleaks git --redact --no-banner --log-opts="--full-history --all --diff-filter=tuxdb $(sh tools/foreign-history.sh not)" . 2>&1); }
leaks && rc=0 || rc=$?
if [ "$rc" = 0 ] && printf '%s' "$out" | grep -qF "no leaks found"; then ok "the history scan leaves the foreign history out: its secret is not ours"
else bad "the history scan leaves the foreign history out: its secret is not ours (exit $rc)"; fi
fpast docs/key.md "token = $token" "docs: a key of ours"
leaks && rc=0 || rc=$?
if [ "$rc" = 1 ] && printf '%s' "$out" | grep -qF "leaks found: 1"; then ok "the history scan still finds a secret in a commit of ours"
else bad "the history scan still finds a secret in a commit of ours (exit $rc)"; fi
git reset -q --hard HEAD~1
# Without the keys the same repository is judged as before: the foreign word is ours again.
grep -v '^foreign-' checks.conf >"$work/conf" && cat "$work/conf" >checks.conf && git add checks.conf
git commit -q --no-verify -m "chore: no foreign history"
put CONTRIBUTING.md "$(cat CONTRIBUTING.md; printf 'a line of ours')"
commit "without the keys: the foreign word in a changed file is judged, refused" fail "docs: a line of ours" "CONTRIBUTING.md:2"
git remote remove origin
cd "$r"
echo "== $failures failed"
[ "$failures" = 0 ]
