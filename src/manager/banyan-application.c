/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The application: one process for every window (docs/interface.md, "Package and command"). A second
 * `banyan` hands its request to the first through GApplication and exits. Nothing keeps the process
 * once its last window is closed.
 */
#include "banyan-application.h"
#include "banyan-items.h"
#include "banyan-style.h"
#include "banyan-thumbs.h"
#include "banyan-view.h"
#include "banyan-window.h"

struct _BanyanApplication
{
  GtkApplication parent_instance;

  GSettings *settings;
  BanyanPlaces *places; /* of all windows, and so is the state */
  BanyanState *state;
  guint disks_id;
};

G_DEFINE_FINAL_TYPE (BanyanApplication, banyan_application, GTK_TYPE_APPLICATION)

static void
thumbnails_changed (GSettings *settings)
{
  banyan_thumbs_set_where ((BanyanThumbsWhere) g_settings_get_enum (settings, "thumbnails"));
}

static gboolean
application_start_disks (gpointer data)
{
  BanyanApplication *self = data;

  self->disks_id = 0;
  banyan_disks_start (banyan_places_get_disks (self->places), NULL);
  return G_SOURCE_REMOVE;
}

/* The window is there: GIO may take its time now to look for the disks. */
static void
window_mapped (BanyanApplication *self)
{
  if (self->disks_id == 0 && banyan_places_started (self->places))
    self->disks_id = g_idle_add_full (G_PRIORITY_LOW, application_start_disks, self, NULL);
}

static void
application_open_window (BanyanApplication *self, GFile *location)
{
  BanyanWindow *window = banyan_window_new (GTK_APPLICATION (self), self->settings, self->places, self->state);

  g_signal_connect_object (window, "map", G_CALLBACK (window_mapped), self, G_CONNECT_SWAPPED | G_CONNECT_AFTER);
  banyan_window_show_location (window, location);
  gtk_window_present (GTK_WINDOW (window));
}

static void
banyan_application_activate (GApplication *application)
{
  g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());

  application_open_window (BANYAN_APPLICATION (application), home);
}

static void
banyan_application_open (GApplication *application, GFile **files, int n_files, const char *hint)
{
  for (int i = 0; i < n_files; i++)
    application_open_window (BANYAN_APPLICATION (application), files[i]);
}

/* Only in the process that holds the windows; one that hands its request over stops before this. */
static void
banyan_application_startup (GApplication *application)
{
  BanyanApplication *self = BANYAN_APPLICATION (application);
  g_autoptr (BanyanBookmarks) bookmarks = NULL;
  g_autoptr (BanyanDisks) disks = NULL;

  G_APPLICATION_CLASS (banyan_application_parent_class)->startup (application);
  banyan_style_add (gdk_display_get_default ());
  self->settings = g_settings_new ("org.dodotux.banyan");
  /* Before any listing hears of it. */
  g_signal_connect (self->settings, "changed::thumbnails", G_CALLBACK (thumbnails_changed), NULL);
  thumbnails_changed (self->settings);
  self->state = banyan_state_new ();
  bookmarks = banyan_bookmarks_new (NULL);
  disks = banyan_disks_new ();
  banyan_dir_title_use (disks);
  self->places = banyan_places_new (self->settings, bookmarks, disks);
  banyan_items_add_accels (GTK_APPLICATION (self));
}

static void
banyan_application_shutdown (GApplication *application)
{
  BanyanApplication *self = BANYAN_APPLICATION (application);

  if (self->places != NULL)
    banyan_places_finish (self->places);
  banyan_thumbs_finish ();
  G_APPLICATION_CLASS (banyan_application_parent_class)->shutdown (application);
}

static void
banyan_application_dispose (GObject *object)
{
  g_clear_handle_id (&BANYAN_APPLICATION (object)->disks_id, g_source_remove);
  g_clear_object (&BANYAN_APPLICATION (object)->places);
  g_clear_object (&BANYAN_APPLICATION (object)->state);
  g_clear_object (&BANYAN_APPLICATION (object)->settings);
  G_OBJECT_CLASS (banyan_application_parent_class)->dispose (object);
}

static void
banyan_application_class_init (BanyanApplicationClass *klass)
{
  GApplicationClass *app_class = G_APPLICATION_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_application_dispose;
  app_class->startup = banyan_application_startup;
  app_class->shutdown = banyan_application_shutdown;
  app_class->activate = banyan_application_activate;
  app_class->open = banyan_application_open;
}

static void
banyan_application_init (BanyanApplication *self)
{
}

BanyanApplication *
banyan_application_new (void)
{
  return g_object_new (BANYAN_TYPE_APPLICATION,
                       "application-id", "org.dodotux.Banyan",
                       "flags", G_APPLICATION_HANDLES_OPEN,
                       NULL);
}
