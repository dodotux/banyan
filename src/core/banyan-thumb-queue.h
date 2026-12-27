/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-thumb-file.h"

G_BEGIN_DECLS

/* Of which files thumbnails are shown: of none, of those on the disks of this computer, of all. */
typedef enum
{
  BANYAN_THUMBS_NEVER,
  BANYAN_THUMBS_LOCAL,
  BANYAN_THUMBS_ALWAYS,
} BanyanThumbsWhere;

/* Makes of a PNG what is to be handed out, with a longer side of SIDE pixels at most, in a thread; ONCE: it is for one place, of just
 * that size. NULL: it cannot. */
typedef GObject *(*BanyanThumbDecode) (GBytes *png, int side, gboolean once);
/* THUMB is what was made of it; NULL: there is no thumbnail of that file. */
typedef void (*BanyanThumbFunc) (GObject *thumb, gpointer data);

typedef struct _BanyanThumbAsk BanyanThumbAsk;

#define BANYAN_TYPE_THUMB_QUEUE (banyan_thumb_queue_get_type ())
G_DECLARE_FINAL_TYPE (BanyanThumbQueue, banyan_thumb_queue, BANYAN, THUMB_QUEUE, GObject)

BanyanThumbQueue *banyan_thumb_queue_new (BanyanThumbDecode decode);
void banyan_thumb_queue_set_where (BanyanThumbQueue *self, BanyanThumbsWhere where);

BanyanThumbAsk *banyan_thumb_queue_ask (BanyanThumbQueue *self, GFile *file, int side, gboolean first,
                                        BanyanThumbFunc func, gpointer data);
BanyanThumbAsk *banyan_thumb_queue_ask_once (BanyanThumbQueue *self, GFile *file, int side, BanyanThumbFunc func, gpointer data);
void banyan_thumb_ask_drop (BanyanThumbAsk *ask);

G_END_DECLS
