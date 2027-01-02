/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-place.h"
#include "banyan-places.h"
#include "banyan-state.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_PANE (banyan_pane_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPane, banyan_pane, BANYAN, PANE, GtkWidget)

GtkWidget *banyan_pane_new (GSettings *settings, BanyanPlaces *places, BanyanState *state, BanyanViewKind kind);
gboolean banyan_pane_shows_picture (BanyanPane *self);
void banyan_pane_set_view (BanyanPane *self, BanyanViewKind kind);
void banyan_pane_show_location (BanyanPane *self, GFile *location);
void banyan_pane_show_place (BanyanPane *self, GFile *place);
void banyan_pane_connect (BanyanPane *self, const char *disk);
gboolean banyan_pane_can_step (BanyanPane *self, int by);
void banyan_pane_step (BanyanPane *self, int by);
GFile *banyan_pane_get_root (BanyanPane *self);
GFile *banyan_pane_get_dir (BanyanPane *self);
GtkSelectionModel *banyan_pane_get_selection (BanyanPane *self);
GFile *banyan_pane_dup_folder (BanyanPane *self);
void banyan_pane_refresh (BanyanPane *self);
void banyan_pane_say (BanyanPane *self, const char *text);
void banyan_pane_rename (BanyanPane *self);
void banyan_pane_trash (BanyanPane *self);
gboolean banyan_pane_can_rename (BanyanPane *self);
gboolean banyan_pane_can_trash (BanyanPane *self);
void banyan_pane_key_released (BanyanPane *self, guint keyval);
void banyan_pane_step_file (BanyanPane *self, GtkDirectionType direction);
void banyan_pane_enter (BanyanPane *self);
void banyan_pane_zoom (BanyanPane *self, int by);
void banyan_pane_hold (BanyanPane *self, int width, int x);
void banyan_pane_slide (BanyanPane *self, int from, int to, double done);

G_END_DECLS
