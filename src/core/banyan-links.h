/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-sort.h"

G_BEGIN_DECLS

/* One link that is asked about, and the answer. */
typedef struct
{
  char *name;
  guint index; /* it was added as so manieth, from 0 */
  gboolean want_icon;

  enum
  {
    BANYAN_LINK_OPEN,   /* no answer yet */
    BANYAN_LINK_FOUND,  /* FACTS say what it is now, which may be no link any more */
    BANYAN_LINK_FAILED, /* it is not there, or cannot be looked at */
    BANYAN_LINK_LEFT,   /* not asked: its disk owes another answer; banyan_links_await() says when to try again */
  } state;
  BanyanFacts facts;
  gboolean icon_asked; /* ICON is all there is to know */
  GIcon *icon;
} BanyanLink;

typedef struct _BanyanWalk BanyanWalk;

/* Answers can be taken: called in the main context of whoever made the walk. */
typedef void (*BanyanWalkFunc) (gpointer data);

BanyanWalk *banyan_walk_new (GFile *dir, const BanyanOrder *order, BanyanWalkFunc func, gpointer data);
BanyanWalk *banyan_walk_ref (BanyanWalk *self);
void banyan_walk_drop (BanyanWalk *self);

void banyan_walk_add (BanyanWalk *self, const char *name, gboolean want_icon);
void banyan_walk_start (BanyanWalk *self);
void banyan_walk_wait (BanyanWalk *self, gint64 usec);
const BanyanLink *banyan_walk_take (BanyanWalk *self);
GPtrArray *banyan_walk_get_open (BanyanWalk *self);
gboolean banyan_walk_is_done (BanyanWalk *self);
gboolean banyan_walk_goes_on (BanyanWalk *self);
gboolean banyan_walk_hangs (BanyanWalk *self);
BanyanWalk *banyan_walk_split (BanyanWalk *self);
guint banyan_walk_get_time (BanyanWalk *self);

void banyan_links_await (BanyanWalkFunc func, gpointer data, guint since, gboolean left);
void banyan_links_await_no_more (gpointer data);

G_END_DECLS
