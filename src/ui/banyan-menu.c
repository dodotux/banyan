/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A menu for one use, at a point of a widget: made when it is asked for, gone once it has closed. The widget it
 * is over has to unparent it when it is disposed itself, as any child, and a layout of its own to leave it out.
 */
#include "banyan-menu.h"

GtkWidget *
banyan_menu_new (void)
{
  GtkWidget *menu = gtk_popover_new ();

  gtk_widget_add_css_class (menu, "menu-of-row");
  gtk_popover_set_child (GTK_POPOVER (menu), gtk_box_new (GTK_ORIENTATION_VERTICAL, 0));
  return menu;
}

void
banyan_menu_add (GtkWidget *menu, GtkWidget *entry)
{
  gtk_box_append (GTK_BOX (gtk_popover_get_child (GTK_POPOVER (menu))), entry);
}

/* A click on it closes the menu; what else it does, the caller connects or gives it as an action. */
GtkWidget *
banyan_menu_add_button (GtkWidget *menu, const char *text)
{
  GtkWidget *button = gtk_button_new_with_label (text);

  gtk_label_set_xalign (GTK_LABEL (gtk_button_get_child (GTK_BUTTON (button))), 0);
  gtk_widget_add_css_class (button, "flat");
  g_signal_connect_object (button, "clicked", G_CALLBACK (gtk_popover_popdown), menu, G_CONNECT_SWAPPED);
  banyan_menu_add (menu, button);
  return button;
}

/* Between what is there and what comes; at the top there is nothing to part. */
void
banyan_menu_add_line (GtkWidget *menu)
{
  if (gtk_widget_get_first_child (gtk_popover_get_child (GTK_POPOVER (menu))) != NULL)
    banyan_menu_add (menu, gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));
}

static gboolean
menu_leave (gpointer menu)
{
  g_object_set_data (G_OBJECT (menu), "leaves", NULL);
  gtk_widget_unparent (menu);
  return G_SOURCE_REMOVE;
}

/* Not at once: what was chosen in it is done after it has closed. It is not held until then: a widget that
 * outlives its window keeps the actions of that window, and with them a pointer to it. */
static void
menu_closed (GtkWidget *menu)
{
  if (g_object_get_data (G_OBJECT (menu), "leaves") == NULL)
    g_object_set_data (G_OBJECT (menu), "leaves", GUINT_TO_POINTER (g_idle_add (menu_leave, menu)));
}

static void
menu_destroyed (GtkWidget *menu)
{
  guint id = GPOINTER_TO_UINT (g_object_steal_data (G_OBJECT (menu), "leaves"));

  if (id != 0)
    g_source_remove (id);
}

/* X, Y: in OVER, the corner of the menu. */
void
banyan_menu_open (GtkWidget *menu, GtkWidget *over, double x, double y)
{
  gtk_widget_set_parent (menu, over);
  gtk_popover_set_has_arrow (GTK_POPOVER (menu), FALSE);
  gtk_popover_set_position (GTK_POPOVER (menu), GTK_POS_BOTTOM);
  gtk_widget_set_halign (menu, GTK_ALIGN_START);
  gtk_popover_set_pointing_to (GTK_POPOVER (menu), &(GdkRectangle) { (int) x, (int) y, 1, 1 });
  g_signal_connect_after (menu, "closed", G_CALLBACK (menu_closed), NULL);
  g_signal_connect (menu, "destroy", G_CALLBACK (menu_destroyed), NULL);
  gtk_popover_popup (GTK_POPOVER (menu));
}
