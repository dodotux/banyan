/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

#include "banyan-widths.h"

G_BEGIN_DECLS

/* The ways to look at a folder, as they stand in the toolbar. The names are banyan_view_kind_name(). */
typedef enum
{
  BANYAN_VIEW_KIND_ICONS,
  BANYAN_VIEW_KIND_LIST,
  BANYAN_VIEW_KIND_COLUMNS,
  BANYAN_VIEW_KIND_GALLERY,
  BANYAN_N_VIEW_KINDS
} BanyanViewKind;

/* Where the user is in a view, enough to come back there. */
typedef struct
{
  GFile *root;    /* where the way begins; NULL: the view decides */
  GFile *dir;     /* the folder that is open */
  char *selected; /* the one file selected there; NULL: none, or several */
  gboolean selected_opens; /* and that is a folder, or a link that may lead to one: columns would open it */
  gboolean gone;      /* DIR is not there: to the history, that it was deleted */
  gboolean disk_gone; /* the disk of the last folder in sight is not connected, and the view says so */
  guint above;    /* the keys go to the files of the folder so many levels above DIR */
  BanyanViewKind seen_in;             /* the view the offsets are of: in another one they mean nothing */
  double offsets[BANYAN_COLUMNS_MAX]; /* how far each column is scrolled, that of ROOT first; the one listing of others */
  guint n_offsets;
} BanyanPlace;

/* What made a view show something else. */
typedef enum
{
  BANYAN_CHANGE_GO,      /* the user went there */
  BANYAN_CHANGE_WALK,    /* the user went through the files of a folder with the keys */
  BANYAN_CHANGE_ARRIVED, /* what the user went to before is read by now: a file waited for is selected */
  BANYAN_CHANGE_CAME,    /* the user went there, and only now it is known to be a folder; other things may be asked for by now */
  BANYAN_CHANGE_DISK,    /* the disk */
} BanyanChange;

BanyanPlace *banyan_place_new (GFile *root, GFile *dir, const char *selected);
BanyanPlace *banyan_place_copy (const BanyanPlace *self);
void banyan_place_free (BanyanPlace *self);
GFile *banyan_place_dup_active (const BanyanPlace *self);
GFile *banyan_place_dup_top (const BanyanPlace *self, GFile *now);
void banyan_place_move (BanyanPlace *self, GFile *from, GFile *to);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (BanyanPlace, banyan_place_free)

G_END_DECLS
