#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The process of the preview window on the session bus of the test; nothing when there is none.
gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
	--method org.freedesktop.DBus.GetConnectionUnixProcessID org.dodotux.Preview 2>/dev/null | sed -n 's/^(uint32 \([0-9]*\),)$/\1/p'
