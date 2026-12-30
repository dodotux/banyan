/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-thumb-queue.h"

G_BEGIN_DECLS

/* A hold on the thumbnail of a file, one that is there or on its way. */
typedef struct _BanyanThumb BanyanThumb;
typedef void (*BanyanThumbCame) (gpointer data);

BanyanThumb *banyan_thumb_hold (GFile *file, BanyanStamp stamp, int pixels, gboolean first, BanyanThumbCame came, gpointer data);
BanyanThumb *banyan_thumb_hold_once (GFile *file, BanyanStamp stamp, int pixels, BanyanThumbCame came, gpointer data);
gboolean banyan_thumb_is_over (BanyanThumb *self);
gboolean banyan_thumb_is_whole (GdkTexture *texture);
GdkTexture *banyan_thumb_peek (GFile *file, BanyanStamp stamp);
gboolean banyan_thumb_stand_in (BanyanThumb *self, BanyanThumb *before);
void banyan_thumb_let_go (BanyanThumb *self);
GdkTexture *banyan_thumb_get_texture (BanyanThumb *self);
GdkTexture *banyan_thumb_get_shown (BanyanThumb *self);
gboolean banyan_thumb_is_of (BanyanThumb *self, GFile *file, BanyanStamp stamp, int pixels);
void banyan_thumb_place (GdkTexture *texture, const graphene_rect_t *box, graphene_rect_t *place);
void banyan_thumb_draw (GdkTexture *texture, GtkSnapshot *snapshot, double scale, const GdkRGBA *color, const graphene_rect_t *box,
                        graphene_rect_t *drawn);

void banyan_thumbs_set_where (BanyanThumbsWhere where);
void banyan_thumbs_forget (void);
void banyan_thumbs_finish (void);

G_END_DECLS
