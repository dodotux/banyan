/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What plays sound and films: GTK, with the GStreamer of the system, that knows no other place than the file here.
 *
 * What is called a film may be a list of addresses, or say that it is to be found at another one, and GStreamer goes there at once: whoever
 * made the file would hear of it when somebody looks at it, or have something asked of the network it is looked at in. So:
 *
 * - whatever asks for the parts of a film by itself is taken out of the list of what this process can use;
 * - a film that is somewhere else is one that cannot be played, and where it is nobody is told. playbin3 would go there from the thread that
 *   reads the film, and now and then waits for itself for ever then, and the window with it (GStreamer 1.28.10,
 *   gst_uri_decode_bin3_handle_redirection()).
 *
 * The sound goes a way of its own, on which a film does not wait for it (banyan-sound.c).
 */
#include "banyan-player.h"
#include "banyan-sound.h"

#include <gmodule.h>
#include <gst/gst.h>

#include <string.h>

unsigned int eglTerminate (void *display);

/* Where GTK draws with GL, GStreamer has the same EGL display, takes it for its own, and ends it when a film is closed
 * (gst_gl_display_egl_finalize()): GTK is left with nothing to draw with, and the process with an abort. It is GTK's, for as long as the
 * process is there. This is found before that of libEGL, by all but GTK, which looks for it there. */
G_MODULE_EXPORT unsigned int
eglTerminate (void *display)
{
  return 1;
}

/* It asks for more than it is given, of the network. */
static gboolean
leads_away (GstElementFactory *factory)
{
  const char *what = gst_element_factory_get_metadata (factory, GST_ELEMENT_METADATA_KLASS);

  return what != NULL && (strstr (what, "Adaptive") != NULL || strstr (what, "Network") != NULL);
}

static gboolean (*post_message) (GstElement *element, GstMessage *message);

/* What an element of GStreamer has to say, before anybody hears it. */
static gboolean
say (GstElement *element, GstMessage *message)
{
  const GstStructure *details = NULL;

  if (GST_MESSAGE_TYPE (message) == GST_MESSAGE_ERROR)
    gst_message_parse_error_details (message, &details);
  if ((details != NULL && gst_structure_has_field (details, "redirect-location")) || gst_message_has_name (message, "redirect"))
    {
      g_autoptr (GError) error = g_error_new_literal (GST_STREAM_ERROR, GST_STREAM_ERROR_DEMUX, "This is somewhere else");

      gst_message_unref (message);
      message = gst_message_new_error (GST_OBJECT (element), error, NULL);
    }
  return post_message (element, message);
}

static void
stay_here (void)
{
  GstRegistry *registry = gst_registry_get ();
  GstElementClass *any = g_type_class_ref (GST_TYPE_ELEMENT);
  GList *features = gst_registry_get_feature_list (registry, GST_TYPE_ELEMENT_FACTORY);
  guint n = 0;

  for (GList *each = features; each != NULL; each = each->next)
    if (leads_away (GST_ELEMENT_FACTORY (each->data)))
      {
        gst_registry_remove_feature (registry, each->data);
        n++;
      }
  gst_plugin_feature_list_free (features);
  /* Those that read films are made after this one, and take it from here. */
  post_message = any->post_message;
  any->post_message = say;
  g_debug ("plays files of this machine alone, without %u parts of GStreamer", n);
}

static gboolean silent;
static BanyanPlayerFunc told;
static gpointer told_data;

static void
sound_told (gboolean is_silent, gpointer data)
{
  silent = is_silent;
  if (told != NULL)
    told (told_data);
}

/* Nobody takes the sound of what plays. */
gboolean
banyan_player_is_silent (void)
{
  return silent;
}

/* FUNC is called when banyan_player_is_silent() has changed; one at a time, NULL: nobody. */
void
banyan_player_watch (BanyanPlayerFunc func, gpointer data)
{
  told = func;
  told_data = data;
}

/* The one who watches with DATA does so no more. */
void
banyan_player_unwatch (gpointer data)
{
  if (told_data == data)
    banyan_player_watch (NULL, NULL);
}

/* For one file, with gtk_media_file_set_file(). */
GtkMediaStream *
banyan_player_new (void)
{
  static gboolean ready;

  if (!ready && gst_init_check (NULL, NULL, NULL))
    {
      stay_here ();
      banyan_sound_set_up (sound_told, NULL);
    }
  ready = TRUE;
  silent = FALSE;
  return GTK_MEDIA_STREAM (gtk_media_file_new ());
}
