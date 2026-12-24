/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The window of Banyan: the toolbar, one pane and the status line in a frame. It holds nothing about a
 * folder itself; what stands around the pane shows what the pane says.
 */
#include "banyan-window.h"
#include "banyan-frame.h"
#include "banyan-pane.h"
#include "banyan-path.h"
#include "banyan-status.h"
#include "banyan-toolbar.h"
#include "banyan-view.h"

struct _BanyanWindow
{
  GtkApplicationWindow parent_instance;

  GtkWidget *pane;
  GtkWidget *path;
  GtkWidget *status;
  GSimpleAction *back;
  GSimpleAction *forward;
  guint focus_id;
  gboolean focus_files; /* wherever the focus is by then */
};

G_DEFINE_FINAL_TYPE (BanyanWindow, banyan_window, GTK_TYPE_APPLICATION_WINDOW)

static void
window_update_steps (BanyanWindow *self)
{
  gboolean back = banyan_pane_can_step (BANYAN_PANE (self->pane), -1);
  gboolean forward = banyan_pane_can_step (BANYAN_PANE (self->pane), 1);

  if (back == g_action_get_enabled (G_ACTION (self->back)) && forward == g_action_get_enabled (G_ACTION (self->forward)))
    return;
  g_simple_action_set_enabled (self->back, back);
  g_simple_action_set_enabled (self->forward, forward);
  g_debug ("steps: %s, %s", g_action_get_enabled (G_ACTION (self->back)) ? "back" : "no back",
           g_action_get_enabled (G_ACTION (self->forward)) ? "forward" : "no forward");
}

static void
window_pane_changed (BanyanWindow *self)
{
  GFile *dir;
  g_autofree char *title = NULL;

  if (self->status == NULL)
    return;
  dir = banyan_pane_get_dir (BANYAN_PANE (self->pane));
  title = banyan_dir_title (dir);
  /* For the list of windows: the window itself shows the path. */
  gtk_window_set_title (GTK_WINDOW (self), title);
  window_update_steps (self);
  banyan_path_set (BANYAN_PATH (self->path), banyan_pane_get_root (BANYAN_PANE (self->pane)), dir);
  banyan_status_follow (BANYAN_STATUS (self->status), dir, banyan_pane_get_selection (BANYAN_PANE (self->pane)));
}

/* A folder is shown; of a file, the folder it is in, with the file selected. */
void
banyan_window_show_location (BanyanWindow *self, GFile *location)
{
  g_return_if_fail (BANYAN_IS_WINDOW (self));

  banyan_pane_show_location (BANYAN_PANE (self->pane), location);
}

static gboolean
window_focus_pane (gpointer data)
{
  BanyanWindow *self = data;

  self->focus_id = 0;
  if ((self->focus_files && !banyan_path_is_edited (BANYAN_PATH (self->path)))
      || gtk_window_get_focus (GTK_WINDOW (self)) == NULL)
    gtk_widget_grab_focus (self->pane);
  self->focus_files = FALSE;
  return G_SOURCE_REMOVE;
}

/* What had the focus is gone, a button of a toolbar that was built anew: the keys go to the files. */
static void
window_focus_moved (BanyanWindow *self)
{
  if (self->pane != NULL && self->focus_id == 0 && gtk_window_get_focus (GTK_WINDOW (self)) == NULL)
    self->focus_id = g_idle_add (window_focus_pane, self);
}

static void
window_go (BanyanWindow *self, GFile *location)
{
  gtk_widget_grab_focus (self->pane);
  banyan_pane_show_location (BANYAN_PANE (self->pane), location);
}

/* The text of the path or a list was closed. GTK gives the focus to the button of a list after it has said
 * so: the files get it a turn later. */
static void
window_focus_files (BanyanWindow *self)
{
  if (self->pane == NULL)
    return;
  gtk_widget_grab_focus (self->pane);
  self->focus_files = TRUE;
  if (self->focus_id == 0)
    self->focus_id = g_idle_add (window_focus_pane, self);
}

static void
window_step (BanyanWindow *self, int by)
{
  if (self->pane != NULL)
    banyan_pane_step (BANYAN_PANE (self->pane), by);
}

static void
window_back (BanyanWindow *self)
{
  window_step (self, -1);
}

static void
window_forward (BanyanWindow *self)
{
  window_step (self, 1);
}

/* The two buttons at the side of a mouse. */
static void
side_button_pressed (GtkGestureClick *gesture, int n_press, double x, double y, BanyanWindow *self)
{
  guint button = gtk_gesture_single_get_current_button (GTK_GESTURE_SINGLE (gesture));

  if (button == 8 || button == 9)
    window_step (self, button == 8 ? -1 : 1);
  gtk_gesture_set_state (GTK_GESTURE (gesture),
                         button == 8 || button == 9 ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}

static void
window_edit_path (BanyanWindow *self)
{
  if (self->path != NULL)
    banyan_path_edit (BANYAN_PATH (self->path));
}

static void
window_is_active (BanyanWindow *self)
{
  if (self->status != NULL && gtk_window_is_active (GTK_WINDOW (self)))
    banyan_status_refresh (BANYAN_STATUS (self->status));
}

static void
banyan_window_map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_window_parent_class)->map (widget);
  /* Tests wait for this line (G_MESSAGES_DEBUG=banyan); it is no interface. */
  g_debug ("window mapped");
}

static void
banyan_window_dispose (GObject *object)
{
  BanyanWindow *self = BANYAN_WINDOW (object);

  /* They go with the content of the window, and what is said on the way is not for them. */
  self->pane = self->path = self->status = NULL;
  g_clear_handle_id (&self->focus_id, g_source_remove);
  g_clear_object (&self->back);
  g_clear_object (&self->forward);
  G_OBJECT_CLASS (banyan_window_parent_class)->dispose (object);
}

static void
banyan_window_class_init (BanyanWindowClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_window_dispose;
  GTK_WIDGET_CLASS (klass)->map = banyan_window_map;
}

static void
banyan_window_init (BanyanWindow *self)
{
  GtkWidget *none = gtk_header_bar_new ();

  gtk_window_set_title (GTK_WINDOW (self), "Banyan");
  gtk_window_set_default_size (GTK_WINDOW (self), 960, 600);
  /* A title bar that is not seen: the window has a frame of its own and none from the compositor, and the
   * toolbar can stand right of the sidebar, where a title bar cannot. */
  gtk_widget_set_visible (none, FALSE);
  gtk_window_set_titlebar (GTK_WINDOW (self), none);
  gtk_widget_add_css_class (GTK_WIDGET (self), "banyan");
  /* The corners are round. */
  gtk_widget_set_overflow (GTK_WIDGET (self), GTK_OVERFLOW_HIDDEN);
}

static GSimpleAction *
window_add_action (BanyanWindow *self, const char *name, GCallback callback)
{
  GSimpleAction *action = g_simple_action_new (name, NULL);

  g_signal_connect_object (action, "activate", callback, self, G_CONNECT_SWAPPED);
  g_action_map_add_action (G_ACTION_MAP (self), G_ACTION (action));
  return action;
}

BanyanWindow *
banyan_window_new (GtkApplication *application, GSettings *settings)
{
  BanyanWindow *self = g_object_new (BANYAN_TYPE_WINDOW, "application", application, NULL);
  g_autoptr (GAction) show_hidden = g_settings_create_action (settings, "show-hidden");
  g_autoptr (GSettings) view_settings = banyan_view_settings_new ("columns");
  g_autoptr (GSimpleAction) location = window_add_action (self, "location", G_CALLBACK (window_edit_path));
  GtkGesture *click = gtk_gesture_click_new ();
  GtkWidget *toolbar, *frame;

  self->back = window_add_action (self, "back", G_CALLBACK (window_back));
  self->forward = window_add_action (self, "forward", G_CALLBACK (window_forward));
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click), 0);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (click), GTK_PHASE_CAPTURE);
  g_signal_connect (click, "pressed", G_CALLBACK (side_button_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (click));

  self->pane = banyan_pane_new (settings);
  self->status = banyan_status_new ();
  self->path = banyan_path_new ();
  window_update_steps (self);
  g_signal_connect_object (self->path, "go", G_CALLBACK (window_go), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->path, "closed", G_CALLBACK (window_focus_files), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->pane, "changed", G_CALLBACK (window_pane_changed), self, G_CONNECT_SWAPPED);
  g_signal_connect (self, "notify::is-active", G_CALLBACK (window_is_active), NULL);
  g_signal_connect (self, "notify::focus-widget", G_CALLBACK (window_focus_moved), NULL);
  toolbar = banyan_toolbar_new (self->path, settings, view_settings);
  g_signal_connect_object (toolbar, "closed", G_CALLBACK (window_focus_files), self, G_CONNECT_SWAPPED);
  frame = banyan_frame_new (toolbar, self->pane, self->status);
  g_signal_connect_object (frame, "slide", G_CALLBACK (banyan_pane_slide), self->pane, G_CONNECT_SWAPPED);
  gtk_window_set_child (GTK_WINDOW (self), frame);
  g_action_map_add_action (G_ACTION_MAP (self), show_hidden);
  return self;
}
