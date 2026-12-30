/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The thumbnails that are shown, one picture for each file and size, whoever holds it. Whoever shows a file holds its
 * thumbnail as long as it is in sight and no longer. The pictures nobody holds stay for the way back, KEPT_BYTES of
 * them, until the folder is left; all of them together never take more than MOST_BYTES: beyond that a file has the icon
 * of its type, until there is room again. So many fit since none is kept larger than its place on the screen: a window full of them takes less than
 * the window.
 *
 * A file that is to be shown in another size has the picture it had until the new one has come (banyan_thumb_stand_in()).
 * That one is held like any other until then, and counts: with two windows full of pictures the new ones may find no room,
 * and those before stay.
 *
 * A picture for one place on the screen (banyan_thumb_hold_once()) is of just the size of that, and larger than any
 * thumbnail if need be. It goes when nobody holds it; it counts beside the others, up to MOST_WITH_LARGE for all; and when there is no room for it whoever asked is told, and may ask for less.
 *
 * Files that pass by while a list is scrolled are not asked for: only when nothing new has come into sight for
 * REST_MSEC; but for the one the user looks at now. Where the thumbnails come from: banyan-thumb-queue.c. Nothing of all this is there before the first file
 * that may have one is in sight. The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no
 * interface.
 */
#include "banyan-thumbs.h"
#include "banyan-sharp.h"

#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <math.h>

#define MOST_BYTES (32 * 1024 * 1024)
/* With the pictures for one place, of which there may be two of 17 MiB on the largest screen, the next one being made before it is wanted. */
#define MOST_WITH_LARGE (48 * 1024 * 1024)
#define KEPT_BYTES (8 * 1024 * 1024)
#define REST_MSEC 100
/* A picture for one place has come, and was drawn since: what that took besides is given back to the system. */
#define TRIM_MSEC 400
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
  BanyanStamp stamp;
  gboolean first;
  gboolean once;        /* it is for one place, and goes with whoever holds it */
  GPtrArray *holds;     /* BanyanThumb */
  GdkTexture *texture;  /* NULL: not there yet, or there is none */
  gsize bytes;
  gsize refused;        /* it came and there was no room for so many bytes; 0: it was not refused */
  BanyanThumbAsk *ask;
  GList *waits;         /* its place in "waiting"; NULL: it was asked for */
  guint64 used;
} Picture;

struct _BanyanThumb
{
  Picture *picture;
  BanyanThumbCame came; /* NULL: it stands in for another one */
  gpointer data;
  BanyanThumb *before;  /* what is shown until the picture has come; NULL: nothing */
};

static BanyanThumbQueue *queue;
static BanyanThumbsWhere where = BANYAN_THUMBS_LOCAL;
static GHashTable *pictures; /* its key -> Picture */
static GQueue waiting;       /* Picture: to be asked for once nothing new comes into sight */
static guint rest_id;
static guint trim_id;
static gsize n_bytes, n_kept_bytes, n_once_bytes; /* of all of them, of those nobody holds, and of those for one place */
static guint n_refused;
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
  if (picture->once)
    n_once_bytes -= picture->bytes;
  if (picture->holds->len == 0)
    n_kept_bytes -= picture->bytes;
  n_refused -= picture->refused > 0;
  g_clear_object (&picture->texture);
  g_ptr_array_unref (picture->holds);
  g_object_unref (picture->file);
  g_free (picture->key);
  g_free (picture);
}

/* Whether MORE bytes are too many for those that are held; ONCE: they are of a picture for one place. */
static gboolean
is_too_much (gssize more, gboolean once)
{
  gssize all = (gssize) (n_bytes - n_kept_bytes) + more;

  return all > MOST_WITH_LARGE || (!once && all - (gssize) n_once_bytes > MOST_BYTES);
}

/* The one not looked at for the longest time goes first. */
static void
make_room (void)
{
  while (n_kept_bytes > 0 && (n_kept_bytes > KEPT_BYTES || is_too_much ((gssize) n_kept_bytes, FALSE)))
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

/* All of those a PNG may turn out to have. */
static gboolean
is_deep (GdkMemoryFormat format)
{
  return format == GDK_MEMORY_R16G16B16 || format == GDK_MEMORY_R16G16B16A16 || format == GDK_MEMORY_R16G16B16A16_PREMULTIPLIED;
}

/* In a thread. */
static GObject *
decode (GBytes *png, int side, gboolean once)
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
  if (side > WHOLE_SIDE && !once)
    scale = MIN (scale, side * sqrt (USUAL_SHAPE / (width * height)));
  if (scale < 1)
    {
      GdkTexture *scaled = scale_down (whole, scale);

      if (scaled == NULL)
        return NULL;
      g_object_unref (whole);
      whole = scaled;
    }
  /* What has 16 bits for a colour would take twice as much as is counted. */
  if (scale >= 1 && is_deep (gdk_texture_get_format (whole)))
    {
      GdkTexture *flat = scale_down (whole, 1);

      if (flat == NULL)
        return NULL;
      g_object_unref (whole);
      whole = flat;
    }
  /* A thumbnail is as large as those of its kind may be, unless the picture itself is smaller. */
  if (scale < 1 || longer == banyan_thumb_pixels (banyan_thumb_size_for (longer)) || (once && longer == side))
    g_object_set_qdata (G_OBJECT (whole), of_larger_quark (), GINT_TO_POINTER (TRUE));
  return (GObject *) g_steal_pointer (&whole);
}

/* It waits for its turn, and not for room any more. */
static void
picture_wait (Picture *picture)
{
  n_refused -= picture->refused > 0;
  picture->refused = 0;
  g_queue_push_tail (&waiting, picture);
  picture->waits = waiting.tail;
}

static void
picture_refuse (Picture *picture, gsize bytes)
{
  n_refused += picture->refused == 0;
  picture->refused = bytes;
  g_debug ("no room for '%s'", g_file_peek_path (picture->file));
}

/* How many bytes go with those that stand in for PICTURE, once it is there: with all who hold one it goes. */
static gsize
picture_replaces (Picture *picture)
{
  gsize bytes = 0;

  for (guint i = 0; i < picture->holds->len; i++)
    {
      BanyanThumb *before = ((BanyanThumb *) picture->holds->pdata[i])->before;
      guint n = 0;

      if (before == NULL)
        continue;
      for (guint k = 0; k < picture->holds->len; k++)
        {
          BanyanThumb *other = ((BanyanThumb *) picture->holds->pdata[k])->before;

          n += other != NULL && other->picture == before->picture;
        }
      if (n == before->picture->holds->len)
        bytes += before->picture->bytes / n;
    }
  return bytes;
}

static gboolean
trim (gpointer data)
{
  trim_id = 0;
#ifdef __GLIBC__
  malloc_trim (0);
#endif
  return G_SOURCE_REMOVE;
}

/* Whoever holds one for a place is told that it is there, or that there will be none. */
static void
picture_tell (GPtrArray *holds)
{
  for (guint i = 0; i < holds->len; i++)
    if (((BanyanThumb *) holds->pdata[i])->came != NULL)
      ((BanyanThumb *) holds->pdata[i])->came (((BanyanThumb *) holds->pdata[i])->data);
}

static void
picture_came (GObject *thumb, gpointer data)
{
  Picture *picture = data;
  g_autoptr (GPtrArray) holds = g_ptr_array_copy (picture->holds, NULL, NULL);
  gsize bytes;

  picture->ask = NULL;
  if (thumb == NULL)
    {
      if (picture->once)
        picture_tell (holds);
      return;
    }
  bytes = 4 * (gsize) gdk_texture_get_width (GDK_TEXTURE (thumb)) * (gsize) gdk_texture_get_height (GDK_TEXTURE (thumb));
  /* A window full of them was asked for before the first had come. The pane, which is first, has but a few. */
  if ((!picture->first || picture->once) && is_too_much ((gssize) bytes - (gssize) picture_replaces (picture), picture->once))
    {
      if (picture->once)
        {
          g_debug ("no room for %d of '%s'", picture->side, g_file_peek_path (picture->file));
          picture_tell (holds);
          return;
        }
      picture_refuse (picture, bytes);
      return;
    }
  picture->texture = GDK_TEXTURE (g_object_ref (thumb));
  picture->bytes = bytes;
  n_bytes += bytes;
  if (picture->once)
    n_once_bytes += bytes;
  for (guint i = 0; i < holds->len; i++)
    g_clear_pointer (&((BanyanThumb *) holds->pdata[i])->before, banyan_thumb_let_go);
  make_room ();
  if (picture->once)
    {
      g_clear_handle_id (&trim_id, g_source_remove);
      trim_id = g_timeout_add (TRIM_MSEC, trim, NULL);
    }
  g_debug ("thumbnail of '%s', %" G_GSIZE_FORMAT " KiB in all", g_file_peek_path (picture->file), n_bytes / 1024);
  /* They draw it later, and hold it until then. */
  picture_tell (holds);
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
  picture->ask = picture->once ? banyan_thumb_queue_ask_once (queue, picture->file, picture->side, picture_came, picture)
                               : banyan_thumb_queue_ask (queue, picture->file, picture->side, picture->first, picture_came, picture);
}

/* Those that found no room and have it now. */
static void
wait_for_refused (void)
{
  gssize more = 0;
  GHashTableIter iter;
  gpointer value;

  if (n_refused == 0)
    return;
  g_hash_table_iter_init (&iter, pictures);
  while (g_hash_table_iter_next (&iter, NULL, &value))
    {
      Picture *picture = value;

      if (picture->refused == 0 || is_too_much (more + (gssize) picture->refused - (gssize) picture_replaces (picture), FALSE))
        continue;
      more += (gssize) picture->refused;
      picture_wait (picture);
    }
}

static gboolean
ask_for_those_in_sight (gpointer data)
{
  rest_id = 0;
  wait_for_refused ();
  while (!g_queue_is_empty (&waiting))
    {
      Picture *picture = g_queue_peek_head (&waiting);

      if (picture->first || !is_too_much (1 - (gssize) picture_replaces (picture), FALSE))
        {
          picture_ask (picture);
          continue;
        }
      /* There is no use in making it. */
      g_queue_delete_link (&waiting, picture->waits);
      picture->waits = NULL;
      picture_refuse (picture, 1);
    }
  return G_SOURCE_REMOVE;
}

/* Once nothing new has come into sight for a while. */
static void
rest_anew (void)
{
  g_clear_handle_id (&rest_id, g_source_remove);
  rest_id = g_timeout_add (REST_MSEC, ask_for_those_in_sight, NULL);
}

static BanyanThumb *
picture_hold (Picture *picture, BanyanThumbCame came, gpointer data)
{
  BanyanThumb *self = g_new (BanyanThumb, 1);

  if (picture->holds->len == 0)
    n_kept_bytes -= picture->bytes;
  *self = (BanyanThumb) { picture, came, data, NULL };
  g_ptr_array_add (picture->holds, self);
  return self;
}

/* The largest one of FILE that is in memory. */
static Picture *
picture_find (GFile *file, BanyanStamp stamp)
{
  Picture *best = NULL;
  GHashTableIter iter;
  gpointer value;

  if (pictures == NULL)
    return NULL;
  g_hash_table_iter_init (&iter, pictures);
  while (g_hash_table_iter_next (&iter, NULL, &value))
    {
      Picture *picture = value;

      if (picture->texture != NULL && banyan_stamp_equal (picture->stamp, stamp) && (best == NULL || picture->bytes > best->bytes)
          && g_file_equal (picture->file, file))
        best = picture;
    }
  return best;
}

static BanyanThumb *
thumb_hold (GFile *file, BanyanStamp stamp, int side, gboolean once, gboolean first, BanyanThumbCame came, gpointer data)
{
  g_autofree char *uri = NULL, *key = NULL;
  BanyanThumb *self;
  Picture *picture;

  if (where == BANYAN_THUMBS_NEVER)
    return NULL;
  uri = g_file_get_uri (file);
  key = g_strdup_printf ("%s%d %" G_GINT64_FORMAT " %" G_GINT64_FORMAT " %s", once ? "once " : "", side, stamp.modified, stamp.bytes, uri);
  if (pictures == NULL)
    pictures = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, picture_free);
  picture = g_hash_table_lookup (pictures, key);
  if (picture == NULL)
    {
      picture = g_new0 (Picture, 1);
      picture->key = g_steal_pointer (&key);
      picture->file = g_object_ref (file);
      picture->side = side;
      picture->once = once;
      picture->stamp = stamp;
      picture->holds = g_ptr_array_new ();
      g_hash_table_insert (pictures, picture->key, picture);
      picture_wait (picture);
      rest_anew ();
    }
  self = picture_hold (picture, came, data);
  picture->first = picture->first || first;
  if (first && picture->refused > 0)
    picture_wait (picture);
  if (first && picture->waits != NULL)
    picture_ask (picture);
  return self;
}

/* The thumbnail of FILE as it is by its STAMP, for a place where its longer side has so many PIXELS. CAME is told
 * when it is there; it may be there at once. FIRST: before all others, and now. NULL: no thumbnail is to be shown. */
BanyanThumb *
banyan_thumb_hold (GFile *file, BanyanStamp stamp, int pixels, gboolean first, BanyanThumbCame came, gpointer data)
{
  return thumb_hold (file, stamp, side_for (pixels), FALSE, first, came, data);
}

/* The same of a picture for one place, with a longer side of just so many PIXELS, BANYAN_PICTURE_SIDE at most. CAME is told as
 * well when there will be none: banyan_thumb_is_over(). */
BanyanThumb *
banyan_thumb_hold_once (GFile *file, BanyanStamp stamp, int pixels, BanyanThumbCame came, gpointer data)
{
  return thumb_hold (file, stamp, CLAMP (pixels, 1, BANYAN_PICTURE_SIDE), TRUE, TRUE, came, data);
}

/* Nothing more will come of it: it is there, or will not be. */
gboolean
banyan_thumb_is_over (BanyanThumb *self)
{
  return self->picture->texture != NULL || (self->picture->ask == NULL && self->picture->waits == NULL);
}

/* The file itself has no more pixels than TEXTURE, as far as one can tell. */
gboolean
banyan_thumb_is_whole (GdkTexture *texture)
{
  return g_object_get_qdata (G_OBJECT (texture), of_larger_quark ()) == NULL;
}

/* A thumbnail of FILE as it is by its STAMP, that is in memory now, the largest of them; NULL: none is. */
GdkTexture *
banyan_thumb_peek (GFile *file, BanyanStamp stamp)
{
  Picture *picture = where != BANYAN_THUMBS_NEVER ? picture_find (file, stamp) : NULL;

  return picture != NULL ? picture->texture : NULL;
}

/* Until the picture of SELF has come, that of BEFORE is shown, a hold on one of the same file as it is now, whose name may have
 * been another; SELF has it from now on. Without one (NULL) any other of the file that is in memory. TRUE: there is one. */
gboolean
banyan_thumb_stand_in (BanyanThumb *self, BanyanThumb *before)
{
  /* That may not have come itself. */
  if (before != NULL && before->picture->texture == NULL)
    {
      BanyanThumb *its = g_steal_pointer (&before->before);

      banyan_thumb_let_go (before);
      before = its;
    }
  if (before != NULL && (self->picture->texture != NULL || !banyan_stamp_equal (before->picture->stamp, self->picture->stamp)))
    g_clear_pointer (&before, banyan_thumb_let_go);
  if (before == NULL && self->picture->texture == NULL)
    {
      Picture *other = picture_find (self->picture->file, self->picture->stamp);

      if (other != NULL)
        before = picture_hold (other, NULL, NULL);
    }
  if (before != NULL)
    before->came = NULL;
  self->before = before;
  return before != NULL;
}

/* What is not there by then is not wanted any more. */
void
banyan_thumb_let_go (BanyanThumb *self)
{
  Picture *picture = self->picture;

  g_clear_pointer (&self->before, banyan_thumb_let_go);
  g_ptr_array_remove_fast (picture->holds, self);
  g_free (self);
  if (picture->holds->len > 0)
    return;
  n_kept_bytes += picture->bytes;
  picture->used = ++clock_;
  /* That was never in the way of others. */
  if (picture->texture == NULL)
    {
      g_hash_table_remove (pictures, picture->key);
      return;
    }
  if (picture->once)
    g_hash_table_remove (pictures, picture->key);
  else
    make_room ();
  if (n_refused > 0 && rest_id == 0)
    rest_anew ();
}

/* NULL: it is not there, yet or at all. */
GdkTexture *
banyan_thumb_get_texture (BanyanThumb *self)
{
  return self->picture->texture;
}

/* The same, or what stands in for it. */
GdkTexture *
banyan_thumb_get_shown (BanyanThumb *self)
{
  return self->picture->texture != NULL || self->before == NULL ? self->picture->texture : self->before->picture->texture;
}

/* Whether SELF is what is to be held now; FILE: one that was called something else has another thumbnail. */
gboolean
banyan_thumb_is_of (BanyanThumb *self, GFile *file, BanyanStamp stamp, int pixels)
{
  return where != BANYAN_THUMBS_NEVER && banyan_stamp_equal (self->picture->stamp, stamp) && self->picture->side == side_for (pixels) && g_file_equal (self->picture->file, file);
}

/* Where TEXTURE is drawn in BOX: in its middle, as large as it fits, but no larger than the picture itself. */
void
banyan_thumb_place (GdkTexture *texture, const graphene_rect_t *box, graphene_rect_t *place)
{
  float width = (float) gdk_texture_get_width (texture), height = (float) gdk_texture_get_height (texture);
  float scale = MIN (box->size.width / width, box->size.height / height);

  if (banyan_thumb_is_whole (texture))
    scale = MIN (1, scale);
  width = MAX (1, (float) (int) (width * scale + 0.5F));
  height = MAX (1, (float) (int) (height * scale + 0.5F));
  graphene_rect_init (place, box->origin.x + (float) (int) ((box->size.width - width) / 2),
                      box->origin.y + (float) (int) ((box->size.height - height) / 2), width, height);
}

/* Draws TEXTURE there, where a point has SCALE pixels, with a thin edge in COLOR; DRAWN is where it is then. */
void
banyan_thumb_draw (GdkTexture *texture, GtkSnapshot *snapshot, double scale, const GdkRGBA *color, const graphene_rect_t *box,
                   graphene_rect_t *drawn)
{
  GskRoundedRect edge;
  GdkRGBA faint = *color;

  banyan_thumb_place (texture, box, drawn);
  gsk_rounded_rect_init_from_rect (&edge, drawn, MIN (CORNER, MIN (drawn->size.width, drawn->size.height) / 2));
  faint.alpha *= EDGE_OPACITY;
  gtk_snapshot_push_rounded_clip (snapshot, &edge);
  banyan_sharp_append (snapshot, texture, drawn, scale);
  gtk_snapshot_pop (snapshot);
  gtk_snapshot_append_border (snapshot, &edge, (const float[]) { 1, 1, 1, 1 }, (const GdkRGBA[]) { faint, faint, faint, faint });
}

/* Of which files they are shown. Where none are to be whoever holds one lets go of it; those that had none may have one now. */
void
banyan_thumbs_set_where (BanyanThumbsWhere its)
{
  GHashTableIter iter;
  gpointer value;

  if (its == where)
    return;
  where = its;
  if (queue != NULL)
    banyan_thumb_queue_set_where (queue, where);
  if (where == BANYAN_THUMBS_NEVER || pictures == NULL)
    return;
  g_hash_table_iter_init (&iter, pictures);
  while (g_hash_table_iter_next (&iter, NULL, &value))
    {
      Picture *picture = value;

      if (picture->texture != NULL || picture->ask != NULL || picture->waits != NULL || picture->refused > 0)
        continue;
      picture_wait (picture);
      rest_anew ();
    }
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
  g_clear_handle_id (&trim_id, g_source_remove);
  g_clear_pointer (&pictures, g_hash_table_unref);
  g_clear_object (&queue);
}
