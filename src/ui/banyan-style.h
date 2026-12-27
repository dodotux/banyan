/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

void banyan_style_add (GdkDisplay *display);
void banyan_style_get_color (GtkWidget *widget, const char *name, GdkRGBA *color);
void banyan_style_get_mark (GtkWidget *widget, GdkRGBA *color);

G_END_DECLS
