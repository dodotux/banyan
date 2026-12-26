/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-room.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_FRAME (banyan_frame_get_type ())
G_DECLARE_FINAL_TYPE (BanyanFrame, banyan_frame, BANYAN, FRAME, GtkWidget)

GtkWidget *banyan_frame_new (GtkWidget *bar, GtkWidget *middle, GtkWidget *status);
void banyan_frame_set_sidebar (BanyanFrame *self, GtkWidget *sidebar);
void banyan_frame_set_preview (BanyanFrame *self, GtkWidget *preview);
void banyan_frame_show_panels (BanyanFrame *self, const BanyanPanels *panels);
gboolean banyan_frame_has_room_for_preview (BanyanFrame *self);
int banyan_frame_get_sidebar_whole (BanyanFrame *self);

G_END_DECLS
