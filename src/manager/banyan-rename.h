/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-file.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_RENAME (banyan_rename_get_type ())
G_DECLARE_FINAL_TYPE (BanyanRename, banyan_rename, BANYAN, RENAME, GtkWidget)

GtkWidget *banyan_rename_new (BanyanFile *file);
void banyan_rename_begin (BanyanRename *self);
BanyanFile *banyan_rename_get_file (BanyanRename *self);
const char *banyan_rename_get_old_name (BanyanRename *self);
const char *banyan_rename_get_text (BanyanRename *self);
int banyan_rename_get_wide (BanyanRename *self);
int banyan_rename_get_field_height (BanyanRename *self);
void banyan_rename_place (BanyanRename *self, const GdkRectangle *field, gboolean centred, int width, int height);
void banyan_rename_set_problem (BanyanRename *self, const char *problem);
void banyan_rename_set_busy (BanyanRename *self, gboolean busy);
gboolean banyan_rename_is_busy (BanyanRename *self);
gboolean banyan_rename_has_focus (GtkWidget *within);
int banyan_rename_stem (const char *name, gboolean folder);

G_END_DECLS
