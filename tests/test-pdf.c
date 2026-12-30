/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * dodo-preview-pdf (docs/interface.md, "Preview plugins" and "Thumbnails") on documents written here, whose pages have a colour in each
 * quarter: the thumbnail of the first page; as a plugin, spoken to on a socket as Banyan does, the number, the sizes and the
 * pages, turned and cut as the file says, in memory that cannot be changed any more; what is asked for and is not there; a document with a
 * password; and files that are damaged in every way a random number finds, which end it with 1 and never with a signal
 * or a word of the sanitizers.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <glib/gstdio.h>
#include <png.h>

#define PATH "/org/dodotux/PreviewProvider"
#define INTERFACE "org.dodotux.PreviewProvider1"

static char *dir, *in, *out;
static long peak_kb; /* of the last thumbnailer */

typedef struct
{
  int width; /* in points, of the paper */
  int height;
  int turned;       /* by so many degrees, with the clock */
  const char *more; /* what else the page says of itself */
} Page;

/* For "more": nothing is drawn on the page. */
static const char empty[] = " ";

/* The quarters of the paper, from left to right and downwards. */
static const guint8 quarters[][3] = { { 204, 51, 51 }, { 51, 204, 51 }, { 51, 51, 204 }, { 102, 102, 102 }, { 255, 255, 255 } /* the paper itself */ };

static void
add_object (GString *pdf, GArray *at, const char *what)
{
  gsize begins = pdf->len;

  g_array_append_val (at, begins);
  g_string_append_printf (pdf, "%u 0 obj\n%s\nendobj\n", at->len, what);
}

/* LOCKED: with a password nobody knows. */
static void
pdf_write (const Page *pages, guint n, gboolean locked)
{
  g_autoptr (GString) pdf = g_string_new ("%PDF-1.4\n"), kids = g_string_new (NULL);
  g_autoptr (GArray) at = g_array_new (FALSE, FALSE, sizeof (gsize));
  g_autofree char *tree = NULL;
  gsize begins;

  for (guint i = 0; i < n; i++)
    g_string_append_printf (kids, "%u 0 R ", 3 + 2 * i);
  add_object (pdf, at, "<< /Type /Catalog /Pages 2 0 R >>");
  tree = g_strdup_printf ("<< /Type /Pages /Count %u /Kids [ %s] >>", n, kids->str);
  add_object (pdf, at, tree);
  for (guint i = 0; i < n; i++)
    {
      const Page *page = &pages[i];
      double wide = page->width / 2.0, high = page->height / 2.0;
      g_autoptr (GString) draws = g_string_new (NULL);
      g_autofree char *says = NULL, *stream = NULL;

      for (int q = 0; q < 4 && page->more != empty; q++)
        g_string_append_printf (draws, "%.1f %.1f %.1f rg %.1f %.1f %.1f %.1f re f\n", quarters[q][0] / 255.0, quarters[q][1] / 255.0,
                                quarters[q][2] / 255.0, q % 2 * wide, q < 2 ? high : 0, wide, high);
      says = g_strdup_printf ("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %d %d] /Rotate %d %s /Contents %u 0 R >>", page->width,
                              page->height, page->turned, page->more != NULL ? page->more : "", 4 + 2 * i);
      add_object (pdf, at, says);
      stream = g_strdup_printf ("<< /Length %" G_GSIZE_FORMAT " >>\nstream\n%s\nendstream", draws->len, draws->str);
      add_object (pdf, at, stream);
    }
  if (locked)
    add_object (pdf, at,
                "<< /Filter /Standard /V 1 /R 2 /P -4 /O <000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f>"
                " /U <202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f> >>");
  begins = pdf->len;
  g_string_append_printf (pdf, "xref\n0 %u\n0000000000 65535 f \n", at->len + 1);
  for (guint i = 0; i < at->len; i++)
    g_string_append_printf (pdf, "%010" G_GSIZE_FORMAT " 00000 n \n", g_array_index (at, gsize, i));
  g_string_append_printf (pdf, "trailer\n<< /Size %u /Root 1 0 R /ID [<00> <00>]", at->len + 1);
  if (locked)
    g_string_append_printf (pdf, " /Encrypt %u 0 R", at->len);
  g_string_append_printf (pdf, " >>\nstartxref\n%" G_GSIZE_FORMAT "\n%%%%EOF\n", begins);
  g_assert_true (g_file_set_contents (in, pdf->str, (gssize) pdf->len, NULL));
}

/* The colour in the middle of quarter Q of a picture is that of the paper's quarter IS. */
static void
assert_color (const guint8 *color, guint is, guint q)
{
  for (int i = 0; i < 3; i++)
    if (ABS (color[i] - quarters[is][i]) > 3)
      g_error ("quarter %u is %d %d %d, not %d %d %d", q, color[0], color[1], color[2], quarters[is][0], quarters[is][1], quarters[is][2]);
}

/* As a thumbnailer */

static int
thumbnail (const char *size)
{
  const char *argv[] = { g_getenv ("PREVIEW_PDF"), "--thumbnail", in, out, size, NULL };
  g_autoptr (GError) error = NULL;
  struct rusage usage;
  int status;
  GPid pid;

  g_unlink (out);
  g_spawn_async (NULL, (char **) argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &pid, &error);
  g_assert_no_error (error);
  g_assert_cmpint (wait4 (pid, &status, 0, &usage), ==, pid);
  peak_kb = usage.ru_maxrss;
  if (!WIFEXITED (status))
    g_error ("the thumbnailer ended with signal %d", WTERMSIG (status));
  return WEXITSTATUS (status);
}

static void
assert_thumbnail (guint width, guint height, const char *order)
{
  png_image image = { .version = PNG_IMAGE_VERSION };
  g_autofree png_bytep pixels = NULL;

  g_assert_cmpint (png_image_begin_read_from_file (&image, out), !=, 0);
  image.format = PNG_FORMAT_RGB;
  pixels = g_malloc (PNG_IMAGE_SIZE (image));
  g_assert_cmpint (png_image_finish_read (&image, NULL, pixels, 0, NULL), !=, 0);
  g_assert_cmpuint (image.width, ==, width);
  g_assert_cmpuint (image.height, ==, height);
  for (guint q = 0; q < 4; q++)
    assert_color (pixels + 3 * ((height * (1 + q / 2 * 2) / 4) * width + width * (1 + q % 2 * 2) / 4), (guint) (order[q] - '0'), q);
}

static void
test_thumbnail (void)
{
  pdf_write ((const Page[]) { { 200, 300, 0, NULL }, { 100, 100, 0, NULL } }, 2, FALSE);
  g_assert_cmpint (thumbnail ("150"), ==, 0);
  assert_thumbnail (100, 150, "0123");
  /* A drawing has any size: a large one is not compressed, for somebody waits for it. */
  g_assert_cmpint (thumbnail ("2400"), ==, 0);
  assert_thumbnail (1600, 2400, "0123");
  pdf_write ((const Page[]) { { 200, 300, 90, NULL } }, 1, FALSE);
  g_assert_cmpint (thumbnail ("300"), ==, 0);
  assert_thumbnail (300, 200, "2031");
}

static void
test_refused (void)
{
  pdf_write ((const Page[]) { { 200, 300, 0, NULL } }, 1, FALSE);
  g_assert_cmpint (thumbnail ("0"), ==, 2);
  g_assert_cmpint (thumbnail ("2561"), ==, 2);
  g_assert_cmpint (thumbnail ("12x"), ==, 2);
  pdf_write ((const Page[]) { { 200, 300, 0, NULL } }, 1, TRUE);
  g_assert_cmpint (thumbnail ("128"), ==, 1);
  g_assert_true (g_file_set_contents (in, "no document", -1, NULL));
  g_assert_cmpint (thumbnail ("128"), ==, 1);
  g_unlink (in);
  g_assert_cmpint (thumbnail ("128"), ==, 1);
  g_assert_false (g_file_test (out, G_FILE_TEST_EXISTS));
}

static void
test_memory (void)
{
  pdf_write ((const Page[]) { { 595, 842, 0, NULL } }, 1, FALSE);
  g_assert_cmpint (thumbnail ("1024"), ==, 0);
  g_test_message ("%ld KiB at most", peak_kb);
#ifndef __SANITIZE_ADDRESS__
  g_assert_cmpint (peak_kb, <, 64 * 1024);
#endif
}

static void
test_damaged (void)
{
  g_autofree char *text = NULL;
  gsize length;
  guint n_made = 0;

  pdf_write ((const Page[]) { { 200, 300, 0, NULL }, { 100, 100, 0, NULL } }, 2, FALSE);
  g_assert_true (g_file_get_contents (in, &text, &length, NULL));
  for (guint round = 0; round < 200; round++)
    {
      g_autofree char *bad = g_memdup2 (text, length);
      int status;

      for (int i = g_test_rand_int_range (1, 12); i > 0; i--)
        bad[g_test_rand_int_range (0, (int) length)] = (char) g_test_rand_int_range (0, 256);
      g_assert_true (g_file_set_contents (in, bad, (gssize) (round % 4 == 0 ? (gsize) g_test_rand_int_range (1, (int) length) : length), NULL));
      status = thumbnail ("128");
      if (status > 1)
        g_error ("exit %d in round %u", status, round);
      n_made += status == 0;
    }
  g_test_message ("%u of 200 made", n_made);
  /* Both ends are met. */
  g_assert_cmpuint (n_made, >, 20);
  g_assert_cmpuint (n_made, <, 195);
}

/* As a plugin */

typedef struct
{
  GPid pid;
  GDBusConnection *connection;
} Plugin;

static void
move_channel (gpointer data)
{
  dup2 (GPOINTER_TO_INT (data), 3);
}

static Plugin
plugin_start (void)
{
  const char *argv[] = { g_getenv ("PREVIEW_PDF"), in, NULL };
  g_autofree char *guid = g_dbus_generate_guid ();
  g_autoptr (GError) error = NULL;
  g_autoptr (GSocket) socket = NULL;
  g_autoptr (GSocketConnection) stream = NULL;
  Plugin plugin;
  int ends[2];

  g_assert_cmpint (socketpair (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends), ==, 0);
  g_spawn_async (NULL, (char **) argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_LEAVE_DESCRIPTORS_OPEN, move_channel, GINT_TO_POINTER (ends[1]),
                 &plugin.pid, &error);
  g_assert_no_error (error);
  close (ends[1]);
  socket = g_socket_new_from_fd (ends[0], &error);
  g_assert_no_error (error);
  stream = g_socket_connection_factory_create_connection (socket);
  plugin.connection = g_dbus_connection_new_sync (G_IO_STREAM (stream), guid, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_SERVER, NULL, NULL, &error);
  g_assert_no_error (error);
  return plugin;
}

/* NULL: it refused. */
static GVariant *
ask (Plugin *plugin, const char *method, GVariant *parameters, const char *type, GUnixFDList **fds)
{
  g_autoptr (GError) error = NULL;
  GVariant *answer = g_dbus_connection_call_with_unix_fd_list_sync (plugin->connection, NULL, PATH, INTERFACE, method, parameters,
                                                                    G_VARIANT_TYPE (type), G_DBUS_CALL_FLAGS_NONE, 10000, NULL, fds, NULL, &error);

  if (answer == NULL && !g_dbus_error_is_remote_error (error))
    g_error ("%s: %s", method, error->message);
  return answer;
}

/* It ends by itself when nobody is there any more. */
static void
plugin_end (Plugin *plugin)
{
  int status;

  g_assert_true (g_dbus_connection_close_sync (plugin->connection, NULL, NULL));
  g_clear_object (&plugin->connection);
  for (int i = 0; waitpid (plugin->pid, &status, WNOHANG) == 0; i++)
    {
      g_assert_cmpint (i, <, 500);
      g_usleep (10000);
    }
  g_assert_true (WIFEXITED (status));
  g_assert_cmpint (WEXITSTATUS (status), ==, 0);
}

static guint
open_document (Plugin *plugin, gboolean *locked)
{
  g_autoptr (GVariant) answer = ask (plugin, "Open", g_variant_new ("(s)", "application/pdf"), "(ua{sv})", NULL);
  g_autoptr (GVariant) info = NULL;
  guint n;

  g_assert_nonnull (answer);
  g_variant_get (answer, "(u@a{sv})", &n, &info);
  *locked = FALSE;
  g_variant_lookup (info, "locked", "b", locked);
  return n;
}

static void
assert_page (Plugin *plugin, guint number, guint most_width, guint most_height, guint width, guint height, const char *order)
{
  g_autoptr (GUnixFDList) fds = NULL;
  g_autoptr (GVariant) answer = ask (plugin, "Render", g_variant_new ("(uuu)", number, most_width, most_height), "(huuu)", &fds);
  const int all = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL;
  guint32 its_width, its_height, stride;
  const guint8 *pixels;
  struct stat status;
  int fd, at;

  g_assert_nonnull (answer);
  g_variant_get (answer, "(huuu)", &at, &its_width, &its_height, &stride);
  g_assert_cmpuint (its_width, ==, width);
  g_assert_cmpuint (its_height, ==, height);
  g_assert_cmpuint (stride, >=, 4 * width);
  fd = g_unix_fd_list_get (fds, at, NULL);
  g_assert_cmpint (fd, >=, 0);
  g_assert_cmpint (fcntl (fd, F_GET_SEALS) & all, ==, all);
  g_assert_cmpint (fstat (fd, &status), ==, 0);
  g_assert_cmpint (status.st_size, >=, (goffset) stride * height);
  pixels = mmap (NULL, (gsize) stride * height, PROT_READ, MAP_PRIVATE, fd, 0);
  g_assert_true (pixels != MAP_FAILED);
  for (guint q = 0; q < 4 && order != NULL; q++)
    {
      guint32 pixel;
      guint8 color[3];

      memcpy (&pixel, pixels + height * (1 + q / 2 * 2) / 4 * stride + width * (1 + q % 2 * 2) / 4 * 4, sizeof pixel);
      g_assert_cmpuint (pixel >> 24, ==, 255);
      color[0] = (guint8) (pixel >> 16);
      color[1] = (guint8) (pixel >> 8);
      color[2] = (guint8) pixel;
      assert_color (color, (guint) (order[q] - '0'), q);
    }
  munmap ((gpointer) pixels, (gsize) stride * height);
  close (fd);
}

/* The sizes ANSWER holds, and how many. */
static guint
sizes_in (GVariant *answer, double sizes[][2], guint most)
{
  g_autoptr (GVariant) all = g_variant_get_child_value (answer, 0);
  guint n = (guint) g_variant_n_children (all);

  for (guint i = 0; i < MIN (n, most); i++)
    g_variant_get_child (all, i, "(dd)", &sizes[i][0], &sizes[i][1]);
  return n;
}

static void
test_pages (void)
{
  static const Page pages[] = { { 200, 300, 0, NULL }, { 400, 100, 0, NULL }, { 200, 300, 90, NULL }, { 200, 300, 180, NULL }, { 200, 400, 0, "/CropBox [0 200 200 400]" }, { 100, 100, 0, empty } };
  static const double sizes[][2] = { { 200, 300 }, { 400, 100 }, { 300, 200 }, { 200, 300 }, { 200, 200 }, { 100, 100 } };
  g_autoptr (GVariant) all = NULL, some = NULL, none = NULL, refused = NULL;
  double its[G_N_ELEMENTS (sizes)][2];
  gboolean locked;
  Plugin plugin;

  pdf_write (pages, G_N_ELEMENTS (pages), FALSE);
  plugin = plugin_start ();
  /* Nothing is there before it is open. */
  refused = ask (&plugin, "Render", g_variant_new ("(uuu)", 0, 100, 100), "(huuu)", NULL);
  g_assert_null (refused);
  g_assert_cmpuint (open_document (&plugin, &locked), ==, G_N_ELEMENTS (pages));
  g_assert_false (locked);

  all = ask (&plugin, "Sizes", g_variant_new ("(uu)", 0, 256), "(a(dd))", NULL);
  g_assert_cmpuint (sizes_in (all, its, G_N_ELEMENTS (sizes)), ==, G_N_ELEMENTS (pages));
  for (guint i = 0; i < G_N_ELEMENTS (sizes); i++)
    {
      g_assert_cmpfloat (its[i][0], ==, sizes[i][0]);
      g_assert_cmpfloat (its[i][1], ==, sizes[i][1]);
    }
  some = ask (&plugin, "Sizes", g_variant_new ("(uu)", 4, G_MAXUINT32), "(a(dd))", NULL);
  g_assert_cmpuint (sizes_in (some, its, 0), ==, 2);
  none = ask (&plugin, "Sizes", g_variant_new ("(uu)", 6, 1), "(a(dd))", NULL);
  g_assert_cmpuint (sizes_in (none, its, 0), ==, 0);

  assert_page (&plugin, 0, 400, 600, 400, 600, "0123");
  assert_page (&plugin, 0, 400, 300, 200, 300, "0123");
  assert_page (&plugin, 1, 400, 300, 400, 100, "0123");
  assert_page (&plugin, 2, 300, 300, 300, 200, "2031");
  assert_page (&plugin, 3, 200, 300, 200, 300, "3210");
  /* The upper half of the paper: two colours. */
  assert_page (&plugin, 4, 100, 100, 100, 100, "0101");
  /* White paper, though nothing says so. */
  assert_page (&plugin, 5, 100, 100, 100, 100, "4444");
  g_assert_null (ask (&plugin, "Render", g_variant_new ("(uuu)", 6, 100, 100), "(huuu)", NULL));
  g_assert_null (ask (&plugin, "Render", g_variant_new ("(uuu)", 0, 0, 100), "(huuu)", NULL));
  plugin_end (&plugin);
}

static void
test_locked (void)
{
  gboolean locked;
  Plugin plugin;

  pdf_write ((const Page[]) { { 200, 300, 0, NULL } }, 1, TRUE);
  plugin = plugin_start ();
  g_assert_cmpuint (open_document (&plugin, &locked), ==, 0);
  g_assert_true (locked);
  plugin_end (&plugin);

  g_assert_true (g_file_set_contents (in, "no document", -1, NULL));
  plugin = plugin_start ();
  g_assert_null (ask (&plugin, "Open", g_variant_new ("(s)", "application/pdf"), "(ua{sv})", NULL));
  plugin_end (&plugin);
}

int
main (int argc, char **argv)
{
  int status;

  if (g_getenv ("PREVIEW_PDF") == NULL)
    {
      g_printerr ("test-pdf: PREVIEW_PDF is to be the program\n");
      return 2;
    }
  dir = g_dir_make_tmp ("banyan-pdf.XXXXXX", NULL);
  in = g_build_filename (dir, "in.pdf", NULL);
  out = g_build_filename (dir, "out.png", NULL);
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/pdf/thumbnail", test_thumbnail);
  g_test_add_func ("/pdf/refused", test_refused);
  g_test_add_func ("/pdf/memory", test_memory);
  g_test_add_func ("/pdf/damaged", test_damaged);
  g_test_add_func ("/pdf/pages", test_pages);
  g_test_add_func ("/pdf/locked", test_locked);
  status = g_test_run ();
  g_unlink (in);
  g_unlink (out);
  g_rmdir (dir);
  return status;
}
