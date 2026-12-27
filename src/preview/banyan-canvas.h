/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_CANVAS (banyan_canvas_get_type ())
G_DECLARE_FINAL_TYPE (BanyanCanvas, banyan_canvas, BANYAN, CANVAS, GtkWidget)

GtkWidget *banyan_canvas_new (void);
void banyan_canvas_set (BanyanCanvas *self, GdkTexture *texture, int width, int height);
void banyan_canvas_fit (int width, int height, int most_width, int most_height, int *fits_width, int *fits_height);
double banyan_canvas_get_scale (BanyanCanvas *self);

G_END_DECLS
