/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The window of Banyan: the sidebar, the toolbar, one pane and the status line in a frame. It holds nothing about a
 * folder itself; what stands around the pane shows what the pane says.
 */
#include "banyan-window.h"
#include "banyan-about-window.h"
#include "banyan-frame.h"
#include "banyan-pane.h"
#include "banyan-path.h"
#include "banyan-preview-client.h"
#include "banyan-preview-pane.h"
#include "banyan-sidebar.h"
#include "banyan-status.h"
#include "banyan-toolbar.h"
#include "banyan-view.h"
#include "banyan-folder.h"

#include <string.h>

struct _BanyanWindow
{
  GtkApplicationWindow parent_instance;

  GSettings *settings;
  BanyanPlaces *places;
  BanyanState *state;
  GtkWidget *frame;
  GtkWidget *toolbar;
  GtkWidget *sidebar; /* NULL until it is shown the first time, and so is the preview pane */
  GtkWidget *preview;
  GtkWidget *pane;
  GtkWidget *path;
  GtkWidget *status;
  GSimpleAction *back;
  GSimpleAction *forward;
  GSimpleAction *rename;
  GSimpleAction *trash;
  GSimpleAction *show_preview; /* its state: the pane is seen */
  gboolean preview_over;       /* over the files, as there is no room beside them; of this window alone */
  guint preview_id;
  BanyanPreviewClient *shows; /* the window that Space opens; NULL until it does */
  gboolean space_down;
  guint shown_at;             /* the file it shows, among those beside it */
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

/* The file at POSITION; NULL: there is none. */
static GFile *
window_dup_file (GtkSelectionModel *selection, guint position)
{
  g_autoptr (BanyanFile) file = g_list_model_get_item (G_LIST_MODEL (selection), position);
  BanyanFolder *folder = BANYAN_FOLDER (gtk_multi_selection_get_model (GTK_MULTI_SELECTION (selection)));

  return file != NULL ? g_file_get_child (banyan_folder_get_dir (folder), banyan_file_get_name (file)) : NULL;
}

/* The first file that is selected goes to the preview window, and which one is likely to be next: the picture after it, on the way the user
 * went last. FLIP: when that shows the file already it is closed. */
static void
window_show_selected (BanyanWindow *self, gboolean flip)
{
  GtkSelectionModel *selection = banyan_pane_get_selection (BANYAN_PANE (self->pane));
  g_autoptr (GtkBitset) selected = selection != NULL ? gtk_selection_model_get_selection (selection) : NULL;
  g_autoptr (GFile) file = NULL, next = NULL;
  guint at, n;
  gboolean back;

  if (selected == NULL || gtk_bitset_is_empty (selected))
    return;
  at = gtk_bitset_get_minimum (selected);
  n = g_list_model_get_n_items (G_LIST_MODEL (selection));
  back = at > 0 && (at < self->shown_at || at + 1 >= n);
  self->shown_at = at;
  file = window_dup_file (selection, at);
  if (file == NULL)
    return;
  if (n > 1 && gtk_bitset_get_size (selected) == 1)
    {
      g_autofree char *name = NULL;

      next = window_dup_file (selection, back ? at - 1 : at + 1);
      name = next != NULL ? g_file_get_basename (next) : NULL;
      if (name == NULL || !g_str_has_prefix (banyan_type_of_name (name, BANYAN_KIND_FILE), "image/"))
        g_clear_object (&next);
    }
  banyan_preview_client_show (self->shows, GTK_WINDOW (self), file, next, flip);
}

static gboolean
window_is_shown_from (BanyanWindow *self)
{
  return self->shows != NULL && banyan_preview_client_is_of (self->shows, GTK_WINDOW (self));
}

/* An arrow in the preview window. */
static void
shown_step (BanyanWindow *self, GtkDirectionType direction)
{
  if (self->pane != NULL && window_is_shown_from (self))
    banyan_pane_step_file (BANYAN_PANE (self->pane), direction);
}

static void
shown_enter (BanyanWindow *self, GFile *folder)
{
  if (self->pane != NULL && window_is_shown_from (self))
    banyan_pane_enter (BANYAN_PANE (self->pane));
}

/* Space, or BY_KEY is FALSE. The key is told again and again while it is held down, and the window would come and go. */
static void
window_preview_pressed (BanyanWindow *self, gboolean by_key)
{
  GDBusConnection *connection = g_application_get_dbus_connection (G_APPLICATION (gtk_window_get_application (GTK_WINDOW (self))));

  if ((by_key && self->space_down) || connection == NULL)
    return;
  self->space_down = by_key;
  if (self->shows == NULL)
    {
      self->shows = banyan_preview_client_get (connection);
      g_signal_connect_object (self->shows, "step", G_CALLBACK (shown_step), self, G_CONNECT_SWAPPED);
      g_signal_connect_object (self->shows, "enter", G_CALLBACK (shown_enter), self, G_CONNECT_SWAPPED);
    }
  window_show_selected (self, TRUE);
}

static void
window_key_released (BanyanWindow *self, guint keyval)
{
  if (keyval == GDK_KEY_space || keyval == GDK_KEY_KP_Space)
    self->space_down = FALSE;
  if (self->pane != NULL)
    banyan_pane_key_released (BANYAN_PANE (self->pane), keyval);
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
  g_simple_action_set_enabled (self->rename, banyan_pane_can_rename (BANYAN_PANE (self->pane)));
  g_simple_action_set_enabled (self->trash, banyan_pane_can_trash (BANYAN_PANE (self->pane)));
  banyan_path_set (BANYAN_PATH (self->path), banyan_pane_get_root (BANYAN_PANE (self->pane)), dir);
  if (self->sidebar != NULL)
    banyan_sidebar_follow (BANYAN_SIDEBAR (self->sidebar), banyan_pane_get_root (BANYAN_PANE (self->pane)), dir);
  if (self->preview != NULL)
    banyan_preview_pane_follow (BANYAN_PREVIEW_PANE (self->preview), banyan_pane_get_selection (BANYAN_PANE (self->pane)));
  banyan_status_follow (BANYAN_STATUS (self->status), dir, banyan_pane_get_selection (BANYAN_PANE (self->pane)));
  if (window_is_shown_from (self))
    window_show_selected (self, FALSE);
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

static void
window_visit (BanyanWindow *self, GFile *place)
{
  gtk_widget_grab_focus (self->pane);
  banyan_pane_show_place (BANYAN_PANE (self->pane), place);
}

static void
window_connect (BanyanWindow *self, const char *disk)
{
  gtk_widget_grab_focus (self->pane);
  banyan_pane_connect (BANYAN_PANE (self->pane), disk);
}

/* What is asked for in one window may fail after the user has gone on to another: that one says so. */
static void
window_favorites_failed (BanyanWindow *self, const char *text)
{
  if (self->pane != NULL && gtk_window_is_active (GTK_WINDOW (self)))
    banyan_pane_say (BANYAN_PANE (self->pane), text);
}

static void
window_add_to (BanyanWindow *self, BanyanSection section, GVariant *uri)
{
  g_autoptr (GFile) folder = g_file_new_for_uri (g_variant_get_string (uri, NULL));

  banyan_places_add (self->places, section, folder);
}

static void
window_add_favorite (BanyanWindow *self, GVariant *uri)
{
  window_add_to (self, BANYAN_SECTION_FAVORITES, uri);
}

static void
window_add_place (BanyanWindow *self, GVariant *uri)
{
  window_add_to (self, BANYAN_SECTION_PLACES, uri);
}

/* The folder the user is at, by the key. */
static void
window_favorite (BanyanWindow *self)
{
  g_autoptr (GFile) folder = self->pane != NULL ? banyan_pane_dup_folder (BANYAN_PANE (self->pane)) : NULL;

  if (folder != NULL)
    banyan_places_add (self->places, BANYAN_SECTION_FAVORITES, folder);
}

/* The preview pane as it is asked for: beside the files as the settings say, for all windows, and where there is no room for
 * that over them, in this window. */
static gboolean
window_wants_preview (BanyanWindow *self)
{
  return banyan_frame_has_room_for_preview (BANYAN_FRAME (self->frame)) ? g_settings_get_boolean (self->settings, "preview-pane")
                                                                       : self->preview_over;
}

static void
window_show_panels (BanyanWindow *self)
{
  int width = banyan_state_get_preview (self->state);
  gboolean fits = banyan_frame_has_room_for_preview (BANYAN_FRAME (self->frame));

  /* It is made when it is first seen. */
  if (self->preview == NULL && window_wants_preview (self))
    {
      GtkSelectionModel *selection = banyan_pane_get_selection (BANYAN_PANE (self->pane));

      self->preview = banyan_preview_pane_new (self->settings);
      banyan_preview_pane_set_words_alone (BANYAN_PREVIEW_PANE (self->preview), banyan_pane_shows_picture (BANYAN_PANE (self->pane)));
      if (selection != NULL)
        banyan_preview_pane_follow (BANYAN_PREVIEW_PANE (self->preview), selection);
      banyan_frame_set_preview (BANYAN_FRAME (self->frame), self->preview);
    }
  if (self->preview != NULL && fits)
    gtk_widget_remove_css_class (self->preview, "over");
  else if (self->preview != NULL)
    gtk_widget_add_css_class (self->preview, "over");
  banyan_frame_show_panels (BANYAN_FRAME (self->frame),
                            &(BanyanPanels) {
                                .sidebar = g_settings_get_boolean (self->settings, "sidebar") ? banyan_state_get_sidebar (self->state) : 0,
                                .preview = g_settings_get_boolean (self->settings, "preview-pane") ? width : 0,
                                .preview_over = self->preview_over ? width : 0,
                            });
}

/* The settings, the key or the width of the window have changed what is to be seen of the pane. */
static void
window_update_preview (BanyanWindow *self)
{
  if (self->pane == NULL)
    return;
  /* With room beside the files again there is nothing over them. */
  if (banyan_frame_has_room_for_preview (BANYAN_FRAME (self->frame)))
    self->preview_over = FALSE;
  window_show_panels (self);
  g_simple_action_set_state (self->show_preview, g_variant_new_boolean (window_wants_preview (self)));
}

static gboolean
window_preview_idle (gpointer data)
{
  BanyanWindow *self = data;

  self->preview_id = 0;
  window_update_preview (self);
  return G_SOURCE_REMOVE;
}

static void
window_flip_preview (BanyanWindow *self)
{
  if (self->pane == NULL)
    return;
  if (banyan_frame_has_room_for_preview (BANYAN_FRAME (self->frame)))
    /* The windows hear of that, and this one is one of them. */
    g_settings_set_boolean (self->settings, "preview-pane", !g_settings_get_boolean (self->settings, "preview-pane"));
  else
    {
      self->preview_over = !self->preview_over;
      window_update_preview (self);
    }
}

/* Escape, when nothing else had a use for it. */
static gboolean
window_key_pressed (BanyanWindow *self, guint keyval)
{
  if (keyval != GDK_KEY_Escape || !self->preview_over)
    return GDK_EVENT_PROPAGATE;
  window_flip_preview (self);
  return GDK_EVENT_STOP;
}

/* As the settings say; the sidebar is made when it is first shown. */
static void
window_show_sidebar (BanyanWindow *self)
{
  gboolean show = g_settings_get_boolean (self->settings, "sidebar");
  GtkWidget *focus;

  if (self->pane == NULL)
    return;
  if (show && self->sidebar == NULL)
    {
      /* A row is as high as in the columns, whichever view is beside it. */
      g_autoptr (GSettings) view_settings = banyan_view_settings_new ("columns");
      GFile *dir = banyan_pane_get_dir (BANYAN_PANE (self->pane));

      banyan_places_start (self->places);
      /* Before the window is there the application sees to it, after it. */
      if (gtk_widget_get_mapped (GTK_WIDGET (self)))
        banyan_disks_start (banyan_places_get_disks (self->places), NULL);
      self->sidebar = banyan_sidebar_new (self->places, view_settings);
      g_signal_connect_object (self->sidebar, "go", G_CALLBACK (window_visit), self, G_CONNECT_SWAPPED);
      g_signal_connect_object (self->sidebar, "connect", G_CALLBACK (window_connect), self, G_CONNECT_SWAPPED);
      banyan_frame_set_sidebar (BANYAN_FRAME (self->frame), self->sidebar);
      if (dir != NULL)
        banyan_sidebar_follow (BANYAN_SIDEBAR (self->sidebar), banyan_pane_get_root (BANYAN_PANE (self->pane)), dir);
    }
  /* What goes out of sight must not keep the keys. */
  focus = gtk_window_get_focus (GTK_WINDOW (self));
  if (!show && self->sidebar != NULL && focus != NULL && gtk_widget_is_ancestor (focus, self->sidebar))
    gtk_widget_grab_focus (self->pane);
  window_show_panels (self);
}

/* The panels are on their way, or the window has another width. */
static void
window_slid (BanyanWindow *self, int from, int to, double done)
{
  g_autoptr (GVariant) seen = NULL;

  if (self->pane == NULL)
    return;
  /* Not here: the window is being laid out. */
  seen = g_action_get_state (G_ACTION (self->show_preview));
  if (self->preview_id == 0
      && (g_variant_get_boolean (seen) != window_wants_preview (self) || (self->preview_over && banyan_frame_has_room_for_preview (BANYAN_FRAME (self->frame)))))
    self->preview_id = g_idle_add_full (G_PRIORITY_HIGH_IDLE, window_preview_idle, self, NULL);
  banyan_pane_slide (BANYAN_PANE (self->pane), from, to, done);
  if (self->sidebar != NULL)
    banyan_sidebar_set_whole (BANYAN_SIDEBAR (self->sidebar), banyan_frame_get_sidebar_whole (BANYAN_FRAME (self->frame)));
}

/* The edge of a panel is held, or let go. */
static void
window_held (BanyanWindow *self, int width, int x)
{
  if (self->pane != NULL)
    banyan_pane_hold (BANYAN_PANE (self->pane), width, x);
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

/* What is chosen in one window stays with it; the windows to come begin with it. */
static void
window_change_view (BanyanWindow *self, GVariant *name, GSimpleAction *action)
{
  g_autoptr (GVariant) now = g_action_get_state (G_ACTION (action));
  BanyanViewKind view = banyan_view_kind_from_name (g_variant_get_string (name, NULL));

  if (self->pane == NULL || g_variant_equal (now, name))
    return;
  g_simple_action_set_state (action, name);
  banyan_toolbar_set_view (BANYAN_TOOLBAR (self->toolbar), view);
  banyan_pane_set_view (BANYAN_PANE (self->pane), view);
  if (self->preview != NULL)
    banyan_preview_pane_set_words_alone (BANYAN_PREVIEW_PANE (self->preview), banyan_pane_shows_picture (BANYAN_PANE (self->pane)));
  g_settings_set_string (self->settings, "view", banyan_view_kind_name (view));
}

static void
window_zoom_in (BanyanWindow *self)
{
  if (self->pane != NULL)
    banyan_pane_zoom (BANYAN_PANE (self->pane), 1);
}

static void
window_zoom_out (BanyanWindow *self)
{
  if (self->pane != NULL)
    banyan_pane_zoom (BANYAN_PANE (self->pane), -1);
}

static void
window_zoom_reset (BanyanWindow *self)
{
  if (self->pane != NULL)
    banyan_pane_zoom (BANYAN_PANE (self->pane), 0);
}

static void
window_rename (BanyanWindow *self)
{
  if (self->pane != NULL)
    banyan_pane_rename (BANYAN_PANE (self->pane));
}

static void
window_trash (BanyanWindow *self)
{
  if (self->pane != NULL)
    banyan_pane_trash (BANYAN_PANE (self->pane));
}

static void
window_about (BanyanWindow *self)
{
  banyan_about_window_show (GTK_WINDOW (self));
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
  /* Where a key is let go of another window is told of. */
  self->space_down = FALSE;
  if (self->pane != NULL)
    banyan_pane_key_released (BANYAN_PANE (self->pane), 0);
  if (self->status == NULL || !gtk_window_is_active (GTK_WINDOW (self)))
    return;
  banyan_status_refresh (BANYAN_STATUS (self->status));
  banyan_places_refresh (self->places);
  banyan_pane_refresh (BANYAN_PANE (self->pane));
}

/* It has another size, or is maximized or not: the next window begins so, whichever is closed meanwhile. Its own size below
 * that GTK keeps. */
static void
window_resized (BanyanWindow *self)
{
  int width, height;

  if (self->pane == NULL)
    return;
  gtk_window_get_default_size (GTK_WINDOW (self), &width, &height);
  banyan_state_set_window (self->state, width, height, gtk_window_is_maximized (GTK_WINDOW (self)));
}

static gboolean
banyan_window_close_request (GtkWindow *window)
{
  banyan_state_keep_window (BANYAN_WINDOW (window)->state);
  return GTK_WINDOW_CLASS (banyan_window_parent_class)->close_request (window);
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
  static const char *const of_settings[] = { "show-hidden", "sidebar" };

  /* The window of GTK's tooltips, one for all windows, may have been over this one last: it keeps the actions,
   * and they would go on telling this window, by then gone, how the settings change. */
  for (guint i = 0; i < G_N_ELEMENTS (of_settings); i++)
    g_action_map_remove_action (G_ACTION_MAP (self), of_settings[i]);
  if (window_is_shown_from (self))
    banyan_preview_client_close (self->shows);
  if (self->shows != NULL)
    g_signal_handlers_disconnect_by_data (self->shows, self);
  g_clear_object (&self->shows);
  /* They go with the content of the window, and what is said on the way is not for them. */
  self->pane = self->path = self->status = self->frame = self->sidebar = self->preview = self->toolbar = NULL;
  g_clear_object (&self->places);
  g_clear_object (&self->state);
  g_clear_object (&self->settings);
  g_clear_handle_id (&self->focus_id, g_source_remove);
  g_clear_handle_id (&self->preview_id, g_source_remove);
  g_clear_object (&self->show_preview);
  g_clear_object (&self->rename);
  g_clear_object (&self->trash);
  g_clear_object (&self->back);
  g_clear_object (&self->forward);
  G_OBJECT_CLASS (banyan_window_parent_class)->dispose (object);
}

static void
banyan_window_class_init (BanyanWindowClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_window_dispose;
  GTK_WIDGET_CLASS (klass)->map = banyan_window_map;
  GTK_WINDOW_CLASS (klass)->close_request = banyan_window_close_request;
}

static void
banyan_window_init (BanyanWindow *self)
{
  GtkWidget *none = gtk_header_bar_new ();

  gtk_window_set_title (GTK_WINDOW (self), "Banyan");
  /* A title bar that is not seen: the window has a frame of its own and none from the compositor, and the
   * toolbar can stand right of the sidebar, where a title bar cannot. */
  gtk_widget_set_visible (none, FALSE);
  gtk_window_set_titlebar (GTK_WINDOW (self), none);
  gtk_widget_add_css_class (GTK_WIDGET (self), "banyan");
  /* The corners are round. */
  gtk_widget_set_overflow (GTK_WIDGET (self), GTK_OVERFLOW_HIDDEN);
}

/* TYPE: of what it is done to; NULL: nothing is given. */
static GSimpleAction *
window_add_action (BanyanWindow *self, const char *name, const GVariantType *type, GCallback callback)
{
  GSimpleAction *action = g_simple_action_new (name, type);

  g_signal_connect_object (action, "activate", callback, self, G_CONNECT_SWAPPED);
  g_action_map_add_action (G_ACTION_MAP (self), G_ACTION (action));
  return action;
}

BanyanWindow *
banyan_window_new (GtkApplication *application, GSettings *settings, BanyanPlaces *places, BanyanState *state)
{
  BanyanWindow *self = g_object_new (BANYAN_TYPE_WINDOW, "application", application, NULL);
  g_autoptr (GAction) show_hidden = g_settings_create_action (settings, "show-hidden");
  g_autoptr (GAction) sidebar = g_settings_create_action (settings, "sidebar");
  g_autofree char *view_name = g_settings_get_string (settings, "view");
  BanyanViewKind view = banyan_view_kind_from_name (view_name);
  g_autoptr (GSimpleAction) show_view = g_simple_action_new_stateful ("view", G_VARIANT_TYPE_STRING,
                                                                      g_variant_new_string (banyan_view_kind_name (view)));
  g_autoptr (GSimpleAction) location = window_add_action (self, "location", NULL, G_CALLBACK (window_edit_path));
  GtkGesture *click = gtk_gesture_click_new ();
  GtkEventController *keys = gtk_event_controller_key_new (), *let_go = gtk_event_controller_key_new ();
  int width, height;
  gboolean maximized;

  self->settings = g_object_ref (settings);
  self->places = g_object_ref (places);
  self->state = g_object_ref (state);
  self->back = window_add_action (self, "back", NULL, G_CALLBACK (window_back));
  self->forward = window_add_action (self, "forward", NULL, G_CALLBACK (window_forward));
  self->rename = window_add_action (self, "rename", NULL, G_CALLBACK (window_rename));
  self->trash = window_add_action (self, "trash", NULL, G_CALLBACK (window_trash));
  g_simple_action_set_enabled (self->rename, FALSE);
  g_simple_action_set_enabled (self->trash, FALSE);
  g_object_unref (window_add_action (self, "about", NULL, G_CALLBACK (window_about)));
  g_object_unref (window_add_action (self, "favorite", NULL, G_CALLBACK (window_favorite)));
  g_object_unref (window_add_action (self, "zoom-in", NULL, G_CALLBACK (window_zoom_in)));
  g_object_unref (window_add_action (self, "zoom-out", NULL, G_CALLBACK (window_zoom_out)));
  g_object_unref (window_add_action (self, "zoom-reset", NULL, G_CALLBACK (window_zoom_reset)));
  g_object_unref (window_add_action (self, "add-favorite", G_VARIANT_TYPE_STRING, G_CALLBACK (window_add_favorite)));
  g_object_unref (window_add_action (self, "add-place", G_VARIANT_TYPE_STRING, G_CALLBACK (window_add_place)));
  self->show_preview = g_simple_action_new_stateful ("preview", NULL, g_variant_new_boolean (FALSE));
  g_signal_connect_object (self->show_preview, "activate", G_CALLBACK (window_flip_preview), self, G_CONNECT_SWAPPED);
  g_action_map_add_action (G_ACTION_MAP (self), G_ACTION (self->show_preview));
  gtk_event_controller_set_propagation_phase (keys, GTK_PHASE_BUBBLE);
  g_signal_connect_swapped (keys, "key-pressed", G_CALLBACK (window_key_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), keys);
  /* Before the files: a key they took when it was pressed is told to nobody after them when it is let go. */
  gtk_event_controller_set_propagation_phase (let_go, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (let_go, "key-released", G_CALLBACK (window_key_released), self);
  gtk_widget_add_controller (GTK_WIDGET (self), let_go);
  g_signal_connect_object (places, "failed", G_CALLBACK (window_favorites_failed), self, G_CONNECT_SWAPPED);
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click), 0);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (click), GTK_PHASE_CAPTURE);
  g_signal_connect (click, "pressed", G_CALLBACK (side_button_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (click));

  self->pane = banyan_pane_new (settings, places, state, view);
  self->status = banyan_status_new ();
  self->path = banyan_path_new ();
  window_update_steps (self);
  g_signal_connect_object (self->path, "go", G_CALLBACK (window_go), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->path, "closed", G_CALLBACK (window_focus_files), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->pane, "changed", G_CALLBACK (window_pane_changed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->pane, "preview", G_CALLBACK (window_preview_pressed), self, G_CONNECT_SWAPPED);
  g_signal_connect (self, "notify::is-active", G_CALLBACK (window_is_active), NULL);
  g_signal_connect (self, "notify::focus-widget", G_CALLBACK (window_focus_moved), NULL);
  self->toolbar = banyan_toolbar_new (self->path, settings, view);
  g_signal_connect_object (self->toolbar, "closed", G_CALLBACK (window_focus_files), self, G_CONNECT_SWAPPED);
  self->frame = banyan_frame_new (self->toolbar, self->pane, self->status);
  g_signal_connect_object (self->frame, "slide", G_CALLBACK (window_slid), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->frame, "hold", G_CALLBACK (window_held), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->frame, "resized", G_CALLBACK (banyan_state_set_sidebar), state, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->frame, "preview-resized", G_CALLBACK (banyan_state_set_preview), state, G_CONNECT_SWAPPED);
  g_signal_connect_object (state, "changed", G_CALLBACK (window_show_sidebar), self, G_CONNECT_SWAPPED);
  gtk_window_set_child (GTK_WINDOW (self), self->frame);
  g_signal_connect_object (show_view, "change-state", G_CALLBACK (window_change_view), self, G_CONNECT_SWAPPED);
  g_action_map_add_action (G_ACTION_MAP (self), G_ACTION (show_view));
  g_action_map_add_action (G_ACTION_MAP (self), show_hidden);
  g_action_map_add_action (G_ACTION_MAP (self), sidebar);
  g_signal_connect_object (settings, "changed::preview-pane", G_CALLBACK (window_update_preview), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (settings, "changed::sidebar", G_CALLBACK (window_show_sidebar), self, G_CONNECT_SWAPPED);
  window_show_sidebar (self);
  banyan_state_get_window (state, &width, &height, &maximized);
  gtk_window_set_default_size (GTK_WINDOW (self), width, height);
  if (maximized)
    gtk_window_maximize (GTK_WINDOW (self));
  g_signal_connect (self, "notify::default-width", G_CALLBACK (window_resized), NULL);
  g_signal_connect (self, "notify::default-height", G_CALLBACK (window_resized), NULL);
  g_signal_connect (self, "notify::maximized", G_CALLBACK (window_resized), NULL);
  return self;
}
