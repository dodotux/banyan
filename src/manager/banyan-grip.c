/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What can be done with a folder that a view shows, whichever view it is: it can be dragged to the sidebar, and
 * the right button or a key asks for its menu. And where in a view a click selects nothing.
 */
#include "banyan-grip.h"
#include "banyan-cell.h"
#include "banyan-drag.h"
#include "banyan-view.h"

/* The folder shown at X, Y; NULL: none is. */
static BanyanCell *
folder_at (GtkWidget *view, double x, double y)
{
  GtkWidget *widget = gtk_widget_pick (view, x, y, GTK_PICK_DEFAULT), *cell;
  BanyanFile *file;

  /* The row is wider than what it shows. */
  while (widget != NULL && widget != view && !BANYAN_IS_CELL (widget) && !BANYAN_IS_CELL (gtk_widget_get_first_child (widget)))
    widget = gtk_widget_get_parent (widget);
  if (widget == NULL || widget == view)
    return NULL;
  cell = BANYAN_IS_CELL (widget) ? widget : gtk_widget_get_first_child (widget);
  file = banyan_cell_get_file (BANYAN_CELL (cell));
  return file != NULL && banyan_file_is_folder (file) ? BANYAN_CELL (cell) : NULL;
}

static GdkContentProvider *
folder_drag_prepare (GtkDragSource *source, double x, double y, gpointer data)
{
  GtkWidget *view = data;
  BanyanGripFunc free_at = g_object_get_data (G_OBJECT (view), "banyan-grip");
  BanyanCell *cell = free_at == NULL || free_at (view, x, y) ? folder_at (view, x, y) : NULL;
  g_autoptr (GFile) folder = NULL;
  g_autofree char *name = NULL;
  g_autoptr (GIcon) icon = NULL;

  if (cell == NULL)
    return NULL;
  folder = banyan_cell_dup_location (cell);
  name = banyan_file_dup_display_name (banyan_cell_get_file (cell));
  icon = banyan_file_dup_icon (banyan_cell_get_file (cell));
  banyan_drag_set_name (source, name, icon);
  return banyan_drag_provider (BANYAN_DRAG_FOLDER, 0, NULL, folder);
}

static void
open_menu (GtkWidget *view, BanyanCell *cell, double x, double y)
{
  g_autoptr (GFile) folder = banyan_cell_dup_location (cell);

  banyan_view_menu (BANYAN_VIEW (view), folder, x, y);
}

static void
menu_pressed (GtkGestureClick *gesture, int n_press, double x, double y, GtkWidget *view)
{
  BanyanCell *cell = folder_at (view, x, y);

  gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  if (cell != NULL)
    open_menu (view, cell, x, y);
}

/* The same by a key, for the file with the focus. FALSE: that is no folder. */
gboolean
banyan_grip_menu_key (GtkWidget *view)
{
  GtkWidget *focus = gtk_root_get_focus (gtk_widget_get_root (view));
  GtkWidget *cell = focus != NULL ? gtk_widget_get_first_child (focus) : NULL;
  graphene_rect_t place;

  if (cell == NULL || !BANYAN_IS_CELL (cell) || !gtk_widget_compute_bounds (cell, view, &place)
      || banyan_cell_get_file (BANYAN_CELL (cell)) == NULL || !banyan_file_is_folder (banyan_cell_get_file (BANYAN_CELL (cell))))
    return FALSE;
  open_menu (view, BANYAN_CELL (cell), place.origin.x + 24, place.origin.y + place.size.height);
  return TRUE;
}

/* Whether a click of CONTROLLER at X, Y is one that selects nothing: neither a file is there nor anything else that has a
 * use for it, and no key is held that would add to what is selected. LISTING: whose files are there; NULL: nobody's. */
gboolean
banyan_grip_is_empty_at (GtkWidget *view, GtkEventController *controller, double x, double y, BanyanListing **listing)
{
  GdkModifierType state = gtk_event_controller_get_current_event_state (controller);
  GtkWidget *before = NULL;

  *listing = NULL;
  if ((state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) != 0)
    return FALSE;
  for (GtkWidget *widget = gtk_widget_pick (view, x, y, GTK_PICK_DEFAULT); widget != NULL && widget != view;
       before = widget, widget = gtk_widget_get_parent (widget))
    {
      if (BANYAN_IS_CELL (widget) || BANYAN_IS_CELL (gtk_widget_get_first_child (widget)) || GTK_IS_BUTTON (widget)
          || GTK_IS_SCROLLBAR (widget))
        return FALSE;
      if (!BANYAN_IS_LISTING (widget))
        continue;
      *listing = BANYAN_LISTING (widget);
      /* The heading stands above the stack of the files. */
      return before == NULL || GTK_IS_STACK (before);
    }
  return TRUE;
}

/* FREE_AT (NULL: everywhere) says where a drag may begin. */
void
banyan_grip_add (GtkWidget *view, BanyanGripFunc free_at)
{
  GtkGesture *click = gtk_gesture_click_new ();

  g_object_set_data (G_OBJECT (view), "banyan-grip", free_at);
  banyan_drag_add_source (view, folder_drag_prepare);
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click), GDK_BUTTON_SECONDARY);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (click), GTK_PHASE_CAPTURE);
  g_signal_connect (click, "pressed", G_CALLBACK (menu_pressed), view);
  gtk_widget_add_controller (view, GTK_EVENT_CONTROLLER (click));
}
