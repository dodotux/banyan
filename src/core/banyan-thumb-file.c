/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The thumbnails all programs share, $XDG_CACHE_HOME/thumbnails (the thumbnail specification of
 * freedesktop.org): a PNG for each file and size, named by the MD5 of the file's address, with that address and
 * the time the file was changed inside; and with how large the file was, which tells two pictures of one second apart.
 *
 * GIO tells of them as well, but it takes the time for whole seconds only, and calls every thumbnail of tumbler,
 * which writes "1766734567.123456", out of date. So the time is compared here.
 *
 * Any program of the user may have written there. What is given on to a decoder is a PNG by its look, no larger
 * than a thumbnail can be, whole, and with the picture alone in it: colour profiles, texts and whatever else a PNG
 * may hold are left out. What is written is made of the same parts.
 *
 * All of it asks the disk: not for the main thread.
 */
#include "banyan-thumb-file.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib/gstdio.h>

#define SIDE_MAX 1024
/* The parts of a PNG: the length of the data, the kind, the data, a checksum. */
#define CHUNK_FRAME 12
/* tumbler rounds a time it keeps as a floating number. */
#define MODIFIED_SLACK 2

static const guint8 signature[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
static const char *const dirs[BANYAN_N_THUMB_SIZES] = { "normal", "large", "x-large", "xx-large" };

/* The smallest one with so many pixels on the longer side; the largest when none has. */
BanyanThumbSize
banyan_thumb_size_for (int pixels)
{
  BanyanThumbSize size = BANYAN_THUMB_NORMAL;

  while (size < BANYAN_THUMB_XX_LARGE && banyan_thumb_pixels (size) < pixels)
    size++;
  return size;
}

int
banyan_thumb_pixels (BanyanThumbSize size)
{
  return 128 << size;
}

char *
banyan_thumb_path (const char *uri, BanyanThumbSize size)
{
  g_autofree char *sum = g_compute_checksum_for_string (G_CHECKSUM_MD5, uri, -1);
  g_autofree char *name = g_strconcat (sum, ".png", NULL);

  g_return_val_if_fail (size < BANYAN_N_THUMB_SIZES, NULL);

  return g_build_filename (g_get_user_cache_dir (), "thumbnails", dirs[size], name, NULL);
}

static guint32
read_number (const guint8 *data)
{
  return (guint32) data[0] << 24 | (guint32) data[1] << 16 | (guint32) data[2] << 8 | data[3];
}

static void
add_number (GByteArray *to, guint32 number)
{
  guint8 data[] = { (guint8) (number >> 24), (guint8) (number >> 16), (guint8) (number >> 8), (guint8) number };

  g_byte_array_append (to, data, sizeof data);
}

/* The checksum of a chunk, over its kind and its data. In any thread. */
static guint32
chunk_sum (const guint8 *data, gsize length)
{
  static guint32 table[256];
  static gsize made;
  guint32 sum = 0xffffffff;

  if (g_once_init_enter (&made))
    {
      for (guint32 i = 0; i < G_N_ELEMENTS (table); i++)
        {
          table[i] = i;
          for (int bit = 0; bit < 8; bit++)
            table[i] = table[i] >> 1 ^ (0xedb88320 & -(table[i] & 1));
        }
      g_once_init_leave (&made, 1);
    }
  while (length-- > 0)
    sum = sum >> 8 ^ table[(sum ^ *data++) & 0xff];
  return ~sum;
}

/* A line of text, KEY and VALUE, neither of which has a character beyond ASCII. */
static void
add_text (GByteArray *to, const char *key, const char *value)
{
  gsize key_length = strlen (key), value_length = strlen (value);
  guint begins;

  add_number (to, (guint32) (key_length + 1 + value_length));
  begins = to->len;
  g_byte_array_append (to, (const guint8 *) "tEXt", 4);
  g_byte_array_append (to, (const guint8 *) key, (guint) key_length + 1);
  g_byte_array_append (to, (const guint8 *) value, (guint) value_length);
  add_number (to, chunk_sum (to->data + begins, to->len - begins));
}

/* Whether the LENGTH characters at VALUE are the time MODIFIED (microseconds since the epoch): its seconds alone, or
 * with a fraction. */
static gboolean
is_modified (const char *value, gsize length, gint64 modified)
{
  gint64 seconds = 0, fraction = 0;
  gsize i = 0;
  int digits = 0;

  for (; i < length && g_ascii_isdigit (value[i]); i++)
    {
      if (seconds > G_MAXINT64 / G_USEC_PER_SEC / 10 - 1)
        return FALSE;
      seconds = seconds * 10 + (value[i] - '0');
    }
  if (i == 0)
    return FALSE;
  if (i == length)
    return seconds == modified / G_USEC_PER_SEC;
  if (value[i++] != '.' || i == length)
    return FALSE;
  for (; i < length && g_ascii_isdigit (value[i]); i++)
    if (digits < 6)
      {
        fraction = fraction * 10 + (value[i] - '0');
        digits++;
      }
  if (i < length)
    return FALSE;
  for (; digits < 6; digits++)
    fraction *= 10;
  return ABS (seconds * G_USEC_PER_SEC + fraction - modified) <= MODIFIED_SLACK;
}

typedef struct
{
  const char *uri; /* NULL: whatever is said in there */
  BanyanStamp stamp; /* not every program says how large the file was */
  gboolean uri_found;
  gboolean modified_found;
} Expected;

/* FALSE: the text says that this is the thumbnail of something else. */
static gboolean
text_fits (Expected *expected, const char *data, gsize length)
{
  const char *end = memchr (data, '\0', length);
  const char *value = end != NULL ? end + 1 : NULL;
  gsize value_length = end != NULL ? length - (gsize) (value - data) : 0;

  if (end == NULL || expected->uri == NULL)
    return TRUE;
  if (g_str_equal (data, "Thumb::URI"))
    {
      expected->uri_found = TRUE;
      return value_length == strlen (expected->uri) && memcmp (value, expected->uri, value_length) == 0;
    }
  if (g_str_equal (data, "Thumb::Size"))
    {
      g_autofree char *bytes = g_strdup_printf ("%" G_GINT64_FORMAT, expected->stamp.bytes);

      return value_length == strlen (bytes) && memcmp (value, bytes, value_length) == 0;
    }
  if (g_str_equal (data, "Thumb::MTime"))
    {
      expected->modified_found = TRUE;
      return is_modified (value, value_length, expected->stamp.modified);
    }
  return TRUE;
}

/* The PNG in DATA with the picture alone, and with what is said in SAYS (NULL: nothing); NULL: it is no whole
 * PNG with sides of MOST pixels or less, or not the EXPECTED one. */
static GByteArray *
png_dup (const guint8 *data, gsize length, guint32 most, Expected *expected, const Expected *says)
{
  g_autoptr (GByteArray) png = NULL;
  gboolean has_data = FALSE;
  gsize at = sizeof signature;

  if (length < sizeof signature || memcmp (data, signature, sizeof signature) != 0)
    return NULL;
  png = g_byte_array_sized_new ((guint) length + 256);
  g_byte_array_append (png, signature, sizeof signature);
  while (length - at >= CHUNK_FRAME)
    {
      gsize size = read_number (data + at);
      const guint8 *kind = data + at + 4, *body = data + at + 8;
      gboolean first = at == sizeof signature, header = memcmp (kind, "IHDR", 4) == 0;

      if (size > length - at - CHUNK_FRAME || header != first)
        return NULL;
      /* GTK loses the memory it had for a picture that turns out to be broken. */
      if (read_number (body + size) != chunk_sum (kind, size + 4))
        return NULL;
      if (header)
        {
          guint32 width, height;

          if (size != 13)
            return NULL;
          width = read_number (body);
          height = read_number (body + 4);
          if (width == 0 || height == 0 || width > most || height > most)
            return NULL;
        }
      if (memcmp (kind, "tEXt", 4) == 0 && !text_fits (expected, (const char *) body, size))
        return NULL;
      if (header || memcmp (kind, "PLTE", 4) == 0 || memcmp (kind, "tRNS", 4) == 0 || memcmp (kind, "IDAT", 4) == 0
          || memcmp (kind, "IEND", 4) == 0)
        g_byte_array_append (png, data + at, (guint) (size + CHUNK_FRAME));
      if (header && says != NULL)
        {
          g_autofree char *time = g_strdup_printf ("%" G_GINT64_FORMAT, says->stamp.modified / G_USEC_PER_SEC);
          g_autofree char *bytes = g_strdup_printf ("%" G_GINT64_FORMAT, says->stamp.bytes);

          add_text (png, "Thumb::URI", says->uri);
          add_text (png, "Thumb::MTime", time);
          add_text (png, "Thumb::Size", bytes);
          add_text (png, "Software", "Banyan");
        }
      has_data = has_data || memcmp (kind, "IDAT", 4) == 0;
      if (memcmp (kind, "IEND", 4) == 0)
        return has_data && (expected->uri == NULL || (expected->uri_found && expected->modified_found))
                   ? g_steal_pointer (&png)
                   : NULL;
      at += size + CHUNK_FRAME;
    }
  return NULL;
}

/* What is in the file at PATH; NULL: nothing that may be a thumbnail. */
static GByteArray *
file_read (const char *path)
{
  g_autoptr (GByteArray) data = NULL;
  struct stat status;
  gsize got = 0;
  /* A pipe somebody put there must hold nobody up. */
  int fd = open (path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);

  if (fd < 0)
    return NULL;
  if (fstat (fd, &status) != 0 || !S_ISREG (status.st_mode) || status.st_size <= 0 || status.st_size > BANYAN_THUMB_MOST_BYTES)
    {
      close (fd);
      return NULL;
    }
  data = g_byte_array_sized_new ((guint) status.st_size);
  g_byte_array_set_size (data, (guint) status.st_size);
  while (got < data->len)
    {
      gssize n = read (fd, data->data + got, data->len - got);

      if (n < 0 && errno == EINTR)
        continue;
      if (n <= 0)
        break;
      got += (gsize) n;
    }
  close (fd);
  g_byte_array_set_size (data, (guint) got);
  return g_steal_pointer (&data);
}

/* The thumbnail of the file at the address URI as it is now, by its STAMP, in SIZE or, when
 * there is none, in a larger one: a PNG that may be decoded. NULL: there is none that is up to date. */
GBytes *
banyan_thumb_read (const char *uri, BanyanStamp stamp, BanyanThumbSize size)
{
  g_return_val_if_fail (uri != NULL, NULL);

  if (stamp.modified < 0)
    return NULL;
  for (guint i = size; i < BANYAN_N_THUMB_SIZES; i++)
    {
      Expected expected = { uri, stamp, FALSE, FALSE };
      g_autofree char *path = banyan_thumb_path (uri, (BanyanThumbSize) i);
      g_autoptr (GByteArray) data = file_read (path);
      GByteArray *png = data != NULL ? png_dup (data->data, data->len, SIDE_MAX, &expected, NULL) : NULL;

      if (png != NULL)
        return g_byte_array_free_to_bytes (png);
    }
  return NULL;
}

static GBytes *
take (GBytes *made, gsize most_bytes, guint32 most_side)
{
  Expected anything = { .uri = NULL };
  gsize length;
  const guint8 *data = g_bytes_get_data (made, &length);
  GByteArray *clean = data != NULL && length <= most_bytes ? png_dup (data, length, most_side, &anything, NULL) : NULL;

  return clean != NULL ? g_byte_array_free_to_bytes (clean) : NULL;
}

/* The picture alone of the PNG a thumbnailer has MADE, which may be decoded; NULL: it is no thumbnail. The file may have got
 * the better of the program that looked into it: these may be any bytes. */
GBytes *
banyan_thumb_take (GBytes *made)
{
  return take (made, BANYAN_THUMB_MOST_BYTES, SIDE_MAX);
}

/* The same of one that was made for a place on the screen, and may be larger. */
GBytes *
banyan_picture_take (GBytes *made)
{
  return take (made, BANYAN_PICTURE_MOST_BYTES, BANYAN_PICTURE_SIDE);
}

/* Keeps PNG, made of that file as it was by its STAMP, for all programs: whole or not at all, and for the user alone. */
gboolean
banyan_thumb_write (const char *uri, BanyanStamp stamp, BanyanThumbSize size, GBytes *png, GError **error)
{
  const Expected its = { uri, stamp, TRUE, TRUE };
  Expected anything = { .uri = NULL };
  g_autofree char *path = banyan_thumb_path (uri, size);
  g_autofree char *dir = g_path_get_dirname (path);
  g_autoptr (GByteArray) data = NULL;
  gsize length;
  const guint8 *given = g_bytes_get_data (png, &length);

  if (stamp.modified >= 0 && length <= BANYAN_THUMB_MOST_BYTES)
    data = png_dup (given, length, SIDE_MAX, &anything, &its);
  if (data == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "not a thumbnail");
      return FALSE;
    }
  if (g_mkdir_with_parents (dir, 0700) != 0)
    {
      int code = errno;

      g_set_error (error, G_IO_ERROR, (int) g_io_error_from_errno (code), "%s: %s", dir, g_strerror (code));
      return FALSE;
    }
  return g_file_set_contents_full (path, (const char *) data->data, (gssize) data->len, G_FILE_SET_CONTENTS_CONSISTENT,
                                   0600, error);
}
