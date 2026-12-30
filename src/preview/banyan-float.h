/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_FLOAT (banyan_float_get_type ())
G_DECLARE_FINAL_TYPE (BanyanFloat, banyan_float, BANYAN, FLOAT, GtkWidget)

GtkWidget *banyan_float_new (GtkWidget *child, int least_width, int least_height);
int banyan_float_get_width (BanyanFloat *self);
void banyan_float_set_size (BanyanFloat *self, int width, int height);
void banyan_float_set_filled (BanyanFloat *self, gboolean filled);

G_END_DECLS
