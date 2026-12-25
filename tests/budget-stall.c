/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * How long the window stands still while a folder is read (tests/budget.sh): a view of Banyan on
 * FOLDER, and the longest time between two turns of the main loop from the moment the folder is opened
 * until half a second after it is ready. Prints "stall MICROSECONDS read MICROSECONDS".
 *
 * Usage: budget-stall FOLDER VIEW   VIEW: columns, list or icons
 */
#include <string.h>

#include <gtk/gtk.h>

#include "banyan-columns.h"
#include "banyan-single.h"
#include "banyan-style.h"

static gint64 last, longest, opened, ready;
static GMainLoop *loop;
static char *awaited; /* said of FOLDER, not of the folders above it */

static gboolean
beat (gpointer data)
{
  gint64 now = g_get_monotonic_time ();

  longest = MAX (longest, now - last);
  last = now;
  return G_SOURCE_CONTINUE;
}

static gboolean
done (gpointer data)
{
  g_main_loop_quit (loop);
  return G_SOURCE_REMOVE;
}

/* The column says these for the tests; here they are the clock. */
static GLogWriterOutput
hear (GLogLevelFlags level, const GLogField *fields, gsize n_fields, gpointer data)
{
  for (gsize i = 0; i < n_fields; i++)
    if (g_str_equal (fields[i].key, "MESSAGE") && g_str_has_prefix (fields[i].value, awaited))
      {
        ready = g_get_monotonic_time ();
        g_timeout_add (500, done, NULL);
      }
  return level <= G_LOG_LEVEL_WARNING ? g_log_writer_default (level, fields, n_fields, data) : G_LOG_WRITER_HANDLED;
}

static gboolean
open_folder (gpointer data)
{
  g_autoptr (BanyanPlace) place = banyan_place_new (NULL, g_object_get_data (data, "dir"), NULL);

  opened = last = g_get_monotonic_time ();
  g_timeout_add_full (G_PRIORITY_HIGH, 1, beat, NULL, NULL);
  banyan_view_open (BANYAN_VIEW (data), place);
  return G_SOURCE_REMOVE;
}

int
main (int argc, char **argv)
{
  g_autoptr (GSettings) settings = NULL;
  g_autoptr (BanyanState) state = NULL;
  BanyanViewKind kind;
  GtkWidget *window, *view;
  g_autofree char *name = NULL;

  if (argc != 3 || !gtk_init_check ())
    return 2;
  g_log_set_debug_enabled (TRUE);
  g_log_set_writer_func (hear, NULL, NULL);
  name = g_path_get_basename (argv[1]);
  awaited = g_strdup_printf ("folder '%s' ready: ", name);
  banyan_style_add (gdk_display_get_default ());
  loop = g_main_loop_new (NULL, FALSE);
  settings = g_settings_new ("org.dodotux.banyan");
  window = gtk_window_new ();
  gtk_window_set_default_size (GTK_WINDOW (window), 960, 600);
  kind = banyan_view_kind_from_name (argv[2]);
  state = banyan_state_new ();
  view = kind == BANYAN_VIEW_KIND_COLUMNS ? banyan_columns_new (settings) : banyan_single_new (kind, settings, state);
  g_object_set_data_full (G_OBJECT (view), "dir", g_file_new_for_path (argv[1]), g_object_unref);
  gtk_window_set_child (GTK_WINDOW (window), view);
  gtk_window_present (GTK_WINDOW (window));
  /* The first frames of the window are not what is measured. */
  g_timeout_add (700, open_folder, view);
  g_main_loop_run (loop);
  g_print ("stall %" G_GINT64_FORMAT " read %" G_GINT64_FORMAT "\n", longest, ready - opened);
  gtk_window_destroy (GTK_WINDOW (window));
  g_main_loop_unref (loop);
  return 0;
}
