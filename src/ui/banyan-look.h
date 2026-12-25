/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* How high a row of a list may be. */
#define BANYAN_ROW_HEIGHT_MIN 24
#define BANYAN_ROW_HEIGHT_MAX 32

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
} BanyanLookKind;

/* How the files of one listing look: one for all its cells, which hold it as long as they are there. */
typedef struct
{
  BanyanLookKind kind;
  int row_height;
  int own[BANYAN_N_FIELDS]; /* how wide each field is to be; that of the name is what is left */
} BanyanLook;

BanyanLook *banyan_look_new (BanyanLookKind kind);
BanyanLook *banyan_look_ref (BanyanLook *self);
void banyan_look_unref (BanyanLook *self);

int banyan_field_width (BanyanField field);
int banyan_look_icon (const BanyanLook *self);
void banyan_fields_fill (const int *own, int room, int *widths);

G_END_DECLS
