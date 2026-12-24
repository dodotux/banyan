/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The bar at the top of the window, in place of a title bar: its empty parts move the window, a double
 * click there maximizes it, and the buttons of the window stand where GTK's settings put them.
 */
#include "banyan-toolbar.h"

struct _BanyanToolbar
{
  GtkWidget parent_instance;

  GtkWidget *handle;
  GtkWidget *items;
};

G_DEFINE_FINAL_TYPE (BanyanToolbar, banyan_toolbar, GTK_TYPE_WIDGET)

static void
banyan_toolbar_dispose (GObject *object)
{
  g_clear_pointer (&BANYAN_TOOLBAR (object)->handle, gtk_widget_unparent);
  G_OBJECT_CLASS (banyan_toolbar_parent_class)->dispose (object);
}

static void
banyan_toolbar_class_init (BanyanToolbarClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_toolbar_dispose;
  gtk_widget_class_set_layout_manager_type (GTK_WIDGET_CLASS (klass), GTK_TYPE_BIN_LAYOUT);
  gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "bar");
}

static GtkWidget *
controls_new (GtkPackType side)
{
  GtkWidget *controls = gtk_window_controls_new (side);

  gtk_widget_set_valign (controls, GTK_ALIGN_CENTER);
  g_object_bind_property (controls, "empty", controls, "visible", G_BINDING_SYNC_CREATE | G_BINDING_INVERT_BOOLEAN);
  return controls;
}

static void
banyan_toolbar_init (BanyanToolbar *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);

  self->items = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (self->items, "items");
  gtk_widget_set_hexpand (self->items, TRUE);
  gtk_box_append (GTK_BOX (box), controls_new (GTK_PACK_START));
  gtk_box_append (GTK_BOX (box), self->items);
  gtk_box_append (GTK_BOX (box), controls_new (GTK_PACK_END));
  self->handle = gtk_window_handle_new ();
  gtk_window_handle_set_child (GTK_WINDOW_HANDLE (self->handle), box);
  gtk_widget_set_parent (self->handle, GTK_WIDGET (self));
}

GtkWidget *
banyan_toolbar_new (GtkWidget *path)
{
  BanyanToolbar *self = g_object_new (BANYAN_TYPE_TOOLBAR, NULL);

  gtk_widget_set_hexpand (path, TRUE);
  gtk_widget_set_valign (path, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (self->items), path);
  return GTK_WIDGET (self);
}
