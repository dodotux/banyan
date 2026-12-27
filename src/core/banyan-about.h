/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

#include "banyan-file.h"

G_BEGIN_DECLS

/* So many pictures of what is in a folder, or among several files, are named at most. */
#define BANYAN_ABOUT_PICTURES 4

/* What is told of what is selected. */
typedef struct
{
  guint n_files; /* how many files were asked about, and how many of them are folders */
  guint n_folders;
  guint64 bytes; /* of the files, all together */

  /* Of one file alone; a link is what it leads to. */
  GError *error; /* why nothing is known of it; NULL: something is */
  BanyanDetails details;
  gboolean is_folder;
  gboolean is_broken;  /* a link that leads nowhere: the details are its own, and only the icon is of use */
  char *target;        /* where a link leads, as it says itself; NULL: it is none */
  char *text;          /* the first lines of a text; NULL: it is none, or in letters nobody told us of */
  guint n_inside;      /* of a folder: how many files are listed there */
  gboolean more_inside; /* and there are more, not counted */

  GPtrArray *pictures; /* GFile: those that may have a thumbnail, the first ones by name in a folder */
  GArray *stamps;      /* BanyanStamp: which state of each */
} BanyanAbout;

/* ABOUT is of the last question alone, and gone after this. */
typedef void (*BanyanAboutFunc) (const BanyanAbout *about, gpointer data);

typedef struct _BanyanAsker BanyanAsker;

BanyanAsker *banyan_asker_new (BanyanAboutFunc func, gpointer data);
void banyan_asker_ask (BanyanAsker *self, GPtrArray *files, gboolean show_hidden);
void banyan_asker_stop (BanyanAsker *self);
void banyan_asker_free (BanyanAsker *self);

G_END_DECLS
