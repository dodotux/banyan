# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 The Dodotux authors
install_data('org.dodotux.banyan.gschema.xml', install_dir: get_option('datadir') / 'glib-2.0/schemas')
gnome = import('gnome')
gnome.post_install(glib_compile_schemas: true, gtk_update_icon_cache: true)
# The same schema compiled in the build tree: the tests there find it by GSETTINGS_SCHEMA_DIR.
gnome.compile_schemas(build_by_default: true, depend_files: 'org.dodotux.banyan.gschema.xml')
schema_dir = meson.current_build_dir()
# The program's own icons.
resources = gnome.compile_resources('banyan-resources', 'banyan.gresource.xml', c_name: 'banyan')
preview_resources = gnome.compile_resources('banyan-preview-resources', 'banyan-preview.gresource.xml', c_name: 'banyan_preview')
provider_resources = gnome.compile_resources('preview-provider-resources', 'preview-provider.gresource.xml', c_name: 'preview_provider')
install_data('org.dodotux.Preview1.xml', 'org.dodotux.PreviewProvider1.xml', install_dir: get_option('datadir') / 'dbus-1/interfaces')
install_data('org.dodotux.Banyan.desktop', install_dir: get_option('datadir') / 'applications')
hicolor = get_option('datadir') / 'icons/hicolor'
install_data('icons/org.dodotux.Banyan.svg', install_dir: hicolor / 'scalable/apps')
install_data('icons/org.dodotux.Banyan-symbolic.svg', install_dir: hicolor / 'symbolic/apps')
