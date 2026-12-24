/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * How wide the columns are. That follows the window alone, never how deep the folders go: a column that is
 * open does not move when another one comes or leaves.
 *
 * As many columns are seen at once as 260 pixels fit into the window, but at least three while each has
 * 200; they share the room, and those further on are as wide. A column dragged by its edge keeps the width
 * it was given, and so do the ones left of it, or the edge would run away from the pointer; the others
 * share what is left.
 */
#include "banyan-widths.h"

#include <string.h>

#define IDEAL 260
#define SEEN_MIN 3

/* How many columns stand side by side in ROOM. */
guint
banyan_widths_seen (int room)
{
  int fit = MAX (1, room / BANYAN_COLUMN_MIN);

  return (guint) CLAMP (CLAMP (room / IDEAL, MIN (SEEN_MIN, fit), fit), 1, BANYAN_COLUMNS_MAX);
}

/* The widths of the first N columns in ROOM. */
void
banyan_widths_fill (const BanyanWidths *self, int room, guint n, int *widths)
{
  guint seen = banyan_widths_seen (room);
  int left = room, sharing = 0, share = IDEAL, spare = 0, extra[BANYAN_COLUMNS_MAX] = { 0 };

  /* The place counts, open or not: the width of the others must not change with the depth. */
  for (guint i = 0; i < seen; i++)
    if (self->own[i] > 0)
      left -= self->own[i];
    else
      sharing++;
  if (sharing > 0)
    {
      share = MAX (BANYAN_COLUMN_MIN, left / sharing);
      spare = MAX (0, left - share * sharing);
    }
  /* The pixels lost in the division: the last column seen ends where the window does. And so it is after
   * the row was scrolled, for the same pixels are given again further on. */
  for (guint i = 0; i < seen && spare > 0; i++)
    if (self->own[i] == 0)
      {
        extra[i] = 1;
        spare--;
      }
  for (guint i = 0; i < n; i++)
    widths[i] = self->own[i] > 0 ? self->own[i] : share + extra[i % seen];
}

/* The same while the room goes FROM one width TO another and so much of that is DONE: every column goes
 * straight to the width it will have. */
void
banyan_widths_between (const BanyanWidths *self, int from, int to, double done, guint n, int *widths)
{
  int start[BANYAN_COLUMNS_MAX];

  banyan_widths_fill (self, from, n, start);
  banyan_widths_fill (self, to, n, widths);
  for (guint i = 0; i < n; i++)
    widths[i] = start[i] + (int) ((widths[i] - start[i]) * done);
}

/* COLUMN is given WIDTH by its edge; WIDTHS are those of the columns when that began. */
void
banyan_widths_drag (BanyanWidths *self, guint column, const int *widths, int width)
{
  g_return_if_fail (column < BANYAN_COLUMNS_MAX);

  for (guint i = 0; i < column; i++)
    if (self->own[i] == 0)
      {
        self->own[i] = widths[i];
        self->held[i] = TRUE;
      }
  self->own[column] = CLAMP (width, BANYAN_COLUMN_MIN, BANYAN_COLUMN_MAX);
  self->held[column] = FALSE;
}

/* COLUMN shares again, and so do those that were only held in place left of it. */
void
banyan_widths_release (BanyanWidths *self, guint column)
{
  g_return_if_fail (column < BANYAN_COLUMNS_MAX);

  for (guint i = 0; i <= column; i++)
    if (self->held[i] || i == column)
      {
        self->own[i] = 0;
        self->held[i] = FALSE;
      }
}

/* A column came before the first (BY 1), or the first left (BY -1). */
void
banyan_widths_shift (BanyanWidths *self, int by)
{
  BanyanWidths old = *self;

  memset (self, 0, sizeof *self);
  for (int i = 0; i < BANYAN_COLUMNS_MAX; i++)
    if (i + by >= 0 && i + by < BANYAN_COLUMNS_MAX)
      {
        self->own[i + by] = old.own[i];
        self->held[i + by] = old.held[i];
      }
}
