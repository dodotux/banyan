#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Text rules of the repository, checked line by line, in the text of files and in their names:
#   - no Cyrillic outside the paths checks.conf allows (cyrillic-allowed, read by tools/checks-conf.sh):
#     everything published is English, other languages live only where the repository says;
#   - none of the words listed in .git/info/forbidden-words, one per line, case-insensitive. The list
#     is local to each clone and never committed: it holds what must not be published (host names,
#     home paths, names of tools), so naming it here would publish it.
#
# Usage: tools/check-text.sh              every tracked file, as it is in the working tree
#        tools/check-text.sh --staged     the files staged for commit, as they are in the index
#        tools/check-text.sh --message F  a commit message file, every line: `git commit -m` keeps
#                                         lines starting with #, so they are checked too
#        tools/check-text.sh --commits REV...  every commit `git rev-list REV...` lists: its message,
#                                         the names and addresses of its author and committer, and the
#                                         lines it adds (a merge: against its first parent), as
#                                         .githooks/pre-push and CI check what is pushed
# A repository with foreign history (checks.conf foreign-branch, docs/checks.md) has its lines and commits
# judged, not the other project's, by content, never by reading diffs (which a user's diff settings shape):
# --commits leaves out the commits the foreign branch holds and judges in a commit only the lines of a
# file the foreign version it stands on (tools/foreign-history.sh base) does not hold; the tree and --staged judge a file that is on the foreign branch or on the foreign version
# HEAD stands on only by the lines neither of them holds (the merge of a release, made after the branch
# moved to it, is compared with the release), and its name not at all. Line numbers stay the file's own.
# Exit: 0 clean, 1 found something (printed as file:line), 2 could not check.
# Binary files are skipped. A clone without a word list (or with comments only) checks nothing and exits
# 2: a skipped list would read as clean. A clone without a list on purpose says so,
# `git config dodotux.forbiddenWords none` (tools/setup-clone.sh --no-word-list), and the words are
# skipped with a line saying so (docs/checks.md).
set -eu
export LC_ALL=C
# A file name is a name, never a pathspec (":(glob)x", "*"): every path below is meant literally.
export GIT_LITERAL_PATHSPECS=1
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
command -v git >/dev/null || { echo "check-text: git is missing: checked nothing" >&2; exit 2; }
words=$(git rev-parse --git-path info/forbidden-words)
cyr=$(printf '[\320\321][\200-\277]')
found=0

# One file: <name to print> <Cyrillic allowed: yes|no> <path of its text>. Runs in this shell, never
# at the end of a pipe: a pipe would run it in a subshell, and what it found would be lost. Only the
# label and the line numbers are printed, never the line: the output may go to a public CI log.
check() {
	if [ "$2" = no ]; then
		# grep -I skips binary content, where bytes of Cyrillic letters occur by chance; exit 1 means
		# "no match", 2 "could not read".
		rc=0; grep -I -n -- "$cyr" "$3" >"$hit" || rc=$?
		[ "$rc" -le 1 ] || { echo "check-text: could not read $1" >&2; exit 2; }
		if [ -s "$hit" ]; then report "$1" "Cyrillic outside the paths checks.conf allows"; fi
	fi
	if [ -n "$patterns" ]; then
		# -a: a word in binary content (an image's text chunk, a file with one NUL byte) is published too.
		rc=0; grep -a -n -i -F -f "$patterns" "$3" >"$hit" || rc=$?
		[ "$rc" -le 1 ] || { echo "check-text: could not read $1" >&2; exit 2; }
		if [ -s "$hit" ]; then report "$1" "a word from the local forbidden list"; fi
	fi
	return 0
}
# <file> <known>...: the lines of <file> that no <known> file holds, in their places, every other line empty,
# so grep -n names the file's own line numbers and an empty line matches nothing. A line is compared whole,
# as bytes. awk reads each file on its own (joined, a version without its last newline would run into the
# next one), the file judged last, told by its place; every operand starts with / or ./, so a name such as
# x=1 or - is read as a file, never as an assignment or standard input.
ours() {
	ours_file=$1
	shift
	for k in "$@"; do set -- "$@" "$(operand "$k")"; shift; done
	awk 'FILENAME != ARGV[ARGC - 1] { known[$0]; next } { print (($0 in known) ? "" : $0) }' "$@" "$(operand "$ours_file")"
}
# <path>: the path as an operand awk reads as a file.
operand() { case $1 in /*) printf '%s' "$1" ;; *) printf './%s' "$1" ;; esac; }
# <label> <why>: one line per line number in $hit.
report() {
	found=1
	cut -d: -f1 "$hit" | while IFS= read -r n; do printf '%s:%s   <- %s\n' "$1" "$n" "$2"; done
}
# <path>: the path as it may be printed: a name that holds a forbidden word is not printed (the word
# would reach a public log); it is named by its place in the list being checked.
shown() {
	if [ -n "$patterns" ] && printf '%s\n' "$1" | grep -q -a -i -F -f "$patterns"; then
		printf 'a file whose name holds a forbidden word (number %s of the files checked)' "$count"
	else printf '%s' "$1"; fi
}
# <list0> <list>: the NUL-separated names as lines; a name that holds a newline cannot be read as a
# line, so nothing is checked (docs/shell.md rule 22).
lines() {
	if [ "$(tr -cd '\n' <"$1" | wc -c | tr -d ' ')" != 0 ]; then
		echo "check-text: a file name holds a newline: checked nothing (docs/shell.md rule 22)" >&2
		exit 2
	fi
	tr '\0' '\n' <"$1" >"$2"
}

# Everything printed once the work directory is made, by this script and by git, grep and awk, is held
# back and shown when it ends, with each line that holds a forbidden word replaced: a file's name may hold
# one, and the output may go to a public log. When the filter fails, nothing is shown.
work=
patterns=
held=
# <file>: its lines, a line that holds a word replaced (any case, as the check matches).
filtered() {
	if [ -z "$patterns" ]; then cat "$1"; return; fi
	awk 'NR == FNR { w[tolower($0)]; next }
		{ l = tolower($0); for (x in w) if (index(l, x)) { print "check-text: a line that holds a forbidden word: not shown"; next }; print }' "$patterns" "$1"
}
release() {
	[ -n "$held" ] || return 0
	exec 1>&3 2>&4
	if filtered "$work/out" >"$work/out.shown" && filtered "$work/err" >"$work/err.shown"; then
		cat "$work/out.shown"
		cat "$work/err.shown" >&2
	else
		echo "check-text: what the check printed is held back: the filter over the forbidden words failed: nothing certified" >&2
		[ "$rc" != 0 ] || rc=2
	fi
}
# Both traps before the directory exists, the exit handler first: a signal at any point ends the check as
# not passed through it (docs/shell.md rules 14 and 15), and a second signal does not stop it, as $work
# holds a copy of the word list until it is removed.
trap 'rc=$?; trap "" INT TERM HUP; release; [ -z "$work" ] || rm -rf "$work"; exit "$rc"' EXIT
trap 'exit 130' INT TERM HUP
work=$(mktemp -d "${TMPDIR:-/tmp}/check-text.XXXXXX") || { echo "check-text: cannot make a work directory: checked nothing" >&2; exit 2; }
held=1
exec 3>&1 4>&2 >"$work/out" 2>"$work/err"
hit=$work/hit
# A file's name is published as much as its text: <label prefix> <path>.
name() {
	printf '%s\n' "$2" >"$work/name"
	check "$1 (its name)" "$(cyr_allowed "$2")" "$work/name"
}
count=0
cyr_allowed() {
	while IFS= read -r p; do
		case $1 in "$p"*) echo yes; return 0 ;; esac
	done <"$work/cyr-allowed"
	echo no
}
if [ -s "$words" ]; then
	# A word is its line without the blanks around it, CR among them: a list saved with CRLF or a
	# trailing space would otherwise match nothing, in silence.
	sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' "$words" | grep -v -e '^#' -e '^$' >"$work/words" || true
	# What a word may be (docs/checks.md); a list that breaks it checks nothing, rather than match
	# nothing in silence. grep -i folds only ASCII letters under LC_ALL=C; a comment is a whole line, so
	# a # in a word is a comment written where none is read; a short word matches by chance: in the bytes
	# of an image (any case: 2 in 256 a byte) a word of three letters turns up a few times in a few
	# megabytes, and in text it hides inside other words.
	bad=$(awk '
		/[^ -~]/ { print "holds a letter outside ASCII, whose other cases grep cannot match: write it in ASCII"; exit }
		/#/ { print "holds #, but only a line that starts with # is a comment: move the comment to a line of its own"; exit }
		length($0) < 5 { print "is shorter than 5 characters and would match by chance (in images, inside other words): lengthen it"; exit }
	' "$work/words") || bad="could not be read (awk failed)"
	[ -z "$bad" ] || { echo "check-text: a word of the list $bad: checked nothing (docs/checks.md)" >&2; exit 2; }
	[ -s "$work/words" ] && patterns=$work/words
fi
if [ -z "$patterns" ]; then
	# git config exits 1 for a key that is not set; anything else is an error, not "not set".
	optout=$(git config --get dodotux.forbiddenWords) && rc=0 || rc=$?
	case $rc:$optout in
	0:none) echo "check-text: SKIPPED the forbidden words: this clone has no list on purpose (git config dodotux.forbiddenWords none)" >&2 ;;
	0:*) echo "check-text: git config dodotux.forbiddenWords is '$optout'; only none is known: checked nothing" >&2; exit 2 ;;
	1:) echo "check-text: no forbidden-word list in $words (or comments only): checked nothing. Run tools/setup-clone.sh; a clone that has no list on purpose: tools/setup-clone.sh --no-word-list (docs/checks.md)" >&2; exit 2 ;;
	*) echo "check-text: could not read git config dodotux.forbiddenWords (exit $rc): checked nothing" >&2; exit 2 ;;
	esac
fi
# The prefixes under which Cyrillic is allowed, one per line; a checks.conf that cannot be read checks
# nothing. Read after the word list, so what it says about a line of checks.conf passes the filter.
"$root/tools/checks-conf.sh" cyrillic-allowed >"$work/cyr-allowed" ||
	{ echo "check-text: could not read checks.conf (above): checked nothing" >&2; exit 2; }
# The foreign history, only when checks.conf names it: without the key nothing below changes.
foreign=$("$root/tools/checks-conf.sh" foreign-branch) ||
	{ echo "check-text: could not read checks.conf (above): checked nothing" >&2; exit 2; }
F=
if [ -n "$foreign" ]; then
	F=$(sh "$root/tools/foreign-history.sh" ref) ||
		{ echo "check-text: could not tell the foreign history (above): checked nothing" >&2; exit 2; }
fi
# [REV]: the foreign commit the work (or REV) stands on, in $base; empty without the key or a common history.
base=
foreign_base() {
	base=
	[ -n "$foreign" ] || return 0
	base=$(sh "$root/tools/foreign-history.sh" base "$@") ||
		{ echo "check-text: could not tell the foreign history (above): checked nothing" >&2; exit 2; }
}
# <rev> <path> <file>: the version of <path> at <rev>, in <file>; 1 when <rev> has no such file.
version() {
	id=$(git rev-parse -q --verify "$1:$2") || return 1
	git cat-file blob "$id" >"$3" || { echo "check-text: could not read $(shown "$2") on the foreign branch" >&2; exit 2; }
}
# <path> <file of ours>: when <path> is a file of the foreign branch or of $base, its name is the other
# project's: 0 with $work/blob holding the lines of <file> neither version holds, 1 when <path> is on
# neither, a file of ours.
foreign_file() {
	known=
	for v in "$F" "$base"; do
		if version "$v" "$1" "$work/known-$v"; then known="$known $work/known-$v"; fi
	done
	[ -n "$known" ] || return 1
	# shellcheck disable=SC2086 # the paths are this script's own, without blanks
	ours "$2" $known >"$work/blob"
}
case ${1:-} in
--message)
	f=${2:?usage: tools/check-text.sh --message FILE}
	[ -r "$f" ] || { echo "check-text: could not read $f" >&2; exit 2; }
	check "commit message" no "$f"
	;;
--staged)
	# T: a link that became a file (or back) is new text as much as an added file.
	git diff --cached --name-only --diff-filter=ACMRT -z >"$work/list0" ||
		{ echo "check-text: could not list the staged files" >&2; exit 2; }
	lines "$work/list0" "$work/list"
	foreign_base
	while IFS= read -r f; do
		count=$((count + 1))
		# :0:<path> is the staged blob of exactly that path, whatever colons the name holds.
		git show ":0:$f" >"$work/blob" || { echo "check-text: could not read $(shown "$f") from the index" >&2; exit 2; }
		if [ -n "$base" ]; then
			mv "$work/blob" "$work/mine"
			if foreign_file "$f" "$work/mine"; then
				check "$(shown "$f")" "$(cyr_allowed "$f")" "$work/blob"
				continue
			fi
			mv "$work/mine" "$work/blob"
		fi
		label=$(shown "$f")
		name "$label" "$f"
		check "$label" "$(cyr_allowed "$f")" "$work/blob"
	done <"$work/list"
	;;
'')
	git ls-files -z >"$work/list0" || { echo "check-text: could not list the files" >&2; exit 2; }
	lines "$work/list0" "$work/list"
	foreign_base
	while IFS= read -r f; do
		count=$((count + 1))
		label=$(shown "$f")
		if [ -n "$base" ] && [ -f "$f" ]; then
			if foreign_file "$f" "$f"; then
				check "$label" "$(cyr_allowed "$f")" "$work/blob"
				continue
			fi
		fi
		name "$label" "$f"
		[ -f "$f" ] || continue
		check "$label" "$(cyr_allowed "$f")" "$f"
	done <"$work/list"
	;;
--commits)
	shift
	[ "$#" -gt 0 ] || { echo "usage: tools/check-text.sh --commits REV..." >&2; exit 2; }
	# Each end of every revision names a commit: git lists no commit of a tree or a blob and says
	# nothing, which would pass as clean. An empty range (A..A) names commits and lists none: clean.
	# Revisions that only leave commits out (^A) list none either: one must name what to check.
	any=
	for a in "$@"; do
		case $a in ^*) ;; *) any=1 ;; esac
		r=${a#^}
		case $r in
		-*) echo "check-text: --commits takes revisions, not options: $(shown "$a")" >&2; exit 2 ;;
		*...*) lo=${r%%...*} hi=${r#*...} ;;
		*..*) lo=${r%%..*} hi=${r#*..} ;;
		*) lo=$r hi=$r ;;
		esac
		# An empty end of a range is HEAD, as git reads it.
		for e in "${lo:-HEAD}" "${hi:-HEAD}"; do
			git rev-parse -q --verify "$e^{commit}" >/dev/null ||
				{ echo "check-text: $(shown "$a") names no commit: nothing was checked" >&2; exit 2; }
		done
	done
	[ -n "$any" ] || { echo "check-text: --commits $(shown "$*") only leaves commits out: nothing was checked" >&2; exit 2; }
	# The commits of the foreign branch are the other project's.
	[ -z "$F" ] || set -- "$@" --not "$F"
	git rev-list --reverse "$@" >"$work/commits" || { echo "check-text: could not list the commits $*" >&2; exit 2; }
	# A commit with no parent adds its whole tree: it is compared with the empty tree.
	empty=$(git hash-object -t tree /dev/null) || { echo "check-text: git cannot name the empty tree" >&2; exit 2; }
	while IFS= read -r c; do
		short=$(git rev-parse --short "$c") || { echo "check-text: could not name commit $c" >&2; exit 2; }
		git cat-file commit "$c" >"$work/raw" || { echo "check-text: could not read commit $c" >&2; exit 2; }
		sed '1,/^$/d' "$work/raw" >"$work/blob"
		check "commit $short (message)" no "$work/blob"
		git log -1 --format='%an%n%ae%n%cn%n%ce' "$c" >"$work/blob" ||
			{ echo "check-text: could not read the author of commit $c" >&2; exit 2; }
		check "commit $short (author and committer)" no "$work/blob"
		parent=$(git rev-parse -q --verify "$c^1") || parent=$empty
		foreign_base "$c"
		git diff --no-renames --name-only --diff-filter=ACMRT -z "$parent" "$c" >"$work/list0" ||
			{ echo "check-text: could not list the files of commit $c" >&2; exit 2; }
		lines "$work/list0" "$work/list"
		while IFS= read -r f; do
			count=$((count + 1))
			label=$(shown "$f")
			if [ -n "$base" ] && version "$base" "$f" "$work/known-base"; then
				# A file of the foreign branch: its lines the foreign version the commit stands on does not
				# hold, ours (judged again with each commit that touches the file). A merge of a new
				# release brings the release's lines, which that version holds.
				version "$c" "$f" "$work/mine" || { echo "check-text: could not read $label in commit $c" >&2; exit 2; }
				ours "$work/mine" "$work/known-base" >"$work/blob"
				check "commit $short $label (its lines that the foreign branch does not hold)" "$(cyr_allowed "$f")" "$work/blob"
				continue
			fi
			# --text: an attribute (-diff, binary) must not turn the added lines into "Binary files differ".
			git diff --text --no-ext-diff --no-textconv --no-color --no-renames -U0 "$parent" "$c" -- "$f" >"$work/diff" ||
				{ echo "check-text: could not read what commit $c adds to $label" >&2; exit 2; }
			# Added lines are the "+" lines after the first hunk header; the "+++" line before it names the file.
			awk '/^@@/ { h = 1; next } h && /^\+/ { print substr($0, 2) }' "$work/diff" >"$work/blob"
			name "commit $short $label" "$f"
			check "commit $short $label (added lines)" "$(cyr_allowed "$f")" "$work/blob"
		done <"$work/list"
	done <"$work/commits"
	;;
*) echo "usage: tools/check-text.sh [--staged | --message FILE | --commits REV...]" >&2; exit 2 ;;
esac
[ "$found" = 0 ] || { echo "check-text: the lines above break the text rules (CONTRIBUTING.md)" >&2; exit 1; }
