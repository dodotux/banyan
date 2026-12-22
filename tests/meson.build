# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The tests of the build tree. sort and folder are programs of their own on the folder model and need no
# display. cli, window and browse are scripts tools/ci-build.sh runs again on the installed program: cli
# needs no display, the other two need labwc, wtype and dbus-daemon (tests/session.sh).
foreach name : ['sort', 'folder']
  test(name, executable('test-' + name, 'test-@0@.c'.format(name), dependencies: core),
    protocol: 'tap', args: ['--tap'], timeout: 180)
endforeach

sh = find_program('sh')
test('cli', sh, args: [files('cli.sh'), banyan], timeout: 60)
# Leaks of libraries that are not ours (each with its reason in lsan.supp); read only by a build with
# the sanitizers.
foreach name : ['window', 'browse']
  test(name, sh, args: [files(name + '.sh'), banyan], timeout: 180,
    env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp',
      'GSETTINGS_SCHEMA_DIR=' + schema_dir])
endforeach

# Memory, idle CPU and the time the window stands still, against the recorded numbers. Run by
# tools/ci-build.sh on the plain build only, one program at a time: another one beside it, or a
# sanitizer, would change the numbers. Not a test() here for that reason.
budget_empty = executable('budget-empty', 'budget-empty.c', dependencies: gtk)
budget_stall = executable('budget-stall', 'budget-stall.c', '../src/manager/banyan-column.c',
  include_directories: '../src/manager', dependencies: ui)
