# Contributing to Banyan

Banyan is the file manager of the Dodotux desktop. Dodotux itself lives at
[dodotux/dodotux](https://github.com/dodotux/dodotux), which also packages Banyan for Debian: this
repository holds no `debian/`.

## Layout

| Path | What |
|---|---|
| `docs/interface.md` | the outward interface: the command, the D-Bus names, the settings, what it writes. Written before the code it describes; tests point to it |
| `src/core/` | the model of a folder: GIO only, no display |
| `src/ui/` | widgets on that model; with `src/core/` shared with the desktop, which will live here too |
| `src/manager/` | the program `banyan` |
| `src/preview/` | the program `banyan-preview`, the window that shows one file |
| `src/providers/` | preview plugins, a program of its own each: `dodo-preview-pdf`, the pages of PDF files |
| `src/thumbnailer/` | the program `banyan-thumbnailer`, which makes the thumbnails of JPEG files |
| `data/` | the desktop entries and the icon, the settings schema, the D-Bus interface of the preview |
| `tests/` | the tests: `meson test` runs them on the build tree, `tools/ci-build.sh` again on the installed program |
| `meson.build` | the build |
| `tools/` | `check-banyan.sh` and `release.sh` with their tests, `ci-build.sh`; the rest is the check core of Dodotux ([docs/checks.md](docs/checks.md)) |
| `.githooks/`, `checks.conf`, `.core/source` | the hooks: the check core, pinned to its source, and this repository's own part (`pre-commit-repo`) |
| `.github/workflows/` | CI: `lint.yml` (the core's checks and ours), `build.yml` (build and test on amd64 and arm64) |

## Before the first commit

Set up every clone; git does not turn hooks on for you:

```sh
tools/setup-clone.sh                  # must end with "0 failed": proves the hooks run and refuse
tools/setup-clone.sh --no-word-list   # the same, for a clone without a forbidden-word list
```

The checks are those of every Dodotux repository: text rules (no Cyrillic, none of the clone's forbidden
words), secrets, shellcheck, Conventional Commits, and a pre-push check of everything a push publishes
([docs/checks.md](docs/checks.md)). This repository's own part (`tools/check-banyan.sh`) checks, on what
a commit changes: the SPDX line of every file of the program (`src/`, `tests/`, `data/`, the meson files),
that XML is well-formed, and that the settings schemas compile; and it runs the tests of that check when
it changes. The hooks build nothing: building and testing is CI's work.

The check core is a copy: change it in [dodotux/dodotux](https://github.com/dodotux/dodotux) and bring it
here with its `tools/sync-core.sh`, never by hand; a copy that differs from its source is refused.

## How a change gets in

```
commit (hooks) --> push to dev --> CI: lint.yml + build.yml (amd64 + arm64) --> tools/release.sh --> tag, main, release
```

`main` holds what is released; open pull requests against `dev`. `tools/ci-build.sh` builds HEAD in a
clean Debian forky container: a build with AddressSanitizer, UndefinedBehaviorSanitizer and
LeakSanitizer and `meson test` on it, then a plain build installed into the system and the same tests on
it, the window under a headless labwc, and the memory it takes against the numbers in `tests/budget.tsv`
(`tests/budget.sh`): a growth of 10 % is refused until it is explained.

## How a change is released

1. On `dev`: the version in `meson.build`, and its section in `NEWS.md`, `## <version> - <date>`.
2. `tools/release.sh <version>` releases the newest commit of `dev` once its `lint.yml` and `build.yml` runs
   from the push are green: it pushes the tag `v<version>`, waits for both on the tag too, moves `main` there
   (fast-forward) and makes a GitHub release that carries the tag's archive as a file,
   `banyan-<version>.tar.gz`, once the archive is seen to hold that commit; the notes give the file's address
   and sha256. A distribution builds from that file.

Stopped after the tag is published, the script is run again and goes on from the tag. A tag stays for ever. When
one of its runs fails and the commit is not at fault, that run is started again on GitHub, then the script; when it
is, the next version is released. Nothing reaches `main` any other way, so CI does not run again when
`main` moves.

## Rules

- **This repository is public.** No notes, session logs, machine details, e-mail addresses or secrets.
- **Licence.** New files are GPL-2.0-or-later, `Copyright (C) <year> The Dodotux authors`. Code taken
  from another project keeps its notice and its licence must allow GPL-2.0-or-later.
- **Commits** follow [Conventional Commits](https://www.conventionalcommits.org/):
  `<type>[optional scope]: <description>`, in English, imperative mood, lowercase, no trailing period.
- **Language.** Everything here is in English.
- **The interface first.** A change to what Banyan promises (docs/interface.md) changes that page in the
  same commit.
- **Memory is a condition of the design**, not a check at the end: nothing resident, nothing decoded in
  the file manager's process, every cache with a ceiling.
- **Shell scripts** follow [docs/shell.md](docs/shell.md).
- **File operations** (anything that writes to the user's files) are proven check by check: each check
  of their tests is made to fail once by a needle of its own ([docs/shell.md](docs/shell.md), rule 33).
