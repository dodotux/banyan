/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Makes a film for the tests: a WebM file with a small moving picture and a tone, that need not begin or end with it.
 *
 * Usage: new-film FILE PICTURE FROM SOUND   for how long there is a picture, when the tone begins, and how long that lasts, in milliseconds
 */
#include <gst/gst.h>

#include <stdlib.h>

int
main (int argc, char **argv)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GstElement) film = NULL;
  g_autoptr (GstBus) bus = NULL;
  g_autoptr (GstMessage) end = NULL;
  g_autofree char *how = NULL;

  gst_init (NULL, NULL);
  if (argc != 5)
    return 2;
  how = g_strdup_printf ("webmmux name=film ! filesink location=\"%s\" "
                         "videotestsrc num-buffers=%d ! video/x-raw,width=160,height=120,framerate=25/1 ! vp8enc deadline=1 cpu-used=8 "
                         "! queue max-size-time=0 max-size-bytes=0 max-size-buffers=0 ! film. "
                         "audiotestsrc num-buffers=%d samplesperbuffer=480 timestamp-offset=%d000000 ! audio/x-raw,rate=48000,channels=1 ! vorbisenc "
                         "! queue max-size-time=0 max-size-bytes=0 max-size-buffers=0 ! film.",
                         argv[1], atoi (argv[2]) / 40, atoi (argv[4]) / 10, atoi (argv[3]));
  film = gst_parse_launch (how, &error);
  if (error != NULL)
    {
      g_printerr ("new-film: %s\n", error->message);
      return 1;
    }
  gst_element_set_state (film, GST_STATE_PLAYING);
  bus = gst_element_get_bus (film);
  end = gst_bus_timed_pop_filtered (bus, 30 * GST_SECOND, GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
  if (end != NULL && GST_MESSAGE_TYPE (end) == GST_MESSAGE_ERROR)
    {
      gst_message_parse_error (end, &error, NULL);
      g_printerr ("new-film: %s\n", error->message);
    }
  gst_element_set_state (film, GST_STATE_NULL);
  return end != NULL && GST_MESSAGE_TYPE (end) == GST_MESSAGE_EOS ? 0 : 1;
}
