# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Banyan, the file manager of Dodotux (docs/interface.md). C and GTK 4, no libadwaita.
#   src/core/     the model of a folder: GIO only, no display; the desktop will use it too
#   src/ui/       widgets shared with the desktop
#   src/manager/  the program
#   src/preview/  the window that shows one file, a program of its own
#   src/providers/  preview plugins, a program of its own each: the pages of PDF files
#   src/thumbnailer/  makes the thumbnails of JPEG files, a program of its own
# core and ui see no header of the manager: each is given only the directories it may include.
project('banyan', 'c',
  version: '0.2.1',
  license: 'GPL-2.0-or-later',
  meson_version: '>= 1.1',
  default_options: ['c_std=gnu11', 'warning_level=2', 'prefix=/usr'])

# 2.76: the GLib of the oldest GTK named below; what later versions deprecate is still used.
add_project_arguments('-DG_LOG_DOMAIN="banyan"', '-Wno-unused-parameter',
  '-DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_76', '-DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_76',
  '-DBANYAN_VERSION="@0@"'.format(meson.project_version()),
  language: 'c')

gio = [dependency('gio-2.0', version: '>= 2.76'), dependency('gio-unix-2.0', version: '>= 2.76')]
libm = meson.get_compiler('c').find_library('m', required: false)
# 4.16: the oldest GTK 4 it has been built with (4.14 lacks a name it uses); Debian 13 has 4.18, forky 4.24
gtk = [dependency('gtk4', version: '>= 4.16'), dependency('gtk4-wayland')]

subdir('data')

core_lib = static_library('banyan-core',
  'src/core/banyan-about.c',
  'src/core/banyan-bookmarks.c',
  'src/core/banyan-box.c',
  'src/core/banyan-deed.c',
  'src/core/banyan-disks.c',
  'src/core/banyan-file.c',
  'src/core/banyan-folder.c',
  'src/core/banyan-links.c',
  'src/core/banyan-mounts.c',
  'src/core/banyan-places.c',
  'src/core/banyan-provider.c',
  'src/core/banyan-reader.c',
  'src/core/banyan-renames.c',
  'src/core/banyan-sort.c',
  'src/core/banyan-thumb-file.c',
  'src/core/banyan-thumb-queue.c',
  dependencies: gio)
core = declare_dependency(link_with: core_lib, include_directories: 'src/core', dependencies: gio)

ui_lib = static_library('banyan-ui',
  'src/ui/banyan-cell.c',
  'src/ui/banyan-icons.c',
  'src/ui/banyan-logo.c',
  'src/ui/banyan-look.c',
  'src/ui/banyan-menu.c',
  'src/ui/banyan-open.c',
  'src/ui/banyan-preview-client.c',
  'src/ui/banyan-sharp.c',
  'src/ui/banyan-style.c',
  'src/ui/banyan-thumbs.c',
  'src/ui/banyan-words.c',
  dependencies: [core, gtk, libm])
ui = declare_dependency(link_with: ui_lib, include_directories: 'src/ui', dependencies: [core, gtk, libm])

banyan = executable('banyan',
  resources,
  'src/manager/banyan-main.c',
  'src/manager/banyan-about-window.c',
  'src/manager/banyan-above.c',
  'src/manager/banyan-application.c',
  'src/manager/banyan-columns.c',
  'src/manager/banyan-drag.c',
  'src/manager/banyan-frame.c',
  'src/manager/banyan-grip.c',
  'src/manager/banyan-header.c',
  'src/manager/banyan-history.c',
  'src/manager/banyan-items.c',
  'src/manager/banyan-listing.c',
  'src/manager/banyan-options.c',
  'src/manager/banyan-pane.c',
  'src/manager/banyan-path.c',
  'src/manager/banyan-place.c',
  'src/manager/banyan-preview-pane.c',
  'src/manager/banyan-rename.c',
  'src/manager/banyan-room.c',
  'src/manager/banyan-side-drop.c',
  'src/manager/banyan-side-row.c',
  'src/manager/banyan-sidebar.c',
  'src/manager/banyan-single.c',
  'src/manager/banyan-stage.c',
  'src/manager/banyan-state.c',
  'src/manager/banyan-subject.c',
  'src/manager/banyan-status.c',
  'src/manager/banyan-toolbar.c',
  'src/manager/banyan-view.c',
  'src/manager/banyan-widths.c',
  'src/manager/banyan-window.c',
  dependencies: ui,
  install: true)

# Without it Space does nothing.
glycin = dependency('glycin-2', version: '>= 2.0', required: get_option('preview'))
# What GTK plays films with, and is linked to itself.
gstreamer = dependency('gstreamer-1.0', required: get_option('preview'))
if glycin.found() and gstreamer.found()
  preview = executable('banyan-preview',
    preview_resources,
    'src/preview/banyan-canvas.c',
    'src/preview/banyan-float.c',
    'src/preview/banyan-image.c',
    'src/preview/banyan-pages.c',
    'src/preview/banyan-player.c',
    'src/preview/banyan-preview-application.c',
    'src/preview/banyan-preview-main.c',
    'src/preview/banyan-preview-window.c',
    'src/preview/banyan-sound.c',
    'src/preview/banyan-text.c',
    dependencies: [ui, glycin, gstreamer],
    link_args: '-Wl,--export-dynamic-symbol=eglTerminate', # banyan-player.c
    install: true, install_dir: get_option('libexecdir'))
  configure_file(input: 'data/org.dodotux.Preview.service.in', output: 'org.dodotux.Preview.service',
    configuration: {'PROGRAM': get_option('prefix') / get_option('libexecdir') / 'banyan-preview'},
    install_dir: get_option('datadir') / 'dbus-1/services')
  install_data('data/org.dodotux.Preview.desktop', install_dir: get_option('datadir') / 'applications')
endif

# Without it another thumbnailer of the system takes these files.
jpeg = dependency('libjpeg', required: get_option('jpeg-thumbnailer'))
png = dependency('libpng', version: '>= 1.6', required: get_option('jpeg-thumbnailer'))
if jpeg.found() and png.found()
  thumbnailer = executable('banyan-thumbnailer', 'src/thumbnailer/banyan-thumbnailer.c', dependencies: [jpeg, png],
    install: true, install_dir: get_option('libexecdir'))
  configure_file(input: 'src/thumbnailer/banyan.thumbnailer.in', output: 'banyan.thumbnailer',
    configuration: {'PROGRAM': get_option('prefix') / get_option('libexecdir') / 'banyan-thumbnailer'},
    install_dir: get_option('datadir') / 'thumbnailers')
endif

# Without it a PDF file has its icon.
poppler = dependency('poppler-glib', version: '>= 22.0', required: get_option('pdf'))
pdf_png = dependency('libpng', version: '>= 1.6', required: get_option('pdf'))
if poppler.found() and pdf_png.found()
  preview_pdf = executable('dodo-preview-pdf', provider_resources, 'src/providers/pdf/dodo-preview-pdf.c',
    dependencies: [gio, poppler, pdf_png, libm], install: true, install_dir: get_option('libexecdir'))
  pdf_program = {'PROGRAM': get_option('prefix') / get_option('libexecdir') / 'dodo-preview-pdf'}
  configure_file(input: 'src/providers/pdf/pdf.previewer.in', output: 'pdf.previewer', configuration: pdf_program,
    install_dir: get_option('datadir') / 'dodo/previewers')
  configure_file(input: 'src/providers/pdf/dodo-preview-pdf.thumbnailer.in', output: 'dodo-preview-pdf.thumbnailer',
    configuration: pdf_program, install_dir: get_option('datadir') / 'thumbnailers')
endif

subdir('tests')
