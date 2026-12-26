/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The thumbnails all programs share (docs/interface.md, "Thumbnails"): which of them is one of a file as it is
 * now, what is refused before anybody decodes it, and that GIO takes for good what is written here. In a cache of
 * its own.
 */
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib/gstdio.h>

#include "banyan-thumb-file.h"

#define URI "file:///isles/lagoon.jpg"
#define SECOND G_GINT64_CONSTANT (1766734567)
#define MODIFIED (SECOND * G_USEC_PER_SEC + 123456)

static void
add_number (GByteArray *to, guint32 number)
{
  guint32 there = GUINT32_TO_BE (number);

  g_byte_array_append (to, (const guint8 *) &there, 4);
}

/* A part of a PNG. Its checksum is left wrong: that is for whoever decodes it to look at. */
static void
add_part (GByteArray *to, const char *kind, const void *data, guint length)
{
  add_number (to, length);
  g_byte_array_append (to, (const guint8 *) kind, 4);
  if (length > 0)
    g_byte_array_append (to, data, length);
  add_number (to, 0);
}

static void
add_text (GByteArray *to, const char *key, const char *value)
{
  g_autoptr (GByteArray) text = g_byte_array_new ();

  g_byte_array_append (text, (const guint8 *) key, (guint) strlen (key) + 1);
  g_byte_array_append (text, (const guint8 *) value, (guint) strlen (value));
  add_part (to, "tEXt", text->data, text->len);
}

/* URI_THERE, TIME: what it says it is of; NULL: it does not say. */
static GByteArray *
png_new (guint32 width, guint32 height, const char *uri_there, const char *time)
{
  GByteArray *png = g_byte_array_new ();
  g_autoptr (GByteArray) header = g_byte_array_new ();

  g_byte_array_append (png, (const guint8 *) "\x89PNG\r\n\x1a\n", 8);
  add_number (header, width);
  add_number (header, height);
  g_byte_array_append (header, (const guint8 *) "\x08\x06\0\0\0", 5);
  add_part (png, "IHDR", header->data, header->len);
  if (uri_there != NULL)
    add_text (png, "Thumb::URI", uri_there);
  if (time != NULL)
    add_text (png, "Thumb::MTime", time);
  add_part (png, "iCCP", "profile", 7);
  add_part (png, "IDAT", "picture", 7);
  add_part (png, "IEND", NULL, 0);
  return png;
}

static void
put (BanyanThumbSize size, GByteArray *png)
{
  g_autofree char *path = banyan_thumb_path (URI, size);
  g_autofree char *dir = g_path_get_dirname (path);

  g_assert_cmpint (g_mkdir_with_parents (dir, 0700), ==, 0);
  g_assert_true (g_file_set_contents (path, (const char *) png->data, (gssize) png->len, NULL));
  g_byte_array_unref (png);
}

static void
take_away (void)
{
  for (guint i = 0; i < BANYAN_N_THUMB_SIZES; i++)
    {
      g_autofree char *path = banyan_thumb_path (URI, (BanyanThumbSize) i);

      g_unlink (path);
    }
}

static gboolean
is_there (gint64 modified, BanyanThumbSize size)
{
  g_autoptr (GBytes) bytes = banyan_thumb_read (URI, modified, size);

  return bytes != NULL;
}

/* Whether one that says TIME is taken for one of a file changed at MODIFIED. */
static gboolean
says (const char *time)
{
  put (BANYAN_THUMB_NORMAL, png_new (128, 96, URI, time));
  return is_there (MODIFIED, BANYAN_THUMB_NORMAL);
}

static void
test_sizes (void)
{
  g_autofree char *path = banyan_thumb_path (URI, BANYAN_THUMB_X_LARGE);

  g_assert_cmpint (banyan_thumb_size_for (1), ==, BANYAN_THUMB_NORMAL);
  g_assert_cmpint (banyan_thumb_size_for (128), ==, BANYAN_THUMB_NORMAL);
  g_assert_cmpint (banyan_thumb_size_for (129), ==, BANYAN_THUMB_LARGE);
  g_assert_cmpint (banyan_thumb_size_for (464), ==, BANYAN_THUMB_X_LARGE);
  g_assert_cmpint (banyan_thumb_size_for (5000), ==, BANYAN_THUMB_XX_LARGE);
  g_assert_cmpint (banyan_thumb_pixels (BANYAN_THUMB_XX_LARGE), ==, 1024);
  /* printf %s file:///isles/lagoon.jpg | md5sum */
  g_assert_true (g_str_has_suffix (path, "/thumbnails/x-large/9b26768e4cc8b01006dddcee2cb91046.png"));
}

static void
test_time (void)
{
  g_assert_true (says ("1766734567"));
  g_assert_true (says ("1766734567.123456"));
  g_assert_true (says ("1766734567.123457"));
  g_assert_false (says ("1766734567.5"));
  g_assert_false (says ("1766734568"));
  g_assert_false (says ("1766734566.123456"));
  g_assert_false (says (""));
  g_assert_false (says ("."));
  g_assert_false (says ("1766734567."));
  g_assert_false (says ("1766734567.123456 "));
  g_assert_false (says ("99999999999999999999999999991766734567"));
  g_assert_false (says (NULL));
}

static void
test_file (void)
{
  put (BANYAN_THUMB_NORMAL, png_new (128, 96, "file:///isles/lagoon.jp", "1766734567"));
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  put (BANYAN_THUMB_NORMAL, png_new (128, 96, "file:///isles/lagoon.jpg2", "1766734567"));
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  put (BANYAN_THUMB_NORMAL, png_new (128, 96, NULL, "1766734567"));
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  put (BANYAN_THUMB_NORMAL, png_new (128, 96, URI, "1766734567"));
  g_assert_true (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  g_assert_false (is_there (-1, BANYAN_THUMB_NORMAL));
  take_away ();
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
}

static void
test_larger (void)
{
  take_away ();
  put (BANYAN_THUMB_X_LARGE, png_new (512, 400, URI, "1766734567"));
  g_assert_true (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_XX_LARGE));
  /* An old one hides no good one. */
  put (BANYAN_THUMB_NORMAL, png_new (128, 100, URI, "1"));
  g_assert_true (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
}

/* None of these may come to a decoder. */
static void
test_broken (void)
{
  g_autoptr (GByteArray) good = png_new (128, 96, URI, "1766734567");
  g_autofree char *path = banyan_thumb_path (URI, BANYAN_THUMB_NORMAL);
  GByteArray *png;

  take_away ();
  put (BANYAN_THUMB_NORMAL, png_new (100000, 100000, URI, "1766734567"));
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  put (BANYAN_THUMB_NORMAL, png_new (1025, 1, URI, "1766734567"));
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  put (BANYAN_THUMB_NORMAL, png_new (128, 0, URI, "1766734567"));
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  put (BANYAN_THUMB_NORMAL, png_new (1024, 1024, URI, "1766734567"));
  g_assert_true (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  for (guint length = 0; length < good->len; length++)
    {
      png = g_byte_array_new ();
      g_byte_array_append (png, good->data, length);
      put (BANYAN_THUMB_NORMAL, png);
      g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
    }
  /* A part that says it is longer than the file. */
  png = g_byte_array_new ();
  g_byte_array_append (png, good->data, good->len);
  memset (png->data + 33, 0xff, 4);
  put (BANYAN_THUMB_NORMAL, png);
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  /* Another kind of picture under that name. */
  png = g_byte_array_new ();
  g_byte_array_append (png, (const guint8 *) "\xff\xd8\xff\xe0 a JPEG, and long enough to be one", 38);
  put (BANYAN_THUMB_NORMAL, png);
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  /* A pipe with nobody at its other end. */
  g_unlink (path);
  g_assert_cmpint (mkfifo (path, 0600), ==, 0);
  g_assert_false (is_there (MODIFIED, BANYAN_THUMB_NORMAL));
  g_unlink (path);
}

/* The picture is what is left of a PNG. */
static void
test_picture_alone (void)
{
  g_autoptr (GBytes) bytes = NULL;
  gconstpointer data;
  gsize length;

  put (BANYAN_THUMB_NORMAL, png_new (128, 96, URI, "1766734567.123456"));
  bytes = banyan_thumb_read (URI, MODIFIED, BANYAN_THUMB_NORMAL);
  g_assert_nonnull (bytes);
  data = g_bytes_get_data (bytes, &length);
  g_assert_null (memmem (data, length, "iCCP", 4));
  g_assert_null (memmem (data, length, "tEXt", 4));
  g_assert_nonnull (memmem (data, length, "picture", 7));
  /* The signature and three parts. */
  g_assert_cmpuint (length, ==, 8 + 25 + 19 + 12);
}

static void
test_write (void)
{
  g_autofree char *dir = g_dir_make_tmp ("banyan-thumb.XXXXXX", NULL);
  g_autofree char *name = g_build_filename (dir, "\xc3\x8ele aux Cerfs & co.jpg", NULL);
  g_autoptr (GFile) file = g_file_new_for_path (name);
  g_autofree char *uri = g_file_get_uri (file);
  g_autofree char *path = banyan_thumb_path (uri, BANYAN_THUMB_LARGE);
  g_autofree char *folder = g_path_get_dirname (path);
  g_autoptr (GByteArray) png = png_new (256, 100, "file:///of/another", "7");
  g_autoptr (GBytes) bytes = g_bytes_new (png->data, png->len);
  g_autoptr (GBytes) read = NULL;
  g_autoptr (GBytes) nonsense = g_bytes_new_static ("nonsense", 8);
  g_autoptr (GFileInfo) info = NULL;
  g_autoptr (GError) error = NULL;
  struct stat status;
  gint64 modified;

  g_assert_true (g_file_set_contents (name, "x", 1, NULL));
  g_assert_cmpint (g_stat (name, &status), ==, 0);
  modified = (gint64) status.st_mtim.tv_sec * G_USEC_PER_SEC + status.st_mtim.tv_nsec / 1000;
  g_assert_false (banyan_thumb_write (uri, modified, BANYAN_THUMB_LARGE, nonsense, &error));
  g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
  g_clear_error (&error);
  g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));

  banyan_thumb_write (uri, modified, BANYAN_THUMB_LARGE, bytes, &error);
  g_assert_no_error (error);
  read = banyan_thumb_read (uri, modified, BANYAN_THUMB_LARGE);
  g_assert_nonnull (read);
  g_assert_cmpint (g_stat (path, &status), ==, 0);
  g_assert_cmpint (status.st_mode & 0777, ==, 0600);
  g_assert_cmpint (g_stat (folder, &status), ==, 0);
  g_assert_cmpint (status.st_mode & 0777, ==, 0700);

  /* Other programs ask GIO. */
  info = g_file_query_info (file, "thumbnail::*", G_FILE_QUERY_INFO_NONE, NULL, &error);
  g_assert_no_error (error);
  g_assert_cmpstr (g_file_info_get_attribute_byte_string (info, "thumbnail::path-large"), ==, path);
  g_assert_true (g_file_info_get_attribute_boolean (info, "thumbnail::is-valid-large"));

  /* A cache that cannot be written. */
  g_unlink (path);
  g_assert_cmpint (g_rmdir (folder), ==, 0);
  g_assert_true (g_file_set_contents (folder, "", 0, NULL));
  g_assert_false (banyan_thumb_write (uri, modified, BANYAN_THUMB_LARGE, bytes, &error));
  g_assert_nonnull (error);
  g_unlink (folder);
  g_unlink (name);
  g_rmdir (dir);
}

int
main (int argc, char **argv)
{
  g_autofree char *cache = g_dir_make_tmp ("banyan-cache.XXXXXX", NULL);
  g_autofree char *thumbnails = g_build_filename (cache, "thumbnails", NULL);
  int status;

  g_setenv ("XDG_CACHE_HOME", cache, TRUE);
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/thumb-file/sizes", test_sizes);
  g_test_add_func ("/thumb-file/time", test_time);
  g_test_add_func ("/thumb-file/file", test_file);
  g_test_add_func ("/thumb-file/larger", test_larger);
  g_test_add_func ("/thumb-file/broken", test_broken);
  g_test_add_func ("/thumb-file/picture-alone", test_picture_alone);
  g_test_add_func ("/thumb-file/write", test_write);
  status = g_test_run ();
  take_away ();
  for (guint i = 0; i < BANYAN_N_THUMB_SIZES; i++)
    {
      g_autofree char *path = banyan_thumb_path (URI, (BanyanThumbSize) i);
      g_autofree char *dir = g_path_get_dirname (path);

      g_rmdir (dir);
    }
  g_rmdir (thumbnails);
  g_rmdir (cache);
  return status;
}
