/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_PANE (banyan_pane_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPane, banyan_pane, BANYAN, PANE, GtkWidget)

GtkWidget *banyan_pane_new (GSettings *settings);
void banyan_pane_show_location (BanyanPane *self, GFile *location);
gboolean banyan_pane_can_step (BanyanPane *self, int by);
void banyan_pane_step (BanyanPane *self, int by);
GFile *banyan_pane_get_root (BanyanPane *self);
GFile *banyan_pane_get_dir (BanyanPane *self);
GtkSelectionModel *banyan_pane_get_selection (BanyanPane *self);
void banyan_pane_slide (BanyanPane *self, int from, int to, double done);

G_END_DECLS
