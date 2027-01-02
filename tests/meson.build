# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# The tests of the build tree. sort and folder are programs of their own on the folder model, widths on
# how wide the columns are, thumb-file on the thumbnails all programs share, thumb-queue on
# who makes them, jpeg on banyan-thumbnailer, thumbs on how many of them are kept, about on what
# is told of what is selected, room on who gives way in a narrow window, places on what the sidebar offers,
# bookmarks on how those of the user are written, deed on what is done to files and undone,
# look on what the fields of the list say,
# history on where the user has been; they need no display. The scripts are
# run again by tools/ci-build.sh on the installed program: cli needs no display, the others need labwc,
# wtype, wlrctl and dbus-daemon (tests/session.sh), and so do the programs tests/style.sh runs: style,
# items, what can stand in the toolbar, menu, one for a point of the window, stage, the picture in the preview pane, and
# frame, the parts of the window and the panels on their way. shown is the preview window without Banyan, silent the
# same while nobody takes the sound (it needs pulseaudio and its parec),
# space the two together.
test('widths', executable('test-widths', 'test-widths.c', '../src/manager/banyan-widths.c',
    include_directories: '../src/manager', dependencies: gio),
  protocol: 'tap', args: ['--tap'])
test('room', executable('test-room', 'test-room.c', '../src/manager/banyan-room.c',
    include_directories: '../src/manager', dependencies: gio),
  protocol: 'tap', args: ['--tap'])
test('history', executable('test-history', 'test-history.c', '../src/manager/banyan-history.c',
    '../src/manager/banyan-place.c', include_directories: '../src/manager', dependencies: gio),
  protocol: 'tap', args: ['--tap'])
foreach name : ['sort', 'folder', 'thumb-file']
  test(name, executable('test-' + name, 'test-@0@.c'.format(name), dependencies: core),
    protocol: 'tap', args: ['--tap'], timeout: 180)
endforeach
test('look', executable('test-look', 'test-look.c', '../src/ui/banyan-look.c', '../src/ui/banyan-words.c',
    include_directories: '../src/ui', dependencies: core), protocol: 'tap', args: ['--tap'])
fuzz_links = executable('fuzz-links', 'fuzz-links.c', dependencies: core)
foreach seed : ['1', '2', '3']
  test('links-' + seed, fuzz_links, args: [seed, '12'], timeout: 90)
endforeach
test('side-drop', executable('test-side-drop', 'test-side-drop.c', '../src/manager/banyan-side-drop.c',
    include_directories: '../src/manager', dependencies: core), protocol: 'tap', args: ['--tap'])
# On a home of its own, which it makes, and on /dev/shm, for that is another disk.
test('deed', executable('test-deed', 'test-deed.c', dependencies: core), protocol: 'tap', args: ['--tap', '-k'])
test('bookmarks', executable('test-bookmarks', 'test-bookmarks.c', dependencies: core), protocol: 'tap', args: ['--tap'])
# With a thumbnailer that has a second, not twenty, and three until one that failed is tried again, not ten minutes.
test('thumb-queue', executable('test-thumb-queue', 'test-thumb-queue.c', '../src/core/banyan-thumb-queue.c', c_args: ['-DMAKE_SEC=1', '-DFAILED_SEC=3'],
    dependencies: core), protocol: 'tap', args: ['--tap', '-k'], env: ['TESTS_DIR=' + meson.current_source_dir()], timeout: 60)
if jpeg.found() and png.found()
  test('jpeg', executable('test-jpeg', 'test-jpeg.c', dependencies: [gio, jpeg, png]), args: ['--tap', '-k'], protocol: 'tap',
    env: ['THUMBNAILER=' + thumbnailer.full_path(), 'ASAN_OPTIONS=exitcode=99'], depends: thumbnailer, timeout: 90)
endif
# With a limit of 50 files in a folder, not 10 000.
bad_provider = executable('bad-provider', 'bad-provider.c', provider_resources, dependencies: [gio, libm])
test_provider = executable('test-provider', 'test-provider.c', '../src/core/banyan-provider.c', c_args: '-DANSWER_SEC=1', dependencies: [core, libm])
provider_env = ['TESTS_DIR=' + meson.current_source_dir(), 'BAD_PROVIDER=' + bad_provider.full_path()]
test('provider', test_provider, protocol: 'tap', args: ['--tap', '-k'], depends: bad_provider, timeout: 120, env: provider_env)
# Skipped where no sandbox can be made, as in the containers of CI.
test('sandbox', test_provider, protocol: 'tap', args: ['--real', '--tap'], depends: bad_provider, env: provider_env)
if poppler.found() and pdf_png.found()
  test('pdf', executable('test-pdf', 'test-pdf.c', dependencies: [gio, pdf_png]), args: ['--tap', '-k'], protocol: 'tap',
    env: ['PREVIEW_PDF=' + preview_pdf.full_path(), 'ASAN_OPTIONS=exitcode=99'], depends: preview_pdf, timeout: 90)
endif
test('about', executable('test-about', 'test-about.c', '../src/core/banyan-about.c', c_args: '-DMOST_INSIDE=50', dependencies: core),
  protocol: 'tap', args: ['--tap', '-k'])
test('places', executable('test-places', 'test-places.c', 'fake-disks.c', dependencies: core),
  protocol: 'tap', args: ['--tap'], env: ['GSETTINGS_SCHEMA_DIR=' + schema_dir])

sh = find_program('sh')
# Leaks of libraries that are not ours (each with its reason in lsan.supp); read only by a build with
# the sanitizers.
test('cli', sh, args: [files('cli.sh'), banyan], timeout: 60,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
foreach name : ['window', 'size', 'browse', 'columns', 'follow', 'above', 'bar', 'history', 'toolbar', 'order']
  test(name, sh, args: [files(name + '.sh'), banyan], timeout: 180,
    env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp',
      'GSETTINGS_SCHEMA_DIR=' + schema_dir])
endforeach

slow_disk = shared_module('slow-disk', 'slow-disk.c', override_options: ['b_sanitize=none'])
test('slow', sh, args: [files('slow.sh'), banyan, slow_disk],
  timeout: 180, env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp',
    'GSETTINGS_SCHEMA_DIR=' + schema_dir])

test('change', sh, args: [files('change.sh'), banyan, slow_disk],
  timeout: 180, env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp',
    'GSETTINGS_SCHEMA_DIR=' + schema_dir])

fake_disks = shared_module('fake-disks', 'fake-disks.c', dependencies: gio, c_args: '-DFAKE_DISKS_PRELOAD',
  override_options: ['b_sanitize=none'])

test('sidebar', sh, args: [files('sidebar.sh'), banyan, fake_disks], timeout: 180,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

pointer = executable('pointer', 'pointer.c', dependencies: dependency('wayland-client'))
test('keep', sh, args: [files('keep.sh'), banyan, fake_disks, pointer], timeout: 180,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

test('edge', sh, args: [files('edge.sh'), banyan, pointer], timeout: 180,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

foreach view : ['list', 'icons', 'gallery']
  test('views-' + view, sh, args: [files('views.sh'), banyan, pointer, view], timeout: 200,
    env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])
endforeach

test('rows', sh, args: [files('rows.sh'), banyan, fake_disks, pointer, slow_disk], timeout: 180,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

test('sharp', executable('test-sharp', 'test-sharp.c', dependencies: ui), protocol: 'tap', args: ['--tap', '-k'])
test('thumbs', executable('test-thumbs', 'test-thumbs.c', dependencies: ui), protocol: 'tap', args: ['--tap', '-k'], timeout: 60)
new_png = executable('new-png', 'new-png.c', dependencies: gtk)
test('pictures', sh, args: [files('pictures.sh'), banyan, new_png], timeout: 120,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

test('gallery', sh, args: [files('gallery.sh'), banyan, new_png, pointer], timeout: 150,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

test('preview', sh, args: [files('preview.sh'), banyan, new_png], timeout: 120,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

if glycin.found() and gstreamer.found()
  odd_files = executable('odd-files', 'odd-files.c', dependencies: gio)
  ask_preview = executable('ask-preview', 'ask-preview.c', dependencies: gio)
  test('shown', sh, args: [files('shown.sh'), preview, ask_preview, new_png, pointer, odd_files, slow_disk], timeout: 150,
    env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
  new_film = executable('new-film', 'new-film.c', dependencies: gstreamer)
  test('silent', sh, args: [files('silent.sh'), preview, ask_preview, new_film], timeout: 150,
    env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
  if poppler.found() and pdf_png.found()
    test('pages', sh, args: [files('pages.sh'), preview, ask_preview, new_png, pointer, bad_provider, preview_pdf], timeout: 150,
      env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
  endif
  test('space', sh, args: [files('space.sh'), banyan, preview, new_png, pointer], timeout: 120,
    env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])
endif

test('menu', sh, args: [files('style.sh'), executable('test-menu', 'test-menu.c', dependencies: ui)], timeout: 60,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
test('style', sh, args: [files('style.sh'), executable('test-style', 'test-style.c', dependencies: gtk)], timeout: 60,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
test('frame', sh, args: [files('style.sh'), executable('test-frame', 'test-frame.c', '../src/manager/banyan-frame.c',
      '../src/manager/banyan-room.c', include_directories: '../src/manager', dependencies: gtk)], timeout: 60,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
test('stage', sh, args: [files('style.sh'), executable('test-stage', 'test-stage.c', include_directories: '../src/manager',
      dependencies: ui)], timeout: 60,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp'])
test('items', sh, args: [files('style.sh'), executable('test-items', 'test-items.c', resources,
      include_directories: '../src/manager', dependencies: gtk)], timeout: 60,
  env: ['LSAN_OPTIONS=suppressions=' + meson.current_source_dir() / 'lsan.supp', 'GSETTINGS_SCHEMA_DIR=' + schema_dir])

# Memory, idle CPU and the time the window stands still, against the recorded numbers. Run by
# tools/ci-build.sh on the plain build only, one program at a time: another one beside it, or a
# sanitizer, would change the numbers. Not a test() here for that reason.
in_use = shared_module('in-use', 'in-use.c', override_options: ['b_sanitize=none'])
budget_empty = executable('budget-empty', 'budget-empty.c', dependencies: gtk)
budget_stall = executable('budget-stall', 'budget-stall.c', '../src/manager/banyan-above.c', '../src/manager/banyan-listing.c', '../src/manager/banyan-rename.c', '../src/manager/banyan-header.c', '../src/manager/banyan-single.c',
  '../src/manager/banyan-stage.c', '../src/manager/banyan-subject.c',
  '../src/manager/banyan-state.c',
  '../src/manager/banyan-drag.c', '../src/manager/banyan-grip.c',
  '../src/manager/banyan-columns.c', '../src/manager/banyan-place.c', '../src/manager/banyan-view.c', '../src/manager/banyan-widths.c',
  include_directories: '../src/manager', dependencies: ui)
