/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* A folder the user keeps at hand. */
typedef struct
{
  GFile *file;
  char *label; /* what the user calls it; NULL: by its own name */
} BanyanBookmark;

GPtrArray *banyan_bookmarks_parse (const char *text, gsize length);

/* What the user asks for. */
typedef enum
{
  BANYAN_BOOKMARK_PUT,  /* it is there; before another one, if one is given */
  BANYAN_BOOKMARK_LAST, /* it is the last */
  BANYAN_BOOKMARK_REMOVE,
} BanyanBookmarkEdit;

GBytes *banyan_bookmarks_edit (const char *text, gsize length, BanyanBookmarkEdit how, GFile *file, GFile *before);

#define BANYAN_TYPE_BOOKMARKS (banyan_bookmarks_get_type ())
G_DECLARE_FINAL_TYPE (BanyanBookmarks, banyan_bookmarks, BANYAN, BOOKMARKS, GObject)

BanyanBookmarks *banyan_bookmarks_new (const char *path);
void banyan_bookmarks_refresh (BanyanBookmarks *self);
GPtrArray *banyan_bookmarks_get (BanyanBookmarks *self);
gboolean banyan_bookmarks_known (BanyanBookmarks *self);

void banyan_bookmarks_add (BanyanBookmarks *self, GFile *file);
void banyan_bookmarks_move (BanyanBookmarks *self, GFile *file, GFile *before);
void banyan_bookmarks_remove (BanyanBookmarks *self, GFile *file);
void banyan_bookmarks_finish (BanyanBookmarks *self);

G_END_DECLS
