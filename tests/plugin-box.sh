# shellcheck shell=sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Read (with .) by the tests that show documents: $work/box-bin/bwrap, to be put before the others in PATH, runs a preview plugin by
# tests/fake-bwrap, which looks at how it is asked for, for a container has no sandbox; it needs $BWRAP_LOG. libglycin asks for one as well, for the pictures: that
# is what the machine has, or none.
: "${work:?}" "${here:?}"
mkdir "$work/box-bin"
cat >"$work/box-bin/bwrap" <<BWRAP
#!/bin/sh
case " \$* " in *" /run/thumb/file"*) exec "$here/fake-bwrap/bwrap" "\$@" ;; esac
exec "$(command -v bwrap || echo /none)" "\$@"
BWRAP
chmod +x "$work/box-bin/bwrap"
