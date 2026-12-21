/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The application: one process for every window (docs/interface.md, "Package and command"). A second
 * `banyan` hands its request to the first through GApplication and exits. Nothing keeps the process
 * once its last window is closed.
 */
#include "banyan-application.h"
#include "banyan-window.h"

struct _BanyanApplication
{
  GtkApplication parent_instance;
};

G_DEFINE_FINAL_TYPE (BanyanApplication, banyan_application, GTK_TYPE_APPLICATION)

static void
banyan_application_activate (GApplication *application)
{
  gtk_window_present (GTK_WINDOW (banyan_window_new (GTK_APPLICATION (application))));
}

static void
banyan_application_open (GApplication *application, GFile **files, int n_files, const char *hint)
{
  /* A window for each argument; what it shows comes with the folder model. */
  for (int i = 0; i < n_files; i++)
    gtk_window_present (GTK_WINDOW (banyan_window_new (GTK_APPLICATION (application))));
}

static void
banyan_application_class_init (BanyanApplicationClass *klass)
{
  GApplicationClass *app_class = G_APPLICATION_CLASS (klass);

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
