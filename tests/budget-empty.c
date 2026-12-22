/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * An empty GTK window of Banyan's size: what GTK itself costs (tests/budget.sh). Banyan is judged by what
 * it adds to this, so a new GTK that weighs more is not taken for a fault of ours. Like Banyan it has one
 * heap and gives freed memory back once the window is drawn; else what GTK freed would count for it.
 */
#include <gtk/gtk.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

static gboolean
trim (gpointer data)
{
#ifdef __GLIBC__
  malloc_trim (0);
#endif
  return G_SOURCE_REMOVE;
}

static void
activate (GtkApplication *app)
{
  GtkWidget *window = gtk_application_window_new (app);

  gtk_window_set_default_size (GTK_WINDOW (window), 960, 600);
  gtk_window_present (GTK_WINDOW (window));
  g_timeout_add (500, trim, NULL);
  g_debug ("window mapped");
}

int
main (int argc, char **argv)
{
  g_autoptr (GtkApplication) app = NULL;

#ifdef __GLIBC__
  mallopt (M_ARENA_MAX, 1);
#endif
  app = gtk_application_new ("org.dodotux.BanyanEmpty", G_APPLICATION_DEFAULT_FLAGS);

  g_signal_connect (app, "activate", G_CALLBACK (activate), NULL);
  return g_application_run (G_APPLICATION (app), argc, argv);
}
