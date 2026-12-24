/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Where something that is dragged over the sidebar would go: between two rows, into a section that has none
 * to go between, or nowhere. No display is needed for that.
 */
#include "banyan-side-drop.h"

/* The first line of the section line I is of, and the one after its last. */
static void
section_around (const BanyanSideLine *lines, guint n, guint i, guint *first, guint *end)
{
  for (*first = i; *first > 0 && !lines[*first].heading; (*first)--)
    ;
  for (*end = *first + 1; *end < n && !lines[*end].heading; (*end)++)
    ;
}

static void
drop_section (const BanyanSideLine *lines, guint n, int y, BanyanSection from, BanyanSideDrop *drop)
{
  guint i = 0, first, end, own = 0;
  int after = -1;

  /* Before the first section whose middle is below. */
  for (; i < n; i = end)
    {
      section_around (lines, n, i, &first, &end);
      if (lines[first].section == from)
        own = first;
      if (y < (lines[first].y + lines[end - 1].y + lines[end - 1].height) / 2)
        break;
      after = (int) first;
    }
  drop->section = from;
  drop->moves = TRUE;
  drop->before_section = i < n ? (int) lines[i].section : -1;
  drop->y = i < n ? lines[i].y : lines[n - 1].y + lines[n - 1].height;
  /* Next to itself on either side: it is there. */
  drop->fits = !(i < n && lines[i].section == from) && !(after >= 0 && (guint) after == own && lines[own].section == from);
}

/* LINES are what stands in the sidebar, from top to bottom; Y the pointer. FROM is the section of the row or
 * heading that is dragged, ID that row; NULL: a folder from elsewhere. */
void
banyan_side_drop (const BanyanSideLine *lines, guint n, int y, BanyanDragKind kind, BanyanSection from, const char *id,
                  BanyanSideDrop *drop)
{
  guint at = 0, first, end, next;
  gboolean own;

  *drop = (BanyanSideDrop) { .before_section = -1, .y = -1, .into = -1 };
  if (n == 0)
    return;
  if (kind == BANYAN_DRAG_SECTION)
    {
      drop_section (lines, n, y, from, drop);
      return;
    }
  while (at + 1 < n && y >= lines[at].y + lines[at].height)
    at++;
  section_around (lines, n, at, &first, &end);
  own = id != NULL && lines[at].section == from;
  if (!own && (kind == BANYAN_DRAG_DEVICE || lines[at].section == BANYAN_SECTION_DEVICES))
    return;
  drop->section = lines[at].section;
  drop->moves = own;
  /* A section with no rows in sight, folded or empty, takes it as a whole. */
  if (end == first + 1 || lines[first + 1].id == NULL)
    {
      drop->fits = !own;
      drop->into = (int) (end - 1);
      return;
    }
  next = lines[at].heading ? first + 1 : y < lines[at].y + lines[at].height / 2 ? at : at + 1;
  drop->before = next < end ? lines[next].id : NULL;
  drop->y = next < end ? lines[next].y : lines[end - 1].y + lines[end - 1].height;
  drop->fits = TRUE;
  if (own)
    /* Before itself, or right after: it is there. */
    drop->fits = g_strcmp0 (drop->before, id) != 0 && g_strcmp0 (lines[next - 1].id, id) != 0;
}
