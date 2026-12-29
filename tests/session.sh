# shellcheck shell=sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Read (with .) by the tests that need a window: a session of their own, Debian's labwc, headless, on a
# session bus of its own, with an empty home. The caller sets $work, its work directory, $bin,
# the program, $here, the directory of the tests, and $me, its name in messages; and has ok and bad to report with.
#
#   need_session                    exit 77 (in CI: 2) when a tool of the session is missing, or one of $also
#   run_session SECONDS SCRIPT      run SCRIPT, a file, by sh inside the session, for at most SECONDS; it
#                                   has $w (the work directory), $bin (the program) and $here (tests/) in
#                                   its environment,
#                                   and ends the session with labwc --exit. labwc's exit code; the output
#                                   of both is in $work/labwc.log
#   report_steps                    the steps that SCRIPT wrote down with tests/steps.sh, and whether it came
#                                   to its end
#   report_criticals FILE           a check: FILE, the output of banyan, holds no critical and no error
#
# A window begins there with 960 by 600, as the tests know where things are in one: Banyan remembers that size. A test
# that writes a state of its own, or none, sets own_state.
#
# GTK's own transitions of styles are off, but where memory is weighed: GTK 4.24 loses 32 bytes in each frame of one
# (gtk_css_number_value_multiply()), and LeakSanitizer says so now and then. The panels of Banyan slide without them.
#
# One keyboard stays plugged in for the whole session (wtype, asleep). Every wtype of a test plugs in one of its own for
# a moment: were it the only one, the seat would have a keyboard for that moment alone, and a program too busy to
# learn of it in time would lose the key.
#
# GTK_A11Y=none: the session has no accessibility bus, and GTK would warn about it. The settings go to a
# file in the empty home (GSETTINGS_BACKEND=keyfile), so gsettings in the session changes them for banyan
# and nothing outside is touched. GSK_RENDERER and WLR_RENDERER may be given from outside.

need_session() {
	: "${me:?}"
	for t in labwc wtype dbus-run-session gsettings timeout ${also:-}; do
		command -v "$t" >/dev/null && continue
		if [ -n "${CI:-}" ]; then echo "$me: $t is missing: NOT tested" >&2; exit 2; fi
		echo "$me: SKIP: $t is missing (Debian: labwc, wtype, wlrctl, wlr-randr, dbus-daemon, libglib2.0-bin)" >&2
		exit 77
	done
}

run_session() {
	: "${work:?}" "${bin:?}" "${here:?}"
	mkdir -p "$work/home"
	mkdir -m 700 "$work/run"
	if [ -z "${own_state:-}" ] && [ ! -e "$work/home/.local/state/dodo/banyan/state" ]; then
		mkdir -p "$work/home/.local/state/dodo/banyan"
		printf '[window]\nwidth=960\nheight=600\n' >"$work/home/.local/state/dodo/banyan/state"
	fi
	if [ "${me:-}" != budget.sh ]; then
		mkdir -p "$work/home/.config/gtk-4.0"
		echo '* { transition: none; }' >"$work/home/.config/gtk-4.0/gtk.css"
	fi
	cat >"$work/with-keyboard.sh" <<-KEYBOARD
		wtype -s ${1}000 & keyboard=\$!
		sh "$2"
		kill "\$keyboard" 2>/dev/null
	KEYBOARD
	env -u DISPLAY -u WAYLAND_DISPLAY -u GTK_THEME -u XDG_CONFIG_DIRS -u XDG_CURRENT_DESKTOP w="$work" bin="$bin" here="$here" \
		HOME="$work/home" XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/home/.config" \
		XDG_DATA_HOME="$work/home/.local/share" XDG_CACHE_HOME="$work/home/.cache" \
		XDG_STATE_HOME="$work/home/.local/state" GSETTINGS_BACKEND=keyfile \
		WLR_BACKENDS=headless WLR_RENDERER="${WLR_RENDERER:-pixman}" WLR_LIBINPUT_NO_DEVICES=1 \
		GSK_RENDERER="${GSK_RENDERER:-cairo}" GTK_A11Y=none LANG=C.UTF-8 \
		timeout "$1" dbus-run-session -- labwc -s "sh $work/with-keyboard.sh" >"$work/labwc.log" 2>&1
}

report_steps() {
	while IFS= read -r line; do
		case $line in
		PASS*) ok "${line#PASS }" ;;
		FAIL*) bad "${line#FAIL }" ;;
		*) printf '%s\n' "$line" ;;
		esac
	done <"$work/results"
	[ -f "$work/done" ] || { bad "the session did not finish"; tail -n 15 "$work/labwc.log"; }
}

report_criticals() {
	grep -E -e '-CRITICAL' -e '-ERROR' -e 'ERROR:' "$1" >"$work/criticals" && grc=0 || grc=$?
	case $grc in
	0) bad "no critical from GTK or GLib"; tail -n 15 "$work/criticals"
		# Whose leak it is.
		sed -n '/ERROR: LeakSanitizer/,/^SUMMARY/p' "$1" | head -n 60 ;;
	1) ok "no critical from GTK or GLib" ;;
	*) bad "no critical from GTK or GLib: banyan's output could not be read" ;;
	esac
}
