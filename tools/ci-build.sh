#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Builds and tests Banyan the way a distribution would, in a clean debian:forky container pinned by
# digest (CI's build.yml runs it on amd64 and arm64; it runs the same on a developer's machine):
#   1. a build with every warning an error and AddressSanitizer, UndefinedBehaviorSanitizer and
#      LeakSanitizer, then meson test on it (tests/meson.build);
#   2. a plain build with every warning an error, meson install as root into the system, then the same
#      tests on the installed /usr/bin/banyan and its memory against tests/budget.tsv (tests/budget.sh, tests/budget-space.sh).
# Only the files git knows at HEAD are built; nothing is downloaded but Debian's packages.
#
# Usage: tools/ci-build.sh
# Exit: 0 built and every test passed, otherwise not.
# Needs docker and git.
set -eu
export LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
die() { echo "ci-build: $*" >&2; exit 2; }
command -v docker >/dev/null || die "docker is missing: built nothing"
command -v git >/dev/null || die "git is missing: built nothing"
image=${BANYAN_BUILD_IMAGE:-debian:forky@sha256:f3671d5a279b1ae356c7318ce6cdb84c600c2063d708ee97d3cce607bebfb85a}

work=$(mktemp -d "${TMPDIR:-/tmp}/ci-build.XXXXXX") || die "cannot make a work directory"
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
# Only the files git knows: nothing untracked or ignored reaches the build.
git archive --format=tar HEAD | tar -xf - -C "$work" || die "cannot take the files of HEAD"
[ -z "$(git status --porcelain --untracked-files=no)" ] ||
	echo "ci-build: the working tree has changes HEAD does not; HEAD is built" >&2
# Every session of the tests keeps the pictures of its screen in /dev/shm: docker gives 64 MB, too few for them all.
docker run --rm --shm-size=1g -v "$work:/src:ro" -e CI="${CI:-}" "$image" sh -euc '
	export DEBIAN_FRONTEND=noninteractive
	apt-get update -qq
	apt-get install -y -qq --no-install-recommends build-essential meson ninja-build pkgconf libgtk-4-dev libglib2.0-bin \
		libjpeg62-turbo-dev libpng-dev libpoppler-glib-dev libglycin-2-dev glycin-loaders libgstreamer1.0-dev gstreamer1.0-plugins-good \
		labwc wtype wlrctl wlr-randr dbus-daemon pulseaudio pulseaudio-utils shared-mime-info adwaita-icon-theme desktop-file-utils >/dev/null
	echo "--- the build with the sanitizers"
	meson setup /tmp/asan /src -Dwerror=true -Djpeg-thumbnailer=enabled -Dpreview=enabled -Dpdf=enabled -Db_sanitize=address,undefined >/dev/null
	meson compile -C /tmp/asan
	# Half as many at once as there are processors: with the sanitizers a window is slow enough to be late for its test.
	meson test -C /tmp/asan --num-processes "$((($(nproc) + 1) / 2))" --print-errorlogs
	echo "--- the plain build, installed"
	meson setup /tmp/build /src -Dwerror=true -Djpeg-thumbnailer=enabled -Dpreview=enabled -Dpdf=enabled -Dbuildtype=debugoptimized >/dev/null
	meson compile -C /tmp/build
	meson install -C /tmp/build >/dev/null
	echo "--- the tests on /usr/bin/banyan"
	# Side by side, each in a session of its own, but no more at once than there are processors: they press keys and
	# wait for the screen, and with all of them at once on the four of CI now one fails, now another.
	tests="installed cli window size browse columns follow above bar history toolbar order change sidebar keep rows edge views-list views-icons views-gallery pictures preview gallery shown silent pages space"
	cat >/tmp/one-test.sh <<"ONE"
	t=$1 with=
	case $t in space) with="/usr/libexec/banyan-preview /tmp/build/tests/new-png /tmp/build/tests/pointer" ;;
	sidebar) with=/tmp/build/tests/libfake-disks.so ;;
	change) with=/tmp/build/tests/libslow-disk.so ;;
	keep) with="/tmp/build/tests/libfake-disks.so /tmp/build/tests/pointer" ;;
	edge) with=/tmp/build/tests/pointer ;;
	gallery) with="/tmp/build/tests/new-png /tmp/build/tests/pointer" ;;
	pictures | preview) with=/tmp/build/tests/new-png ;;
	pages) with="/tmp/build/tests/ask-preview /tmp/build/tests/new-png /tmp/build/tests/pointer /tmp/build/tests/bad-provider /usr/libexec/dodo-preview-pdf" ;;
	views-*) with="/tmp/build/tests/pointer ${t#views-}" ;;
	rows) with="/tmp/build/tests/libfake-disks.so /tmp/build/tests/pointer /tmp/build/tests/libslow-disk.so" ;; esac
	program=/usr/bin/banyan
	[ "$t" != pages ] || program=/usr/libexec/banyan-preview
	case $t in silent) program=/usr/libexec/banyan-preview with="/tmp/build/tests/ask-preview /tmp/build/tests/new-film" ;;
	shown) program=/usr/libexec/banyan-preview with="/tmp/build/tests/ask-preview /tmp/build/tests/new-png /tmp/build/tests/pointer /tmp/build/tests/odd-files /tmp/build/tests/libslow-disk.so" ;; esac
	# A failed test does not stop the others: what is missing below is what failed.
	if sh "/src/tests/${t%%-*}.sh" "$program" $with >"/tmp/$t.log" 2>&1; then echo passed >"/tmp/$t.passed"; fi
ONE
	printf "%s\n" $tests | xargs -P "$(nproc)" -n 1 sh /tmp/one-test.sh
	for t in $tests; do echo "--- $t"; cat "/tmp/$t.log"; done
	for t in $tests; do [ -f "/tmp/$t.passed" ]; done
	echo "--- the budget"
	sh /src/tests/budget.sh /usr/bin/banyan /tmp/build/tests/budget-empty /tmp/build/tests/budget-stall \
		/tmp/build/tests/libin-use.so /tmp/build/tests/new-png
	sh /src/tests/budget-space.sh /usr/bin/banyan /usr/libexec/banyan-preview /tmp/build/tests/new-png /usr/libexec/dodo-preview-pdf
'
echo "ci-build: built and tested"
