/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One folder as a column: its name and how many files it shows, then the files, or a line that says why
 * there are none. The folder is read when the column first comes on the screen: of the folders above the
 * one that was asked for only those in sight cost anything. The others are watched, for they may get
 * another name.
 *
 * Signals: "selected", another selection, with whether the user made it; "updated" and "renamed", as the
 * folder says them; "activate", with a file (Enter, a double click).
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-column.h"
#include "banyan-cell.h"
#include "banyan-view.h"

#include <string.h>

/* "Reading…" is said only when the reading takes longer than this. */
#define READING_MSEC 300

struct _BanyanColumn
{
  GtkWidget parent_instance;

  GSettings *view_settings;
  GFile *dir;
  BanyanFolder *folder;
  GtkSelectionModel *selection;

  GtkWidget *heading;
  GtkWidget *title;
  GtkWidget *count;
  GtkWidget *stack;
  GtkWidget *view;
  GtkWidget *note; /* made when there is something to say; NULL until then */
  GtkWidget *note_icon;
  GtkWidget *note_text;
  GtkWidget *note_button;

  char *disk_gone;       /* the name of the disk the folder was on, which is not there; NULL: it is */
  char *select;          /* a name to select once it is listed */
  gboolean select_first; /* or whatever comes first */
  gboolean placing;      /* what is selected now was not selected by the user */
  gboolean touched;      /* the user has scrolled or selected since the folder was opened */
  gboolean loaded;
  guint load_id;
  guint reading_id;
  int row_height;

  double offset;         /* where the list is to stand, until the user moves it; less than 0: wherever it does */
  gboolean offset_given; /* it is where the user left it once, and no top of a list never seen */
  double offset_put;     /* where it was put for that: when it is elsewhere by now, the user has moved it */
  guint offset_id;       /* it is on its way there */
  int offset_frames;
};

enum
{
  SELECTED,
  UPDATED,
  RENAMED,
  ACTIVATE,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanColumn, banyan_column, GTK_TYPE_WIDGET)

static guint
column_n_files (BanyanColumn *self)
{
  return g_list_model_get_n_items (G_LIST_MODEL (self->folder));
}

static gboolean
column_has_focus (BanyanColumn *self)
{
  return gtk_widget_get_focus_child (GTK_WIDGET (self)) != NULL || gtk_widget_is_focus (GTK_WIDGET (self));
}

static gboolean
column_shows_note (BanyanColumn *self)
{
  return self->note != NULL && gtk_stack_get_visible_child (GTK_STACK (self->stack)) == self->note;
}

/* What the column shows */

static gboolean column_reading_long (gpointer data);

static void
column_expect_reading (BanyanColumn *self)
{
  if (self->reading_id == 0)
    self->reading_id = g_timeout_add (READING_MSEC, column_reading_long, self);
}

static void
column_try_again (BanyanColumn *self)
{
  gtk_widget_set_visible (self->note_button, FALSE);
  g_clear_pointer (&self->disk_gone, g_free);
  column_expect_reading (self);
  banyan_folder_reload (self->folder);
}

static void
column_say (BanyanColumn *self, const char *icon, const char *text, gboolean again)
{
  if (self->note == NULL)
    {
      self->note = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
      gtk_widget_set_valign (self->note, GTK_ALIGN_CENTER);
      gtk_widget_add_css_class (self->note, "note");
      self->note_icon = gtk_image_new ();
      gtk_image_set_pixel_size (GTK_IMAGE (self->note_icon), 24);
      self->note_text = gtk_label_new (NULL);
      gtk_label_set_wrap (GTK_LABEL (self->note_text), TRUE);
      gtk_label_set_wrap_mode (GTK_LABEL (self->note_text), PANGO_WRAP_WORD_CHAR);
      gtk_label_set_justify (GTK_LABEL (self->note_text), GTK_JUSTIFY_CENTER);
      self->note_button = gtk_button_new_with_label ("Try Again");
      gtk_widget_set_halign (self->note_button, GTK_ALIGN_CENTER);
      g_signal_connect_swapped (self->note_button, "clicked", G_CALLBACK (column_try_again), self);
      gtk_box_append (GTK_BOX (self->note), self->note_icon);
      gtk_box_append (GTK_BOX (self->note), self->note_text);
      gtk_box_append (GTK_BOX (self->note), self->note_button);
      gtk_stack_add_child (GTK_STACK (self->stack), self->note);
    }
  if (!column_shows_note (self) || strcmp (gtk_label_get_label (GTK_LABEL (self->note_text)), text) != 0)
    g_debug ("says '%s'", text);
  gtk_image_set_from_icon_name (GTK_IMAGE (self->note_icon), icon);
  gtk_widget_set_visible (self->note_icon, icon != NULL);
  gtk_label_set_label (GTK_LABEL (self->note_text), text);
  gtk_widget_set_visible (self->note_button, again);
  gtk_stack_set_visible_child (GTK_STACK (self->stack), self->note);
}

/* The files, or a line of text in their place. The focus stays in the column when what had it goes. */
static void
column_update_page (BanyanColumn *self)
{
  const GError *error = banyan_folder_get_error (self->folder);
  gboolean had_focus = column_has_focus (self), had_note = column_shows_note (self);
  guint n = column_n_files (self);
  g_autofree char *count = error == NULL && self->loaded ? g_strdup_printf ("%u", n) : NULL;

  if (self->disk_gone != NULL)
    {
      g_autofree char *text = g_strdup_printf ("“%s” is not connected", self->disk_gone);

      /* Whatever is found in its place now is another folder. */
      gtk_label_set_label (GTK_LABEL (self->count), "");
      column_say (self, "drive-harddisk-symbolic", text, TRUE);
      if (had_focus && !had_note)
        banyan_column_take_focus (self, FALSE);
      return;
    }
  gtk_label_set_label (GTK_LABEL (self->count), count != NULL ? count : "");
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED))
    column_say (self, "changes-prevent-symbolic", "You are not allowed to look into this folder", TRUE);
  else if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
    column_say (self, "dialog-warning-symbolic", "This folder is no longer here", TRUE);
  else if (error != NULL)
    column_say (self, "dialog-warning-symbolic", error->message, TRUE);
  else if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY && n == 0)
    column_say (self, NULL, banyan_folder_get_n_hidden (self->folder) > 0 ? "Only hidden files here" : "Folder is empty",
                FALSE);
  else
    gtk_stack_set_visible_child (GTK_STACK (self->stack), gtk_widget_get_parent (self->view));
  if (had_focus && had_note != column_shows_note (self))
    banyan_column_take_focus (self, FALSE);
}

static gboolean
column_reading_long (gpointer data)
{
  BanyanColumn *self = data;

  self->reading_id = 0;
  if (column_n_files (self) == 0)
    column_say (self, NULL, "Reading…", FALSE);
  return G_SOURCE_REMOVE;
}

/* How far it is scrolled */

static GtkAdjustment *
column_scroll (BanyanColumn *self)
{
  return gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (gtk_widget_get_parent (self->view)));
}

/* The user goes on from where the list is. */
static void
column_forget_offset (BanyanColumn *self)
{
  if (self->offset_id != 0)
    gtk_widget_remove_tick_callback (GTK_WIDGET (self), self->offset_id);
  self->offset_id = 0;
  self->offset = -1;
}

static gboolean
column_scroll_back (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanColumn *self = BANYAN_COLUMN (widget);

  /* How long the list is it knows only after it was laid out with the files, at the end of a frame. */
  if (++self->offset_frames < 2)
    {
      gtk_widget_queue_allocate (widget);
      return G_SOURCE_CONTINUE;
    }
  gtk_adjustment_set_value (column_scroll (self), self->offset);
  self->offset_put = gtk_adjustment_get_value (column_scroll (self));
  g_debug ("scrolled back to %d", (int) self->offset_put);
  self->offset_id = 0;
  /* What the links lead to moves them to the folders, above what is seen. */
  if (!banyan_folder_awaits_links (self->folder))
    self->offset = -1;
  return G_SOURCE_REMOVE;
}

static void
column_stand_again (BanyanColumn *self)
{
  if (self->offset_id != 0)
    return;
  self->offset_frames = 0;
  self->offset_id = gtk_widget_add_tick_callback (GTK_WIDGET (self), column_scroll_back, NULL, NULL);
}

static void
column_start_scrolling_back (BanyanColumn *self)
{
  if (self->offset < 0 || self->offset_id != 0 || !banyan_column_is_ready (self))
    return;
  /* A new list is at its top, and stays there for as long as its links are not known. */
  if (!self->offset_given && gtk_adjustment_get_value (column_scroll (self)) == 0)
    {
      self->offset_put = 0;
      if (!banyan_folder_awaits_links (self->folder))
        self->offset = -1;
      return;
    }
  column_stand_again (self);
}

/* A scrollbar that is dragged says nothing but this. */
static void
column_look_where_it_is (BanyanColumn *self)
{
  if (self->offset >= 0 && self->offset_id == 0 && banyan_column_is_ready (self)
      && gtk_adjustment_get_value (column_scroll (self)) != self->offset_put)
    column_forget_offset (self);
}

double
banyan_column_get_offset (BanyanColumn *self)
{
  column_look_where_it_is (self);
  return self->offset >= 0 ? self->offset : gtk_adjustment_get_value (column_scroll (self));
}

/* Scrolls to OFFSET, at once or when the files are there, unless the user scrolls or selects before that. */
void
banyan_column_set_offset (BanyanColumn *self, double offset)
{
  column_forget_offset (self);
  self->offset = offset;
  self->offset_given = TRUE;
  column_start_scrolling_back (self);
}

/* What is selected */

static void
column_place_at (BanyanColumn *self, guint position)
{
  self->placing = TRUE;
  self->touched = TRUE;
  gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), position, GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT, NULL);
  self->placing = FALSE;
}

/* Selects what is awaited once it is there; until the user touches the list it stays at its top while
 * files are still being added above the ones shown first. */
static void
column_place (BanyanColumn *self)
{
  gboolean ready = banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY;
  guint position;

  if (self->select != NULL && banyan_folder_find (self->folder, self->select, &position))
    {
      g_clear_pointer (&self->select, g_free);
      self->select_first = FALSE;
      /* It may be anywhere in the list, and is to be seen. */
      if (!self->offset_given)
        column_forget_offset (self);
      column_place_at (self, position);
    }
  else if (self->select_first && ready && column_n_files (self) > 0)
    {
      self->select_first = FALSE;
      column_place_at (self, 0);
    }
  else if (!self->touched && column_n_files (self) > 0)
    gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), 0, GTK_LIST_SCROLL_FOCUS, NULL);
}

static void
column_selection_changed (BanyanColumn *self)
{
  g_autoptr (BanyanFile) file = banyan_column_get_selected (self);
  gboolean by_user = !self->placing;

  self->touched = TRUE;
  if (by_user)
    {
      g_clear_pointer (&self->select, g_free);
      self->select_first = FALSE;
      column_forget_offset (self);
    }
  if (file != NULL)
    g_debug ("selected '%s'", banyan_file_get_name (file));
  g_signal_emit (self, signals[SELECTED], 0, by_user);
}

static void
column_items_changed (BanyanColumn *self)
{
  if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READING || self->select != NULL || self->select_first)
    column_place (self);
  /* The list would keep what it shows in its place, and hide what has come above it. */
  column_look_where_it_is (self);
  if (self->offset >= 0 && banyan_column_is_ready (self))
    column_stand_again (self);
  column_update_page (self);
}

static void
column_updated (BanyanColumn *self)
{
  /* A folder that was read already is ready all the while it is read again: this is the end of that. */
  if (banyan_folder_is_settled (self->folder))
    {
      g_clear_handle_id (&self->reading_id, g_source_remove);
      column_update_page (self);
    }
  g_signal_emit (self, signals[UPDATED], 0);
}

static void
column_renamed (BanyanColumn *self, const char *from, const char *to)
{
  g_signal_emit (self, signals[RENAMED], 0, from, to);
}

static void
column_state_changed (BanyanColumn *self)
{
  g_autofree char *name = g_file_get_basename (self->dir);
  const GError *error = banyan_folder_get_error (self->folder);

  if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READING)
    return;
  g_clear_handle_id (&self->reading_id, g_source_remove);
  column_place (self);
  self->touched = TRUE;
  /* A name that was not in the folder is not waited for any longer. */
  g_clear_pointer (&self->select, g_free);
  self->select_first = FALSE;
  column_start_scrolling_back (self);
  column_update_page (self);
  if (column_has_focus (self))
    banyan_column_take_focus (self, FALSE);
  if (error != NULL)
    g_debug ("folder '%s' failed: %s", name, error->message);
  else
    g_debug ("folder '%s' ready: %u files", name, column_n_files (self));
}

static void
column_activated (BanyanColumn *self, guint position)
{
  g_autoptr (BanyanFile) file = g_list_model_get_item (G_LIST_MODEL (self->selection), position);

  if (file != NULL)
    g_signal_emit (self, signals[ACTIVATE], 0, file);
}

static gboolean
column_scrolled (BanyanColumn *self, double dx, double dy)
{
  self->touched = TRUE;
  column_forget_offset (self);
  return GDK_EVENT_PROPAGATE;
}

/* The rows */

static void
row_numbered (GtkListItem *item)
{
  GtkWidget *cell = gtk_list_item_get_child (item);
  GtkWidget *row = cell != NULL ? gtk_widget_get_parent (cell) : NULL;

  if (row == NULL)
    return;
  if (gtk_list_item_get_position (item) % 2 == 1)
    gtk_widget_add_css_class (row, "odd");
  else
    gtk_widget_remove_css_class (row, "odd");
}

static void
cell_setup (GtkSignalListItemFactory *factory, GtkListItem *item, BanyanColumn *self)
{
  GtkWidget *cell = banyan_cell_new (item);

  banyan_cell_set_height (BANYAN_CELL (cell), self->row_height);
  gtk_list_item_set_child (item, cell);
  g_signal_connect (item, "notify::position", G_CALLBACK (row_numbered), NULL);
}

static void
cell_bind (GtkSignalListItemFactory *factory, GtkListItem *item, BanyanColumn *self)
{
  banyan_cell_set_file (BANYAN_CELL (gtk_list_item_get_child (item)), self->folder, gtk_list_item_get_item (item));
  row_numbered (item);
}

static void
cell_unbind (GtkSignalListItemFactory *factory, GtkListItem *item)
{
  banyan_cell_set_file (BANYAN_CELL (gtk_list_item_get_child (item)), NULL, NULL);
}

static void
column_row_height_changed (BanyanColumn *self)
{
  self->row_height = g_settings_get_int (self->view_settings, "row-height");
  for (GtkWidget *row = gtk_widget_get_first_child (self->view); row != NULL; row = gtk_widget_get_next_sibling (row))
    {
      GtkWidget *cell = gtk_widget_get_first_child (row);

      if (cell != NULL && BANYAN_IS_CELL (cell))
        banyan_cell_set_height (BANYAN_CELL (cell), self->row_height);
    }
}

/* The column */

static gboolean
column_load (gpointer data)
{
  BanyanColumn *self = data;

  self->load_id = 0;
  self->loaded = TRUE;
  column_expect_reading (self);
  banyan_folder_load (self->folder);
  return G_SOURCE_REMOVE;
}

static void
banyan_column_map (GtkWidget *widget)
{
  BanyanColumn *self = BANYAN_COLUMN (widget);

  GTK_WIDGET_CLASS (banyan_column_parent_class)->map (widget);
  /* Not here: a column comes on the screen while the columns are being laid out. */
  if (!self->loaded && self->load_id == 0)
    self->load_id = g_idle_add_full (G_PRIORITY_DEFAULT, column_load, self, NULL);
}

/* The heading says what banyan_dir_title() calls the folder by now. */
void
banyan_column_update_title (BanyanColumn *self)
{
  g_autofree char *title = banyan_dir_title (self->dir);

  gtk_label_set_label (GTK_LABEL (self->title), title);
}

static void
banyan_column_dispose (GObject *object)
{
  BanyanColumn *self = BANYAN_COLUMN (object);

  g_clear_handle_id (&self->load_id, g_source_remove);
  g_clear_handle_id (&self->reading_id, g_source_remove);
  if (self->selection != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->selection, self);
      g_signal_handlers_disconnect_by_data (self->folder, self);
      gtk_list_view_set_model (GTK_LIST_VIEW (self->view), NULL);
      g_clear_object (&self->selection);
      g_clear_object (&self->folder);
    }
  g_clear_pointer (&self->heading, gtk_widget_unparent);
  g_clear_pointer (&self->stack, gtk_widget_unparent);
  g_clear_pointer (&self->select, g_free);
  g_clear_pointer (&self->disk_gone, g_free);
  g_clear_object (&self->view_settings);
  g_clear_object (&self->dir);
  G_OBJECT_CLASS (banyan_column_parent_class)->dispose (object);
}

static void
banyan_column_class_init (BanyanColumnClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_column_dispose;
  widget_class->map = banyan_column_map;
  gtk_widget_class_set_layout_manager_type (widget_class, GTK_TYPE_BOX_LAYOUT);
  gtk_widget_class_set_css_name (widget_class, "column");

  signals[SELECTED] = g_signal_new ("selected", BANYAN_TYPE_COLUMN, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
  signals[UPDATED] = g_signal_new ("updated", BANYAN_TYPE_COLUMN, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
  signals[RENAMED] = g_signal_new ("renamed", BANYAN_TYPE_COLUMN, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
  signals[ACTIVATE] = g_signal_new ("activate", BANYAN_TYPE_COLUMN, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 1, BANYAN_TYPE_FILE);
}

static void
banyan_column_init (BanyanColumn *self)
{
  GtkListItemFactory *factory = gtk_signal_list_item_factory_new ();
  GtkWidget *scrolled = gtk_scrolled_window_new ();
  GtkEventController *controller;

  gtk_orientable_set_orientation (GTK_ORIENTABLE (gtk_widget_get_layout_manager (GTK_WIDGET (self))),
                                  GTK_ORIENTATION_VERTICAL);
  self->heading = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (self->heading, "heading");
  self->title = gtk_label_new (NULL);
  gtk_label_set_ellipsize (GTK_LABEL (self->title), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_xalign (GTK_LABEL (self->title), 0);
  gtk_widget_set_hexpand (self->title, TRUE);
  self->count = gtk_label_new (NULL);
  gtk_widget_add_css_class (self->count, "count");
  gtk_box_append (GTK_BOX (self->heading), self->title);
  gtk_box_append (GTK_BOX (self->heading), self->count);
  gtk_widget_set_parent (self->heading, GTK_WIDGET (self));

  g_signal_connect (factory, "setup", G_CALLBACK (cell_setup), self);
  g_signal_connect (factory, "bind", G_CALLBACK (cell_bind), self);
  g_signal_connect (factory, "unbind", G_CALLBACK (cell_unbind), NULL);
  self->view = gtk_list_view_new (NULL, factory);
  /* Tab goes on to the next part of the window, not through every file. */
  gtk_list_view_set_tab_behavior (GTK_LIST_VIEW (self->view), GTK_LIST_TAB_ITEM);
  g_signal_connect_swapped (self->view, "activate", G_CALLBACK (column_activated), self);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), self->view);
  self->stack = gtk_stack_new ();
  gtk_stack_add_child (GTK_STACK (self->stack), scrolled);
  gtk_widget_set_vexpand (self->stack, TRUE);
  gtk_widget_set_parent (self->stack, GTK_WIDGET (self));

  controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "scroll", G_CALLBACK (column_scrolled), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);
}

/* SETTINGS are Banyan's, VIEW_SETTINGS those of the columns. */
GtkWidget *
banyan_column_new (GFile *dir, GSettings *settings, GSettings *view_settings)
{
  static const char *const keys[] = { "show-hidden", "sort-by", "sort-reversed", "folders-first" };
  BanyanColumn *self = g_object_new (BANYAN_TYPE_COLUMN, NULL);

  self->dir = g_object_ref (dir);
  banyan_column_update_title (self);
  self->view_settings = g_object_ref (view_settings);
  self->row_height = g_settings_get_int (view_settings, "row-height");
  g_signal_connect_object (view_settings, "changed::row-height", G_CALLBACK (column_row_height_changed), self,
                           G_CONNECT_SWAPPED);
  g_settings_bind (view_settings, "column-headings", self->heading, "visible", G_SETTINGS_BIND_GET);

  self->folder = banyan_folder_new (dir);
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    g_settings_bind (settings, keys[i], self->folder, keys[i], G_SETTINGS_BIND_GET);
  self->selection = GTK_SELECTION_MODEL (gtk_multi_selection_new (g_object_ref (G_LIST_MODEL (self->folder))));
  gtk_list_view_set_model (GTK_LIST_VIEW (self->view), self->selection);
  /* After the view's own handlers: by then it knows the new files. */
  g_signal_connect_swapped (self->selection, "selection-changed", G_CALLBACK (column_selection_changed), self);
  g_signal_connect_data (self->selection, "items-changed", G_CALLBACK (column_items_changed), self, NULL,
                         G_CONNECT_SWAPPED | G_CONNECT_AFTER);
  g_signal_connect_swapped (self->folder, "notify::state", G_CALLBACK (column_state_changed), self);
  g_signal_connect_swapped (self->folder, "updated", G_CALLBACK (column_updated), self);
  g_signal_connect_swapped (self->folder, "renamed", G_CALLBACK (column_renamed), self);
  banyan_folder_watch (self->folder);
  return GTK_WIDGET (self);
}

GFile *
banyan_column_get_dir (BanyanColumn *self)
{
  return self->dir;
}

/* The folder has another name or place now; what is selected in it stays. */
void
banyan_column_move (BanyanColumn *self, GFile *dir)
{
  g_set_object (&self->dir, dir);
  banyan_folder_move (self->folder, dir);
  banyan_column_update_title (self);
}

/* The files are all there. */
gboolean
banyan_column_is_ready (BanyanColumn *self)
{
  return self->loaded && self->disk_gone == NULL && banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY;
}

/* The files are what the disk was last heard to hold. */
gboolean
banyan_column_is_settled (BanyanColumn *self)
{
  return banyan_folder_is_settled (self->folder);
}

gboolean
banyan_column_failed (BanyanColumn *self)
{
  return self->disk_gone != NULL || banyan_folder_get_error (self->folder) != NULL;
}

/* There is no such folder: moved or deleted. */
gboolean
banyan_column_is_gone (BanyanColumn *self)
{
  return self->disk_gone == NULL
         && g_error_matches (banyan_folder_get_error (self->folder), G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
}

/* The disk of the folder, NAME, is not connected any more; NULL: it is again, and the folder is read, whatever
 * was found in its place meanwhile. */
void
banyan_column_set_disk_gone (BanyanColumn *self, const char *name)
{
  g_free (self->disk_gone);
  self->disk_gone = g_strdup (name);
  if (name == NULL && self->loaded)
    {
      column_expect_reading (self);
      banyan_folder_reload (self->folder);
    }
  if (name != NULL || self->loaded)
    column_update_page (self);
}

gboolean
banyan_column_lists (BanyanColumn *self, const char *name)
{
  return banyan_folder_find (self->folder, name, NULL);
}

/* banyan_folder_look_again(). */
void
banyan_column_look_again (BanyanColumn *self, const char *name)
{
  if (banyan_column_is_ready (self))
    banyan_folder_look_again (self->folder, name);
}

/* The file waited for has another name now. */
void
banyan_column_await_instead (BanyanColumn *self, const char *old_name, const char *new_name)
{
  if (g_strcmp0 (self->select, old_name) != 0)
    return;
  g_free (self->select);
  self->select = g_strdup (new_name);
}

GtkSelectionModel *
banyan_column_get_selection (BanyanColumn *self)
{
  return self->selection;
}

/* The one file that is selected; NULL when there is none or more. The caller owns a reference. */
BanyanFile *
banyan_column_get_selected (BanyanColumn *self)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);

  /* What was selected on a disk that is gone waits for it to come back. */
  if (gtk_bitset_get_size (selected) != 1 || self->disk_gone != NULL)
    return NULL;
  return g_list_model_get_item (G_LIST_MODEL (self->selection), gtk_bitset_get_minimum (selected));
}

/* The name of that file, or of the one that is waited for. */
char *
banyan_column_dup_selected_name (BanyanColumn *self)
{
  g_autoptr (BanyanFile) file = banyan_column_get_selected (self);

  return g_strdup (self->select != NULL || file == NULL ? self->select : banyan_file_get_name (file));
}

/* Selects NAME, at once or when it is listed, and until then nothing; NULL: nothing. */
void
banyan_column_select (BanyanColumn *self, const char *name)
{
  g_free (self->select);
  self->select = g_strdup (name);
  self->select_first = FALSE;
  if (name != NULL)
    {
      column_place (self);
      if (self->select == NULL)
        return;
      /* Nothing more is going to come. */
      if (banyan_column_is_ready (self))
        g_clear_pointer (&self->select, g_free);
    }
  self->placing = TRUE;
  gtk_selection_model_unselect_all (self->selection);
  self->placing = FALSE;
}

/* When nothing is selected, selects the FIRST file or the one with the focus: that is the first at the
 * start, and the next one after what was selected is gone. FALSE: something is selected, or there is no file. */
gboolean
banyan_column_select_one (BanyanColumn *self, gboolean first)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  GtkWidget *row = gtk_widget_get_focus_child (self->view);
  GtkWidget *cell = row != NULL ? gtk_widget_get_first_child (row) : NULL;
  guint position = !first && cell != NULL && BANYAN_IS_CELL (cell) ? banyan_cell_get_position (BANYAN_CELL (cell)) : 0;

  if (!gtk_bitset_is_empty (selected) || column_n_files (self) == 0)
    return FALSE;
  gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), position < column_n_files (self) ? position : 0,
                           GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT, NULL);
  return TRUE;
}

/* Selects the first file whose name begins with PREFIX; when that is a single letter and the name of the
 * selected file begins with it, the next one. FALSE: there is none. */
gboolean
banyan_column_select_prefix (BanyanColumn *self, const char *prefix)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  guint start = 0, position;

  if (!gtk_bitset_is_empty (selected) && g_utf8_strlen (prefix, -1) == 1)
    {
      guint now = gtk_bitset_get_minimum (selected);

      if (banyan_folder_find_prefix (self->folder, prefix, now, &position) && position == now)
        start = now + 1;
    }
  if (!banyan_folder_find_prefix (self->folder, prefix, start, &position))
    return FALSE;
  gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), position, GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT, NULL);
  return TRUE;
}

/* The focus goes to the file selected here, or with SELECT_FIRST to the first one, which is then selected,
 * as soon as there is one. Without files the column itself has it, so that the way back works there too. */
void
banyan_column_take_focus (BanyanColumn *self, gboolean select_first)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  gboolean files = column_n_files (self) > 0 && !column_shows_note (self);

  gtk_widget_set_focusable (GTK_WIDGET (self), !files);
  if (select_first && gtk_bitset_is_empty (selected) && self->select == NULL && !banyan_column_is_ready (self))
    self->select_first = TRUE;
  if (!files)
    {
      gtk_widget_grab_focus (GTK_WIDGET (self));
      return;
    }
  /* Scrolling moves the focus only within a list that has it. */
  if (gtk_widget_get_focus_child (self->view) == NULL)
    gtk_widget_grab_focus (self->view);
  if (!gtk_bitset_is_empty (selected))
    gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), gtk_bitset_get_minimum (selected), GTK_LIST_SCROLL_FOCUS, NULL);
  else if (select_first && banyan_column_is_ready (self))
    column_place_at (self, 0);
}

/* The focus comes back from another part of the window, and the list stays where the user has scrolled it:
 * GTK would show the file with the focus. */
void
banyan_column_take_focus_back (BanyanColumn *self)
{
  GtkAdjustment *scroll = column_scroll (self);
  double offset = gtk_adjustment_get_value (scroll);

  banyan_column_take_focus (self, FALSE);
  if (self->offset >= 0 && (self->offset_id != 0 || !banyan_column_is_ready (self)))
    return;
  /* The list takes a value as the place to stay at only when it is another one. */
  gtk_adjustment_set_value (scroll, offset > 0 ? offset - 1 : 1);
  gtk_adjustment_set_value (scroll, offset);
}
