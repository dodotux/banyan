#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Tests tools/ci-forbidden-words.sh in throwaway repositories, with a decoy word list in the secret's
# place and the variables CI sets from the event made up for each case.
#
# Usage: tools/test-ci-forbidden-words.sh       exit 0 when every case behaves, 1 otherwise
# Needs git, base64.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
for t in git base64; do
	command -v "$t" >/dev/null || { echo "test-ci-forbidden-words: $t is missing: tested nothing" >&2; exit 2; }
done
work=$(mktemp -d "${TMPDIR:-/tmp}/test-ci-forbidden-words.XXXXXX")
trap 'rm -rf "$work"' EXIT
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_PREFIX GIT_OBJECT_DIRECTORY GIT_CONFIG_PARAMETERS GIT_CONFIG_COUNT
unset DODOTUX_FORBIDDEN_WORDS DODOTUX_EVENT DODOTUX_FORK DODOTUX_FROM DODOTUX_TO DODOTUX_REF
# CI sets GITHUB_REPOSITORY, which makes tools/foreign-history.sh verify ask GitHub: only ciexpect sets it.
unset GITHUB_REPOSITORY DODOTUX_GH
words=$(printf '# decoys\nzebrafinch\nlyrebird\n' | base64 | tr -d '\n')
cyr=$(printf '\320\224\320\276\320\264\320\276')
zero=0000000000000000000000000000000000000000

n=0
# A new repository with the tools of this tree, origin/main at its first commit: its path in $r, that
# commit in $base.
fresh() {
	n=$((n + 1))
	r=$work/repo$n
	git init -q "$r"
	mkdir -p "$r/tools"
	cp "$root/tools/ci-forbidden-words.sh" "$root/tools/check-text.sh" "$root/tools/checks-conf.sh" "$r/tools/"
	printf 'cyrillic-allowed site/ru/\n' >"$r/checks.conf"
	printf 'plain\n' >"$r/README"
	gc add -A
	gc commit -q -m "chore: start"
	base=$(git -C "$r" rev-parse HEAD)
	git -C "$r" update-ref refs/remotes/origin/main "$base"
}
gc() { git -C "$r" -c user.name=test -c user.email=test@example.org -c commit.gpgsign=false "$@"; }
add() { mkdir -p "$r/$(dirname "$1")" && printf '%s\n' "$2" >"$r/$1" && gc add "$1" && gc commit -q -m "$3"; }
# <label> <want exit> [text the output must hold]; the secret comes in $secret, the event in the
# variables set before.
expect() {
	out=$(cd "$r" && DODOTUX_FORBIDDEN_WORDS=$secret sh tools/ci-forbidden-words.sh 2>&1) && rc=0 || rc=$?
	if [ "$rc" = "$2" ] && { [ -z "${3:-}" ] || printf '%s\n' "$out" | grep -qF -- "$3"; } &&
		! printf '%s\n' "$out" | grep -qi -e zebrafinch -e lyrebird; then ok "$1"
	else bad "$1 (exit $rc, want $2): $(printf '%s' "$out" | tail -n 3 | tr '\n' ' ')"; fi
}
push() { export DODOTUX_EVENT=push DODOTUX_FROM="$1" DODOTUX_TO="$2" DODOTUX_FORK=false; }

fresh; add docs/a.md "plain" "docs: add a"
push "$base" HEAD; secret=$words; expect "a clean push goes through, saying how many words" 0 "2 words loaded"
fresh; add docs/a.md "a Zebrafinch" "docs: add a"
push "$base" HEAD; secret=$words; expect "a word in the tree: refused, the word not printed" 1 "docs/a.md:1"
fresh; add docs/a.md "plain" "docs: add a for lyrebird"
push "$base" HEAD; secret=$words; expect "a word in a pushed message: refused" 1 "(message)"
fresh; add docs/a.md "plain" "docs: add a"
git -C "$r" -c user.name="Lyrebird" -c user.email=test@example.org commit -q --allow-empty -m "docs: nothing"
push "$base" HEAD; secret=$words; expect "a word in a pushed author: refused" 1 "(author and committer)"
fresh; add docs/a.md "a zebrafinch" "docs: add a"; git -C "$r" rm -q docs/a.md; gc commit -q -m "docs: drop a"
push "$base" HEAD; secret=$words; expect "a word added and removed within the push: refused" 1 "(added lines)"
fresh; add docs/a.md "a zebrafinch" "docs: add a"; git -C "$r" rm -q docs/a.md; gc commit -q -m "docs: drop a"
add docs/b.md "plain" "docs: add b"
push "$(git -C "$r" rev-parse HEAD~1)" HEAD; secret=$words; expect "only the pushed commits: an older word is not this push's" 0
fresh; add docs/a.md "a zebrafinch" "docs: add a"; git -C "$r" rm -q docs/a.md; gc commit -q -m "docs: drop a"
push "$zero" HEAD; secret=$words; expect "a new branch: its commits beyond origin/main" 1 "(added lines)"
fresh; add site/ru/a.md "$cyr" "docs: add a"
push "$base" HEAD; secret=$words; expect "Cyrillic where checks.conf allows it: goes through" 0
fresh; add docs/a.md "plain" "docs: add a"
push "$base" HEAD; secret=; expect "a push without the secret: refused" 1 "NOT checked"
export DODOTUX_EVENT=workflow_dispatch DODOTUX_FROM='' DODOTUX_TO=HEAD DODOTUX_FORK=false
secret=; expect "a manual run without the secret: refused" 1 "NOT checked"
export DODOTUX_EVENT=pull_request DODOTUX_FROM="$base" DODOTUX_TO=HEAD DODOTUX_FORK=true
secret=; expect "a pull request from a fork without the secret: goes through, saying it skipped the words" 0 "SKIPPED the forbidden words"
fresh; add docs/a.md "text with $cyr" "docs: add a"
export DODOTUX_EVENT=pull_request DODOTUX_FROM="$base" DODOTUX_TO=HEAD DODOTUX_FORK=true
secret=; expect "a pull request from a fork: Cyrillic still refused" 1 "Cyrillic"
export DODOTUX_EVENT=pull_request DODOTUX_FROM="$base" DODOTUX_TO=HEAD DODOTUX_FORK=false
secret=; expect "a pull request from this repository without the secret: refused" 1 "NOT checked"
fresh; add docs/a.md "plain" "docs: add a"
push "$base" HEAD; secret='not base64!'; expect "a secret that is not base64: could not check" 2 "not base64"
secret=$(printf '# a comment only\n' | base64 | tr -d '\n'); expect "a secret without words: could not check" 2 "holds no words"

fresh; add docs/a.md "plain" "docs: add a"
export DODOTUX_EVENT=pull_request DODOTUX_FROM="$base" DODOTUX_TO=HEAD DODOTUX_FORK=true
secret=; expect "a fork's pull request leaves the clone's config as it was" 0 "SKIPPED the forbidden words"
if git -C "$r" config --get dodotux.forbiddenWords >/dev/null; then bad "the opt-out is not written to the clone's config"
else ok "the opt-out is not written to the clone's config"; fi
fresh; add docs/a.md "plain" "docs: add a"
printf 'other\n' >"$r/.git/info/forbidden-words"
push "$base" HEAD; secret=$words; expect "a word list already in the clone: could not, and left as it was" 2 "already here"
if [ "$(cat "$r/.git/info/forbidden-words")" = other ]; then ok "a word list already in the clone is not overwritten"
else bad "a word list already in the clone is not overwritten"; fi
fresh; add "docs/::warning::x.md" "a zebrafinch" "docs: add a"
push "$base" HEAD; secret=$words
out=$(cd "$r" && GITHUB_ACTIONS=true DODOTUX_FORBIDDEN_WORDS=$secret sh tools/ci-forbidden-words.sh 2>&1) && rc=0 || rc=$?
tok=$(printf '%s\n' "$out" | sed -n 's/^::stop-commands::\([0-9a-f]\{32\}\)$/\1/p')
first=$(printf '%s\n' "$out" | grep -n -m 1 '::warning::' | cut -d: -f1)
start=$(printf '%s\n' "$out" | grep -n -m 1 '^::stop-commands::' | cut -d: -f1)
if [ "$rc" = 1 ] && [ -n "$tok" ] && [ -n "$first" ] && [ "$start" -lt "$first" ] && printf '%s\n' "$out" | grep -qx "::$tok::"; then
	ok "in GitHub Actions, commands stop before any file name is printed"
else bad "in GitHub Actions, commands stop before any file name is printed (exit $rc): $(printf '%s' "$out" | head -n 3 | tr '\n' ' ')"; fi

# A repository with no main yet: every commit of the push is new.
fresh; add docs/a.md "a zebrafinch" "docs: add a"; git -C "$r" rm -q docs/a.md; gc commit -q -m "docs: drop a"
git -C "$r" update-ref -d refs/remotes/origin/main
push "$zero" HEAD; secret=$words; expect "no main yet: a word anywhere in the history is refused" 1 "(added lines)"
fresh; add docs/a.md "plain" "docs: add a"; git -C "$r" update-ref -d refs/remotes/origin/main
push "$zero" HEAD; secret=$words; expect "no main yet: a clean history goes through" 0 "clean"
# The first push of main: origin/main is already this commit, and dev may be too (one push of both).
fresh; add docs/a.md "a zebrafinch" "docs: add a"; git -C "$r" rm -q docs/a.md; gc commit -q -m "docs: drop a"
git -C "$r" update-ref refs/remotes/origin/main HEAD && git -C "$r" update-ref refs/remotes/origin/dev HEAD
push "$zero" HEAD; export DODOTUX_REF=refs/heads/main
secret=$words; expect "the first push of main, dev at the same commit: the whole history, a word refused" 1 "(added lines)"
fresh; add docs/a.md "plain" "docs: add a"; git -C "$r" update-ref refs/remotes/origin/main HEAD
push "$zero" HEAD; export DODOTUX_REF=refs/heads/main
secret=$words; expect "the first push of main: a clean history goes through" 0 "the commits HEAD"
fresh; add docs/a.md "a zebrafinch" "docs: add a"; git -C "$r" rm -q docs/a.md; gc commit -q -m "docs: drop a"
git -C "$r" update-ref refs/remotes/origin/main HEAD
push "$zero" HEAD; export DODOTUX_REF=refs/heads/dev
secret=$words; expect "a new dev with main at its commit: only what is beyond main (main's own run read the rest)" 0 "the commits origin/main..HEAD"
fresh; add docs/a.md "a zebrafinch" "docs: add a"; git -C "$r" rm -q docs/a.md; gc commit -q -m "docs: drop a"
git -C "$r" update-ref refs/remotes/origin/main HEAD
export DODOTUX_EVENT=workflow_dispatch DODOTUX_FROM='' DODOTUX_REF=refs/heads/main
secret=$words; expect "a manual run on main: only what is beyond main, not the whole history" 0 "the commits origin/main..HEAD"
unset DODOTUX_REF

# A pushed tag (DODOTUX_REF): its own text, through any tags in between, and what it points at.
tagpush() { export DODOTUX_EVENT=push DODOTUX_FROM=$zero DODOTUX_TO=HEAD DODOTUX_FORK=false DODOTUX_REF="refs/tags/$1"; }
fresh; add docs/a.md "plain" "docs: add a"; gc tag -a v1 -m "a release"
tagpush v1; secret=$words; expect "a clean annotated tag goes through, its text checked" 0 "the text of the tag"
fresh; add docs/a.md "plain" "docs: add a"; gc tag -a v1 -m "a release for lyrebird"
tagpush v1; secret=$words; expect "a word in a tag's message: refused" 1 "break the text rules"
fresh; add docs/a.md "plain" "docs: add a"
git -C "$r" -c user.name=Zebrafinch -c user.email=test@example.org tag -a v1 -m "a release"
tagpush v1; secret=$words; expect "a word in a tag's tagger: refused" 1 "break the text rules"
fresh; add docs/a.md "plain" "docs: add a"; gc tag -a inner -m "inner, lyrebird"; gc -c advice.nestedTag=false tag -a v1 -m "outer" inner
tagpush v1; secret=$words; expect "a word in a tag the tag points at: refused" 1 "break the text rules"
fresh; add docs/a.md "plain" "docs: add a"; gc tag -a v1 -m "a release" "$(printf 'a blob\n' | git -C "$r" hash-object -w --stdin)"
tagpush v1; secret=$words; expect "a tag of a blob: refused, nothing checks it" 1 "is a tag of a blob"
fresh; add docs/a.md "plain" "docs: add a"; gc tag v1
tagpush v1; secret=$words; expect "a light tag of a clean commit goes through" 0 "clean"
fresh; add docs/a.md "plain" "docs: add a"; gc tag lyrebird-1
tagpush lyrebird-1; secret=$words; expect "a word in a light tag's name: refused, the name not printed" 1 "break the text rules"
fresh; add docs/a.md "plain" "docs: add a"; gc tag -a v1 -m "a release"
git -C "$r" update-ref refs/tags/zebrafinch "$(git -C "$r" rev-parse refs/tags/v1)"
tagpush zebrafinch; secret=$words; expect "an annotated tag pushed under a name holding a word: refused" 1 "break the text rules"
fresh; add docs/a.md "plain" "docs: add a"
tagpush none; secret=$words; expect "a tag that is not here: could not check" 2 "cannot read the pushed tag"
unset DODOTUX_REF

# A repository with foreign history (checks.conf foreign-branch, docs/checks.md), as CI sees it: the foreign
# branch only as origin's, its source at a made-up https address read from a bare repository here.
up=$work/up
git init -q "$up"
ugc() { git -C "$up" -c user.name=other -c user.email=other@example.org -c commit.gpgsign=false "$@"; }
printf 'be kind to the zebrafinch\n%s\n' "$cyr" >"$up/CONTRIBUTING.md"
ugc add -A && ugc commit -q -m "docs: a lyrebird"
printf 'more\n' >>"$up/CONTRIBUTING.md" && ugc commit -q -a -m "docs: more"
# Names awk would read as an assignment and as standard input, were they handed to it bare.
printf 'plain\n' >"$up/x=1.md" && printf 'plain\n' >"$up/-" && ugc add -A && ugc commit -q -m "docs: odd names"
git init -q --bare "$work/up.git"
ugc push -q "$work/up.git" master
# A new repository on that history, with the tools of this tree: its path in $r, the foreign commit in $base;
# the source's address in $fsrc.
fsrc=https://example.invalid/up
foreign_fresh() {
	n=$((n + 1))
	r=$work/repo$n
	git init -q "$r"
	gc config url."file://$work/up.git".insteadOf "$fsrc"
	gc fetch -q "$fsrc" master:refs/remotes/origin/up
	gc checkout -q -b dev origin/up
	mkdir -p "$r/tools"
	cp "$root/tools/ci-forbidden-words.sh" "$root/tools/check-text.sh" "$root/tools/checks-conf.sh" "$root/tools/foreign-history.sh" "$r/tools/"
	printf 'foreign-branch up\nforeign-source %s\n' "$fsrc" >"$r/checks.conf"
	gc add -A
	gc commit -q -m "chore: start"
	base=$(git -C "$r" rev-parse origin/up)
}
foreign_fresh; add docs/a.md "plain" "docs: add a"
push "$zero" HEAD; secret=$words; expect "foreign history, a first push: its words, Cyrillic and messages are not ours" 0 "clean"
foreign_fresh; add docs/a.md "a lyrebird" "docs: add a"
push "$zero" HEAD; secret=$words; expect "foreign history: a word in a file of ours is refused" 1 "docs/a.md:1"
foreign_fresh; printf 'a lyrebird of ours\n' >>"$r/x=1.md"; gc commit -q -a -m "docs: ours"
push "$base" HEAD; secret=$words; expect "foreign history: a foreign file named like an awk assignment is still read" 1 "x=1.md:2"
foreign_fresh; printf 'a lyrebird of ours\n' >>"$r/-"; add docs/z.md "a zebrafinch" "docs: ours"
push "$base" HEAD; secret=$words
out=$(cd "$r" && DODOTUX_FORBIDDEN_WORDS=$secret sh tools/ci-forbidden-words.sh 2>&1) && rc=0 || rc=$?
if [ "$rc" = 1 ] && printf '%s\n' "$out" | grep -qF -- "-:2" && printf '%s\n' "$out" | grep -qF "docs/z.md:1"; then
	ok "foreign history: a foreign file named - is read, and the files after it too"
else bad "foreign history: a foreign file named - is read, and the files after it too (exit $rc): $(printf '%s' "$out" | tail -n 3 | tr '\n' ' ')"; fi
foreign_fresh; printf 'plain\nthe lyrebird of ours\n' >>"$r/CONTRIBUTING.md"; gc commit -q -a -m "docs: ours"
push "$base" HEAD; secret=$words; expect "foreign history: a word of ours in a foreign file, in the tree and the commit" 1 "CONTRIBUTING.md:5"
# verify, as the job's step before the text runs it.
vexpect() {
	out=$(cd "$r" && sh tools/foreign-history.sh verify --fetch 2>&1) && rc=0 || rc=$?
	if [ "$rc" = "$2" ] && printf '%s\n' "$out" | grep -qF -- "$3"; then ok "$1"
	else bad "$1 (exit $rc, want $2): $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
}
foreign_fresh
# The source moved on since this clone fetched: its commits come by --fetch.
ugc commit -q --allow-empty -m "docs: newer" && ugc push -q "$work/up.git" master
rm -f "$r/.git/FETCH_HEAD"
git -C "$r" for-each-ref >"$work/refs-before"
vexpect "verify --fetch: the foreign branch is its source's" 0 "is the foreign source's"
git -C "$r" for-each-ref >"$work/refs-after"
if git -C "$r" cat-file -e "$(git -C "$up" rev-parse HEAD)^{commit}" && cmp -s "$work/refs-before" "$work/refs-after" &&
	[ ! -e "$r/.git/FETCH_HEAD" ]; then
	ok "verify --fetch brings the commits and makes no ref (a scan of every ref would reach it)"
else bad "verify --fetch brings the commits and makes no ref (a scan of every ref would reach it)"; fi
gc update-ref refs/remotes/origin/up "$(gc commit-tree "$base^{tree}" -p "$base" -m "chore: ours")"
vexpect "verify --fetch: a commit of ours on the foreign branch is refused" 1 "which no branch or tag of the foreign source reaches"
foreign_fresh
gc config url."file://$work/nowhere.git".insteadOf https://example.invalid/up
gc config --unset-all url."file://$work/up.git".insteadOf
vexpect "verify --fetch: a source that does not answer could not be checked" 2 "could not ask the foreign source"
foreign_fresh; rm "$r/checks.conf"; printf 'cyrillic-allowed site/ru/\n' >"$r/checks.conf"
vexpect "verify without the keys: nothing to verify" 0 "names no foreign branch"
foreign_fresh
git init -q --bare "$work/empty.git"
gc config url."file://$work/empty.git".insteadOf https://example.invalid/up
gc config --unset-all url."file://$work/up.git".insteadOf
vexpect "verify --fetch: a source with no branch and no tag could not be checked" 2 "holds no branch and no tag"
foreign_fresh
ugc commit -q --allow-empty -m "docs: newest" && ugc push -q "$work/up.git" master
gc update-ref refs/remotes/origin/up "$(git -C "$up" rev-parse HEAD~1)"
out=$(cd "$r" && sh tools/foreign-history.sh verify 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && printf '%s\n' "$out" | grep -qF "no branch or tag of the foreign source is in this clone"; then
	ok "verify without --fetch: the source's commits not in the clone, could not be checked"
else bad "verify without --fetch: the source's commits not in the clone, could not be checked (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
# The foreign branch beyond the source's tag this clone has, on a branch the source has moved since: not
# known whether the source reaches it, so not "a commit of ours".
ugc tag -f v-old "$(git -C "$up" rev-list --max-parents=0 HEAD)" && ugc push -q -f "$work/up.git" v-old
foreign_fresh
gc fetch -q https://example.invalid/up 'refs/tags/*:refs/tags/*'
ugc commit -q --allow-empty -m "docs: later" && ugc push -q "$work/up.git" master
out=$(cd "$r" && sh tools/foreign-history.sh verify 2>&1) && rc=0 || rc=$?
if [ "$rc" = 2 ] && printf '%s\n' "$out" | grep -qF "are not in this clone"; then
	ok "verify: the source moved on since this clone fetched, not known: could not be checked"
else bad "verify: the source moved on since this clone fetched, not known: could not be checked (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
# In CI the source and this repository are told apart by the ids GitHub gives them (a stand-in gh here).
cat >"$work/gh" <<'EOF'
#!/bin/sh
# Test stand-in for gh: repository ids by name; another-name answers with atoll's id, as GitHub does after
# a rename; broken fails.
[ "$1 $3 $4" = "api --jq .id" ] || { echo "gh stand-in: unexpected call: $*" >&2; exit 9; }
case $2 in
repos/other/up) echo 101 ;;
repos/other/empty) ;;
repos/dodotux/atoll | repos/dodotux/another-name) echo 202 ;;
*) exit 1 ;;
esac
EOF
chmod +x "$work/gh"
# <label> <want exit> <text>: verify --fetch as CI runs it, for dodotux/atoll.
ciexpect() {
	out=$(cd "$r" && GITHUB_REPOSITORY=dodotux/atoll DODOTUX_GH="$work/gh" sh tools/foreign-history.sh verify --fetch 2>&1) && rc=0 || rc=$?
	if [ "$rc" = "$2" ] && printf '%s\n' "$out" | grep -qF -- "$3"; then ok "$1"
	else bad "$1 (exit $rc, want $2): $(printf '%s' "$out" | tail -n 1)"; fi
}
fsrc=https://github.com/other/up; foreign_fresh
ciexpect "CI: a source on GitHub that is another repository: vouched for" 0 "is the foreign source's"
fsrc=https://github.com/dodotux/another-name.git; foreign_fresh
ciexpect "CI: a source GitHub gives this repository's id (another name): refused" 1 "is this repository"
fsrc=https://github.com/other/empty; foreign_fresh
ciexpect "CI: GitHub answers the source with no id at all: not checked" 2 "gave no repository id"
fsrc=https://github.com/other/missing; foreign_fresh
ciexpect "CI: GitHub gives no id for the source: not checked" 2 "did not give the id of the foreign source"
fsrc=https://example.invalid/up; foreign_fresh
ciexpect "CI: a source outside github.com: not checked" 2 "not a repository on github.com"
# <label> <want exit> <text> <args...>: tools/foreign-history.sh in $r.
fexpect() {
	label=$1 want=$2 text=$3
	shift 3
	out=$(cd "$r" && sh tools/foreign-history.sh "$@" 2>&1) && rc=0 || rc=$?
	if [ "$rc" = "$want" ] && printf '%s\n' "$out" | grep -qF -- "$text"; then ok "$label"
	else bad "$label (exit $rc, want $want): $(printf '%s' "$out" | tail -n 1)"; fi
}
foreign_fresh
gc update-ref refs/remotes/origin/up "$(printf 'a blob\n' | git -C "$r" hash-object -w --stdin)"
fexpect "a foreign branch that names no commit: checked nothing" 2 "names no commit" ref
foreign_fresh
fexpect "a usage error: checked nothing" 2 "usage:" verify --later
# Two best common commits of the foreign branch and the work (merges crossed both ways): no one version.
foreign_fresh
d=$(git -C "$r" rev-parse HEAD)
add docs/x.md "x" "docs: x"
x=$(git -C "$r" rev-parse HEAD)
gc checkout -q -b other "$d"
add docs/y.md "y" "docs: y"
y=$(git -C "$r" rev-parse HEAD)
gc merge -q --no-ff -m "chore: merge x" "$x"
gc update-ref refs/remotes/origin/up HEAD
gc checkout -q dev
gc merge -q --no-ff -m "chore: merge y" "$y"
fexpect "the work stands on two foreign commits, not one: checked nothing" 2 "not one" base

echo "== $failures failed"
[ "$failures" = 0 ]
