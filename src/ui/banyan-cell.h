/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-folder.h"
#include "banyan-look.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_CELL (banyan_cell_get_type ())
G_DECLARE_FINAL_TYPE (BanyanCell, banyan_cell, BANYAN, CELL, GtkWidget)

GtkWidget *banyan_cell_new (GtkListItem *item, BanyanLook *look);
void banyan_cell_set_file (BanyanCell *self, BanyanFolder *folder, BanyanFile *file);
guint banyan_cell_get_position (BanyanCell *self);
BanyanFile *banyan_cell_get_file (BanyanCell *self);
GFile *banyan_cell_dup_location (BanyanCell *self);
void banyan_cell_get_name_place (BanyanCell *self, GdkRectangle *place);
void banyan_cell_look_changed (BanyanCell *self);

G_END_DECLS
