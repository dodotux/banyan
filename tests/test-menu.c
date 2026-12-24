/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A menu at a point of a window (tests/style.sh runs this in a session of its own): one with more entries
 * than the screen has room for is no higher than its share of that, a short one as high as it has to be, and
 * once it has closed it is gone.
 */
#include <gtk/gtk.h>

#include "banyan-menu.h"

static gboolean
out_of_time (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static void
settle (guint msec)
{
  gboolean done = FALSE;

  g_timeout_add (msec, out_of_time, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

/* A menu of so many entries, open. */
static GtkWidget *
open_menu (GtkWidget *over, int entries)
{
  GtkWidget *menu = banyan_menu_new ();

  for (int i = 0; i < entries; i++)
    banyan_menu_add_button (menu, "Entry");
  banyan_menu_open (menu, over, 10, 10);
  settle (300);
  g_assert_true (gtk_widget_get_mapped (menu));
  return menu;
}

static void
test_menu (void)
{
  GtkWidget *window = gtk_window_new (), *over = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0), *menu;
  GtkWidget *button;
  g_autoptr (GdkMonitor) monitor = g_list_model_get_item (gdk_display_get_monitors (gdk_display_get_default ()), 0);
  GdkRectangle screen;
  int entry;

  gdk_monitor_get_geometry (monitor, &screen);
  gtk_window_set_default_size (GTK_WINDOW (window), 400, 680); /* there is room below its top */
  gtk_window_set_child (GTK_WINDOW (window), over);
  gtk_window_present (GTK_WINDOW (window));
  settle (300);

  menu = open_menu (over, 3);
  button = banyan_menu_add_button (menu, "Last");
  settle (100);
  entry = gtk_widget_get_height (button);
  g_assert_cmpint (entry, >, 0);
  g_assert_cmpint (gtk_widget_get_height (menu), >=, 4 * entry);
  g_assert_cmpint (gtk_widget_get_height (menu), <, 4 * entry + 100); /* its edge and shadow */
  g_object_add_weak_pointer (G_OBJECT (menu), (gpointer *) &menu);
  g_signal_emit_by_name (button, "clicked");
  settle (500);
  g_assert_null (menu);

  menu = open_menu (over, 100);
  g_assert_cmpint (gtk_widget_get_height (menu), >, screen.height / 2);
  g_assert_cmpint (gtk_widget_get_height (menu), <, screen.height * 7 / 10);
  gtk_popover_popdown (GTK_POPOVER (menu));
  settle (500);
  gtk_window_destroy (GTK_WINDOW (window));
  settle (100);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
  gtk_init ();
  g_test_add_func ("/menu", test_menu);
  return g_test_run ();
}
