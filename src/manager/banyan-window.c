/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The window of Banyan. Empty for now: the columns come with the folder model.
 */
#include "banyan-window.h"

struct _BanyanWindow
{
  GtkApplicationWindow parent_instance;
};

G_DEFINE_FINAL_TYPE (BanyanWindow, banyan_window, GTK_TYPE_APPLICATION_WINDOW)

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
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  widget_class->map = banyan_window_map;
}

static void
banyan_window_init (BanyanWindow *self)
{
  gtk_window_set_title (GTK_WINDOW (self), "Banyan");
  gtk_window_set_default_size (GTK_WINDOW (self), 960, 600);
}

BanyanWindow *
banyan_window_new (GtkApplication *application)
{
  return g_object_new (BANYAN_TYPE_WINDOW, "application", application, NULL);
}
