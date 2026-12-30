#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Tests tools/release.sh without GitHub and without the network: a throwaway clone whose origin is a
# local bare repository, a gh stand-in that answers about runs and releases from files (through jq, as
# gh's -q does) and logs the releases it is asked for, a curl stand-in that hands over a real archive of
# a commit, as GitHub makes them. HOME is empty.
#
# Usage: tools/test-release.sh       exit 0 when every case behaves, 1 otherwise, 2 could not test
# Needs git, jq, gzip.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
for t in git jq gzip; do command -v "$t" >/dev/null || { echo "test-release: $t is missing: tested nothing" >&2; exit 2; }; done
work=$(mktemp -d "${TMPDIR:-/tmp}/test-release.XXXXXX")
trap 'rm -rf "$work"' EXIT
failures=0
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_PREFIX GIT_OBJECT_DIRECTORY GIT_CONFIG_PARAMETERS GIT_CONFIG_COUNT
unset BANYAN_REPO BANYAN_REMOTE BANYAN_POLL BANYAN_WAIT

mkdir -p "$work/bin" "$work/runs" "$work/home"
cat >"$work/bin/gh" <<'EOF'
#!/bin/sh
# gh stand-in. run list: from $STUB_RUNS/<workflow>@<branch> (a JSON list, for the commit $STUB_SHA only;
# a branch with no file is refused, so a wrong --branch shows; <file>.next replaces it after one answer;
# <file>.fails fails, every time when empty, else as many times as the number in it; each ask a line of
# <file>.asked). release view: from $STUB_RELEASE, "release not found" when it is empty. release create:
# logged, its notes and its file kept.
case "$1 $2" in
"run list" | "release view")
	w= q= b= c= f= R=
	what="$1 $2"
	while [ $# -gt 0 ]; do
		case $1 in --workflow) w=$2 ;; -q) q=$2 ;; --branch) b=$2 ;; --commit) c=$2 ;; --json) f=$2 ;; -R) R=$2 ;; esac
		shift
	done
	[ "$R" = dodotux/banyan ] || { echo "gh stand-in: nothing in '$R'" >&2; exit 1; }
	if [ "$what" = "release view" ]; then
		[ -n "${STUB_RELEASE:-}" ] || { echo "release not found" >&2; exit 1; }
		printf '%s\n' "$STUB_RELEASE" | jq -r "$q"
		exit
	fi
	[ -z "${STUB_SLOW:-}" ] || { : >"$STUB_RUNS/slow"; exec sleep 2; }
	file=$STUB_RUNS/$w@$b
	printf 'asked\n' >>"$file.asked"
	[ -f "$file" ] || { echo "gh stand-in: no runs known of the branch '$b'" >&2; exit 1; }
	if [ -e "$file.fails" ]; then
		n=$(cat "$file.fails")
		[ -n "$n" ] || { echo "gh stand-in: HTTP 502" >&2; exit 1; }
		if [ "$n" -gt 0 ]; then echo $((n - 1)) >"$file.fails"; echo "gh stand-in: HTTP 502" >&2; exit 1; fi
		rm -f "$file.fails"
	fi
	list='[]'
	if [ "$c" = "$STUB_SHA" ]; then
		list=$(cat "$file")
		[ ! -f "$file.next" ] || mv "$file.next" "$file"
	fi
	printf '%s\n' "$list" | jq -c --arg f "$f" 'map(with_entries(select(.key as $k | $f | split(",") | index($k))))' |
		jq -r "$q" ;;
"release create")
	[ -z "${STUB_RELEASE_FAILS:-}" ] || { echo "gh stand-in: HTTP 422" >&2; exit 1; }
	printf '%s\n' "$*" >>"$STUB_LOG"
	prev=
	for a in "$@"; do
		[ "$prev" != --notes-file ] || cp "$a" "$STUB_NOTES"
		case $a in */banyan-*.tar.gz) cp "$a" "$STUB_ASSET" ;; esac
		prev=$a
	done ;;
*) echo "gh stand-in: $*" >&2; exit 1 ;;
esac
EOF
cat >"$work/bin/curl" <<'EOF'
#!/bin/sh
# curl stand-in: copies $STUB_ARCHIVE to the file -o names, for the address of the tag's archive only.
o= u=
while [ $# -gt 0 ]; do case $1 in -o) o=$2; shift ;; https://*) u=$1 ;; esac; shift; done
[ "$u" = https://github.com/dodotux/banyan/archive/refs/tags/v0.4.0.tar.gz ] || { echo "curl: (22) 404: $u" >&2; exit 22; }
[ -z "${STUB_CURL_FAILS:-}" ] || { echo "curl: (22) The requested URL returned error: 404" >&2; exit 22; }
cp "$STUB_ARCHIVE" "$o"
EOF
# git, but a push of main finds it moved elsewhere the moment before, when $STUB_MOVES names a commit.
real=$(command -v git)
cat >"$work/bin/git" <<EOF
#!/bin/sh
case "\$1 \$*" in "push "*:refs/heads/main) [ -z "\${STUB_MOVES:-}" ] || "$real" --git-dir="$work/remote.git" update-ref refs/heads/main "\$STUB_MOVES" ;; esac
exec "$real" "\$@"
EOF
chmod +x "$work/bin/gh" "$work/bin/curl" "$work/bin/git"

# The remote, and a clone with the release script: dev at a commit saying 0.4.0, main one behind.
git init -q --bare "$work/remote.git"
c=$work/clone
git init -q "$c"
git -C "$c" config user.name test
git -C "$c" config user.email test@example.org
git -C "$c" config commit.gpgsign false
git -C "$c" config tag.gpgsign false
mkdir -p "$c/tools"
cp "$root/tools/release.sh" "$c/tools/"
# As Banyan's: a project() call closed at the end of a line, then a dependency with a version line of its own.
says() { printf "project('banyan', 'c',\n  version: '%s',\n  default_options: ['a=b'])\nx = dependency('x',\n  version: '9.9.9',\n)\n" "$1" >"$c/meson.build"; }
says 0.3.2
news() { printf '# News\n\n%s\n\n- A line.\n' "$1" >"$c/NEWS.md"; }
news "## 0.4.0 - 2026-12-30"
git -C "$c" add -A && git -C "$c" commit -q -m "chore: 0.3.2"
older=$(git -C "$c" rev-parse HEAD)
says 0.4.0
git -C "$c" commit -q -a -m "chore: 0.4.0"
dev=$(git -C "$c" rev-parse HEAD)
git -C "$c" checkout -q -b side "$older"
says 0.4.0
git -C "$c" commit -q -a -m "chore: 0.4.0 on a side branch"
side=$(git -C "$c" rev-parse HEAD)
git -C "$c" checkout -q -
git -C "$c" remote add origin "$work/remote.git"
git -C "$c" push -q origin "$dev:refs/heads/dev" "$side:refs/heads/side"
# The archives GitHub would make: of the commit released, and of another one.
git -C "$c" archive --format=tar.gz --prefix=banyan-0.4.0/ "$dev" >"$work/archive-dev.tar.gz"
git -C "$c" archive --format=tar.gz --prefix=banyan-0.4.0/ "$older" >"$work/archive-older.tar.gz"
# The first one without its last eight bytes: it still names its commit.
head -c $(($(wc -c <"$work/archive-dev.tar.gz") - 8)) "$work/archive-dev.tar.gz" >"$work/archive-cut.tar.gz"
# Commits of dev whose NEWS.md is not ready: the remote's dev is moved to one for a case.
unready() { news "$1"; u=$(git -C "$c" stash create); git -C "$c" checkout -q -- NEWS.md; echo "$u"; }
sum256() { if command -v sha256sum >/dev/null; then sha256sum <"$1"; else shasum -a 256 <"$1"; fi | cut -d' ' -f1; }
archive_sum=$(sum256 "$work/archive-dev.tar.gz")
download=https://github.com/dodotux/banyan/releases/download/v0.4.0/banyan-0.4.0.tar.gz

green='[{"databaseId":3,"event":"push","status":"completed","conclusion":"success"}]'
failed='[{"databaseId":7,"event":"push","status":"completed","conclusion":"failure"}]'
cancelled='[{"databaseId":6,"event":"push","status":"completed","conclusion":"cancelled"}]'
running='[{"databaseId":8,"event":"push","status":"in_progress","conclusion":""}]'
manual='[{"databaseId":9,"event":"workflow_dispatch","status":"completed","conclusion":"success"}]'
whole='{"isDraft":false,"assets":[{"name":"banyan-0.4.0.tar.gz"}]}'
draft='{"isDraft":true,"assets":[]}'
# <workflow> <branch> <runs>
runs() { printf '%s\n' "$3" >"$work/runs/$1@$2"; }
# Every case starts here: dev green, the tag's runs green, main at the older commit, no tag anywhere,
# no release, GitHub's archive of the commit released.
fresh() {
	rm -f "$work/runs/"* "$work/log" "$work/notes" "$work/asset"
	runs lint.yml dev "$green"; runs build.yml dev "$green"
	runs lint.yml v0.4.0 "$green"; runs build.yml v0.4.0 "$green"
	git -C "$work/remote.git" update-ref refs/heads/main "$older"
	git -C "$work/remote.git" update-ref -d refs/tags/v0.4.0 2>/dev/null || true
	git -C "$c" tag -d v0.4.0 >/dev/null 2>&1 || true
	rm -f "$work/remote.git/hooks/pre-receive"
	unset STUB_RELEASE_FAILS STUB_CURL_FAILS STUB_MOVES STUB_SLOW BANYAN_REPO
	git -C "$work/remote.git" update-ref refs/heads/dev "$dev"
	archive=$work/archive-dev.tar.gz poll=0 wait=5 had=
}
# <args...>: the script in the clone, as a maintainer runs it; its output in $out, its exit in $rc.
release() {
	out=$(cd "$c" && env HOME="$work/home" PATH="$work/bin:$PATH" GIT_ALLOW_PROTOCOL=file BANYAN_POLL="$poll" \
		BANYAN_WAIT="$wait" STUB_RUNS="$work/runs" STUB_SHA="$dev" STUB_LOG="$work/log" STUB_NOTES="$work/notes" \
		STUB_ASSET="$work/asset" STUB_ARCHIVE="$archive" STUB_RELEASE="$had" sh tools/release.sh "$@" 2>&1) && rc=0 || rc=$?
}
remote_main() { git -C "$work/remote.git" rev-parse -q --verify refs/heads/main || echo none; }
remote_tag() { git -C "$work/remote.git" rev-parse -q --verify refs/tags/v0.4.0 || echo none; }
released() { grep -q '^release create v0.4.0 ' "$work/log" 2>/dev/null; }
said() { printf '%s\n' "$out" | grep -qF -- "$1"; }
asked() { wc -l <"$work/runs/$1.asked" | tr -d ' '; }
# The tag as an earlier run left it: annotated, of dev, pushed (or kept in the clone only with "local").
tagged() {
	git -C "$c" tag -a v0.4.0 -m "Banyan 0.4.0" "$dev"
	[ "${1:-}" = local ] || { git -C "$c" push -q origin refs/tags/v0.4.0 && git -C "$c" tag -d v0.4.0 >/dev/null; }
}
# <label> <want exit> <text said> <main: moved|kept> <tag: pushed|none> <release: made|none>
expect() {
	why=
	[ "$rc" = "$2" ] || why="exit $rc, want $2"
	said "$3" || why="$why; did not say '$3'"
	case $4 in moved) [ "$(remote_main)" = "$dev" ] || why="$why; main did not move" ;;
	kept) [ "$(remote_main)" = "$older" ] || why="$why; main moved" ;; esac
	case $5 in pushed) [ "$(git -C "$work/remote.git" cat-file -t refs/tags/v0.4.0 2>/dev/null)" = tag ] &&
		[ "$(git -C "$work/remote.git" rev-parse 'refs/tags/v0.4.0^{commit}')" = "$dev" ] || why="$why; no annotated tag of dev" ;;
	none) [ "$(remote_tag)" = none ] || why="$why; a tag was pushed" ;; esac
	case $6 in made) released || why="$why; no release" ;; none) ! released || why="$why; a release was made" ;; esac
	if [ -z "$why" ]; then ok "$1"; else bad "$1: $why: $(printf '%s' "$out" | tail -n 2 | tr '\n' ' ')"; fi
}

fresh; release 0.4.0
expect "a green dev is released: the tag, main, the release" 0 "sha256 $archive_sum" moved pushed made
if grep -qx -- "release create v0.4.0 $(sed -n 's/^release create v0.4.0 \([^ ]*\) .*/\1/p' "$work/log") -R dodotux/banyan --verify-tag --latest --title Banyan 0.4.0 --notes-file $(sed -n 's/.*--notes-file //p' "$work/log" | head -n 1)" "$work/log" &&
	grep -q '^release create v0.4.0 [^ ]*/banyan-0\.4\.0\.tar\.gz ' "$work/log" &&
	[ "$(sum256 "$work/asset")" = "$archive_sum" ] &&
	grep -qF "$download" "$work/notes" && grep -qF "sha256 $archive_sum" "$work/notes" && grep -qF "$dev" "$work/notes"; then
	ok "the release is the tag's, marked latest, carries the archive as a file; its notes name that file, its sha256 and the commit"
else bad "the release is the tag's, marked latest, carries the archive as a file; its notes name that file, its sha256 and the commit: $(tr '\n' ' ' <"$work/log")"; fi
if grep -qFx "https://github.com/dodotux/banyan/blob/v0.4.0/NEWS.md" "$work/notes"; then ok "its notes link NEWS.md of the tag"
else bad "its notes link NEWS.md of the tag: $(tr '\n' ' ' <"$work/notes")"; fi
if grep -qF " dodo-banyan " "$work/notes" &&
	grep -qFx "https://github.com/dodotux/dodotux/blob/main/docs/install.md#banyan-beside-your-file-manager" "$work/notes"; then
	ok "its notes name the Debian package and link how to install it"
else bad "its notes name the Debian package and link how to install it: $(tr '\n' ' ' <"$work/notes")"; fi
if [ "$(git -C "$work/remote.git" tag -l --format='%(contents:subject)' v0.4.0)" = "Banyan 0.4.0" ]; then ok "the tag says what it is"
else bad "the tag says what it is"; fi
for h in "## 0.4.0 (not released yet)" "## 0.3.2" "## 0.4.0.1" "## 0x4.0"; do
	fresh; git -C "$c" push -q -f origin "$(unready "$h"):refs/heads/dev"; release 0.4.0
	expect "NEWS.md says '$h': refused, nothing published" 1 "has no finished section '## 0.4.0'" kept none none
done
fresh; export BANYAN_REPO=someone/else; release 0.4.0
expect "BANYAN_REPO names the repository that is asked" 2 "nothing in 'someone/else'" kept none none
fresh; git -C "$c" remote rename origin hub 2>/dev/null; export BANYAN_REMOTE=hub; release 0.4.0
git -C "$c" remote rename hub origin 2>/dev/null; unset BANYAN_REMOTE
expect "BANYAN_REMOTE names the remote" 0 "is released" moved pushed made
fresh; git -C "$work/remote.git" update-ref -d refs/heads/main; release 0.4.0
if [ "$rc" = 0 ] && [ "$(remote_main)" = "$dev" ]; then ok "a first release makes main"
else bad "a first release makes main (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi

fresh; release 0.5.0
expect "a version meson.build does not say: refused, nothing published" 1 "says version '0.4.0', not 0.5.0" kept none none
fresh; release 9.9.9
expect "the version of a dependency: refused, nothing published" 1 "says version '0.4.0', not 9.9.9" kept none none
fresh; release 0.4
expect "a version that is not three numbers: could not" 2 "three numbers" kept none none
fresh; git -C "$work/remote.git" update-ref refs/tags/v0.4.0 "$dev"; release 0.4.0
expect "a light tag of that name on the remote: refused" 1 "has a light tag v0.4.0" kept skip none
fresh; git -C "$c" tag -a v0.4.0 -m "Banyan 0.4.0" "$side" && git -C "$c" push -q origin refs/tags/v0.4.0 && git -C "$c" tag -d v0.4.0 >/dev/null
release 0.4.0
expect "a tag of that name on the remote, on a commit dev does not hold: refused" 1 "on a commit dev does not hold" kept skip none
fresh; git -C "$c" tag -a v0.4.0 -m "Banyan 0.4.0" "$older" && git -C "$c" push -q origin refs/tags/v0.4.0 && git -C "$c" tag -d v0.4.0 >/dev/null
release 0.4.0
expect "a tag of that name on the remote, on a commit of dev that says another version: refused" 1 "does not say 0.4.0" kept skip none
fresh; git -C "$c" tag -a v0.4.0 -m "Banyan 0.4.0" "$(printf 'a blob\n' | git -C "$c" hash-object -w --stdin)"
git -C "$c" push -q origin refs/tags/v0.4.0 && git -C "$c" tag -d v0.4.0 >/dev/null
release 0.4.0
expect "a tag of that name on the remote, of no commit: refused" 1 "of no commit" kept skip none
fresh; u=$(unready "## 0.4.0 (not released)"); git -C "$c" push -q -f origin "$u:refs/heads/dev"
git -C "$c" tag -a v0.4.0 -m "Banyan 0.4.0" "$u" && git -C "$c" push -q origin refs/tags/v0.4.0 && git -C "$c" tag -d v0.4.0 >/dev/null
release 0.4.0
expect "a tag of that name on the remote, on a commit whose NEWS.md calls it not released: refused" 1 "has no finished section of 0.4.0" kept skip none
fresh; git -C "$c" tag v0.4.0 "$older"; release 0.4.0
expect "another tag of that name in this clone: refused" 1 "this clone has a tag v0.4.0 already" kept none none
fresh; git -C "$work/remote.git" update-ref refs/heads/main "$side"; release 0.4.0
expect "a main dev does not hold: refused" 1 "is not behind dev" skip none none
fresh; runs lint.yml dev "$failed"; release 0.4.0
expect "a failed lint run of dev: refused, nothing published" 1 "the lint.yml run 7 of" kept none none
if said "is failure: a release"; then ok "a failed run is named by its conclusion"; else bad "a failed run is named by its conclusion: $out"; fi
fresh; runs build.yml dev "$manual"; release 0.4.0
expect "a build of dev only by hand, none from the push: refused, says GitHub may be late" 1 "may show a push's run only after a few minutes" kept none none
fresh; runs build.yml dev "$running"; release 0.4.0
expect "a run of dev still going: refused" 1 "is still in_progress" kept none none
fresh; : >"$work/runs/lint.yml@dev.fails"; release 0.4.0
expect "GitHub cannot answer about the runs of dev: could not, nothing published" 2 "cannot read the lint.yml runs" kept none none

fresh; runs lint.yml v0.4.0 "$running"; runs lint.yml v0.4.0.next "$green"; release 0.4.0
expect "the tag's runs still going, then green: waits, then releases" 0 "the runs of v0.4.0 are green" moved pushed made
if [ "$(asked lint.yml@v0.4.0)" -ge 2 ]; then ok "a run of the tag still going is asked about again"
else bad "a run of the tag still going is asked about again: asked $(asked lint.yml@v0.4.0) times"; fi
fresh; runs lint.yml v0.4.0 '[]'; runs lint.yml v0.4.0.next "$green"; release 0.4.0
expect "the tag's runs not shown yet, then green: waits, then releases" 0 "the runs of v0.4.0 are green" moved pushed made
fresh; echo 1 >"$work/runs/build.yml@v0.4.0.fails"; release 0.4.0
expect "GitHub does not answer once while the tag's runs are waited for: asks again, releases" 0 "is released" moved pushed made
fresh; : >"$work/runs/build.yml@v0.4.0.fails"; poll=1 wait=2; release 0.4.0
expect "GitHub does not answer until the deadline: stops, the tag published, says to run again" 3 "run tools/release.sh 0.4.0 again to go on waiting" kept pushed none
fresh; runs build.yml v0.4.0 "$failed"; release 0.4.0
expect "a failed run of the tag: stops, the tag stays, says how to run it again" 3 "gh run rerun 7 -R dodotux/banyan, then run tools/release.sh 0.4.0 again" kept pushed none
runs build.yml v0.4.0 "$green"; release 0.4.0
expect "that run started again and green: released" 0 "is released" moved pushed made
fresh; runs lint.yml v0.4.0 "$cancelled"; release 0.4.0
expect "a cancelled run of the tag: stops as a failed one" 3 "is cancelled: main and the release wait" kept pushed none
fresh; runs build.yml v0.4.0 "$running"; poll=1 wait=2; release 0.4.0
expect "the tag's runs never end: stops after the wait, says to run again" 3 "did not end in 2 s" kept pushed none
fresh
# shellcheck disable=SC2016 # the hook is text; $ref is the hook's own
printf '#!/bin/sh\nwhile read -r _ _ ref; do case $ref in refs/tags/*) echo "no tags" >&2; exit 1 ;; esac; done\n' \
	>"$work/remote.git/hooks/pre-receive" && chmod +x "$work/remote.git/hooks/pre-receive"
release 0.4.0
if [ "$rc" = 1 ] && said "nothing was published" && [ "$(remote_tag)" = none ] &&
	! git -C "$c" rev-parse -q --verify refs/tags/v0.4.0 >/dev/null; then ok "a tag push refused: nothing published, the local tag gone"
else bad "a tag push refused: nothing published, the local tag gone (exit $rc): $(printf '%s' "$out" | tail -n 1)"; fi
fresh
# shellcheck disable=SC2016 # the hook is text; $ref is the hook's own
printf '#!/bin/sh\nwhile read -r _ _ ref; do case $ref in refs/heads/main) echo "main moved" >&2; exit 1 ;; esac; done\n' \
	>"$work/remote.git/hooks/pre-receive" && chmod +x "$work/remote.git/hooks/pre-receive"
release 0.4.0
expect "main cannot move: stops, the tag published, says to run again" 3 "main could not move" kept pushed none
fresh
# Someone moves main elsewhere while the tag's runs go on.
printf '#!/bin/sh\ngit update-ref refs/heads/main %s\n' "$side" >"$work/remote.git/hooks/post-receive" && chmod +x "$work/remote.git/hooks/post-receive"
release 0.4.0
rm -f "$work/remote.git/hooks/post-receive"
expect "main moved off dev's line after the tag: stops, says to run again once it is behind" 3 "is not behind" skip pushed none

fresh; export STUB_MOVES="$side"; release 0.4.0
expect "main moved off dev's line as it is pushed: never forced" 3 "main could not move" skip pushed none
if [ "$(remote_main)" = "$side" ]; then ok "the main someone else moved stays"; else bad "the main someone else moved stays"; fi

fresh; tagged; was=$(remote_tag); runs lint.yml dev "$failed"; release 0.4.0
expect "the tag published by an earlier run: goes on from it, main, the release" 0 "going on from it" moved pushed made
if [ "$(remote_tag)" = "$was" ]; then ok "going on from a published tag makes no other tag"; else bad "going on from a published tag makes no other tag"; fi
fresh; tagged local; release 0.4.0
expect "the tag an earlier run made and did not push: pushed, released" 0 "is released" moved pushed made
fresh; tagged; git -C "$c" tag -a v0.4.0 -m "another" "$dev"; release 0.4.0
expect "a tag in this clone that is not the one on the remote: refused" 1 "is not the one on origin" kept pushed none
fresh; tagged; git -C "$work/remote.git" update-ref refs/heads/main "$dev"; had=$whole; release 0.4.0
expect "released already, whole: says so, makes nothing" 0 "released already" moved pushed none
fresh; tagged; later=$(git -C "$c" commit-tree -p "$dev" -m "chore: go on" "$dev^{tree}")
git -C "$c" push -q origin "$later:refs/heads/main"; had=$whole; release 0.4.0
expect "released already, and main further on: says so, makes nothing" 0 "released already" skip pushed none
if [ "$(remote_main)" = "$later" ]; then ok "main stays further on"; else bad "main stays further on"; fi
fresh; tagged; git -C "$c" push -q origin "$later:refs/heads/main"; release 0.4.0
expect "main further on and no release of the tag: none is made, for it would be the latest" 3 "is past" skip pushed none
fresh; had=$draft; release 0.4.0
expect "a release of the tag that is not whole: stops, says to remove it and run again" 3 "gh release delete v0.4.0" moved pushed none
fresh; archive=$work/archive-older.tar.gz; release 0.4.0
expect "an archive GitHub made of another commit: no release" 3 "not $dev" moved pushed none
fresh; archive=$work/archive-cut.tar.gz; release 0.4.0
expect "an archive cut short: no release, says to run again" 3 "came broken or cut short" moved pushed none
fresh; export STUB_CURL_FAILS=1; release 0.4.0
expect "the archive cannot be fetched: no release, says to run again" 3 "cannot fetch https://github.com/dodotux/banyan/archive/refs/tags/v0.4.0.tar.gz: main is at $(git -C "$c" rev-parse --short "$dev"), no release is made; run tools/release.sh 0.4.0 again to finish" moved pushed none
fresh; export STUB_RELEASE_FAILS=1; release 0.4.0
expect "GitHub refuses the release: says to run again" 3 "GitHub refused the release" moved pushed none
fresh
(cd "$c" && exec env HOME="$work/home" PATH="$work/bin:$PATH" GIT_ALLOW_PROTOCOL=file STUB_SLOW=1 \
	STUB_RUNS="$work/runs" STUB_SHA="$dev" STUB_LOG="$work/log" sh tools/release.sh 0.4.0) >"$work/stopped" 2>&1 &
pid=$!
i=0
while [ ! -e "$work/runs/slow" ] && [ "$i" -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
kill -TERM "$pid" 2>/dev/null || true
wait "$pid" && rc=0 || rc=$?
out=$(cat "$work/stopped")
expect "stopped before the tag: says nothing was published" 130 "nothing was published" kept none none
fresh; runs build.yml v0.4.0 "$running"
(cd "$c" && exec env HOME="$work/home" PATH="$work/bin:$PATH" GIT_ALLOW_PROTOCOL=file BANYAN_POLL=1 BANYAN_WAIT=60 \
	STUB_RUNS="$work/runs" STUB_SHA="$dev" STUB_LOG="$work/log" STUB_NOTES="$work/notes" STUB_ASSET="$work/asset" \
	STUB_ARCHIVE="$archive" sh tools/release.sh 0.4.0) >"$work/stopped" 2>&1 &
pid=$!
i=0
while [ ! -s "$work/runs/build.yml@v0.4.0.asked" ] && [ "$i" -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
kill -TERM "$pid" 2>/dev/null || true
wait "$pid" && rc=0 || rc=$?
out=$(cat "$work/stopped")
expect "stopped while the tag's runs are waited for: says the tag is published" 130 "v0.4.0 is published; run tools/release.sh 0.4.0 again to finish" kept pushed none
fresh

echo "== $failures failed"
[ "$failures" = 0 ]
