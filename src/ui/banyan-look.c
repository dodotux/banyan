/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The sizes a file is drawn in. The fields of the list stand in the same places in every row and in the heading
 * above them, so where they are follows from the room alone: whoever draws one of them asks here.
 */
#include "banyan-look.h"

#include <string.h>

/* A name gets at least so much before another field does. */
#define NAME_MIN 160

BanyanLook *
banyan_look_new (BanyanLookKind kind)
{
  static const int own[BANYAN_N_FIELDS] = { [BANYAN_FIELD_MODIFIED] = 150, [BANYAN_FIELD_SIZE] = 76, [BANYAN_FIELD_TYPE] = 150 };
  BanyanLook *self = g_rc_box_new0 (BanyanLook);

  self->kind = kind;
  self->row_height = BANYAN_ROW_HEIGHT_MIN;
  memcpy (self->own, own, sizeof own);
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

/* The size of the icon in a row. Whole steps, as an icon is sharp only in the sizes it was drawn for. */
int
banyan_look_icon (const BanyanLook *self)
{
  return self->row_height < 27 ? 16 : self->row_height < 31 ? 20 : 24;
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
  for (guint i = 0; i < G_N_ELEMENTS (leaving) && name < NAME_MIN; i++)
    {
      name += widths[leaving[i]];
      widths[leaving[i]] = 0;
    }
  widths[BANYAN_FIELD_NAME] = MAX (0, name);
}
