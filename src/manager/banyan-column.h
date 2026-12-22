/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-folder.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_COLUMN (banyan_column_get_type ())
G_DECLARE_FINAL_TYPE (BanyanColumn, banyan_column, BANYAN, COLUMN, GtkWidget)

GtkWidget *banyan_column_new (GSettings *settings);
void banyan_column_show_folder (BanyanColumn *self, GFile *dir, const char *select);

G_END_DECLS
