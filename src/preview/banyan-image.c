/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A picture out of a file, by libglycin: a program of its own in a sandbox reads the file and hands over the pixels, all of them.
 * What is kept is made to fit the place it is for, in a thread, so that a photo of 12 megapixels takes what the screen does and
 * not 48 MiB. A picture that is smaller than its place stays as it is.
 */
#include "banyan-image.h"

#include <cairo.h>
#include <glycin.h>

/* What cairo and GDK call their own four bytes: blue first on a small endian machine. */
#if G_BYTE_ORDER == G_LITTLE_ENDIAN
#define PIXELS GLY_MEMORY_SELECTION_B8G8R8A8_PREMULTIPLIED
#else
#define PIXELS GLY_MEMORY_SELECTION_A8R8G8B8_PREMULTIPLIED
#endif

/* A picture is made smaller by so many threads at most. */
#define MOST_THREADS 8
/* All of a picture is in memory once, 4 bytes for each pixel, and a file of a few kilobytes can say that it has any number of them. The
 * largest sensors of cameras and phones have as many. */
#define MOST_PIXELS G_GINT64_CONSTANT (200000000)

typedef struct
{
  int most_width; /* the place, in pixels of the screen */
  int most_height;
  GlyImage *image;
  GlyFrame *frame;
  int width; /* of the picture itself */
  int height;
} Loading;

static void
loading_free (gpointer data)
{
  Loading *loading = data;

  g_clear_object (&loading->image);
  g_clear_object (&loading->frame);
  g_free (loading);
}

/* Some rows of the picture that is made smaller. */
typedef struct
{
  const unsigned char *from;
  int width, height, stride;
  unsigned char *to;
  int to_width, to_height, to_stride;
  int first, n; /* the rows */
  gboolean failed;
} Part;

static gpointer
part_thread (gpointer data)
{
  Part *part = data;
  /* It is only read from. */
  cairo_surface_t *from = cairo_image_surface_create_for_data ((unsigned char *) part->from, CAIRO_FORMAT_ARGB32, part->width, part->height, part->stride);
  cairo_surface_t *to = cairo_image_surface_create_for_data (part->to + (gsize) part->first * (gsize) part->to_stride, CAIRO_FORMAT_ARGB32, part->to_width, part->n, part->to_stride);
  cairo_t *cr = cairo_create (to);

  cairo_translate (cr, 0, -part->first);
  cairo_scale (cr, (double) part->to_width / part->width, (double) part->to_height / part->height);
  cairo_set_source_surface (cr, from, 0, 0);
  cairo_pattern_set_filter (cairo_get_source (cr), CAIRO_FILTER_GOOD);
  /* Or its edges would be half transparent. */
  cairo_pattern_set_extend (cairo_get_source (cr), CAIRO_EXTEND_PAD);
  cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
  cairo_paint (cr);
  cairo_surface_flush (to);
  part->failed = cairo_status (cr) != CAIRO_STATUS_SUCCESS;
  cairo_destroy (cr);
  cairo_surface_destroy (from);
  cairo_surface_destroy (to);
  return NULL;
}

/* The whole picture, made to fit; by several threads, or it would take as long as to read it. */
static void
fit_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Loading *loading = data;
  int width = (int) gly_frame_get_width (loading->frame), height = (int) gly_frame_get_height (loading->frame);
  gsize stride = gly_frame_get_stride (loading->frame);
  GBytes *pixels = gly_frame_get_buf_bytes (loading->frame);
  double scale = MIN ((double) loading->most_width / width, (double) loading->most_height / height);
  Part parts[MOST_THREADS];
  GThread *threads[MOST_THREADS];
  int to_width, to_height, n, first = 0;
  gsize to_stride;
  guchar *made;
  gboolean failed = FALSE;
  g_autoptr (GBytes) bytes = NULL;

  if (width < 1 || height < 1 || stride < 4 * (gsize) width || stride > G_MAXINT || g_bytes_get_size (pixels) < stride * (gsize) height)
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "The picture is not as large as it is said to be");
      return;
    }
  if (scale >= 1)
    {
      /* Its own memory: the frame has that of the program that made it. */
      bytes = g_bytes_new (g_bytes_get_data (pixels, NULL), stride * (gsize) height);
      g_task_return_pointer (task, gdk_memory_texture_new (width, height, GDK_MEMORY_DEFAULT, bytes, stride), g_object_unref);
      return;
    }
  to_width = MAX (1, (int) (width * scale + 0.5));
  to_height = MAX (1, (int) (height * scale + 0.5));
  to_stride = 4 * (gsize) to_width;
  made = g_try_malloc (to_stride * (gsize) to_height);
  if (made == NULL)
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "The picture is too large");
      return;
    }
  n = MIN (CLAMP ((int) g_get_num_processors () / 2, 1, MOST_THREADS), to_height);
  for (int i = 0; i < n; i++)
    {
      int last = (int) ((gint64) to_height * (i + 1) / n);

      parts[i] = (Part) { g_bytes_get_data (pixels, NULL), width, height, (int) stride, made, to_width, to_height, (int) to_stride, first, last - first, FALSE };
      first = last;
      threads[i] = i + 1 < n ? g_thread_new ("fit", part_thread, &parts[i]) : NULL;
    }
  part_thread (&parts[n - 1]);
  for (int i = 0; i < n; i++)
    {
      if (threads[i] != NULL)
        g_thread_join (threads[i]);
      failed = failed || parts[i].failed;
    }
  bytes = g_bytes_new_take (made, to_stride * (gsize) to_height);
  if (failed)
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "The picture is too large");
  else
    g_task_return_pointer (task, gdk_memory_texture_new (to_width, to_height, GDK_MEMORY_DEFAULT, bytes, to_stride), g_object_unref);
}

/* It has no pixels of its own, and is made as large as its place. There are packed ones too. */
static gboolean
is_drawing (GlyImage *image)
{
  const char *type = gly_image_get_mime_type (image);

  return type != NULL && g_str_has_prefix (type, "image/svg+xml");
}

static void
frame_came (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GTask) task = data;
  Loading *loading = g_task_get_task_data (task);
  GError *error = NULL;

  loading->frame = gly_image_get_specific_frame_finish (GLY_IMAGE (source), result, &error);
  if (loading->frame == NULL)
    {
      g_task_return_error (task, error);
      return;
    }
  /* Of a drawing, how large it says it is counts. */
  if (!is_drawing (loading->image) || loading->width < 1 || loading->height < 1)
    {
      loading->width = (int) gly_frame_get_width (loading->frame);
      loading->height = (int) gly_frame_get_height (loading->frame);
    }
  g_task_run_in_thread (task, fit_thread);
}

static void
image_came (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GTask) task = data;
  Loading *loading = g_task_get_task_data (task);
  g_autoptr (GlyFrameRequest) request = gly_frame_request_new ();
  GError *error = NULL;

  loading->image = gly_loader_load_finish (GLY_LOADER (source), result, &error);
  if (loading->image == NULL)
    {
      g_task_return_error (task, error);
      return;
    }
  loading->width = (int) gly_image_get_width (loading->image);
  loading->height = (int) gly_image_get_height (loading->image);
  if ((gint64) loading->width * loading->height > MOST_PIXELS && !is_drawing (loading->image))
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "The picture has too many pixels");
      return;
    }
  gly_frame_request_set_scale (request, (guint32) loading->most_width, (guint32) loading->most_height);
  gly_image_get_specific_frame_async (loading->image, request, g_task_get_cancellable (task), frame_came, g_object_ref (task));
}

/* The picture in FILE, for a place of WIDTH by HEIGHT pixels of the screen. */
void
banyan_image_load (GFile *file, int width, int height, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data)
{
  GTask *task = g_task_new (NULL, cancellable, ready, data);
  g_autoptr (GlyLoader) loader = gly_loader_new (file);
  Loading *loading = g_new0 (Loading, 1);

  loading->most_width = MAX (1, width);
  loading->most_height = MAX (1, height);
  g_task_set_task_data (task, loading, loading_free);
  gly_loader_set_accepted_memory_formats (loader, PIXELS);
  gly_loader_load_async (loader, cancellable, image_came, task);
}

/* WIDTH and HEIGHT: how large the picture itself is, which may be more than what is returned has. */
GdkTexture *
banyan_image_load_finish (GAsyncResult *result, int *width, int *height, GError **error)
{
  Loading *loading = g_task_get_task_data (G_TASK (result));

  *width = loading->width;
  *height = loading->height;
  return g_task_propagate_pointer (G_TASK (result), error);
}
