/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* The most columns side by side, and what their widths keep to, in logical pixels. */
#define BANYAN_COLUMNS_MAX 16
#define BANYAN_COLUMN_MIN 200
#define BANYAN_COLUMN_MAX 800

/* Widths given by hand, by the place of a column. */
typedef struct
{
  int own[BANYAN_COLUMNS_MAX];         /* 0: the column shares */
  gboolean held[BANYAN_COLUMNS_MAX];   /* not dragged itself: it stood left of one that was */
} BanyanWidths;

guint banyan_widths_seen (int room);
void banyan_widths_fill (const BanyanWidths *self, int room, guint n, int *widths);
void banyan_widths_between (const BanyanWidths *self, int from, int to, double done, guint n, int *widths);
void banyan_widths_drag (BanyanWidths *self, guint column, const int *widths, int width);
void banyan_widths_release (BanyanWidths *self, guint column);
void banyan_widths_shift (BanyanWidths *self, int by);

G_END_DECLS
