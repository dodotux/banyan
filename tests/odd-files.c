/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Files made to do harm to who looks at them, for tests/shown.sh, and whoever they would have asked: it listens on this machine alone, and
 * writes "asked for PATH" when somebody comes, until its input ends.
 *
 *   many.png  50 kB that are 16000 by 16000 pixels
 *   dense.png no harm: 9000 by 9000 pixels, that take a while to read
 *   list.mp4  a list of addresses, HLS, in letters: a text
 *   parts.mp4 a list of addresses, DASH, in letters that are not UTF-8
 *   away.mov  a film that says it is to be found at another address
 *
 * Usage: odd-files DIRECTORY   writes "ready" when the files are there
 */
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

#include "png-parts.h"

#define MOST_SIDE 16000

static gboolean
write_png (const char *dir, const char *name, int side)
{
  g_autofree char *path = g_build_filename (dir, name, NULL);
  g_autoptr (GByteArray) png = g_byte_array_new (), header = g_byte_array_new ();
  g_autoptr (GOutputStream) packed = g_memory_output_stream_new_resizable ();
  g_autoptr (GConverter) packer = G_CONVERTER (g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 9));
  g_autoptr (GOutputStream) pixels = g_converter_output_stream_new (packed, packer);
  guint8 row[1 + MOST_SIDE / 8];
  gsize length = 1 + (gsize) side / 8;

  memset (row, 0x55, sizeof row);
  row[0] = 0;
  for (int i = 0; i < side; i++)
    if (!g_output_stream_write_all (pixels, row, length, NULL, NULL, NULL))
      return FALSE;
  if (!g_output_stream_close (pixels, NULL, NULL))
    return FALSE;
  g_byte_array_append (png, (const guint8 *) "\x89PNG\r\n\x1a\n", 8);
  add_number (header, (guint32) side);
  add_number (header, (guint32) side);
  /* One bit for each pixel. */
  g_byte_array_append (header, (const guint8 *) "\x01\0\0\0\0", 5);
  add_part (png, "IHDR", header->data, header->len);
  add_part (png, "IDAT", g_memory_output_stream_get_data (G_MEMORY_OUTPUT_STREAM (packed)),
            (guint) g_memory_output_stream_get_data_size (G_MEMORY_OUTPUT_STREAM (packed)));
  add_part (png, "IEND", NULL, 0);
  return g_file_set_contents (path, (const char *) png->data, png->len, NULL);
}

static void
add_atom (GByteArray *to, const char *kind, const GByteArray *what)
{
  add_number (to, 8 + what->len);
  g_byte_array_append (to, (const guint8 *) kind, 4);
  g_byte_array_append (to, what->data, what->len);
}

static gboolean
write_films (const char *dir, guint port)
{
  g_autofree char *list = g_build_filename (dir, "list.mp4", NULL), *parts = g_build_filename (dir, "parts.mp4", NULL),
                  *away = g_build_filename (dir, "away.mov", NULL);
  g_autofree char *hls = g_strdup_printf ("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1000\nhttp://127.0.0.1:%u/list.m3u8\n", port);
  g_autofree char *dash = g_strdup_printf (
      "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><!-- caf\351 -->"
      "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\" mediaPresentationDuration=\"PT8S\" minBufferTime=\"PT1S\""
      " profiles=\"urn:mpeg:dash:profile:isoff-on-demand:2011\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"1\" bandwidth=\"1000\" codecs=\"avc1.42c01e\" width=\"640\" height=\"360\">"
      "<BaseURL>http://127.0.0.1:%u/parts.mp4</BaseURL><SegmentBase indexRange=\"0-100\"/></Representation></AdaptationSet></Period></MPD>", port);
  g_autofree char *address = g_strdup_printf ("http://127.0.0.1:%u/away.mov", port);
  g_autoptr (GByteArray) film = g_byte_array_new (), movie = g_byte_array_new (), others = g_byte_array_new (), other = g_byte_array_new (),
                         where = g_byte_array_new (), kind = g_byte_array_new ();

  add_number (where, 0);
  g_byte_array_append (where, (const guint8 *) "url ", 4);
  add_number (where, (guint32) strlen (address) + 1);
  g_byte_array_append (where, (const guint8 *) address, (guint) strlen (address) + 1);
  add_atom (other, "rdrf", where);
  add_atom (others, "rmda", other);
  add_atom (movie, "rmra", others);
  g_byte_array_append (kind, (const guint8 *) "qt  \0\0\0\0qt  ", 12);
  add_atom (film, "ftyp", kind);
  add_atom (film, "moov", movie);
  return g_file_set_contents (list, hls, -1, NULL) && g_file_set_contents (parts, dash, -1, NULL)
         && g_file_set_contents (away, (const char *) film->data, film->len, NULL);
}

static gboolean
somebody_came (GSocketService *service, GSocketConnection *connection, GObject *source, gpointer data)
{
  g_autoptr (GDataInputStream) says = g_data_input_stream_new (g_io_stream_get_input_stream (G_IO_STREAM (connection)));
  g_autofree char *line = g_data_input_stream_read_line (says, NULL, NULL, NULL);

  printf ("asked for %s\n", line != NULL ? line : "nothing");
  return TRUE;
}

static gboolean
input_ended (GIOChannel *input, GIOCondition condition, gpointer loop)
{
  g_main_loop_quit (loop);
  return G_SOURCE_REMOVE;
}

int
main (int argc, char **argv)
{
  g_autoptr (GSocketService) service = g_socket_service_new ();
  g_autoptr (GInetAddress) here = g_inet_address_new_loopback (G_SOCKET_FAMILY_IPV4);
  g_autoptr (GSocketAddress) any = g_inet_socket_address_new (here, 0), its = NULL;
  g_autoptr (GMainLoop) loop = g_main_loop_new (NULL, FALSE);
  g_autoptr (GIOChannel) input = g_io_channel_unix_new (0);

  setvbuf (stdout, NULL, _IOLBF, 0);
  if (argc != 2 || !g_socket_listener_add_address (G_SOCKET_LISTENER (service), any, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_TCP, NULL, &its, NULL)
      || !write_png (argv[1], "many.png", MOST_SIDE) || !write_png (argv[1], "dense.png", 9000) || !write_films (argv[1], g_inet_socket_address_get_port (G_INET_SOCKET_ADDRESS (its))))
    return 2;
  g_signal_connect (service, "incoming", G_CALLBACK (somebody_came), NULL);
  g_io_add_watch (input, G_IO_IN | G_IO_HUP, input_ended, loop);
  printf ("ready\n");
  g_main_loop_run (loop);
  return 0;
}
