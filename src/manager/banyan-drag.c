/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#include "banyan-drag.h"

static gpointer
drag_copy (gpointer data)
{
  const BanyanDrag *self = data;
  BanyanDrag *copy = g_new (BanyanDrag, 1);

  *copy = *self;
  copy->id = g_strdup (self->id);
  copy->file = self->file != NULL ? g_object_ref (self->file) : NULL;
  return copy;
}

static void
drag_free (gpointer data)
{
  BanyanDrag *self = data;

  g_free (self->id);
  g_clear_object (&self->file);
  g_free (self);
}

G_DEFINE_BOXED_TYPE (BanyanDrag, banyan_drag, drag_copy, drag_free)

GdkContentProvider *
banyan_drag_provider (BanyanDragKind kind, BanyanSection section, const char *id, GFile *file)
{
  BanyanDrag drag = { kind, section, (char *) id, file };

  return gdk_content_provider_new_typed (BANYAN_TYPE_DRAG, &drag);
}

/* What goes with the pointer: the name of the thing, and its icon if it has one. */
void
banyan_drag_set_name (GtkDragSource *source, const char *name, GIcon *icon)
{
  g_object_set_data_full (G_OBJECT (source), "name", g_strdup (name), g_free);
  g_object_set_data_full (G_OBJECT (source), "icon", icon != NULL ? g_object_ref (icon) : NULL, g_object_unref);
}

static void
drag_begins (GtkDragSource *source, GdkDrag *drag, gpointer data)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 7);
  GtkWidget *label = gtk_label_new (g_object_get_data (G_OBJECT (source), "name"));
  GIcon *icon = g_object_get_data (G_OBJECT (source), "icon");

  gtk_widget_add_css_class (box, "banyan-drag");
  gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 32);
  if (icon != NULL)
    gtk_box_append (GTK_BOX (box), gtk_image_new_from_gicon (icon));
  gtk_box_append (GTK_BOX (box), label);
  gtk_drag_icon_set_child (GTK_DRAG_ICON (gtk_drag_icon_get_for_drag (drag)), box);
  /* Beside the pointer, which has to see where it goes. */
  gdk_drag_set_hotspot (drag, -10, -8);
}

/* Things can be dragged out of WIDGET: PREPARE says what is at a point (NULL: nothing) and gives it a name; it
 * is called with WIDGET as its data. */
void
banyan_drag_add_source (GtkWidget *widget, BanyanDragFunc prepare)
{
  GtkDragSource *source = gtk_drag_source_new ();

  /* Before the rows, which take a click for themselves. */
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (source), GTK_PHASE_CAPTURE);
  gtk_drag_source_set_actions (source, GDK_ACTION_COPY);
  g_signal_connect (source, "prepare", G_CALLBACK (prepare), widget);
  g_signal_connect (source, "drag-begin", G_CALLBACK (drag_begins), NULL);
  gtk_widget_add_controller (widget, GTK_EVENT_CONTROLLER (source));
}
