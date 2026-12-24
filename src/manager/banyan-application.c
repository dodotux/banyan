/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The application: one process for every window (docs/interface.md, "Package and command"). A second
 * `banyan` hands its request to the first through GApplication and exits. Nothing keeps the process
 * once its last window is closed.
 */
#include "banyan-application.h"
#include "banyan-style.h"
#include "banyan-window.h"

struct _BanyanApplication
{
  GtkApplication parent_instance;

  GSettings *settings;
};

G_DEFINE_FINAL_TYPE (BanyanApplication, banyan_application, GTK_TYPE_APPLICATION)

static void
application_open_window (BanyanApplication *self, GFile *location)
{
  BanyanWindow *window = banyan_window_new (GTK_APPLICATION (self), self->settings);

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
  static const char *const show_hidden[] = { "<Control>h", NULL };
  static const char *const location[] = { "<Control>l", NULL };
  static const char *const back[] = { "<Alt>Left", NULL };
  static const char *const forward[] = { "<Alt>Right", NULL };
  BanyanApplication *self = BANYAN_APPLICATION (application);

  G_APPLICATION_CLASS (banyan_application_parent_class)->startup (application);
  banyan_style_add (gdk_display_get_default ());
  self->settings = g_settings_new ("org.dodotux.banyan");
  gtk_application_set_accels_for_action (GTK_APPLICATION (self), "win.show-hidden", show_hidden);
  gtk_application_set_accels_for_action (GTK_APPLICATION (self), "win.location", location);
  gtk_application_set_accels_for_action (GTK_APPLICATION (self), "win.back", back);
  gtk_application_set_accels_for_action (GTK_APPLICATION (self), "win.forward", forward);
}

static void
banyan_application_dispose (GObject *object)
{
  g_clear_object (&BANYAN_APPLICATION (object)->settings);
  G_OBJECT_CLASS (banyan_application_parent_class)->dispose (object);
}

static void
banyan_application_class_init (BanyanApplicationClass *klass)
{
  GApplicationClass *app_class = G_APPLICATION_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_application_dispose;
  app_class->startup = banyan_application_startup;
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
