# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
install_data('org.dodotux.banyan.gschema.xml', install_dir: get_option('datadir') / 'glib-2.0/schemas')
gnome = import('gnome')
gnome.post_install(glib_compile_schemas: true)
# The same schema compiled in the build tree: the tests there find it by GSETTINGS_SCHEMA_DIR.
gnome.compile_schemas(build_by_default: true, depend_files: 'org.dodotux.banyan.gschema.xml')
schema_dir = meson.current_build_dir()
# The program's own icons.
resources = gnome.compile_resources('banyan-resources', 'banyan.gresource.xml', c_name: 'banyan')
preview_resources = gnome.compile_resources('banyan-preview-resources', 'banyan-preview.gresource.xml', c_name: 'banyan_preview')
install_data('org.dodotux.Preview1.xml', install_dir: get_option('datadir') / 'dbus-1/interfaces')
