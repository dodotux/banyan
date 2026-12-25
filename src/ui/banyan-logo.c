/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The sign of Banyan, a tree in one line and one colour. It is drawn here and is no icon of the theme: it is
 * the same in every theme, and GTK fills the lines of an icon that takes the colour of the text.
 */
#include "banyan-logo.h"

/* On a square of 24. */
#define SQUARE 24
#define LINE 1.8F
static const char tree[] = "M12 21V9m0 7L6 10m6 6 6-6M4 16C-1 14 1 7 6 7c1-7 11-7 12 0 6 0 7 9 1 9M7 22l5-3 5 3";

/* At the origin of SNAPSHOT, SIZE pixels wide and high. */
void
banyan_logo_draw (GtkSnapshot *snapshot, int size, const GdkRGBA *color)
{
  g_autoptr (GskPath) path = gsk_path_parse (tree);
  g_autoptr (GskStroke) stroke = gsk_stroke_new (LINE);

  gsk_stroke_set_line_cap (stroke, GSK_LINE_CAP_ROUND);
  gsk_stroke_set_line_join (stroke, GSK_LINE_JOIN_ROUND);
  gtk_snapshot_save (snapshot);
  gtk_snapshot_scale (snapshot, (float) size / SQUARE, (float) size / SQUARE);
  gtk_snapshot_append_stroke (snapshot, path, stroke, color);
  gtk_snapshot_restore (snapshot);
}
