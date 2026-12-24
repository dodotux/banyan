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
};

G_DEFINE_FINAL_TYPE (BanyanWindow, banyan_window, GTK_TYPE_APPLICATION_WINDOW)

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

static void
window_go (BanyanWindow *self, GFile *location)
{
  gtk_widget_grab_focus (self->pane);
  banyan_pane_show_location (BANYAN_PANE (self->pane), location);
}

static void
window_path_closed (BanyanWindow *self)
{
  gtk_widget_grab_focus (self->pane);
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

BanyanWindow *
banyan_window_new (GtkApplication *application, GSettings *settings)
{
  BanyanWindow *self = g_object_new (BANYAN_TYPE_WINDOW, "application", application, NULL);
  g_autoptr (GAction) show_hidden = g_settings_create_action (settings, "show-hidden");
  g_autoptr (GSimpleAction) location = g_simple_action_new ("location", NULL);
  GtkWidget *frame;

  self->pane = banyan_pane_new (settings);
  self->status = banyan_status_new ();
  self->path = banyan_path_new ();
  g_signal_connect_object (self->path, "go", G_CALLBACK (window_go), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->path, "closed", G_CALLBACK (window_path_closed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->pane, "changed", G_CALLBACK (window_pane_changed), self, G_CONNECT_SWAPPED);
  g_signal_connect (self, "notify::is-active", G_CALLBACK (window_is_active), NULL);
  frame = banyan_frame_new (banyan_toolbar_new (self->path), self->pane, self->status);
  g_signal_connect_object (frame, "slide", G_CALLBACK (banyan_pane_slide), self->pane, G_CONNECT_SWAPPED);
  gtk_window_set_child (GTK_WINDOW (self), frame);
  g_action_map_add_action (G_ACTION_MAP (self), show_hidden);
  g_signal_connect_object (location, "activate", G_CALLBACK (window_edit_path), self, G_CONNECT_SWAPPED);
  g_action_map_add_action (G_ACTION_MAP (self), G_ACTION (location));
  return self;
}
