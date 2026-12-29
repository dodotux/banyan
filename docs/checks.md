# Checks

The checks every Dodotux repository runs before a commit, before a push and in CI. Git runs hooks only
from files inside the clone, so every repository carries a copy of the same checks: the **core**. This
monorepo is the only source of the core; other repositories take a pinned copy of it, and a copy that
differs from its source is refused. What differs between repositories lives in files of their own.

Every check fails closed: a tool, a list or a file it needs that is missing refuses the commit and says
what was not checked, never passes it in silence ([shell.md](shell.md), rule 19).

## The core and the repository's part

| The core: the same bytes in every repository | Each repository's own |
|---|---|
| `.githooks/pre-commit`: text rules, secrets, shellcheck, the core's own pin, then the repository's part | `.githooks/pre-commit-repo`: the repository's own checks and tests (below) |
| `.githooks/commit-msg`, `.githooks/pre-merge-commit`, `.githooks/pre-push` | `checks.conf`: the settings of the core for this repository (below) |
| `tools/check-text.sh`, `tools/shellcheck-all.sh`, `tools/foreign-history.sh` | `.shellcheckrc` |
| `tools/check-core.sh`, `tools/sync-core.sh`, `tools/setup-clone.sh`, `tools/ci-forbidden-words.sh` | `tools/test-hooks-repo.sh`: cases for the repository's part |
| `tools/needles.py` ([shell.md](shell.md), rule 33) | `.github/workflows/lint.yml`: calls the core's job, then the repository's own steps |
| the tests of all of the above, `tools/test-hooks.sh` | `CONTRIBUTING.md` |
| `.github/workflows/checks.yml`: the core's CI job | |
| `docs/shell.md`, `docs/checks.md` | |

`tools/core-files` lists the core, one path per line, and is part of it. In this monorepo the
repository's part runs the theme check and the tests of the theme tool, of the file-kind check and of
the archive ([CONTRIBUTING.md](../CONTRIBUTING.md)).

## checks.conf

Data, never sourced as shell: one setting per line, `<key> <value>`; blank lines and lines starting with
`#` are skipped. A missing `checks.conf`, an unknown key or a malformed line refuses the commit, so a typo
cannot weaken a check. An error names the line by its number and never quotes it: a line may hold a
forbidden word, and the error reaches the log of every tool that reads the file.

| Key | Value | Meaning |
|---|---|---|
| `cyrillic-allowed` | a path prefix, e.g. `site/ru/` | Cyrillic is allowed in files under it; one line per prefix; without any line, nowhere. The prefix is matched as written: end a directory with `/`, or `site/ru` would also allow `site/rules.md` |
| `core-source` | `yes` | this repository is the source of the core (only `dodotux/dodotux`): it has no `.core/source` |
| `own-part` | `yes` | this repository has a part of its own, `.githooks/pre-commit-repo`: a commit without it is refused |
| `foreign-branch` | a branch name, e.g. `labwc` | the branch that holds another project's history: what it holds is not judged ([below](#a-repository-with-foreign-history)); at most once, only with `foreign-source` |
| `foreign-source` | an `https://` address | where that project publishes its history: every commit of the foreign branch must be reached from one of its branches or tags; at most once, only with `foreign-branch` |

## A repository with foreign history

A repository that carries another project's history and merges its releases (Atoll carries labwc's)
names the branch that holds that history, `foreign-branch`, and where the other project publishes it,
`foreign-source`. The other project's words, languages, scripts and history are not ours to judge; ours
are. One rule decides which is which:

- **a commit is ours when the foreign branch does not reach it;**
- **a line is ours when the version of its file on the foreign branch does not hold it.**

The foreign branch is the clone's own branch of that name, or origin's when the clone has none (a fresh
clone, CI); a key without either branch checks nothing and refuses. Lines are compared by their content,
never by reading diffs, whose form a user's settings change (`GIT_DIFF_OPTS`, `diff.interHunkContext`,
`diff.suppressBlankEmpty` and more): the versions of the file are read whole (`git cat-file`), and a line
of the file that none of them holds, byte for byte, is ours. A commit's file is compared with the foreign
commit the commit stands on (`tools/foreign-history.sh base`: the newest one it holds), so the merge commit
of a release is compared with that release. The working tree and the index are compared with two versions,
the foreign branch and the foreign commit `HEAD` stands on: git writes `MERGE_HEAD` only after the
`pre-merge-commit` hook, so while a release is merged `HEAD` still stands on the old one, and the foreign
branch is already the new one. Move the foreign branch to the release first, then merge it.

| Check | Without the keys | With them |
|---|---|---|
| text rules, tree and `--staged` | every line and name | a file that is on neither foreign version: every line and its name; a file that is: only the lines neither version holds, never its name |
| text rules, `--commits` (`pre-push`, CI) | every commit of the range: message, author, added lines, names | the range without the commits of the foreign branch; in each commit that touches a file of the foreign branch, the lines of that file the foreign version it stands on does not hold (all of ours in it, again; in a merge of a release, the release's lines are that version's), and the names of files that version does not have |
| shellcheck | every script | a script equal, byte for byte, to the same path on either foreign version is left out; a script we changed is linted whole |
| gitleaks in CI | the whole history | the history without the commits of the foreign branch |
| gitleaks in `pre-commit` | the staged changes | the same: the merge of a release is scanned whole (its new lines are a few hundred); a false finding in the other project's text is set aside by its fingerprint in `.gitleaksignore`, in the commit |

Everything left out is left out only because the foreign branch holds nothing of ours, so that is checked
before anything is certified: `pre-push` asks the foreign source what it holds (`git ls-remote`, once a
push, before the first commits it checks; offline, nothing is pushed) and refuses a foreign branch with a
commit that no branch or tag of the source reaches; CI does the same after fetching the source's commits by
their ids, which makes no ref. A commit of ours put on the foreign branch would otherwise make its lines
pass as the other project's. In CI the source must also not be this repository: GitHub is asked for the numeric
ids of both (`gh api`, which follows a renamed repository's redirect), and the same id is refused, however
the address is written. A source outside github.com has no such id, and CI refuses it as not checked. Who
the other project is, is otherwise what `checks.conf` says, read by people in the commit that sets it, as
tools that check upstream reachability do. A
clone that has not fetched the source's newest branches cannot tell and refuses as not checked; a source
that asks for a password is refused, never answered. git's own messages are shown with the source's
address and host replaced, as every value of `checks.conf`.

Every case where the rule errs, errs towards judging more, or leaves out only what the other project has
published (or what a `foreign-source` naming a copy of this repository, set in plain sight, vouches for): a line of ours equal to a line of the other project in the same file is not judged (that text
is the other project's); a file of it that we renamed is judged whole under its new name; a commit of it
picked onto our branch is judged as ours; a release merged before the foreign branch was moved to it is
refused. None of them leaks a line of ours that the other project has not published.

On labwc's real history (3673 commits, 328 files, the forbidden words of a maintainer's list, nine
commits of ours on top) the commits of a first push are judged in about a second with the keys, against
more than a minute without them; the whole tree in about two seconds; the whole `pre-push` of the first
push of both branches, the questions to GitHub included, in under four; CI's fetch of the source's commits
in about two.

## The hooks

`tools/setup-clone.sh` turns them on ([below](#setting-up-a-clone)). Each hook first copies the index to
a snapshot and runs itself and the core's tools from there, so what is being committed is judged by the
checks it holds, not by an unstaged edit of them; shellcheck reads the staged bytes too. Only a hook's
first lines, the ones that take the snapshot, run as the working tree has them. gitleaks reads no
settings from the environment, and a `.gitleaks.toml` or `.gitleaksignore` in the working tree that
differs from the commit refuses it.

| Hook | Runs | Catches |
|---|---|---|
| `pre-commit` | on `git commit` | Cyrillic outside `cyrillic-allowed`, forbidden words and secrets in staged files, words and Cyrillic in their names too; shellcheck findings; an edited copy of a core file (`.core/source`); then `pre-commit-repo` |
| `commit-msg` | on `git commit` and on a merge commit | a subject that is not Conventional Commits; Cyrillic and forbidden words anywhere in the message |
| `pre-merge-commit` | on `git merge` that needs no conflict resolution | the same as `pre-commit`: such a merge would otherwise reach no check before the commit |
| `pre-push` | on `git push` | forbidden words and Cyrillic in the messages, the author and committer names and addresses, the added lines and the names of the files of every commit the remote does not hold (it asks the remote, `git ls-remote`); the text and tagger of a tag; a tag or ref of a tree or a blob is refused; with foreign history, a foreign branch that holds a commit of ours ([above](#a-repository-with-foreign-history)). A few seconds, no build. CI checks a pushed tag again |

What hooks cannot see: `git commit --no-verify` (never used), commits made by rebase or cherry-pick
(`pre-push` sees them), edits on github.com and clones whose hooks are off. CI covers those.

### The repository's part

`pre-commit` runs `.githooks/pre-commit-repo` from the snapshot, when the commit holds one:

- it runs from the top of the working tree, with the hook's git variables; `DODOTUX_SNAPSHOT` is the
  directory of the snapshot of the index, and tests that need no working tree run there;
- exit 0: passed; 1: refused (it says why on stderr); anything else: could not check, which refuses too;
- a commit without the file is refused when `checks.conf` says `own-part yes`; otherwise it says that
  the repository has no part of its own, and goes on.

`tools/test-hooks.sh` builds a throwaway repository with the hooks and tools of this tree and commits in
it; after its own cases it reads `tools/test-hooks-repo.sh` with `.`, so the repository's cases use its
helpers: `put <path> <text>` stages a file, `commit <label> pass|fail <message> [text]` commits and
expects the outcome. The throwaway repository takes the repository's `checks.conf` without its
`foreign-branch` and `foreign-source` (it has no branch of that name): a repository with foreign history
whose part tells the other project's files from its own writes the keys and a branch of its own in its
cases, or its part is never tested with them.

## The forbidden words

Words that must never be published (host names, home paths, names of private tools) are listed one per
line, case-insensitive, in `.git/info/forbidden-words` of each clone: inside `.git`, so never committed.
Naming them in the repository would publish them. On a developer's machine that file is a link to one
list for every clone, `~/.config/dodotux/forbidden-words`, so a word is added once.

A word is its line without the blanks around it; a line that starts with `#` is a comment, and a `#`
anywhere else is refused, as a comment the check would not read. Words are in ASCII (case folding
covers only ASCII letters) and at least 5 characters long: a word is searched in every byte of a file,
images included, where a text chunk may hold a home path, and a word of three letters turns up there by
chance in a few megabytes. A short name is written longer (a path, an address), so it matches only
itself. A list that breaks these rules checks nothing and refuses.

A clone without a list, or with a list of comments only, cannot commit or push: the text check refuses
instead of skipping. A contributor who has no list sets that on purpose, `git config dodotux.forbiddenWords
none` (what `tools/setup-clone.sh --no-word-list` does): the check then prints that it skipped the words.

CI reads the same list from the organisation's secret `DODOTUX_FORBIDDEN_WORDS` (the list in base64, one
line). It checks the whole tree and the commits of the push: messages, authors, added lines; in a
repository with no `main` yet and on the first push of `main`, every commit of the branch. For a pushed
tag, also its name and the text and tagger of every tag on its way to a commit (the checkout with the whole
history fetches tags as they were pushed, so an annotated tag is not read as a light one), and a tag of a
tree or a blob fails. It prints
`file:line` and commit ids, never a word: a file whose name holds a word is named by its number in the
list, and everything the check prints, with what git, grep and awk say inside it, is held back until it
ends and shown with each line that holds a word replaced (when that filter fails, nothing is shown).
GitHub's workflow commands are stopped while names are printed. A push without the secret fails; a pull request from a fork,
which gets no secrets, says that it skipped the words.

## Setting up a clone

```sh
tools/setup-clone.sh               # a maintainer's clone
tools/setup-clone.sh --no-word-list   # a contributor without a word list
```

It sets `core.hooksPath` to `.githooks` (relative, so the clone can move), makes
`.git/info/forbidden-words` a link to the list of the machine (a list the clone already has moves there
when the machine has none; two lists that differ are refused, nothing is lost), appends to
`.git/info/exclude` the lines of `~/.config/dodotux/exclude` that it does not hold yet, and ends with
`tools/test-hooks.sh`, which must end with `0 failed`.

## How the core reaches another repository

`.core/source` pins the copy: the line `source <commit of dodotux/dodotux>`, then `<sha256>  <path>` for
every file of `tools/core-files`. Three checks hold it. The last two are the source's own, so a copy never
certifies itself:

1. `pre-commit` compares the staged bytes of every core file with `.core/source` and refuses an edit; a
   repository whose `checks.conf` does not say `core-source yes` and has no `.core/source` is refused.
2. CI fetches `dodotux/dodotux` (its default branch, `main`) with its history and runs **its**
   `tools/check-core.sh --copy .`: the pin must be a commit of the source's `dev` or `main`; the list and
   the sums of the core at that commit, read from the source's history, must be what `.core/source`
   pins; and every file of it must be in the copy's commit with the source's mode and the source's
   bytes. The copy is judged as committed, never by its working tree, so a link to files elsewhere
   proves nothing. A fetch that fails is red.
3. The monorepo's daily watch (`tools/watch-core.sh`, `.github/workflows/watch.yml`) does the same from
   outside for `dev` and `main` of every repository `tools/core-copies` names, and keeps an issue
   (label `watch-core`) while a copy is not the core it pins (an edit on github.com, which no hook saw)
   or is behind the core on `main`. Behind is not red: the copy is brought when it suits.

To update a copy, from the monorepo, once the core's change is released, so that it is on `main`:
the copy's CI judges it by the script on `main`, and a copy brought from `dev` before a release may need
a script `main` does not have yet.

```sh
tools/sync-core.sh ../chamarel
```

It copies the core as committed at the monorepo's `HEAD` (refusing a commit that is not on `origin/dev`
or `origin/main`, which the other repository's CI could not fetch, and a core file with uncommitted
edits), writes `.core/source`, and makes one commit there, `chore(checks): take the check core from
dodotux <commit>`, which that repository's hooks check. A new repository starts the same way, then gets a
`checks.conf`, its own part and `tools/setup-clone.sh`.

A change to the core is made here, never in a copy.

## CI

`.github/workflows/checks.yml` is the core's job, called by each repository's `lint.yml`:

```yaml
jobs:
  core:
    uses: ./.github/workflows/checks.yml
    secrets: inherit
```

It installs shellcheck and gitleaks at pinned versions and checksums, then runs shellcheck over every
script, the text rules with the word list from the secret, a secret scan of the whole history, the pin of
the core (in a copy, by the source's script, above), and the tests of the hooks, of the needle runner and
of the core's tools. A repository that releases by tags runs its `lint.yml` on them too
(`push: tags`), so a release's tag passes the same checks as its branch. The repository's own
steps follow in `lint.yml`. A release takes a commit only when its `lint.yml` run, the core's job
included, is green.
