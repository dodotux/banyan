/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The sizes a file is drawn in. The fields of the list stand in the same places in every row and in the heading
 * above them, so where they are follows from the room alone: whoever draws one of them asks here.
 */
#include "banyan-look.h"

#include <string.h>

static const int usual[BANYAN_N_FIELDS] = { [BANYAN_FIELD_MODIFIED] = 150, [BANYAN_FIELD_SIZE] = 88, [BANYAN_FIELD_TYPE] = 150 };

/* What a thumbnail may be wider than a large icon, for most pictures are. */
#define THUMB_WIDER 28
/* Beside a large icon, for the words below it: most names of folders fit below the smallest. */
#define TILE_SIDES 32
/* In the strip nothing shares the room that is left: a thumbnail and a little beside it. */
#define STRIP_SIDES (THUMB_WIDER + 16)

/* As it is until the user drags its edge. */
int
banyan_field_width (BanyanField field)
{
  return usual[field];
}

BanyanLook *
banyan_look_new (BanyanLookKind kind)
{
  BanyanLook *self = g_rc_box_new0 (BanyanLook);

  self->kind = kind;
  self->row_height = BANYAN_ROW_HEIGHT_MIN;
  self->icon_size = 64;
  self->names = TRUE;
  memcpy (self->own, usual, sizeof usual);
  return self;
}

BanyanLook *
banyan_look_ref (BanyanLook *self)
{
  return g_rc_box_acquire (self);
}

void
banyan_look_unref (BanyanLook *self)
{
  g_rc_box_release (self);
}

/* In a smaller place nobody would know a picture again. */
#define THUMB_MIN 32
/* At this size nobody misses the sign of a link. */
#define EMBLEM_MAX 48

/* The icon is large, and the name below it. */
gboolean
banyan_look_is_tile (const BanyanLook *self)
{
  return self->kind == BANYAN_LOOK_ICONS || self->kind == BANYAN_LOOK_STRIP;
}

/* The size of the icon. In a row whole steps, as a small icon is sharp only in the sizes it was drawn for. */
int
banyan_look_icon (const BanyanLook *self)
{
  if (banyan_look_is_tile (self))
    return self->icon_size;
  return self->row_height < 27 ? 16 : self->row_height < 31 ? 20 : self->row_height < 36 ? 24 : self->row_height < 54 ? 32 : 48;
}

/* The place a thumbnail has instead of the icon; FALSE: there are none in this look. The columns are for the way, and
 * have icons in any size. */
gboolean
banyan_look_thumb (const BanyanLook *self, int *width, int *height)
{
  int icon = banyan_look_icon (self);

  *height = icon;
  *width = banyan_look_is_tile (self) ? icon + THUMB_WIDER : icon;
  return self->kind != BANYAN_LOOK_COLUMN && icon >= THUMB_MIN;
}

/* The size of the sign of a link on it. */
int
banyan_look_emblem (const BanyanLook *self)
{
  int size = banyan_look_icon (self);

  return size >= THUMB_MIN ? MIN ((size / 3 + 2) / 4 * 4, EMBLEM_MAX) : size / 2;
}

/* The size after NOW by so many steps, less than 0: a smaller one; as far as there are any. Of the icons or, in the other
 * looks, of a row; there each step has another icon (banyan_look_icon()). */
int
banyan_look_zoom (BanyanLookKind kind, int now, int by)
{
  static const int icons[] = { BANYAN_ICON_MIN, 64, 96, 128, 160, 192, BANYAN_ICON_MAX };
  static const int rows[] = { BANYAN_ROW_HEIGHT_MIN, 28, BANYAN_ROW_HEIGHT_MAX, 40, BANYAN_LIST_ROW_HEIGHT_MAX };
  const int *steps = kind == BANYAN_LOOK_ICONS || kind == BANYAN_LOOK_STRIP ? icons : rows;
  int n = kind == BANYAN_LOOK_ICONS   ? G_N_ELEMENTS (icons)
          : kind == BANYAN_LOOK_STRIP ? 4
          : kind == BANYAN_LOOK_LIST  ? G_N_ELEMENTS (rows)
                                      : 3,
      at = 0;

  now = MIN (now, steps[n - 1]);
  if (by == 0)
    return now;
  /* The first step that is not smaller, or for the way up that is larger. */
  while (at < n && (by > 0 ? steps[at] <= now : steps[at] < now))
    at++;
  at += by > 0 ? by - 1 : by;
  return steps[CLAMP (at, 0, n - 1)];
}

/* How wide a large icon is with the words below it, at least. */
int
banyan_look_tile (const BanyanLook *self)
{
  return self->icon_size + (self->kind == BANYAN_LOOK_STRIP ? STRIP_SIDES : TILE_SIDES);
}

/* How many of them stand side by side where there is so much ROOM. */
guint
banyan_look_seen (const BanyanLook *self, int room)
{
  return (guint) MAX (1, room / (banyan_look_tile (self) + self->spacing));
}

/* How wide each field is where there is so much ROOM; 0: it is not shown. The type goes first when the name has
 * too little, then the time, then the size. */
void
banyan_fields_fill (const int *own, int room, int *widths)
{
  static const BanyanField leaving[] = { BANYAN_FIELD_TYPE, BANYAN_FIELD_MODIFIED, BANYAN_FIELD_SIZE };
  int name = room;

  for (int i = BANYAN_FIELD_NAME + 1; i < BANYAN_N_FIELDS; i++)
    {
      widths[i] = own[i];
      name -= own[i];
    }
  for (guint i = 0; i < G_N_ELEMENTS (leaving) && name < BANYAN_FIELD_NAME_MIN; i++)
    {
      name += widths[leaving[i]];
      widths[leaving[i]] = 0;
    }
  widths[BANYAN_FIELD_NAME] = MAX (0, name);
}
