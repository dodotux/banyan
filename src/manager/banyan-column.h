/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-folder.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_COLUMN (banyan_column_get_type ())
G_DECLARE_FINAL_TYPE (BanyanColumn, banyan_column, BANYAN, COLUMN, GtkWidget)

GtkWidget *banyan_column_new (GFile *dir, GSettings *settings, GSettings *view_settings);

GFile *banyan_column_get_dir (BanyanColumn *self);
void banyan_column_update_title (BanyanColumn *self);
void banyan_column_look_again (BanyanColumn *self, const char *name);
void banyan_column_move (BanyanColumn *self, GFile *dir);
gboolean banyan_column_is_ready (BanyanColumn *self);
gboolean banyan_column_is_settled (BanyanColumn *self);
gboolean banyan_column_is_gone (BanyanColumn *self);
void banyan_column_set_disk_gone (BanyanColumn *self, const char *name);
gboolean banyan_column_failed (BanyanColumn *self);
gboolean banyan_column_lists (BanyanColumn *self, const char *name);
void banyan_column_await_instead (BanyanColumn *self, const char *old_name, const char *new_name);

GtkSelectionModel *banyan_column_get_selection (BanyanColumn *self);
BanyanFile *banyan_column_get_selected (BanyanColumn *self);
char *banyan_column_dup_selected_name (BanyanColumn *self);
void banyan_column_select (BanyanColumn *self, const char *name);
gboolean banyan_column_select_one (BanyanColumn *self, gboolean first);
gboolean banyan_column_select_prefix (BanyanColumn *self, const char *prefix);
double banyan_column_get_offset (BanyanColumn *self);
void banyan_column_set_offset (BanyanColumn *self, double offset);
void banyan_column_take_focus (BanyanColumn *self, gboolean select_first);
void banyan_column_take_focus_back (BanyanColumn *self);

G_END_DECLS
