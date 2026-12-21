# Shell scripts

Rules for every shell script in this repository: build and release tools, package tests, the
session's helpers, and the maintainer scripts of our packages. Each rule is here because breaking it
once cost a silent wrong answer: a check that passed without checking, a failure reported as
something else, an exit code lost on the way.

## Which shell

- A script that runs on users' machines or inside packages (`packages/*/libexec`, maintainer scripts,
  `test.sh` of a package) is POSIX `#!/bin/sh`. On Debian `/bin/sh` is dash; on Arch it is bash. Test
  under dash: what works under bash may not exist there.
- A tool that only runs on a developer's machine or in CI may be `#!/bin/bash` when it needs arrays or
  `local`; say so in its header.
- `#!/bin/sh` scripts start with `set -eu`. `pipefail` is not reliably there in dash, so the pipeline
  rules below matter more, not less. Bash scripts start with `set -euo pipefail`.

## Exit codes and `set -e`

1. Capture an exit code with `cmd && rc=0 || rc=$?`, never a bare `cmd` followed by `rc=$?`: under
   `set -e` the script dies before the second line, silently.
2. Never read `$?` after an `if` whose branch did not run: it is 0. Capture the code inside the
   condition (rule 1), then test it.
3. A failing `x=$(cmd)` kills the script before it can explain itself. Write `x=$(cmd) || die "…"`, or
   capture the code as in rule 1.
4. Count with `n=$((n + 1))`. In bash, `((n++))` from 0 returns 1 and `set -e` ends the script.
5. Guard a `find` or a glob on a path that may be missing with `[ -d "$p" ]` first.
6. Exit codes mean: 0 done or nothing found, 1 refused or found, 2 could not check (a tool missing, a
   server not answering, wrong usage). A script never turns "could not check" into 0.

## Pipes

7. Never put a command whose exit code matters inside a pipeline: `git commit -F m | tail` returns
   `tail`'s 0. Write the output to a file, check the command, then read the file.
8. Under `pipefail`, a consumer that quits early (`head`, `grep -q`) can kill the writer with SIGPIPE
   and turn a pass into exit 141, depending on timing. Read to the end (`grep -c`, `while read`).
9. Keep stderr out of output you count or parse: a warning becomes a line.
10. Empty output is not a fact. A number is checked to be a number (`case $v in ''|*[!0-9]*) die`),
    a list to have come from a command that succeeded.

## Locale

11. Text a script matches on is produced under `LC_ALL=C`: error messages come from `strerror` and are
    translated (`No such file or directory` is not what a Russian locale prints), and bracket ranges
    such as `[a-z]` follow the locale's collation. Set `LC_ALL=C` on the command or in the predicate.
12. Match non-ASCII text by bytes under `LC_ALL=C` (Cyrillic starts with byte `\xd0` or `\xd1`),
    never with a range of non-ASCII letters, which fails or widens depending on the locale.

## Signals, traps and temporary files

13. Make temporary files with `mktemp` and remove them in `trap '…' EXIT`, the path in single quotes.
14. dash runs no `EXIT` trap when killed by a signal: add `trap 'exit 130' INT TERM HUP` when the
    exit handler matters (cleanup, "how to start over").
15. An exit handler that reports a state asks the state (the keyring, the file system), not `$?`,
    which is 0 after a signal in some shells.
16. A non-interactive shell starts background jobs with SIGINT ignored. A test that sends Ctrl-C to a
    script runs it under a terminal (`docker run -t`, `set -m`) and signals the process group.
17. Never edit a script while a run of it is in progress: the shell reads it as it goes, and the run
    executes a mix of old and new lines.

## Missing tools

18. Check the tools a script needs first, with `command -v tool || die "…: install …"` (exit 2).
    Otherwise "command not found" falls into a nearby `||` and is reported as something else.
19. A missing tool that guards something (a signature check, a secret scanner, a linter whose silence
    would read as clean) stops the script. A missing convenience may be skipped, with a line saying so.
20. Use forms that work on Debian, Arch and macOS: `mktemp "${TMPDIR:-/tmp}/name.XXXXXX"`, no
    `/dev/tcp`, no `find -perm /mode`, no `sed -i` without checking both GNU and BSD behave alike.

## Quoting and input

21. Read lists with `while IFS= read -r line`, never by splitting a variable on spaces. A deliberate
    split carries `# shellcheck disable=SC2086  # <why>`.
22. A name that cannot be used literally (a path with a newline, a package name outside Debian's
    rules) is refused, not quoted harder.
23. Secrets never go in argv, where `ps` shows them: pass them on stdin or in a file readable only by
    the user.
24. Values that reach a script from outside (CI artifacts, server answers, file contents) are checked
    before they are trusted; environment variables and command-line flags are the operator's and are
    trusted.

## Checks that ask something

25. A check has three outcomes: yes, no, and could not ask. An error is never read as "no": `|| echo 0`
    and `2>/dev/null || true` around a question are bugs. When the answer comes as text (an error
    message), match it under `LC_ALL=C` and treat anything unexpected as "could not ask".
26. Ask the thing you will act on, not a proxy of it: before writing to a server over rsync, ask that
    rsync target, not the web server in front of it.
27. A probe of something that can hang runs under `timeout`, and exit 124 is its own case.
28. Wait for a process by its PID or a marker file, never by `pgrep -f` on a pattern that matches the
    waiting command itself.

## Messages

29. A refusal goes to stderr and says what was not checked, why, and what to do.
30. A skip is printed as a skip, never as "ok".
31. When output is long, keep it in a file and print its tail and its path; never send it to
    `/dev/null` on the failure path.

## Testing and linting

32. Every script passes `shellcheck` with no warnings; a disabled check carries its reason on the same
    line. Print shellcheck's version with the result: the codes change between versions.
33. A new test is proven check by check: every check is made to fail once by a needle of its own,
    a break of the thing it guards in a copy (the code under test first; its input only when no
    break of the code reaches the check, and say so). See red, put it back. Say in the commit message
    or the review ledger what was broken and which check turned red. The broken copies are not kept.
    Code that no needle can turn a check red through is a finding: remove it if it is not needed,
    make the test see it, or check it by hand and write down that the test does not.
    `tools/needles.py` runs the needles of a file kept outside the repository, several at once, each
    in a copy of its own, and prints the table for the ledger: a run takes minutes, not hours.
34. Test behaviour by running the script, not by grepping its text.
35. Tests that need a tool absent on the machine say so at the end of the run; in CI an absent tool
    fails the run instead.
