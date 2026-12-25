/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The pictures of icons, one for each icon, size and scale, however many rows show it. There are never
 * more than MOST of them, and large ones never take more than MOST_BYTES: the one not asked for the longest
 * goes. A new icon theme starts afresh.
 */
#include "banyan-icons.h"

#define MOST 128
#define MOST_BYTES (8 * 1024 * 1024)

typedef struct
{
  GIcon *icon; /* owned, but not by the key of a lookup */
  int size;
  int scale;
  GtkTextDirection direction;
} Key;

typedef struct
{
  Key key;
  GtkIconPaintable *picture; /* NULL: the theme has no such icon */
  guint64 used;
} Picture;

static GHashTable *pictures; /* Key, inside its Picture -> Picture */
static gsize n_bytes;           /* of all of them */
static guint64 clock_;

static guint
key_hash (gconstpointer data)
{
  const Key *key = data;

  return g_icon_hash (key->icon) ^ (guint) key->size ^ ((guint) key->scale << 8) ^ ((guint) key->direction << 16);
}

static gboolean
key_equal (gconstpointer a, gconstpointer b)
{
  const Key *one = a, *other = b;

  return one->size == other->size && one->scale == other->scale && one->direction == other->direction
         && g_icon_equal (one->icon, other->icon);
}

/* What it takes once it is drawn. */
static gsize
key_bytes (const Key *key)
{
  gsize side = (gsize) key->size * (gsize) key->scale;

  return 4 * side * side;
}

static void
picture_free (gpointer data)
{
  Picture *picture = data;

  n_bytes -= key_bytes (&picture->key);
  g_object_unref (picture->key.icon);
  g_clear_object (&picture->picture);
  g_free (picture);
}

static void
theme_changed (GtkIconTheme *theme, gpointer data)
{
  g_hash_table_remove_all (pictures);
}

/* For one that takes so many BYTES. */
static void
make_room (gsize bytes)
{
  while (g_hash_table_size (pictures) > 0 && (g_hash_table_size (pictures) >= MOST || n_bytes + bytes > MOST_BYTES))
    {
      GHashTableIter iter;
      gpointer value;
      Picture *oldest = NULL;

      g_hash_table_iter_init (&iter, pictures);
      while (g_hash_table_iter_next (&iter, NULL, &value))
        if (oldest == NULL || ((Picture *) value)->used < oldest->used)
          oldest = value;
      g_hash_table_remove (pictures, &oldest->key);
    }
}

/* The picture of ICON at SIZE logical pixels for the screen WIDGET is on, or NULL when the theme has none
 * under any of its names. The caller owns a reference. */
GdkPaintable *
banyan_icons_get (GtkWidget *widget, GIcon *icon, int size)
{
  GtkIconTheme *theme = gtk_icon_theme_get_for_display (gtk_widget_get_display (widget));
  Key key = { icon, size, gtk_widget_get_scale_factor (widget), gtk_widget_get_direction (widget) };
  Picture *picture;

  if (pictures == NULL)
    {
      pictures = g_hash_table_new_full (key_hash, key_equal, NULL, picture_free);
      g_signal_connect (theme, "changed", G_CALLBACK (theme_changed), NULL);
    }
  picture = g_hash_table_lookup (pictures, &key);
  if (picture == NULL)
    {
      make_room (key_bytes (&key));
      n_bytes += key_bytes (&key);
      picture = g_new0 (Picture, 1);
      picture->key = key;
      g_object_ref (icon);
      if (gtk_icon_theme_has_gicon (theme, icon))
        picture->picture = gtk_icon_theme_lookup_by_gicon (theme, icon, key.size, key.scale, key.direction, 0);
      g_hash_table_insert (pictures, &picture->key, picture);
    }
  picture->used = ++clock_;
  return picture->picture != NULL ? GDK_PAINTABLE (g_object_ref (picture->picture)) : NULL;
}

/* Draws ICON with its corner at X, Y. An icon the theme does not have is left out. */
void
banyan_icons_draw (GtkWidget *widget, GtkSnapshot *snapshot, GIcon *icon, int size, int x, int y)
{
  g_autoptr (GdkPaintable) picture = banyan_icons_get (widget, icon, size);

  if (picture == NULL)
    return;
  gtk_snapshot_save (snapshot);
  gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) x, (float) y));
  gdk_paintable_snapshot (picture, snapshot, size, size);
  gtk_snapshot_restore (snapshot);
}

/* The same for a one-colour icon, in COLOR. */
void
banyan_icons_draw_symbolic (GtkWidget *widget, GtkSnapshot *snapshot, const char *name, int size,
                            int x, int y, const GdkRGBA *color)
{
  g_autoptr (GIcon) icon = g_themed_icon_new (name);
  g_autoptr (GdkPaintable) picture = banyan_icons_get (widget, icon, size);

  if (picture == NULL)
    return;
  gtk_snapshot_save (snapshot);
  gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) x, (float) y));
  gtk_symbolic_paintable_snapshot_symbolic (GTK_SYMBOLIC_PAINTABLE (picture), snapshot, size, size, color, 1);
  gtk_snapshot_restore (snapshot);
}
