/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

GdkPaintable *banyan_icons_get (GtkWidget *widget, GIcon *icon, int size);
void banyan_icons_draw (GtkWidget *widget, GtkSnapshot *snapshot, GIcon *icon, int size, int x, int y);
void banyan_icons_draw_symbolic (GtkWidget *widget, GtkSnapshot *snapshot, const char *name, int size,
                                 int x, int y, const GdkRGBA *color);

G_END_DECLS
