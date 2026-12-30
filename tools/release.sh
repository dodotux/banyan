#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Releases Banyan (CONTRIBUTING.md, "How a change is released"). The newest commit of dev, once its
# lint.yml and build.yml runs from the push are green and meson.build says the version, gets the
# annotated tag v<version>. The tag is pushed (the pre-push hook checks its text first), and CI runs
# both workflows on it again: only when those are green does main move to the commit (fast-forward,
# never forced) and GitHub get a release of the tag, marked latest. The release carries the archive of
# the tag as a file, banyan-<version>.tar.gz, once the archive is seen to hold that commit; its notes
# give the file's address and sha256, what a distribution builds from, and name our own Debian package,
# built from it later. Nothing here writes CI's
# results or builds.
#
# What it refuses, before anything is published: a version meson.build at dev does not say; a version
# NEWS.md at dev has no section of, "## <version>" or "## <version> - <date>", or calls not released: the
# tag keeps that file for ever, and the notes of the release point to it; a tag of
# that name here or on the remote that is not this release's own; a main that dev does not hold; a dev
# whose runs are not all green.
# Once the tag is published, the release goes on from it: run again, the script finds the annotated tag
# on the remote (its commit on dev, meson.build and NEWS.md there as above) and takes it up where it
# stopped, waiting for its runs, moving main, making the release. A tag run that fails may be run again on
# GitHub when the commit is not at fault; when it is, the version is spent (release the next one).
# Everything else that stops it says how to go on.
#
# Usage: tools/release.sh VERSION        e.g. tools/release.sh 0.1.0
# Environment: BANYAN_REPO    the repository on GitHub (default dodotux/banyan)
#              BANYAN_REMOTE  the remote of this clone that is that repository (default origin)
#              BANYAN_POLL    seconds between asks about the tag's runs (default 30)
#              BANYAN_WAIT    seconds to wait for them (default 3600)
# Exit: 0 released (or found released already), 1 refused: nothing was published, 2 could not: nothing
# was published, 3 the tag is published and the release is not finished (said why and what next),
# 130 stopped by a signal (said whether the tag is published).
# Needs git, gh (signed in), curl, gzip, sha256sum or shasum.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
die() { echo "release: $*" >&2; exit 2; }
no() { echo "release: $*" >&2; exit 1; }
# After the tag is published: the tag stays, the rest waits.
stopped() { echo "release: $*" >&2; exit 3; }
[ "$#" = 1 ] || die "usage: tools/release.sh VERSION"
version=$1
printf '%s\n' "$version" | grep -Eqx '[0-9]+\.[0-9]+\.[0-9]+' || die "a version is three numbers, as 0.4.0: not '$version'"
tag=v$version
asset=banyan-$version.tar.gz
again="run tools/release.sh $version again"
repo=${BANYAN_REPO:-dodotux/banyan}
remote=${BANYAN_REMOTE:-origin}
poll=${BANYAN_POLL:-30}
wait=${BANYAN_WAIT:-3600}
case $poll$wait in *[!0-9]*) die "BANYAN_POLL and BANYAN_WAIT are numbers of seconds" ;; esac
for t in git gh curl gzip; do command -v "$t" >/dev/null || die "$t is missing: released nothing"; done
if command -v sha256sum >/dev/null; then sum() { sha256sum <"$1" | cut -d' ' -f1; }
elif command -v shasum >/dev/null; then sum() { shasum -a 256 <"$1" | cut -d' ' -f1; }
else die "neither sha256sum nor shasum is installed: released nothing"; fi
limit=
if command -v timeout >/dev/null; then limit="timeout --foreground 60"
elif command -v gtimeout >/dev/null; then limit="gtimeout --foreground 60"; fi
work=$(mktemp -d "${TMPDIR:-/tmp}/release.XXXXXX") || die "cannot make a work directory"
published=
trap 'rm -rf "$work"' EXIT
trap 'if [ -n "$published" ]; then echo "release: stopped: $tag is published; $again to finish" >&2
else echo "release: stopped: nothing was published" >&2; fi; exit 130' INT TERM HUP

# <workflow file> <branch or tag> <commit>: "success", "none", or "<status>|<conclusion>|<run id>" of the
# first run of a push that is not a success; fails when GitHub does not answer.
state() {
	# shellcheck disable=SC2086 # $limit is empty or a command and its seconds
	$limit gh run list -R "$repo" --workflow "$1" --branch "$2" --commit "$3" --limit 100 \
		--json databaseId,event,status,conclusion -q '[.[] | select(.event == "push")]
		| if length == 0 then "none" else ((map(select(.status != "completed" or .conclusion != "success")) | .[0])
		// {status: "completed", conclusion: "success", databaseId: 0})
		| if .status == "completed" and .conclusion == "success" then "success"
		else "\(.status)|\(.conclusion // "")|\(.databaseId)" end end'
}
# <commit>: the version the project() call of meson.build says there; dependencies have version lines too.
says() { git show "$1:meson.build" 2>/dev/null | sed -n "/^project(/,/)\$/s/^  version: '\([^']*\)',\$/\1/p"; }
# <commit>: NEWS.md there has the finished section of the version.
told() {
	git show "$1:NEWS.md" 2>/dev/null |
		grep -Eqx "## $(printf '%s' "$version" | sed 's/\./\\./g')( - [0-9]{4}-[0-9]{2}-[0-9]{2})?"
}

echo "release: fetching $remote"
git fetch -q --no-tags "$remote" "+refs/heads/dev:refs/remotes/$remote/dev" || die "cannot fetch dev from $remote"
dev=$(git rev-parse -q --verify "refs/remotes/$remote/dev^{commit}") || die "$remote has no dev"
there=$(git ls-remote "$remote" "refs/tags/$tag") || die "cannot ask $remote for its tags"
there=${there%%"	"*}
mine=$(git rev-parse -q --verify "refs/tags/$tag") || mine=

if [ -n "$there" ]; then
	# A tag on the remote: this release's own, published by an earlier run, or another's.
	git fetch -q --no-tags "$remote" "refs/tags/$tag" 2>/dev/null || die "cannot fetch the tag $tag from $remote"
	there=$(git rev-parse FETCH_HEAD)
	[ "$(git cat-file -t "$there")" = tag ] ||
		no "$remote has a light tag $tag: a version is released once; release another"
	sha=$(git rev-parse -q --verify "$there^{commit}") ||
		no "$remote has a tag $tag of no commit: a version is released once; release another"
	git merge-base --is-ancestor "$sha" "$dev" ||
		no "$remote has the tag $tag on a commit dev does not hold: a version is released once; release another"
	[ "$(says "$sha")" = "$version" ] ||
		no "$remote has the tag $tag on a commit whose meson.build does not say $version: a version is released once; release another"
	told "$sha" ||
		no "$remote has the tag $tag on a commit whose NEWS.md has no finished section of $version: a version is released once; release another"
	[ -z "$mine" ] || [ "$mine" = "$there" ] ||
		no "this clone's tag $tag is not the one on $remote: remove it (git tag -d $tag), then $again"
	short=$(git rev-parse --short "$sha")
	published=1
	echo "release: $tag of $short is published already; going on from it"
else
	sha=$dev
	short=$(git rev-parse --short "$sha")
	said=$(says "$sha") || said=
	[ "$said" = "$version" ] || no "meson.build at dev ($short) says version '$said', not $version: raise it on dev first"
	told "$sha" ||
		no "NEWS.md at dev ($short) has no finished section '## $version' or '## $version - <date>': write it on dev first"
	if [ -n "$mine" ]; then
		# A tag an earlier run made and did not push is pushed as it is; any other is not this release's.
		if [ "$(git cat-file -t "$mine")" != tag ] || [ "$(git rev-parse "$mine^{commit}")" != "$sha" ]; then
			no "this clone has a tag $tag already: remove it (git tag -d $tag) or release another version"
		fi
	fi
	main=$(git ls-remote --heads "$remote" refs/heads/main) || die "cannot ask $remote for main"
	main=${main%%"	"*}
	if [ -n "$main" ]; then
		git merge-base --is-ancestor "$main" "$sha" 2>/dev/null ||
			no "main ($(printf '%.12s' "$main")) is not behind dev ($short): main moves only fast-forward"
	fi
	for w in lint.yml build.yml; do
		s=$(state "$w" dev "$sha") || die "cannot read the $w runs of dev from GitHub (above)"
		case $s in
		success) ;;
		none) no "no $w run of $short from a push to dev yet: GitHub may show a push's run only after a few minutes; wait, then run this again (no run at all: gh workflow run $w -R $repo --ref dev)" ;;
		completed\|*) c=${s#completed|}; no "the $w run ${s##*|} of $short is ${c%|*}: a release takes only a commit whose checks are all green" ;;
		*) no "the $w run ${s##*|} of $short is still ${s%%|*}: wait for it, then release" ;;
		esac
	done
	echo "release: dev $short is green and says $version"
	made=
	if [ -z "$mine" ]; then git tag -a "$tag" -m "Banyan $version" "$sha" || die "cannot make the tag $tag"; made=1; fi
	if ! git push -q "$remote" "refs/tags/$tag"; then
		[ -z "$made" ] || git tag -d "$tag" >/dev/null 2>&1 || true
		no "the push of $tag was refused (above): nothing was published"
	fi
	published=1
	echo "release: $tag is pushed"
fi

echo "release: waiting for the runs of $tag"
start=$(date +%s)
while :; do
	pending=
	for w in lint.yml build.yml; do
		# GitHub not answering once is no reason to stop: the deadline decides.
		s=$(state "$w" "$tag" "$sha") || s=unanswered
		case $s in
		success) ;;
		completed\|*) c=${s#completed|}; stopped "the $w run ${s##*|} of the tag $tag is ${c%|*}: main and the release wait, $tag stays published. Not the commit's fault: gh run rerun ${s##*|} -R $repo, then $again. Its fault: this version is spent, fix it on dev and release the next one" ;;
		unanswered) pending="$pending $w (GitHub did not answer)" ;;
		*) pending="$pending $w" ;;
		esac
	done
	[ -n "$pending" ] || break
	[ $(($(date +%s) - start)) -lt "$wait" ] ||
		stopped "the runs of$pending on $tag did not end in $wait s: $tag is published; $again to go on waiting"
	sleep "$poll"
done
echo "release: the runs of $tag are green"

main=$(git ls-remote --heads "$remote" refs/heads/main) || stopped "cannot ask $remote for main: $tag is published; $again to finish"
main=${main%%"	"*}
# A version after this one is released already: main holds this one, and stays where it is.
past=
if [ -n "$main" ] && [ "$main" != "$sha" ] && git fetch -q --no-tags "$remote" refs/heads/main 2>/dev/null &&
	git merge-base --is-ancestor "$sha" FETCH_HEAD 2>/dev/null; then
	past=1
elif [ -n "$main" ] && ! git merge-base --is-ancestor "$main" "$sha" 2>/dev/null; then
	stopped "main ($(printf '%.12s' "$main")) is not behind $short any more: $tag is published, no release is made; $again once main is behind it"
fi
# Fast-forward only, never forced; a main already there stays as it is.
[ -n "$past" ] || git push -q "$remote" "$sha:refs/heads/main" ||
	stopped "main could not move to $short (above): $tag is published, no release is made; $again to finish"

# A release an earlier run made: whole, or to be removed and made again.
# shellcheck disable=SC2086 # $limit is empty or a command and its seconds
if had=$($limit gh release view "$tag" -R "$repo" --json isDraft,assets \
	-q "\"\(.isDraft) \(any(.assets[]; .name == \"$asset\"))\"" 2>/dev/null); then
	[ "$had" = "false true" ] ||
		stopped "GitHub has a release of $tag that is not whole (a draft, or without $asset): remove it (gh release delete $tag -R $repo --yes; the tag stays), then $again"
	echo "release: Banyan $version is released already, with $asset"
	exit 0
fi
# Made now it would be called the latest.
[ -z "$past" ] ||
	stopped "main is past $short already, and GitHub has no release of $tag: release the next version"
url=https://github.com/$repo/archive/refs/tags/$tag.tar.gz
curl -fsSL --proto =https --connect-timeout 60 --speed-limit 1024 --speed-time 60 -o "$work/archive" "$url" ||
	stopped "cannot fetch $url: main is at $short, no release is made; $again to finish"
# Whole first: what follows reads only its beginning.
gzip -t <"$work/archive" 2>/dev/null ||
	stopped "the archive GitHub made of $tag came broken or cut short: main is at $short, no release is made; $again to finish"
# The archive must hold this commit: a tag moved, or an archive GitHub made of another tree, is no release.
of=$(gzip -dc <"$work/archive" | git get-tar-commit-id) || of=
[ "$of" = "$sha" ] ||
	stopped "the archive GitHub made of $tag holds '${of:-no commit id}', not $sha: main is at $short, no release is made"
mv "$work/archive" "$work/$asset"
digest=$(sum "$work/$asset")
download=https://github.com/$repo/releases/download/$tag/$asset
printf '%s\n' "Banyan $version, the file manager of the Dodotux desktop. What is new:" "https://github.com/$repo/blob/$tag/NEWS.md" "" \
	"Build it from the archive attached to this release, the tree of $tag (commit $sha):" "" \
	"    $download" "    sha256 $digest" "" "The README there says how." "" \
	"On Debian forky, the package dodo-banyan of the Dodotux archive gets this version soon after the release:" \
	"https://github.com/dodotux/dodotux/blob/main/docs/install.md#banyan-beside-your-file-manager" >"$work/notes"
gh release create "$tag" "$work/$asset" -R "$repo" --verify-tag --latest --title "Banyan $version" --notes-file "$work/notes" >/dev/null ||
	stopped "GitHub refused the release (above): $tag is published and main is at $short; $again to finish"
echo "release: Banyan $version is released"
echo "$download"
echo "sha256 $digest"
