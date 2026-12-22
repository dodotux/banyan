/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-folder.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_CELL (banyan_cell_get_type ())
G_DECLARE_FINAL_TYPE (BanyanCell, banyan_cell, BANYAN, CELL, GtkWidget)

GtkWidget *banyan_cell_new (void);
void banyan_cell_set_file (BanyanCell *self, BanyanFolder *folder, BanyanFile *file);

G_END_DECLS
