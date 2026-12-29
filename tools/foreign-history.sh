#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The foreign history of a repository that carries another project's history and merges its releases
# (docs/checks.md, "A repository with foreign history"). checks.conf names the branch that holds that
# history, foreign-branch, and where the other project publishes it, foreign-source. A commit is ours when
# the foreign branch does not reach it; a line is ours when the version of its file on the foreign branch
# does not hold it. What the other project published is not ours to judge, so the checks leave it out,
# and so the foreign branch must hold nothing of ours: verify asks the source.
#
# Usage: tools/foreign-history.sh ref        the commit of the foreign branch: the clone's own branch,
#                                            else origin's (a fresh clone, CI)
#        tools/foreign-history.sh base [REV] the commit of the foreign branch the work stands on: the newest
#                                            one REV (or HEAD) holds. During the merge of a new release that
#                                            is still the old one (git writes MERGE_HEAD only after the
#                                            pre-merge-commit hook), so the checks of the tree and the index
#                                            compare a file with both this commit and the foreign branch
#        tools/foreign-history.sh not        "--not <commit of the foreign branch>", for git log
#        tools/foreign-history.sh verify [--fetch]
#                                            every commit of the foreign branch is reached from a branch or
#                                            a tag of the source, as the source answers now (git ls-remote);
#                                            --fetch first brings the source's commits (CI), making no ref
# Without the keys ref, base and not print nothing, and verify says that there is nothing to verify.
# Values of checks.conf are never printed: a line may hold a forbidden word.
# In CI (GITHUB_REPOSITORY set) verify also asks GitHub for the numeric ids of the source and of this
# repository (gh api, which follows a renamed repository's redirect) and refuses a source that is this
# repository, whatever form its address takes: it would vouch for our own commits. A source outside
# github.com has no such id: in CI it is not vouched for and refuses as not checked. DODOTUX_GH names a
# replacement for gh (tests), and says so.
# Exit: 0 done (verify: the branch is the source's); 1 (verify) the branch holds a commit the source
# does not, or the source is this repository (CI); 2 could not tell: the branch is not in this clone, the
# source did not answer or holds commits this clone has not fetched, a bad usage.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
die() { echo "foreign-history: $*" >&2; exit 2; }
command -v git >/dev/null || die "git is missing: checked nothing"
branch=$(sh "$root/tools/checks-conf.sh" foreign-branch) || die "could not read checks.conf (above): checked nothing"

# The commit of the foreign branch, in $F; empty without the key.
F=
ref() {
	[ -n "$branch" ] || return 0
	for r in "refs/heads/$branch" "refs/remotes/origin/$branch"; do
		git rev-parse -q --verify "$r" >/dev/null || continue
		F=$(git rev-parse -q --verify "$r^{commit}") || die "the foreign branch (checks.conf foreign-branch) names no commit: checked nothing"
		return 0
	done
	die "the foreign branch (checks.conf foreign-branch) is neither a branch of this clone nor of origin: checked nothing (fetch it)"
}

case ${1:-} in
ref)
	[ "$#" = 1 ] || die "usage: tools/foreign-history.sh ref"
	ref
	[ -z "$F" ] || printf '%s\n' "$F"
	;;
base)
	[ "$#" -le 2 ] || die "usage: tools/foreign-history.sh base [REV]"
	ref
	[ -n "$F" ] || exit 0
	if [ "$#" = 2 ]; then
		c=$(git rev-parse -q --verify "$2^{commit}") || die "base: the revision names no commit"
	else
		# No commit yet: nothing stands on the foreign branch.
		c=$(git rev-parse -q --verify 'HEAD^{commit}') || exit 0
	fi
	out=$(git merge-base --all "$F" "$c") && rc=0 || rc=$?
	case $rc in
	0) ;;
	1) exit 0 ;; # no common history: nothing here is foreign
	*) die "git merge-base failed (exit $rc): checked nothing" ;;
	esac
	n=$(printf '%s\n' "$out" | grep -c .) || n=0
	[ "$n" = 1 ] || die "the work stands on $n commits of the foreign branch, not one: checked nothing (merge them into one first)"
	printf '%s\n' "$out"
	;;
not)
	[ "$#" = 1 ] || die "usage: tools/foreign-history.sh not"
	ref
	[ -z "$F" ] || printf -- '--not %s\n' "$F"
	;;
verify)
	fetch=
	case $# in
	1) ;;
	2) [ "$2" = --fetch ] || die "usage: tools/foreign-history.sh verify [--fetch]"; fetch=1 ;;
	*) die "usage: tools/foreign-history.sh verify [--fetch]" ;;
	esac
	ref
	if [ -z "$F" ]; then
		echo "foreign-history: checks.conf names no foreign branch: nothing to verify"
		exit 0
	fi
	src=$(sh "$root/tools/checks-conf.sh" foreign-source) || die "could not read checks.conf (above): nothing was certified"
	if [ -n "${GITHUB_REPOSITORY:-}" ]; then
		# The source is this repository when GitHub gives both the same id, however the address is written.
		gh=${DODOTUX_GH:-gh}
		[ -z "${DODOTUX_GH:-}" ] || echo "foreign-history: gh is replaced by '$DODOTUX_GH' (DODOTUX_GH)" >&2
		command -v "$gh" >/dev/null || die "gh is missing: the foreign source's repository was not compared with this one: nothing was certified"
		# Only https://github.com/<owner>/<repository>[.git][/] names a repository GitHub can give an id for.
		path=${src#https://github.com/}
		path=${path%/}
		path=${path%.git}
		case $path in
		"$src" | */*/* | */ | /* | .* | */.* | *[!A-Za-z0-9._/-]*)
			die "the foreign source (checks.conf foreign-source) is not a repository on github.com: CI cannot tell it from this one: nothing was certified" ;;
		?*/?*) ;;
		*) die "the foreign source (checks.conf foreign-source) is not a repository on github.com: CI cannot tell it from this one: nothing was certified" ;;
		esac
		# gh's own messages would name the source: they are not shown.
		theirs=$("$gh" api "repos/$path" --jq .id 2>/dev/null) ||
			die "GitHub did not give the id of the foreign source's repository: nothing was certified"
		mine=$("$gh" api "repos/$GITHUB_REPOSITORY" --jq .id 2>/dev/null) ||
			die "GitHub did not give the id of this repository: nothing was certified"
		for id in "$theirs" "$mine"; do
			case $id in '' | *[!0-9]*) die "GitHub gave no repository id for the foreign source or for this repository: nothing was certified" ;; esac
		done
		if [ "$theirs" = "$mine" ]; then
			echo "foreign-history: the foreign source (checks.conf foreign-source) is this repository (GitHub gives both one id): it would vouch for our own commits" >&2
			exit 1
		fi
	fi
	work=$(mktemp -d "${TMPDIR:-/tmp}/foreign-history.XXXXXX") || die "cannot make a work directory: nothing was certified"
	trap 'rm -rf "$work"' EXIT
	trap 'exit 130' INT TERM HUP
	# A source that stops answering ends the question instead of holding the push; one that asks for a
	# password is refused, never answered from a terminal or a credential store.
	export GIT_HTTP_LOW_SPEED_LIMIT=1000 GIT_HTTP_LOW_SPEED_TIME=60 GIT_TERMINAL_PROMPT=0 GIT_ASKPASS=false
	# What git says names the source's address, a value of checks.conf: it is shown with the address replaced.
	said() {
		host=${src#https://}
		host=${host%%/*}
		awk -v s="$src" -v h="$host" '
			function hide(x, t,   i) { while (x != "" && (i = index($0, x)) > 0) $0 = substr($0, 1, i - 1) t substr($0, i + length(x)) }
			{ hide(s, "<foreign-source>"); hide(h, "<host>"); print }' "$work/err" >&2
	}
	git -c credential.helper= ls-remote --heads --tags "$src" >"$work/remote" 2>"$work/err" ||
		{ said; die "could not ask the foreign source (checks.conf foreign-source) what it holds: nothing was certified"; }
	cut -f1 "$work/remote" | sort -u >"$work/shas"
	# What the source says is checked before it is trusted (docs/shell.md rule 24).
	rc=0; grep -v -x -E '[0-9a-f]{40}|[0-9a-f]{64}' "$work/shas" >/dev/null || rc=$?
	[ "$rc" = 1 ] || die "the foreign source answered something other than object ids: nothing was certified"
	[ -s "$work/shas" ] || die "the foreign source holds no branch and no tag: nothing was certified"
	if [ -n "$fetch" ]; then
		# By id, so no ref is made: a history scan of every ref (gitleaks --all) must not reach them.
		git -c credential.helper= fetch --quiet --no-tags --no-write-fetch-head --stdin "$src" <"$work/shas" 2>"$work/err" ||
			{ said; die "could not fetch the commits of the foreign source: nothing was certified"; }
	fi
	: >"$work/have"
	missing=0
	while IFS= read -r s; do
		if git cat-file -e "$s^{commit}" 2>/dev/null; then printf '^%s\n' "$s" >>"$work/have"
		else missing=$((missing + 1)); fi
	done <"$work/shas"
	[ -s "$work/have" ] ||
		die "no branch or tag of the foreign source is in this clone: nothing was certified (fetch the source, or run with --fetch)"
	out=$(git rev-list -n 1 "$F" --stdin <"$work/have") || die "git rev-list failed: nothing was certified"
	# A branch or tag of the source this clone has not fetched may be the one that reaches it: not known.
	if [ -n "$out" ] && [ "$missing" != 0 ]; then
		die "the foreign branch holds commit $(git rev-parse --short "$out"), and $missing branches or tags of the foreign source are not in this clone: nothing was certified (fetch the source, or run with --fetch)"
	fi
	if [ -n "$out" ]; then
		echo "foreign-history: the foreign branch holds commit $(git rev-parse --short "$out"), which no branch or tag of the foreign source reaches: a commit of ours there would pass as foreign" >&2
		exit 1
	fi
	echo "foreign-history: every commit of the foreign branch is the foreign source's"
	;;
*) die "usage: tools/foreign-history.sh ref | base [REV] | not | verify [--fetch]" ;;
esac
