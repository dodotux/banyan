/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-provider.h"

G_BEGIN_DECLS

/* Around the pages, and between them. */
#define BANYAN_PAGES_MARGIN 16
#define BANYAN_PAGES_GAP 12

#define BANYAN_TYPE_PAGES (banyan_pages_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPages, banyan_pages, BANYAN, PAGES, GtkWidget)

GtkWidget *banyan_pages_new (BanyanProvider *provider);
void banyan_pages_put (BanyanPages *self, guint number, GdkTexture *texture);
void banyan_pages_put_bad (BanyanPages *self, guint number);
void banyan_pages_set_whole (BanyanPages *self, gboolean whole);
guint banyan_pages_get_page (BanyanPages *self);
void banyan_pages_turn (BanyanPages *self, int by);
void banyan_pages_scroll (BanyanPages *self, double by);
void banyan_pages_go_to_end (BanyanPages *self, gboolean last);

GdkTexture *banyan_pages_texture_new (const BanyanPage *page);
void banyan_pages_fit (double shape, int width, int height, gboolean whole, double scale, int *pixels_wide, int *pixels_high);

G_END_DECLS
