# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The tests of the build tree. sort and folder are programs of their own on the folder model and need no
# display. cli and window are scripts tools/ci-build.sh runs again on the installed program: cli needs no
# display, window needs labwc, wtype and dbus-daemon (docs: tests/window.sh).
foreach name : ['sort', 'folder']
  test(name, executable('test-' + name, 'test-@0@.c'.format(name), dependencies: core),
    protocol: 'tap', args: ['--tap'], timeout: 180)
endforeach

sh = find_program('sh')
test('cli', sh, args: [files('cli.sh'), banyan], timeout: 60)
# Leaks of libraries that are not ours (each with its reason in lsan.supp); read only by a build with
# the sanitizers.
test('window', sh, args: [files('window.sh'), banyan], timeout: 120,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
