/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-folder.h"

G_BEGIN_DECLS

/* How high a row of a list may be. */
#define BANYAN_ROW_HEIGHT_MIN 24
#define BANYAN_ROW_HEIGHT_MAX 32

#define BANYAN_TYPE_CELL (banyan_cell_get_type ())
G_DECLARE_FINAL_TYPE (BanyanCell, banyan_cell, BANYAN, CELL, GtkWidget)

GtkWidget *banyan_cell_new (GtkListItem *item);
void banyan_cell_set_file (BanyanCell *self, BanyanFolder *folder, BanyanFile *file);
guint banyan_cell_get_position (BanyanCell *self);
BanyanFile *banyan_cell_get_file (BanyanCell *self);
GFile *banyan_cell_dup_location (BanyanCell *self);
void banyan_cell_set_height (BanyanCell *self, int height);

G_END_DECLS
