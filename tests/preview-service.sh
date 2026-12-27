# shellcheck shell=sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Read (with .) by the tests that need the preview window: the session bus of the test starts $preview, or $bin where there is none,
# as one that is installed; what it says goes to $w/out with the rest. The session bus is there before the compositor: the
# script of the session has to write WAYLAND_DISPLAY=... to $w/display. While there is a file $w/late it takes a second longer to come.
: "${work:?}" "${bin:?}"
mkdir -p "$work/home/.local/share/dbus-1/services"
cat >"$work/preview" <<PREVIEW
#!/bin/sh
. "$work/display"
[ ! -e "$work/late" ] || sleep 1
export WAYLAND_DISPLAY G_MESSAGES_DEBUG=banyan
exec "${preview:-$bin}" "\$@" >>"$work/out" 2>&1
PREVIEW
chmod +x "$work/preview"
printf '[D-BUS Service]\nName=org.dodotux.Preview\nExec=%s --gapplication-service\n' "$work/preview" \
	>"$work/home/.local/share/dbus-1/services/org.dodotux.Preview.service"
