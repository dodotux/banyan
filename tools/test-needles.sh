#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Tests tools/needles.py on a tree of its own: a copy of the tool in a throwaway root (it finds the
# root from where it lies), a small script calc.sh and its test test-calc.sh, a few tests that hang,
# crash or fail on stderr, and needle files for each outcome the tool knows (red, GREEN, twice,
# MISS, NO TEST), each refusal of a needle file, the unbroken run that comes first and the checks it
# names, how a failed line is matched to a check, and what the tool must stop and remove: groups of
# processes, copies, an interrupted run.
#
# Usage: tools/test-needles.sh   exit 0 when every case behaves, 1 otherwise, 2 could not test
# Needs python3. Two cases need setsid and /dev/full (Linux): elsewhere they are skipped and named
# at the end; in CI (CI=true) a skipped case fails the run (docs/shell.md 35).
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
command -v python3 >/dev/null || { echo "test-needles: python3 is missing: tested nothing" >&2; exit 2; }
work=$(mktemp -d "${TMPDIR:-/tmp}/test-needles.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
failures=0
skipped=
skip() { skipped="$skipped${skipped:+; }$*"; }
ok() { echo "PASS $*"; }
bad() { echo "FAIL $*"; failures=$((failures + 1)); }
# <pid file>: is the process it names gone?
gone() { pid=$(cat "$1" 2>/dev/null) || pid=; [ -n "$pid" ] && ! kill -0 "$pid" 2>/dev/null; }

r=$work/root
mkdir -p "$r/tools" "$r/t" "$r/u" "$work/tmp" "$work/outside"
cp "$root/tools/needles.py" "$r/tools/"
cat >"$r/t/calc.sh" <<'EOF'
#!/bin/sh
case $1 in
add) echo $(($2 + $3)) ;;
neg) echo $((0 - $2)) ;;
*) echo "calc: unknown operation" >&2; exit 2 ;;
esac
EOF
# A failed line carries a byte that is not UTF-8, and the test refuses the caller's git variables.
cat >"$r/t/test-calc.sh" <<'EOF'
#!/bin/sh
here=$(cd "$(dirname "$0")" && pwd)
f=0
c() { got=$("$here/calc.sh" $2 2>/dev/null) || got=refused; if [ "$got" = "$3" ]; then echo "PASS $1"; else printf 'FAIL %s: got %s \377\n' "$1" "$got"; f=$((f + 1)); fi; }
c "adds" "add 2 3" 5
c "negates" "neg 4" -4
c "refuses an unknown operation" "mul 2 3" refused
[ -z "${GIT_DIR:-}${GIT_INDEX_FILE:-}" ] || { echo "FAIL git variables of the caller"; f=$((f + 1)); }
echo "FAILURES: $f"
# --- slow
sleep "${SLOW:-0}"
# --- end
[ "$f" = 0 ]
EOF
# The same checks, a failed line marked "NOT OK" instead of "FAIL".
sed 's/FAIL/NOT OK/' "$r/t/test-calc.sh" >"$r/t/test-notok.sh"
# The same checks, a passed line marked "OK" instead of "PASS".
sed 's/echo "PASS /echo "OK /' "$r/t/test-calc.sh" >"$r/t/test-ok.sh"
# The detail of a failed line after a space, not a colon: "FAIL adds got 0".
sed "s/printf 'FAIL %s: got/printf 'FAIL %s got/" "$r/t/test-calc.sh" >"$r/t/test-space.sh"
# Both lines with a colon after the mark: "PASS: adds", "FAIL: adds: got 0".
sed -e 's/echo "PASS /echo "PASS: /' -e "s/printf 'FAIL %s/printf 'FAIL: %s/" "$r/t/test-calc.sh" >"$r/t/test-colon.sh"
# A failed line about no check the test passes: "FAIL broken adds" for "PASS adds".
sed "s/printf 'FAIL %s: got/printf 'FAIL broken %s: got/" "$r/t/test-calc.sh" >"$r/t/test-other.sh"
# No space after the mark: "FAIL:adds: got 0".
sed "s/printf 'FAIL %s: got/printf 'FAIL:%s: got/" "$r/t/test-calc.sh" >"$r/t/test-nospace.sh"
# A bare failed line, and still exit 0.
# shellcheck disable=SC2016 # sed programs; $f is the test's own
sed 's/^echo "FAILURES: \$f"$/echo "FAILURES: $f"; echo FAIL/' "$r/t/test-calc.sh" | sed 's/^\[ "\$f" = 0 \]$/true/' >"$r/t/test-bare.sh"
# A bare failed line when a check fails, nothing after the mark.
sed "s/printf 'FAIL %s: got %s \\\\377\\\\n' \"\$1\" \"\$got\"/echo FAIL/" "$r/t/test-calc.sh" >"$r/t/test-barefail.sh"
# A check passed twice under one name.
sed 's/^c "negates" "neg 4" -4$/c "adds" "neg 4" -4/' "$r/t/test-calc.sh" >"$r/t/test-dup.sh"
# Two checks, one the start of the other's name before a colon: a failed line about the longer one
# is not about the shorter one.
sed -e 's/^c "negates" "neg 4" -4$/c "refuses: an unknown operation" "div 2 3" refused/' \
	-e 's/^c "refuses an unknown operation"/c "refuses"/' "$r/t/test-calc.sh" >"$r/t/test-two.sh"
# The same checks, but the failures go to stderr, where a failed line does not count.
# shellcheck disable=SC2016 # a sed program, $1 is the test's own
sed 's/printf .FAIL %s: got %s \\377\\n. "\$1" "\$got"/echo "FAIL $1" >\&2/' "$r/t/test-calc.sh" >"$r/t/test-stderr.sh"
# shellcheck disable=SC2016 # the scripts are text; $!, $0 and $SLOWPID are theirs
{
	# Crashes (exit 127) when calc.sh adds into the word "crash", else passes.
	printf '#!/bin/sh\n[ "$(sh "$(dirname "$0")/calc.sh" add 1 1)" != crash ] || exit 127\necho "PASS adds"\n' >"$r/t/test-crash.sh"
	printf '#!/bin/sh\nsleep 60 &\necho $! >"$SLOWPID"\nwait\n' >"$r/t/hang.sh"
	# A child that leaves the group and keeps stdout and stderr open: the runner must not wait for it.
	# It is beyond the runner's reach (needles.py says so); this test kills it itself.
	printf '#!/bin/sh\nsetsid sleep 30 &\necho $! >"$SETSIDPID"\nsleep 60\n' >"$r/t/hang-setsid.sh"
	# A test that passes and leaves a child behind in its group.
	printf '#!/bin/sh\nsleep 60 &\necho $! >"$SLOWPID"\n"$(dirname "$0")/test-calc.sh"\n' >"$r/t/leave.sh"
}
chmod +x "$r/t/"*.sh
# A directory beside the tree, reached through a link inside it.
ln -s "$work/outside" "$r/u/out"
printf 'keep\n' >"$work/outside/f.txt"

# <label> <want exit> <want: grep -F patterns of stdout, "pattern=count;..."> <needle file body> [args]
run() {
	label=$1 want=$2 pats=$3
	printf '%s\n' "$4" >"$work/n.json"
	shift 4
	TMPDIR=$work/tmp SLOW=${slow:-0} SLOWPID=$work/slow.pid SETSIDPID=$work/setsid.pid python3 "$r/tools/needles.py" "$work/n.json" "$@" \
		>"$work/out" 2>"$work/err" && rc=0 || rc=$?
	why=
	[ "$rc" = "$want" ] || why="exit $rc, want $want"
	rest=$pats
	while [ -n "$rest" ]; do
		item=${rest%%;*}
		if [ "$item" = "$rest" ]; then rest=; else rest=${rest#*;}; fi
		n=$(grep -c -F -- "${item%=*}" "$work/out") || n=0
		[ "$n" = "${item##*=}" ] || why="$why; '${item%=*}' $n times, want ${item##*=}"
	done
	left=$(find "$work/tmp" -mindepth 1 -maxdepth 1 -name 'needle.*' | wc -l)
	[ "$left" = 0 ] || why="$why; $left copies left behind"
	[ -z "${errwant:-}" ] || grep -qF -- "$errwant" "$work/err" || why="$why; no '$errwant' on stderr"
	if [ -z "$why" ]; then ok "$label"; else bad "$label: $why; err: $(tail -n 2 "$work/err" | tr '\n' ' ')"; fi
	# A shell in POSIX mode (bash as macOS sh) keeps "errwant=... run" after the call: clear it here.
	errwant=
}
head='"test": "t/test-calc.sh", "copy": ["t/calc.sh", "t/test-calc.sh"]'
# shellcheck disable=SC2016 # JSON with shell code in it, kept literal
red='{"file": "t/calc.sh", "old": "$(($2 + $3))", "new": "$(($2 - $3))", "check": "adds", "what": "add subtracts"}'
quiet='{"file": "t/calc.sh", "old": "calc: unknown operation", "new": "calc: ?", "check": "refuses an unknown operation"}'
# shellcheck disable=SC2016 # JSON with shell code in it, kept literal
zero='{"file": "t/calc.sh", "old": "$(($2 + $3))", "new": "0", "check": "adds"}'

echo "== outcomes"
run "a break its check sees: red, exit 0" 0 "| 1 | t/calc.sh | add subtracts | adds | red=1;needles: 1 red, 0 twice, 0 GREEN, 0 MISS, 0 NO TEST=1" "{$head, \"needles\": [$red]}"
run "a break no check sees: GREEN, exit 1" 1 "| GREEN (=1" "{$head, \"needles\": [$quiet]}"
run "red, but not on its own check: GREEN" 1 "| GREEN (=1" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"\$((\$2 + \$3))\", \"new\": \"0\", \"check\": \"negates\"}]}"
run "green and marked twice: twice, exit 0, with its reason" 0 "| twice (stderr is not looked at)=1" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"calc: unknown operation\", \"new\": \"calc: ?\", \"check\": \"refuses an unknown operation\", \"twice\": \"stderr is not looked at\"}]}"
run "old not in the file: MISS, exit 1" 1 "| MISS (old occurs 0 times)=1" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"nowhere\", \"new\": \"x\", \"check\": \"adds\"}]}"
run "old twice in the file: MISS" 1 "| MISS (old occurs 2 times)=1" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"\$2\", \"new\": \"1\", \"check\": \"adds\"}]}"
run "a failed line on stderr does not count: GREEN" 1 "| GREEN (=1" "{\"test\": \"t/test-stderr.sh\", \"copy\": [\"t/calc.sh\", \"t/test-stderr.sh\"], \"needles\": [$zero]}"
# shellcheck disable=SC2016 # JSON with shell code in it, kept literal
run "a test that crashes (exit 127): NO TEST, even marked twice" 2 "| NO TEST (exit 127=1" '{"test": "t/test-crash.sh", "copy": ["t/calc.sh", "t/test-crash.sh"], "needles": [{"file": "t/calc.sh", "old": "add) echo $(($2 + $3))", "new": "add) echo crash", "check": "adds", "twice": "said so"}]}'
run "NO TEST outweighs GREEN in the exit code" 2 "| GREEN (=1;| NO TEST (=1" "{$head, \"needles\": [$quiet, {\"file\": \"t/test-calc.sh\", \"old\": \"f=0\\n\", \"new\": \"kill -9 \$\$\\n\", \"check\": \"adds\"}]}"
GIT_DIR=$work/no-such-git GIT_INDEX_FILE=$work/no-such-index run "the caller's git variables do not reach the test" 0 "| red (=1" "{$head, \"needles\": [$red]}"
run "a whole directory copied, its scripts still executable: red" 0 "| red (=1" "{\"test\": \"t/test-calc.sh\", \"copy\": [\"t\"], \"needles\": [$red]}"

echo "== which check a failed line is about"
calc() { printf '{"test": "t/%s", "copy": ["t/calc.sh", "t/%s"], %s"needles": [%s]}' "$1" "$1" "${3:-}" "$2"; }
run "its detail after a space: still its check, red" 0 "| red (=1" "$(calc test-space.sh "$zero")"
run "'FAIL: adds: got 0' after 'PASS: adds': red" 0 "| red (=1" "$(calc test-colon.sh "$zero")"
# shellcheck disable=SC2016 # JSON with shell code in it, kept literal
div='{"file": "t/calc.sh", "old": "*) echo \"calc: unknown operation\"", "new": "div) echo 6 ;;\n*) echo \"calc: unknown operation\"", "check": "refuses"}'
run "a failed line about the longer of two checks is not about the shorter: GREEN" 1 "| GREEN (=1" "$(calc test-two.sh "$div")"
run "... and the longer one is red" 0 "| red (=1" "$(calc test-two.sh "$(printf '%s' "$div" | sed 's/"check": "refuses"/"check": "refuses: an unknown operation"/')")"
run "'FAIL:adds: got 0', no space after the mark: red" 0 "| red (=1" "$(calc test-nospace.sh "$zero")"
errwant="the unbroken test fails" run "a bare FAIL line, though the test exits 0: the unbroken run is refused" 2 "| =0" "$(calc test-bare.sh "$zero")"
run "a bare failed line when a check fails: GREEN, and the note says so" 1 "| GREEN (=1;(a bare failed line)=1" "$(calc test-barefail.sh "$zero")"
run "a failed line about no check the test passes: GREEN, and the note names it" 1 "| GREEN (=1;about no check the test knows: broken adds=1" "$(calc test-other.sh "$zero")"
run "passed lines marked as the file says (pass): red" 0 "| red (=1" "$(calc test-ok.sh "$zero" '"pass": "OK", ')"
errwant="is not a check the unbroken test passes (no 'PASS adds' line)" run "... and without it no check is known: refused" 2 "| =0" "$(calc test-ok.sh "$zero")"
errwant="is not a check the unbroken test passes" run "a check the unbroken test does not pass ('refuses'): refused" 2 "| =0" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"calc: unknown operation\", \"new\": \"calc: ?\", \"check\": \"refuses\"}]}"
errwant="passes 'adds' 2 times" run "a check the unbroken test passes twice: refused" 2 "| =0" "$(calc test-dup.sh "$zero")"
errwant="two different prefixes" run "pass and fail the same: refused" 2 "| =0" "$(calc test-calc.sh "$zero" '"pass": "FAIL", ')"

echo "== the unbroken run"
cp "$r/t/calc.sh" "$r/u/calc.sh"
run "a test that fails unbroken (calc.sh not copied beside it): refused, exit 2, no table" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["t/test-calc.sh", "u/calc.sh"], "needles": [{"file": "u/calc.sh", "old": "add)", "new": "plus)", "check": "adds"}]}'
if grep -q 'no needle can mean anything' "$work/err"; then ok "... saying why"; else bad "... saying why: $(tail -n 1 "$work/err")"; fi

echo "== processes, time, copies"
started=$(date +%s)
run "a test past --timeout: refused at the unbroken run, exit 2" 2 "| =0" '{"test": "t/hang.sh", "copy": ["t/calc.sh", "t/hang.sh"], "needles": [{"file": "t/calc.sh", "old": "add)", "new": "plus)", "check": "adds"}]}' --timeout 2
took=$(($(date +%s) - started))
if [ "$took" -lt 20 ]; then ok "... and it ends at the timeout"; else bad "... and it ends at the timeout: ${took} s"; fi
if gone "$work/slow.pid"; then ok "... and its processes are gone"; else bad "... and its processes are gone: pid $(cat "$work/slow.pid" 2>/dev/null) lives on"; fi
if grep -q 'ran past 2 s' "$work/err"; then ok "... saying it ran past the timeout"; else bad "... saying it ran past the timeout: $(tail -n 1 "$work/err")"; fi
if command -v setsid >/dev/null; then
	started=$(date +%s)
	run "a child out of the group holding stdout: the runner does not wait for it" 2 "| =0" '{"test": "t/hang-setsid.sh", "copy": ["t/calc.sh", "t/hang-setsid.sh"], "needles": [{"file": "t/calc.sh", "old": "add)", "new": "plus)", "check": "adds"}]}' --timeout 2
	took=$(($(date +%s) - started))
	if [ "$took" -lt 20 ]; then ok "... and the runner was not held"; else bad "... and the runner was not held: ${took} s"; fi
	pid=$(cat "$work/setsid.pid" 2>/dev/null) || pid=
	[ -z "$pid" ] || kill "$pid" 2>/dev/null || true
else
	skip "a child out of the group: no setsid here"
fi
run "a test that passes and leaves a child: the child is killed" 0 "| red (=1" "{\"test\": \"t/leave.sh\", \"copy\": [\"t/calc.sh\", \"t/test-calc.sh\", \"t/leave.sh\"], \"needles\": [$red]}"
if gone "$work/slow.pid"; then ok "... and it is gone"; else bad "... and it is gone: pid $(cat "$work/slow.pid") lives on"; fi
slow=60
run "a trim cuts the slow part out of the test's copy: red, quickly" 0 "| red (=1" "{\"test\": \"t/test-calc.sh\", \"copy\": [\"t/calc.sh\", \"t/test-calc.sh\"], \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"\$((\$2 + \$3))\", \"new\": \"0\", \"check\": \"adds\", \"trim\": {\"from\": \"# --- slow\\n\", \"to\": \"# --- end\\n\"}}]}" --timeout 20
slow=
run "trim markers not in the test: MISS" 1 "| MISS (trim markers=1" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"\$((\$2 + \$3))\", \"new\": \"0\", \"check\": \"adds\", \"trim\": {\"from\": \"# --- nowhere\\n\", \"to\": \"# --- end\\n\"}}]}"
run "a needle's file through a link out of its copy: NO TEST, the outside untouched" 2 "| NO TEST (the needle's file leads out=1" "{\"test\": \"t/test-calc.sh\", \"copy\": [\"t/calc.sh\", \"t/test-calc.sh\", \"u\"], \"needles\": [{\"file\": \"u/out/f.txt\", \"old\": \"keep\", \"new\": \"clobbered\", \"check\": \"adds\"}]}"
if [ "$(cat "$work/outside/f.txt")" = keep ]; then ok "... the file beyond the link is as it was"; else bad "... the file beyond the link is as it was: $(cat "$work/outside/f.txt")"; fi
# Interrupted by TERM, INT or HUP. A background job of a non-interactive shell starts with INT
# ignored (docs/shell.md 16), and the runner keeps a signal its caller ignores; so the runner is
# started with INT back to its default, as from a terminal.
# The unbroken run passes (test-calc), then the needle's run hangs (its break replaces the sleep).
dfl='import os, signal, sys; signal.signal(signal.SIGINT, signal.SIG_DFL); os.execvp(sys.argv[1], sys.argv[1:])'
hang() { printf '%s\n' "{$head, \"needles\": [{\"file\": \"t/test-calc.sh\", \"old\": \"sleep \\\"\${SLOW:-0}\\\"\", \"new\": \"sleep $1 & echo \$! >\\\"\$SLOWPID\\\"; wait\", \"check\": \"adds\"}]}" >"$work/n.json"; }
for sig in TERM INT HUP; do
	hang 60
	rm -f "$work/slow.pid"
	TMPDIR=$work/tmp SLOWPID=$work/slow.pid python3 -c "$dfl" python3 "$r/tools/needles.py" "$work/n.json" --timeout 60 >"$work/out" 2>"$work/err" &
	runner=$!
	n=0
	until [ -s "$work/slow.pid" ]; do n=$((n + 1)); [ "$n" -le 100 ] || break; sleep 0.1; done
	started=$(date +%s)
	kill -"$sig" "$runner"
	wait "$runner" && rc=0 || rc=$?
	took=$(($(date +%s) - started))
	left=$(find "$work/tmp" -mindepth 1 -maxdepth 1 -name 'needle.*' | wc -l)
	label="$sig: exit 130 at once, tests stopped, copies removed"
	if [ "$rc" = 130 ] && [ "$took" -lt 10 ] && [ "$left" = 0 ] && gone "$work/slow.pid"; then ok "$label"
	else bad "$label: exit $rc in ${took} s, $left copies left, test gone: $(gone "$work/slow.pid" && echo yes || echo no); err: $(tail -n 1 "$work/err")"; fi
done
# HUP ignored by the caller, as under nohup: the runner keeps it ignored and finishes its table.
hang 3
rm -f "$work/slow.pid"
(trap '' HUP; TMPDIR=$work/tmp SLOWPID=$work/slow.pid exec python3 "$r/tools/needles.py" "$work/n.json" --timeout 60 >"$work/out" 2>"$work/err") &
runner=$!
n=0
until [ -s "$work/slow.pid" ]; do n=$((n + 1)); [ "$n" -le 100 ] || break; sleep 0.1; done
# The HUP must reach a runner whose needle is running, or the case proves nothing.
sent=no
if [ -s "$work/slow.pid" ] && kill -HUP "$runner" 2>/dev/null; then sent=yes; fi
wait "$runner" && rc=0 || rc=$?
if [ "$sent" = yes ] && [ "$rc" = 1 ] && grep -qF '| GREEN (' "$work/out"; then ok "HUP ignored by the caller: the run goes on to its table"
else bad "HUP ignored by the caller: the run goes on to its table: HUP sent while a needle ran: $sent, exit $rc; err: $(tail -n 1 "$work/err")"; fi

echo "== order, --only, output"
run "five at once: rows in file order" 0 "| 1 | =1;| 2 | =1;| 3 | =1;| 4 | =1;| 5 | =1;needles: 5 red=1" "{$head, \"needles\": [$red, $red, $red, $red, $red]}" -j 4
if [ "$(grep -o '^| [0-9]' "$work/out" | tr -d '| \n')" = 12345 ]; then ok "... and in that order"; else bad "... and in that order: $(grep -o '^| [0-9]' "$work/out" | tr -d '| \n')"; fi
run "--only runs the needles named" 0 "| 2 | =1;| 1 | =0;| 3 | =0" "{$head, \"needles\": [$quiet, $red, $quiet]}" --only 2
run "a failed check marked as the file says (fail): red" 0 "| red (=1" "{\"test\": \"t/test-notok.sh\", \"copy\": [\"t/calc.sh\", \"t/test-notok.sh\"], \"fail\": \"NOT OK\", \"needles\": [$zero]}"
run "... and FAIL is then no failed line: GREEN" 1 "| GREEN (=1" "{\"test\": \"t/test-notok.sh\", \"copy\": [\"t/calc.sh\", \"t/test-notok.sh\"], \"needles\": [$zero]}"
run "a | in a needle's words keeps the table's columns" 0 "a\\|b=1" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"\$((\$2 + \$3))\", \"new\": \"0\", \"check\": \"adds\", \"what\": \"a|b\"}]}"
if [ -e /dev/full ]; then
	printf '%s\n' "{$head, \"needles\": [$red]}" >"$work/n.json"
	TMPDIR=$work/tmp python3 "$r/tools/needles.py" "$work/n.json" >/dev/full 2>"$work/err" && rc=0 || rc=$?
	if [ "$rc" = 2 ]; then ok "a table that cannot be written: exit 2"; else bad "a table that cannot be written: exit 2: exit $rc"; fi
else
	skip "a table that cannot be written: no /dev/full here"
fi

echo "== refusals"
ln -s "$work/outside/test.sh" "$r/u/test.sh"
printf '#!/bin/sh\necho "PASS adds"\n' >"$work/outside/test.sh" && chmod +x "$work/outside/test.sh"
errwant="the test leads out of its copy" run "a test reached through a link out of its copy: refused at the unbroken run" 2 "| =0" '{"test": "u/test.sh", "copy": ["t/calc.sh", "u"], "needles": [{"file": "t/calc.sh", "old": "add)", "new": "plus)", "check": "adds"}]}'
errwant="named twice" run "a copy named twice: refused" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["t/calc.sh", "t/test-calc.sh", "t/calc.sh"], "needles": [{"file": "t/calc.sh", "old": "a", "new": "b", "check": "c"}]}' 
: >"$work/x"
errwant="cannot read" run "not JSON: refused" 2 "| =0" "{$head,"
errwant="needles: a list is needed" run "no needles: refused" 2 "| =0" "{$head, \"needles\": []}"
errwant="'check' must be text" run "a needle without check: refused" 2 "| =0" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"a\", \"new\": \"b\"}]}"
errwant="'trim' needs" run "a trim of null: refused" 2 "| =0" "{$head, \"needles\": [{\"file\": \"t/calc.sh\", \"old\": \"add)\", \"new\": \"b\", \"check\": \"adds\", \"trim\": null}]}"
errwant="must be a path inside the repository" run "a path out of the repository: refused" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["../x", "t/calc.sh", "t/test-calc.sh"], "needles": [{"file": "t/calc.sh", "old": "a", "new": "b", "check": "c"}]}'
errwant="must be a path inside the repository" run "an absolute path: refused" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["/etc/hostname", "t/calc.sh", "t/test-calc.sh"], "needles": [{"file": "t/calc.sh", "old": "a", "new": "b", "check": "c"}]}'
errwant="names the whole repository" run "the whole repository as a copy: refused" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["."], "needles": [{"file": "t/calc.sh", "old": "a", "new": "b", "check": "c"}]}'
errwant="is inside 't', which is copied already" run "a copy inside another: refused" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["t/calc.sh", "t"], "needles": [{"file": "t/calc.sh", "old": "a", "new": "b", "check": "c"}]}'
errwant="needle 1: 't/calc.sh' is not among the copied paths" run "a needle's file not copied: refused" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["t/test-calc.sh"], "needles": [{"file": "t/calc.sh", "old": "add)", "new": "b", "check": "adds"}]}'
errwant="test: 't/test-calc.sh' is not among the copied paths" run "a test not copied: refused" 2 "| =0" '{"test": "t/test-calc.sh", "copy": ["t/calc.sh"], "needles": [{"file": "t/calc.sh", "old": "add)", "new": "b", "check": "adds"}]}'
errwant="the file has needles 1 to 1" run "--only naming a needle the file lacks: refused" 2 "| =0" "{$head, \"needles\": [$red]}" --only 4

if [ -n "$skipped" ]; then
	echo "SKIPPED (a tool is missing): $skipped"
	[ "${CI:-}" != true ] || bad "cases skipped in CI: $skipped"
fi
echo "== $failures failed"
[ "$failures" = 0 ]
