/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The pages of a PDF file as pictures, drawn by poppler.
 *
 *   dodo-preview-pdf FILE                          a preview plugin (docs/interface.md, org.dodotux.PreviewProvider1): it answers on
 *                                                  the socket it has as descriptor 3, and ends with that
 *   dodo-preview-pdf --thumbnail FILE OUTPUT SIZE  a thumbnailer: a PNG of the first page, its longer side of SIZE pixels
 *
 * Exit status: 0 done, 1 not a document that can be read, 2 a wrong call.
 *
 * FILE may be anything. What is wrong with it ends the program and no more: it runs for one file, and Banyan has it in a sandbox. So it has no
 * net, no bus of the user and nothing to write to, and needs none of them.
 */
#define _GNU_SOURCE /* memfd_create() */
#include <fcntl.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

#include <gio/gio.h>
#include <png.h>
#include <poppler.h>

#define CHANNEL 3
#define PATH "/org/dodotux/PreviewProvider"
#define SIDE_MAX 8192
#define THUMBNAIL_MAX 2560
/* Up to this side it is a thumbnail, which is kept. */
#define THUMBNAIL_KEPT 1024
#define MOST_SIZES 256
/* For those who run it as a thumbnailer and set no limits. */
#define MOST_MEMORY (1024UL * 1024 * 1024)
#define MOST_SECONDS 30
/* The size of a page that cannot be read: A4, in points. */
#define USUAL_WIDTH 595.0
#define USUAL_HEIGHT 842.0

typedef struct
{
  PopplerDocument *document; /* NULL: it is not open */
  const char *path;
  GMainLoop *loop;
} Provider;

static PopplerDocument *
document_open (const char *path, GError **error)
{
  g_autoptr (GFile) file = g_file_new_for_path (path);
  g_autofree char *uri = g_file_get_uri (file);

  return poppler_document_new_from_file (uri, NULL, error);
}

/* As the page is seen: turned, and without what is cut off. */
static void
page_get_size (PopplerPage *page, double *width, double *height)
{
  *width = *height = 0;
  if (page != NULL)
    poppler_page_get_size (page, width, height);
  if (!isfinite (*width) || !isfinite (*height) || *width <= 0 || *height <= 0)
    {
      *width = USUAL_WIDTH;
      *height = USUAL_HEIGHT;
    }
}

/* How large PAGE is in so many pixels at most. */
static void
page_fit (PopplerPage *page, int most_width, int most_height, int *width, int *height)
{
  double wide, high, scale;

  page_get_size (page, &wide, &high);
  scale = MIN (most_width / wide, most_height / high);
  *width = CLAMP ((int) (wide * scale + 0.5), 1, most_width);
  *height = CLAMP ((int) (high * scale + 0.5), 1, most_height);
}

/* On SURFACE, all of which it has, on white paper. */
static gboolean
page_draw (PopplerPage *page, cairo_surface_t *surface)
{
  cairo_t *cr = cairo_create (surface);
  double width, height;
  gboolean done;

  page_get_size (page, &width, &height);
  cairo_set_source_rgb (cr, 1, 1, 1);
  cairo_paint (cr);
  cairo_scale (cr, cairo_image_surface_get_width (surface) / width, cairo_image_surface_get_height (surface) / height);
  poppler_page_render (page, cr);
  done = cairo_status (cr) == CAIRO_STATUS_SUCCESS;
  cairo_destroy (cr);
  cairo_surface_flush (surface);
  return done;
}

/* The plugin */

/* PAGE in memory that nobody can change any more, or make smaller under the hand of who reads it; -1: it cannot be drawn. */
static int
page_seal (PopplerPage *page, int width, int height, gsize *stride)
{
  int fd = memfd_create ("page", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  cairo_surface_t *surface;
  gboolean done;
  guchar *pixels;
  gsize size;

  *stride = (gsize) cairo_format_stride_for_width (CAIRO_FORMAT_ARGB32, width);
  size = *stride * (gsize) height;
  if (fd < 0)
    return -1;
  pixels = ftruncate (fd, (off_t) size) == 0 ? mmap (NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
  if (pixels == MAP_FAILED)
    {
      close (fd);
      return -1;
    }
  surface = cairo_image_surface_create_for_data (pixels, CAIRO_FORMAT_ARGB32, width, height, (int) *stride);
  done = page_draw (page, surface);
  cairo_surface_destroy (surface);
  munmap (pixels, size);
  if (done && fcntl (fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL) == 0)
    return fd;
  close (fd);
  return -1;
}

static void
provider_open (Provider *self, GDBusMethodInvocation *invocation)
{
  g_autoptr (GError) error = NULL;
  GVariantBuilder info;
  int n = 0;

  g_variant_builder_init (&info, G_VARIANT_TYPE_VARDICT);
  if (self->document == NULL)
    self->document = document_open (self->path, &error);
  if (g_error_matches (error, POPPLER_ERROR, POPPLER_ERROR_ENCRYPTED))
    g_variant_builder_add (&info, "{sv}", "locked", g_variant_new_boolean (TRUE));
  else if (self->document == NULL || (n = poppler_document_get_n_pages (self->document)) < 1)
    {
      g_variant_builder_clear (&info);
      g_dbus_method_invocation_return_error_literal (invocation, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "no document that can be read");
      return;
    }
  g_dbus_method_invocation_return_value (invocation, g_variant_new ("(ua{sv})", (guint32) n, &info));
}

static void
provider_sizes (Provider *self, GVariant *parameters, GDBusMethodInvocation *invocation)
{
  guint32 n = (guint32) poppler_document_get_n_pages (self->document), first, count;
  GVariantBuilder sizes;

  g_variant_get (parameters, "(uu)", &first, &count);
  g_variant_builder_init (&sizes, G_VARIANT_TYPE ("a(dd)"));
  for (guint32 i = 0; i < MIN (count, MOST_SIZES) && first < n && i < n - first; i++)
    {
      g_autoptr (PopplerPage) page = poppler_document_get_page (self->document, (int) (first + i));
      double width, height;

      page_get_size (page, &width, &height);
      g_variant_builder_add (&sizes, "(dd)", width, height);
    }
  g_dbus_method_invocation_return_value (invocation, g_variant_new ("(a(dd))", &sizes));
}

static void
provider_render (Provider *self, GVariant *parameters, GDBusMethodInvocation *invocation)
{
  guint32 number, most_width, most_height;
  g_autoptr (PopplerPage) page = NULL;
  int fd = -1, width = 0, height = 0;
  gsize stride = 0;

  g_variant_get (parameters, "(uuu)", &number, &most_width, &most_height);
  if (number < (guint32) poppler_document_get_n_pages (self->document) && most_width > 0 && most_height > 0)
    page = poppler_document_get_page (self->document, (int) number);
  if (page != NULL)
    {
      page_fit (page, (int) MIN (most_width, SIDE_MAX), (int) MIN (most_height, SIDE_MAX), &width, &height);
      fd = page_seal (page, width, height, &stride);
    }
  if (fd < 0)
    {
      g_dbus_method_invocation_return_error_literal (invocation, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "no page that can be drawn");
      return;
    }
  {
    g_autoptr (GUnixFDList) fds = g_unix_fd_list_new_from_array (&fd, 1);

    g_dbus_method_invocation_return_value_with_unix_fd_list (
        invocation, g_variant_new ("(huuu)", 0, (guint32) width, (guint32) height, (guint32) stride), fds);
  }
}

static void
method_called (GDBusConnection *connection, const char *sender, const char *path, const char *interface, const char *method,
               GVariant *parameters, GDBusMethodInvocation *invocation, gpointer data)
{
  Provider *self = data;

  if (g_str_equal (method, "Open"))
    provider_open (self, invocation);
  else if (self->document == NULL)
    g_dbus_method_invocation_return_error_literal (invocation, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED, "no document is open");
  else if (g_str_equal (method, "Sizes"))
    provider_sizes (self, parameters, invocation);
  else
    provider_render (self, parameters, invocation);
}

static void
connection_closed (Provider *self)
{
  g_main_loop_quit (self->loop);
}

static int
provide (const char *path)
{
  static const GDBusInterfaceVTable functions = { method_called, NULL, NULL, { NULL } };
  g_autoptr (GError) error = NULL;
  g_autoptr (GSocket) socket = g_socket_new_from_fd (CHANNEL, &error);
  g_autoptr (GSocketConnection) stream = socket != NULL ? g_socket_connection_factory_create_connection (socket) : NULL;
  g_autoptr (GBytes) xml = g_resources_lookup_data ("/org/dodotux/PreviewProvider/org.dodotux.PreviewProvider1.xml", G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);
  g_autoptr (GDBusNodeInfo) node = g_dbus_node_info_new_for_xml (g_bytes_get_data (xml, NULL), NULL);
  g_autoptr (GDBusConnection) connection = NULL;
  Provider self = { NULL, path, NULL };

  if (stream != NULL)
    connection = g_dbus_connection_new_sync (G_IO_STREAM (stream), NULL,
                                             G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_DELAY_MESSAGE_PROCESSING,
                                             NULL, NULL, &error);
  if (connection == NULL)
    {
      g_printerr ("dodo-preview-pdf: nobody asks on descriptor %d: %s\n", CHANNEL, error->message);
      return 2;
    }
  self.loop = g_main_loop_new (NULL, FALSE);
  g_signal_connect_swapped (connection, "closed", G_CALLBACK (connection_closed), &self);
  g_dbus_connection_register_object (connection, PATH, node->interfaces[0], &functions, &self, NULL, NULL);
  g_dbus_connection_start_message_processing (connection);
  g_main_loop_run (self.loop);
  g_signal_handlers_disconnect_by_data (connection, &self);
  g_main_loop_unref (self.loop);
  g_clear_object (&self.document);
  return 0;
}

/* The thumbnailer */

static gboolean
png_write (cairo_surface_t *surface, const char *path)
{
  int width = cairo_image_surface_get_width (surface), height = cairo_image_surface_get_height (surface);
  png_structp png = png_create_write_struct (PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  png_infop info = png != NULL ? png_create_info_struct (png) : NULL;
  FILE *file = fopen (path, "wb");
  volatile gboolean done = FALSE;

  if (info != NULL && file != NULL && setjmp (png_jmpbuf (png)) == 0)
    {
      png_init_io (png, file);
      png_set_IHDR (png, info, (png_uint_32) width, (png_uint_32) height, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                    PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
      png_set_sRGB (png, info, PNG_sRGB_INTENT_PERCEPTUAL);
      /* Somebody waits for a large one, which is not kept. */
      if (MAX (width, height) > THUMBNAIL_KEPT)
        {
          png_set_compression_level (png, 0);
          png_set_filter (png, PNG_FILTER_TYPE_BASE, PNG_FILTER_NONE);
        }
      png_write_info (png, info);
#if G_BYTE_ORDER == G_LITTLE_ENDIAN
      png_set_bgr (png);
      png_set_filler (png, 0, PNG_FILLER_AFTER);
#else
      png_set_filler (png, 0, PNG_FILLER_BEFORE);
#endif
      for (int y = 0; y < height; y++)
        png_write_row (png, cairo_image_surface_get_data (surface) + (gsize) y * (gsize) cairo_image_surface_get_stride (surface));
      png_write_end (png, info);
      done = TRUE;
    }
  png_destroy_write_struct (&png, &info);
  return file != NULL && fclose (file) == 0 && done;
}

static void
set_limit (int what, rlim_t most)
{
  struct rlimit limit;

  if (getrlimit (what, &limit) != 0 || (limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur <= most))
    return;
  limit.rlim_cur = most;
  setrlimit (what, &limit);
}

static int
thumbnail (const char *path, const char *output, int size)
{
  g_autoptr (PopplerDocument) document = NULL;
  g_autoptr (PopplerPage) page = NULL;
  cairo_surface_t *surface;
  gboolean done;
  int width, height;

#ifndef __SANITIZE_ADDRESS__
  set_limit (RLIMIT_DATA, MOST_MEMORY);
#endif
  set_limit (RLIMIT_CPU, MOST_SECONDS);
  set_limit (RLIMIT_CORE, 0);
  document = document_open (path, NULL);
  page = document != NULL && poppler_document_get_n_pages (document) > 0 ? poppler_document_get_page (document, 0) : NULL;
  if (page == NULL)
    {
      g_printerr ("dodo-preview-pdf: no first page in this file\n");
      return 1;
    }
  page_fit (page, size, size, &width, &height);
  surface = cairo_image_surface_create (CAIRO_FORMAT_RGB24, width, height);
  done = page_draw (page, surface) && png_write (surface, output);
  cairo_surface_destroy (surface);
  if (!done)
    g_printerr ("dodo-preview-pdf: no thumbnail of this file\n");
  return done ? 0 : 1;
}

int
main (int argc, char **argv)
{
  char *end = NULL;
  gulong size = argc == 5 && g_str_equal (argv[1], "--thumbnail") ? strtoul (argv[4], &end, 10) : 0;

  if (argc == 2 && argv[1][0] != '-')
    return provide (argv[1]);
  if (size >= 1 && size <= THUMBNAIL_MAX && *end == '\0')
    return thumbnail (argv[2], argv[3], (int) size);
  g_printerr ("dodo-preview-pdf: usage: dodo-preview-pdf FILE, with a socket as descriptor %d\n"
              "                         dodo-preview-pdf --thumbnail FILE OUTPUT SIZE (1 to %d)\n",
              CHANNEL, THUMBNAIL_MAX);
  return 2;
}
