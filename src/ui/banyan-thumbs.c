/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The thumbnails that are shown, one picture for each file and size, whoever holds it. Whoever shows a file holds its
 * thumbnail as long as it is in sight and no longer. The pictures nobody holds stay for the way back, KEPT_BYTES of
 * them, until the folder is left; all of them together never take more than MOST_BYTES: beyond that a file has the icon
 * of its type. So many fit since none is kept larger than its place on the screen: a window full of them takes less than
 * the window.
 *
 * Files that pass by while a list is scrolled are not asked for: only when nothing new has come into sight for
 * REST_MSEC; but for the one the user looks at now. Where the thumbnails come from: banyan-thumb-queue.c. Nothing of all this is there before the first file
 * that may have one is in sight. The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no
 * interface.
 */
#include "banyan-thumbs.h"

#include <math.h>

#define MOST_BYTES (32 * 1024 * 1024)
#define KEPT_BYTES (8 * 1024 * 1024)
#define REST_MSEC 100
/* Up to this side a picture is kept as it is among the thumbnails of all programs, a larger one is made to fit in steps. */
#define WHOLE_SIDE 256
#define SIDE_STEP 64
/* The height of most photos, beside their width. */
#define USUAL_SHAPE 0.75
#define CORNER 3
#define EDGE_OPACITY 0.18F

typedef struct
{
  char *key;
  GFile *file;
  int side;             /* the longer one, at most */
  gint64 modified;
  gboolean first;
  GPtrArray *holds;     /* BanyanThumb */
  GdkTexture *texture;  /* NULL: not there yet, or there is none */
  gsize bytes;
  BanyanThumbAsk *ask;
  GList *waits;         /* its place in "waiting"; NULL: it was asked for */
  guint64 used;
} Picture;

struct _BanyanThumb
{
  Picture *picture;
  int pixels;
  BanyanThumbCame came;
  gpointer data;
};

static BanyanThumbQueue *queue;
static BanyanThumbsWhere where = BANYAN_THUMBS_LOCAL;
static GHashTable *pictures; /* its key -> Picture */
static GQueue waiting;       /* Picture: to be asked for once nothing new comes into sight */
static guint rest_id;
static gsize n_bytes, n_kept_bytes; /* of all of them, and of those nobody holds */
static guint64 clock_;

static void
picture_free (gpointer data)
{
  Picture *picture = data;

  if (picture->ask != NULL)
    banyan_thumb_ask_drop (picture->ask);
  if (picture->waits != NULL)
    g_queue_delete_link (&waiting, picture->waits);
  n_bytes -= picture->bytes;
  if (picture->holds->len == 0)
    n_kept_bytes -= picture->bytes;
  g_clear_object (&picture->texture);
  g_ptr_array_unref (picture->holds);
  g_object_unref (picture->file);
  g_free (picture->key);
  g_free (picture);
}

/* The one not looked at for the longest time goes first. */
static void
make_room (void)
{
  while (n_kept_bytes > 0 && (n_kept_bytes > KEPT_BYTES || n_bytes > MOST_BYTES))
    {
      GHashTableIter iter;
      gpointer value;
      Picture *oldest = NULL;

      g_hash_table_iter_init (&iter, pictures);
      while (g_hash_table_iter_next (&iter, NULL, &value))
        if (((Picture *) value)->holds->len == 0 && (oldest == NULL || ((Picture *) value)->used < oldest->used))
          oldest = value;
      g_hash_table_remove (pictures, oldest->key);
    }
}

/* What a picture is to be made for that is shown with so many PIXELS. */
static int
side_for (int pixels)
{
  int side = banyan_thumb_pixels (banyan_thumb_size_for (pixels));

  return side <= WHOLE_SIDE ? side : MIN (side, (pixels + SIDE_STEP - 1) / SIDE_STEP * SIDE_STEP);
}

/* WHOLE so much smaller; NULL: there is no memory for that. */
static GdkTexture *
scale_down (GdkTexture *whole, double scale)
{
  int width = gdk_texture_get_width (whole), height = gdk_texture_get_height (whole);
  cairo_surface_t *from = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, width, height);
  cairo_surface_t *to = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, MAX (1, (int) (width * scale + 0.5)), MAX (1, (int) (height * scale + 0.5)));
  cairo_t *cr = cairo_create (to);
  g_autoptr (GBytes) bytes = NULL;
  gsize stride = (gsize) cairo_image_surface_get_stride (to);

  if (cairo_surface_status (from) != CAIRO_STATUS_SUCCESS || cairo_status (cr) != CAIRO_STATUS_SUCCESS)
    {
      cairo_destroy (cr);
      cairo_surface_destroy (from);
      cairo_surface_destroy (to);
      return NULL;
    }
  gdk_texture_download (whole, cairo_image_surface_get_data (from), (gsize) cairo_image_surface_get_stride (from));
  cairo_surface_mark_dirty (from);
  width = cairo_image_surface_get_width (to);
  height = cairo_image_surface_get_height (to);
  cairo_scale (cr, (double) width / cairo_image_surface_get_width (from), (double) height / cairo_image_surface_get_height (from));
  cairo_set_source_surface (cr, from, 0, 0);
  cairo_pattern_set_filter (cairo_get_source (cr), CAIRO_FILTER_GOOD);
  /* Or its edges would be half transparent. */
  cairo_pattern_set_extend (cairo_get_source (cr), CAIRO_EXTEND_PAD);
  cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
  cairo_paint (cr);
  cairo_destroy (cr);
  cairo_surface_destroy (from);
  cairo_surface_flush (to);
  bytes = g_bytes_new_with_free_func (cairo_image_surface_get_data (to), stride * (gsize) height, (GDestroyNotify) cairo_surface_destroy, to);
  return gdk_memory_texture_new (width, height, GDK_MEMORY_DEFAULT, bytes, stride);
}

/* On a texture: the picture it is of is larger, as far as one can tell. It may be drawn larger than it is, if not as sharp,
 * until a better one comes. */
G_DEFINE_QUARK (banyan-thumb-of-larger, of_larger)

/* In a thread. */
static GObject *
decode (GBytes *png, int side)
{
  g_autoptr (GdkTexture) whole = gdk_texture_new_from_bytes (png, NULL);
  double width, height, scale;
  int longer;

  if (whole == NULL)
    return NULL;
  width = gdk_texture_get_width (whole);
  height = gdk_texture_get_height (whole);
  longer = (int) MAX (width, height);
  scale = (double) side / longer;
  /* The place for a large one is wider than high, and a square does not fill it. */
  if (side > WHOLE_SIDE)
    scale = MIN (scale, side * sqrt (USUAL_SHAPE / (width * height)));
  if (scale < 1)
    {
      GdkTexture *scaled = scale_down (whole, scale);

      if (scaled == NULL)
        return NULL;
      g_object_unref (whole);
      whole = scaled;
    }
  /* A thumbnail is as large as those of its kind may be, unless the picture itself is smaller. */
  if (scale < 1 || longer == banyan_thumb_pixels (banyan_thumb_size_for (longer)))
    g_object_set_qdata (G_OBJECT (whole), of_larger_quark (), GINT_TO_POINTER (TRUE));
  return (GObject *) g_steal_pointer (&whole);
}

static void
picture_came (GObject *thumb, gpointer data)
{
  Picture *picture = data;
  g_autoptr (GPtrArray) holds = g_ptr_array_copy (picture->holds, NULL, NULL);

  picture->ask = NULL;
  if (thumb == NULL)
    return;
  picture->texture = GDK_TEXTURE (g_object_ref (thumb));
  picture->bytes = 4 * (gsize) gdk_texture_get_width (picture->texture) * (gsize) gdk_texture_get_height (picture->texture);
  n_bytes += picture->bytes;
  make_room ();
  /* A window full of them was asked for before the first had come. The pane, which is first, has but a few. */
  if (n_bytes > MOST_BYTES && !picture->first)
    {
      n_bytes -= picture->bytes;
      picture->bytes = 0;
      g_clear_object (&picture->texture);
      return;
    }
  g_debug ("thumbnail of '%s', %" G_GSIZE_FORMAT " KiB in all", g_file_peek_path (picture->file), n_bytes / 1024);
  /* They draw it later, and hold it until then. */
  for (guint i = 0; i < holds->len; i++)
    ((BanyanThumb *) holds->pdata[i])->came (((BanyanThumb *) holds->pdata[i])->data);
}

static void
picture_ask (Picture *picture)
{
  if (queue == NULL)
    {
      queue = banyan_thumb_queue_new (decode);
      banyan_thumb_queue_set_where (queue, where);
    }
  g_queue_delete_link (&waiting, picture->waits);
  picture->waits = NULL;
  picture->ask = banyan_thumb_queue_ask (queue, picture->file, picture->side, picture->first, picture_came, picture);
}

static gboolean
ask_for_those_in_sight (gpointer data)
{
  rest_id = 0;
  while (!g_queue_is_empty (&waiting))
    picture_ask (g_queue_peek_head (&waiting));
  return G_SOURCE_REMOVE;
}

/* The thumbnail of FILE, as it was changed at MODIFIED, for a place where its longer side has so many PIXELS. CAME is told
 * when it is there; it may be there at once. FIRST: before all others, and now. NULL: no thumbnail is to be shown. */
BanyanThumb *
banyan_thumb_hold (GFile *file, gint64 modified, int pixels, gboolean first, BanyanThumbCame came, gpointer data)
{
  int side = side_for (pixels);
  g_autofree char *uri = NULL, *key = NULL;
  BanyanThumb *self;
  Picture *picture;

  if (where == BANYAN_THUMBS_NEVER)
    return NULL;
  uri = g_file_get_uri (file);
  key = g_strdup_printf ("%d %" G_GINT64_FORMAT " %s", side, modified, uri);
  if (pictures == NULL)
    pictures = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, picture_free);
  picture = g_hash_table_lookup (pictures, key);
  if (picture == NULL)
    {
      if (n_bytes - n_kept_bytes >= MOST_BYTES)
        return NULL;
      picture = g_new0 (Picture, 1);
      picture->key = g_steal_pointer (&key);
      picture->file = g_object_ref (file);
      picture->side = side;
      picture->modified = modified;
      picture->holds = g_ptr_array_new ();
      g_hash_table_insert (pictures, picture->key, picture);
      g_queue_push_tail (&waiting, picture);
      picture->waits = waiting.tail;
      g_clear_handle_id (&rest_id, g_source_remove);
      rest_id = g_timeout_add (REST_MSEC, ask_for_those_in_sight, NULL);
    }
  else if (picture->holds->len == 0)
    n_kept_bytes -= picture->bytes;
  self = g_new (BanyanThumb, 1);
  *self = (BanyanThumb) { picture, pixels, came, data };
  g_ptr_array_add (picture->holds, self);
  picture->first = picture->first || first;
  if (first && picture->waits != NULL)
    picture_ask (picture);
  return self;
}

/* A thumbnail of FILE, as it was changed at MODIFIED, that is in memory now, the largest of them; NULL: none is. */
GdkTexture *
banyan_thumb_peek (GFile *file, gint64 modified)
{
  GdkTexture *best = NULL;
  gsize bytes = 0;
  GHashTableIter iter;
  gpointer value;

  if (pictures == NULL || where == BANYAN_THUMBS_NEVER)
    return NULL;
  g_hash_table_iter_init (&iter, pictures);
  while (g_hash_table_iter_next (&iter, NULL, &value))
    {
      Picture *picture = value;

      if (picture->texture != NULL && picture->bytes > bytes && picture->modified == modified && g_file_equal (picture->file, file))
        {
          best = picture->texture;
          bytes = picture->bytes;
        }
    }
  return best;
}

/* What is not there by then is not wanted any more. */
void
banyan_thumb_let_go (BanyanThumb *self)
{
  Picture *picture = self->picture;

  g_ptr_array_remove_fast (picture->holds, self);
  g_free (self);
  if (picture->holds->len > 0)
    return;
  n_kept_bytes += picture->bytes;
  picture->used = ++clock_;
  if (picture->texture == NULL)
    g_hash_table_remove (pictures, picture->key);
  else
    make_room ();
}

/* NULL: it is not there, yet or at all. */
GdkTexture *
banyan_thumb_get_texture (BanyanThumb *self)
{
  return self->picture->texture;
}

gboolean
banyan_thumb_is_of (BanyanThumb *self, gint64 modified, int pixels)
{
  return self->picture->modified == modified && self->picture->side == side_for (pixels);
}

/* Where TEXTURE is drawn in BOX: in its middle, as large as it fits, but no larger than the picture itself. */
void
banyan_thumb_place (GdkTexture *texture, const graphene_rect_t *box, graphene_rect_t *place)
{
  float width = (float) gdk_texture_get_width (texture), height = (float) gdk_texture_get_height (texture);
  float scale = MIN (box->size.width / width, box->size.height / height);

  if (g_object_get_qdata (G_OBJECT (texture), of_larger_quark ()) == NULL)
    scale = MIN (1, scale);
  width = MAX (1, (float) (int) (width * scale + 0.5F));
  height = MAX (1, (float) (int) (height * scale + 0.5F));
  graphene_rect_init (place, box->origin.x + (float) (int) ((box->size.width - width) / 2),
                      box->origin.y + (float) (int) ((box->size.height - height) / 2), width, height);
}

/* Draws TEXTURE there, with a thin edge in COLOR; DRAWN is where it is then. */
void
banyan_thumb_draw (GdkTexture *texture, GtkSnapshot *snapshot, const GdkRGBA *color, const graphene_rect_t *box,
                   graphene_rect_t *drawn)
{
  GskRoundedRect edge;
  GdkRGBA faint = *color;

  banyan_thumb_place (texture, box, drawn);
  gsk_rounded_rect_init_from_rect (&edge, drawn, MIN (CORNER, MIN (drawn->size.width, drawn->size.height) / 2));
  faint.alpha *= EDGE_OPACITY;
  gtk_snapshot_push_rounded_clip (snapshot, &edge);
  gtk_snapshot_append_scaled_texture (snapshot, texture, GSK_SCALING_FILTER_TRILINEAR, drawn);
  gtk_snapshot_pop (snapshot);
  gtk_snapshot_append_border (snapshot, &edge, (const float[]) { 1, 1, 1, 1 }, (const GdkRGBA[]) { faint, faint, faint, faint });
}

/* Of which files they are shown. Whoever holds one lets go of it and holds it anew. */
void
banyan_thumbs_set_where (BanyanThumbsWhere its)
{
  where = its;
  if (queue != NULL)
    banyan_thumb_queue_set_where (queue, where);
}

/* The folder is left: those nobody holds go. */
void
banyan_thumbs_forget (void)
{
  GHashTableIter iter;
  gpointer value;

  if (pictures == NULL || n_kept_bytes == 0)
    return;
  g_hash_table_iter_init (&iter, pictures);
  while (g_hash_table_iter_next (&iter, NULL, &value))
    if (((Picture *) value)->holds->len == 0)
      g_hash_table_iter_remove (&iter);
  g_debug ("thumbnails forgotten, %" G_GSIZE_FORMAT " KiB in all", n_bytes / 1024);
}

/* Banyan ends, and what is still being made with it. */
void
banyan_thumbs_finish (void)
{
  g_clear_handle_id (&rest_id, g_source_remove);
  g_clear_pointer (&pictures, g_hash_table_unref);
  g_clear_object (&queue);
}
