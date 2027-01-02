/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* How high a row may be: of the columns and of the sidebar, and of the list. */
#define BANYAN_ROW_HEIGHT_MIN 24
#define BANYAN_ROW_HEIGHT_MAX 32
#define BANYAN_LIST_ROW_HEIGHT_MAX 56

/* How large an icon may be in the grid of icons, and what is left between two of them. */
#define BANYAN_ICON_MIN 48
#define BANYAN_ICON_MAX 256
#define BANYAN_SPACING_MAX 48
/* And in the strip below a large picture. */
#define BANYAN_STRIP_ICON_MAX 128

/* What is told of a file in the list, from left to right. */
typedef enum
{
  BANYAN_FIELD_NAME,
  BANYAN_FIELD_MODIFIED,
  BANYAN_FIELD_SIZE,
  BANYAN_FIELD_TYPE,
  BANYAN_N_FIELDS
} BanyanField;

/* Between the edge of a field and its text. */
#define BANYAN_FIELD_PAD 10
/* How wide a field beside the name may be made. */
#define BANYAN_FIELD_MIN 56
#define BANYAN_FIELD_MAX 400
/* The name gets at least so much before another field does. */
#define BANYAN_FIELD_NAME_MIN 160

typedef enum
{
  BANYAN_LOOK_COLUMN, /* the icon, the name and a chevron after a folder */
  BANYAN_LOOK_LIST,   /* the icon and all the fields */
  BANYAN_LOOK_ICONS,  /* a large icon and the name below it */
  BANYAN_LOOK_STRIP,  /* the same, one beside the other in a single row */
} BanyanLookKind;

/* How the files of one listing look: one for all its cells, which hold it as long as they are there. */
typedef struct
{
  BanyanLookKind kind;
  int row_height; /* of a column and of the list */
  int icon_size; /* and these two in the grid of icons; the size in the strip too */
  int spacing;
  gboolean names; /* in the strip: they are shown */
  int wide; /* how wide an icon and its name are, which share the room; 0: not known, as wide as they are at least */
  gconstpointer renaming; /* the file whose name is being typed anew, and is not shown meanwhile; NULL: none */
  int own[BANYAN_N_FIELDS]; /* how wide each field is to be; that of the name is what is left */
} BanyanLook;

BanyanLook *banyan_look_new (BanyanLookKind kind);
BanyanLook *banyan_look_ref (BanyanLook *self);
void banyan_look_unref (BanyanLook *self);

int banyan_field_width (BanyanField field);
gboolean banyan_look_is_tile (const BanyanLook *self);
int banyan_look_icon (const BanyanLook *self);
gboolean banyan_look_thumb (const BanyanLook *self, int *width, int *height);
int banyan_look_emblem (const BanyanLook *self);
int banyan_look_zoom (BanyanLookKind kind, int now, int by);
int banyan_look_tile (const BanyanLook *self);
guint banyan_look_seen (const BanyanLook *self, int room);
void banyan_fields_fill (const int *own, int room, int *widths);

G_END_DECLS
