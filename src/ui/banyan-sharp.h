/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

void banyan_sharp_append (GtkSnapshot *snapshot, GdkTexture *texture, const graphene_rect_t *place, double scale);
void banyan_sharp_align (graphene_rect_t *place, double x, double y, double scale);

double banyan_sharp_get_scale (GtkWidget *widget);
void banyan_sharp_align_in (GtkWidget *widget, graphene_rect_t *place);

G_END_DECLS
