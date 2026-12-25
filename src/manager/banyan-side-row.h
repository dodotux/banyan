/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-places.h"

G_BEGIN_DECLS

/* The width of a row that has its icon alone. */
#define BANYAN_SIDE_ROW_ICONS 31

#define BANYAN_TYPE_SIDE_ROW (banyan_side_row_get_type ())
G_DECLARE_FINAL_TYPE (BanyanSideRow, banyan_side_row, BANYAN, SIDE_ROW, GtkWidget)

GtkWidget *banyan_side_row_new_heading (BanyanSection section);
GtkWidget *banyan_side_row_new_top (void);
GtkWidget *banyan_side_row_new_hint (BanyanSection section, const char *text);
GtkWidget *banyan_side_row_new_spot (const BanyanSpot *spot);

BanyanSection banyan_side_row_get_section (BanyanSideRow *self);
gboolean banyan_side_row_is_heading (BanyanSideRow *self);
gboolean banyan_side_row_is_top (BanyanSideRow *self);
const BanyanSpot *banyan_side_row_get_spot (BanyanSideRow *self);
void banyan_side_row_set_spot (BanyanSideRow *self, const BanyanSpot *spot);
void banyan_side_row_set_heading (BanyanSideRow *self, gboolean first, gboolean folded);
void banyan_side_row_set_height (BanyanSideRow *self, int height);
void banyan_side_row_set_whole (BanyanSideRow *self, int whole);

G_END_DECLS
