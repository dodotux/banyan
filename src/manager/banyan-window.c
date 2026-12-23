/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The window of Banyan. It holds one pane, and nothing about a folder itself; the path, the toolbar and
 * the panels at the sides come next.
 */
#include "banyan-window.h"
#include "banyan-pane.h"
#include "banyan-view.h"

struct _BanyanWindow
{
  GtkApplicationWindow parent_instance;

  GtkWidget *pane;
};

G_DEFINE_FINAL_TYPE (BanyanWindow, banyan_window, GTK_TYPE_APPLICATION_WINDOW)

static void
window_update_title (BanyanWindow *self)
{
  GFile *dir = banyan_pane_get_dir (BANYAN_PANE (self->pane));
  g_autofree char *title = dir != NULL ? banyan_dir_title (dir) : g_strdup ("Banyan");

  gtk_window_set_title (GTK_WINDOW (self), title);
}

/* A folder is shown; of a file, the folder it is in, with the file selected. */
void
banyan_window_show_location (BanyanWindow *self, GFile *location)
{
  g_return_if_fail (BANYAN_IS_WINDOW (self));

  banyan_pane_show_location (BANYAN_PANE (self->pane), location);
}

static void
banyan_window_map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_window_parent_class)->map (widget);
  /* Tests wait for this line (G_MESSAGES_DEBUG=banyan); it is no interface. */
  g_debug ("window mapped");
}

static void
banyan_window_class_init (BanyanWindowClass *klass)
{
  GTK_WIDGET_CLASS (klass)->map = banyan_window_map;
}

static void
banyan_window_init (BanyanWindow *self)
{
  gtk_window_set_title (GTK_WINDOW (self), "Banyan");
  gtk_window_set_default_size (GTK_WINDOW (self), 960, 600);
  gtk_widget_set_size_request (GTK_WIDGET (self), 480, 320);
}

BanyanWindow *
banyan_window_new (GtkApplication *application, GSettings *settings)
{
  BanyanWindow *self = g_object_new (BANYAN_TYPE_WINDOW, "application", application, NULL);
  g_autoptr (GAction) show_hidden = g_settings_create_action (settings, "show-hidden");

  self->pane = banyan_pane_new (settings);
  g_signal_connect_object (self->pane, "changed", G_CALLBACK (window_update_title), self, G_CONNECT_SWAPPED);
  gtk_window_set_child (GTK_WINDOW (self), self->pane);
  g_action_map_add_action (G_ACTION_MAP (self), show_hidden);
  return self;
}
