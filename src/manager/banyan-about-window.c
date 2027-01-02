/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
/*
 * What this program is, which version of it, and whose: GTK's own window for that, one for each window of Banyan. Not to be
 * taken for banyan-about.c, which tells of files.
 */
#include "banyan-about-window.h"

static void
about_gone (gpointer over)
{
  g_object_set_data (over, "banyan-about", NULL);
}

void
banyan_about_window_show (GtkWindow *over)
{
  GtkWidget *about = g_object_get_data (G_OBJECT (over), "banyan-about"), *focus;

  if (about == NULL)
    {
      about = gtk_about_dialog_new ();
      g_object_set (about, "program-name", "Banyan", "version", BANYAN_VERSION, "logo-icon-name", "org.dodotux.Banyan",
                    "comments", "The file manager of the Dodotux desktop", "website", "https://dodotux.org",
                    "website-label", "dodotux.org", "copyright", "© 2026–2027 The Dodotux authors",
                    "license-type", GTK_LICENSE_GPL_2_0, NULL);
      gtk_window_set_transient_for (GTK_WINDOW (about), over);
      gtk_window_set_destroy_with_parent (GTK_WINDOW (about), TRUE);
      g_object_set_data (G_OBJECT (over), "banyan-about", about);
      g_signal_connect_object (about, "destroy", G_CALLBACK (about_gone), over, G_CONNECT_SWAPPED);
    }
  gtk_window_present (GTK_WINDOW (about));
  /* GTK gives the keys to the name, and selects it. */
  focus = gtk_window_get_focus (GTK_WINDOW (about));
  if (focus != NULL && GTK_IS_LABEL (focus))
    gtk_label_select_region (GTK_LABEL (focus), 0, 0);
  gtk_window_set_focus (GTK_WINDOW (about), NULL);
  g_debug ("about Banyan %s", BANYAN_VERSION);
}
