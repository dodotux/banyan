# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
#
# Banyan, the file manager of Dodotux (docs/interface.md). The first commit holds an empty window; the
# folder model, the columns and the previews come step by step. C and GTK 4, no libadwaita.
project('banyan', 'c',
  version: '0.1.0',
  license: 'GPL-2.0-or-later',
  meson_version: '>= 1.0',
  default_options: ['c_std=gnu11', 'warning_level=2', 'prefix=/usr'])

add_project_arguments('-DG_LOG_DOMAIN="banyan"', '-Wno-unused-parameter',
  '-DBANYAN_VERSION="@0@"'.format(meson.project_version()),
  language: 'c')

# 4.14: the oldest GTK 4 the code is written for (Debian 13 has 4.18, forky 4.24)
gtk = dependency('gtk4', version: '>= 4.14')

banyan = executable('banyan',
  'src/manager/banyan-main.c',
  'src/manager/banyan-application.c',
  'src/manager/banyan-window.c',
  dependencies: gtk,
  install: true)

subdir('tests')
