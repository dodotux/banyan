/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* The sizes a thumbnail is kept in: the longer side has so many pixels at most. */
typedef enum
{
  BANYAN_THUMB_NORMAL,   /* 128 */
  BANYAN_THUMB_LARGE,    /* 256 */
  BANYAN_THUMB_X_LARGE,  /* 512 */
  BANYAN_THUMB_XX_LARGE, /* 1024 */
  BANYAN_N_THUMB_SIZES
} BanyanThumbSize;

/* A PNG of 1024 by 1024 in 16 bits is no larger, compressed or not. */
#define BANYAN_THUMB_MOST_BYTES (8 * 1024 * 1024 + 64 * 1024)

BanyanThumbSize banyan_thumb_size_for (int pixels);
int banyan_thumb_pixels (BanyanThumbSize size);
char *banyan_thumb_path (const char *uri, BanyanThumbSize size);

GBytes *banyan_thumb_read (const char *uri, gint64 modified, gint64 bytes, BanyanThumbSize size);
GBytes *banyan_thumb_take (GBytes *made);
gboolean banyan_thumb_write (const char *uri, gint64 modified, gint64 bytes, BanyanThumbSize size, GBytes *png, GError **error);

G_END_DECLS
