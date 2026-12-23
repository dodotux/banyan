/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One folder as a list of its files. What to do with an activated file is the window's matter: the
 * column says "open" with the file and whether it is a folder, or "leave" for the folder above.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-column.h"
#include "banyan-cell.h"

/* "Reading…" is said only when the reading takes longer than this. */
#define READING_MSEC 300

struct _BanyanColumn
{
  GtkWidget parent_instance;

  GSettings *settings;
  GtkWidget *stack;
  GtkWidget *view;
  GtkWidget *note;
  BanyanFolder *folder;
  char *select;     /* a name to select once it is listed */
  gboolean touched; /* the user has scrolled or selected since the folder was opened */
  guint reading_id;
};

enum
{
  OPEN,
  LEAVE,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanColumn, banyan_column, GTK_TYPE_WIDGET)

static GtkSelectionModel *
column_selection (BanyanColumn *self)
{
  return gtk_list_view_get_model (GTK_LIST_VIEW (self->view));
}

static void
column_say (BanyanColumn *self, const char *text)
{
  gtk_label_set_label (GTK_LABEL (self->note), text);
  gtk_stack_set_visible_child (GTK_STACK (self->stack), self->note);
}

/* The list, or a line of text in its place. */
static void
column_update_page (BanyanColumn *self)
{
  if (banyan_folder_get_error (self->folder) != NULL)
    column_say (self, banyan_folder_get_error (self->folder)->message);
  else if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY
           && g_list_model_get_n_items (G_LIST_MODEL (self->folder)) == 0)
    column_say (self, banyan_folder_get_n_hidden (self->folder) > 0 ? "Only hidden files here" : "Empty folder");
  else
    gtk_stack_set_visible_child (GTK_STACK (self->stack), gtk_widget_get_parent (self->view));
}

static gboolean
column_reading_long (gpointer data)
{
  BanyanColumn *self = data;

  self->reading_id = 0;
  if (g_list_model_get_n_items (G_LIST_MODEL (self->folder)) == 0)
    column_say (self, "Reading…");
  return G_SOURCE_REMOVE;
}

/* Selects the awaited name once it is there; until the user touches the list it stays at its top while
 * files are still being added above the ones shown first. */
static void
column_place (BanyanColumn *self)
{
  guint position;

  if (self->select != NULL && banyan_folder_find (self->folder, self->select, &position))
    {
      g_clear_pointer (&self->select, g_free);
      gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), position, GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT,
                               NULL);
      self->touched = TRUE;
    }
  else if (!self->touched && g_list_model_get_n_items (G_LIST_MODEL (self->folder)) > 0)
    gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), 0, GTK_LIST_SCROLL_FOCUS, NULL);
}

static void
column_items_changed (BanyanColumn *self)
{
  if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READING || self->select != NULL)
    column_place (self);
  column_update_page (self);
}

/* The file that had the focus went away with the folder before this one. Where there is no file to have
 * it, the column does, so that the way back works in an empty folder too. */
static void
column_take_focus (BanyanColumn *self)
{
  gboolean note = gtk_stack_get_visible_child (GTK_STACK (self->stack)) == self->note;

  gtk_widget_set_focusable (GTK_WIDGET (self), note);
  if (note)
    gtk_widget_grab_focus (GTK_WIDGET (self));
  else if (gtk_widget_get_focus_child (self->view) == NULL)
    gtk_widget_grab_focus (self->view);
}

static void
column_state_changed (BanyanColumn *self)
{
  g_autofree char *name = g_file_get_basename (banyan_folder_get_dir (self->folder));

  if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READING)
    return;
  g_clear_handle_id (&self->reading_id, g_source_remove);
  column_place (self);
  self->touched = TRUE;
  /* A name that was not in the folder is not waited for any longer. */
  g_clear_pointer (&self->select, g_free);
  column_update_page (self);
  column_take_focus (self);
  if (banyan_folder_get_error (self->folder) != NULL)
    g_debug ("folder '%s' failed: %s", name, banyan_folder_get_error (self->folder)->message);
  else
    g_debug ("folder '%s' ready: %u files", name, g_list_model_get_n_items (G_LIST_MODEL (self->folder)));
}

static void
column_selection_changed (BanyanColumn *self, guint position, guint n_items, GtkSelectionModel *selection)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (selection);

  self->touched = TRUE;
  if (gtk_bitset_get_size (selected) == 1)
    {
      g_autoptr (BanyanFile) file = g_list_model_get_item (G_LIST_MODEL (selection), gtk_bitset_get_minimum (selected));

      g_debug ("selected '%s'", banyan_file_get_name (file));
    }
  else
    g_debug ("selected %" G_GUINT64_FORMAT " files", gtk_bitset_get_size (selected));
}

static void
column_open (BanyanColumn *self, BanyanFile *file)
{
  g_autoptr (GFile) location = g_file_get_child (banyan_folder_get_dir (self->folder), banyan_file_get_name (file));

  g_signal_emit (self, signals[OPEN], 0, location, banyan_file_is_folder (file));
}

static void
column_activated (BanyanColumn *self, guint position)
{
  g_autoptr (BanyanFile) file = g_list_model_get_item (G_LIST_MODEL (column_selection (self)), position);

  if (file != NULL)
    column_open (self, file);
}

/* Right enters the one selected folder, Left goes to the folder above. With nothing selected, Down and
 * Home select the first file: the list alone would pass over it, as it already has the focus. */
static gboolean
column_key_pressed (BanyanColumn *self, guint keyval, guint keycode, GdkModifierType state)
{
  g_autoptr (GtkBitset) selected = NULL;
  g_autoptr (BanyanFile) file = NULL;

  if ((state & gtk_accelerator_get_default_mod_mask ()) != 0 || self->folder == NULL)
    return GDK_EVENT_PROPAGATE;
  if (keyval == GDK_KEY_Left || keyval == GDK_KEY_KP_Left)
    {
      g_signal_emit (self, signals[LEAVE], 0);
      return GDK_EVENT_STOP;
    }
  selected = gtk_selection_model_get_selection (column_selection (self));
  if (gtk_bitset_is_empty (selected) && g_list_model_get_n_items (G_LIST_MODEL (self->folder)) > 0
      && (keyval == GDK_KEY_Down || keyval == GDK_KEY_KP_Down || keyval == GDK_KEY_Home || keyval == GDK_KEY_KP_Home))
    {
      gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), 0, GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT, NULL);
      return GDK_EVENT_STOP;
    }
  if (keyval != GDK_KEY_Right && keyval != GDK_KEY_KP_Right)
    return GDK_EVENT_PROPAGATE;
  if (gtk_bitset_get_size (selected) == 1)
    file = g_list_model_get_item (G_LIST_MODEL (column_selection (self)), gtk_bitset_get_minimum (selected));
  if (file != NULL && banyan_file_is_folder (file))
    column_open (self, file);
  return GDK_EVENT_STOP;
}

static gboolean
column_scrolled (BanyanColumn *self, double dx, double dy)
{
  self->touched = TRUE;
  return GDK_EVENT_PROPAGATE;
}

static void
cell_setup (GtkSignalListItemFactory *factory, GtkListItem *item)
{
  gtk_list_item_set_child (item, banyan_cell_new (item));
}

static void
cell_bind (GtkSignalListItemFactory *factory, GtkListItem *item, BanyanColumn *self)
{
  banyan_cell_set_file (BANYAN_CELL (gtk_list_item_get_child (item)), self->folder, gtk_list_item_get_item (item));
}

static void
cell_unbind (GtkSignalListItemFactory *factory, GtkListItem *item)
{
  banyan_cell_set_file (BANYAN_CELL (gtk_list_item_get_child (item)), NULL, NULL);
}

static void
column_close_folder (BanyanColumn *self)
{
  g_clear_handle_id (&self->reading_id, g_source_remove);
  g_clear_pointer (&self->select, g_free);
  if (self->folder == NULL)
    return;
  g_signal_handlers_disconnect_by_data (self->folder, self);
  gtk_list_view_set_model (GTK_LIST_VIEW (self->view), NULL);
  g_clear_object (&self->folder);
}

/* Shows DIR; SELECT (NULL: none) is the name of a file in it to select. */
void
banyan_column_show_folder (BanyanColumn *self, GFile *dir, const char *select)
{
  static const char *const keys[] = { "show-hidden", "sort-by", "sort-reversed", "folders-first" };
  g_autoptr (GtkSelectionModel) selection = NULL;

  g_return_if_fail (BANYAN_IS_COLUMN (self));

  column_close_folder (self);
  self->folder = banyan_folder_new (dir);
  self->select = g_strdup (select);
  self->touched = FALSE;
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    g_settings_bind (self->settings, keys[i], self->folder, keys[i], G_SETTINGS_BIND_GET);

  selection = GTK_SELECTION_MODEL (gtk_multi_selection_new (g_object_ref (G_LIST_MODEL (self->folder))));
  gtk_list_view_set_model (GTK_LIST_VIEW (self->view), selection);
  /* After the view's own handlers: by then it knows the new files. */
  g_signal_connect_object (selection, "selection-changed", G_CALLBACK (column_selection_changed), self,
                           G_CONNECT_SWAPPED);
  g_signal_connect_object (selection, "items-changed", G_CALLBACK (column_items_changed), self,
                           G_CONNECT_SWAPPED | G_CONNECT_AFTER);
  g_signal_connect_swapped (self->folder, "notify::state", G_CALLBACK (column_state_changed), self);
  gtk_stack_set_visible_child (GTK_STACK (self->stack), gtk_widget_get_parent (self->view));
  self->reading_id = g_timeout_add (READING_MSEC, column_reading_long, self);
  banyan_folder_load (self->folder);
}

static void
banyan_column_dispose (GObject *object)
{
  BanyanColumn *self = BANYAN_COLUMN (object);

  if (self->stack != NULL)
    column_close_folder (self);
  g_clear_pointer (&self->stack, gtk_widget_unparent);
  g_clear_object (&self->settings);
  G_OBJECT_CLASS (banyan_column_parent_class)->dispose (object);
}

static void
banyan_column_class_init (BanyanColumnClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_column_dispose;
  gtk_widget_class_set_layout_manager_type (GTK_WIDGET_CLASS (klass), GTK_TYPE_BIN_LAYOUT);

  signals[OPEN] = g_signal_new ("open", BANYAN_TYPE_COLUMN, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                G_TYPE_NONE, 2, G_TYPE_FILE, G_TYPE_BOOLEAN);
  signals[LEAVE] = g_signal_new ("leave", BANYAN_TYPE_COLUMN, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                 G_TYPE_NONE, 0);
}

static void
banyan_column_init (BanyanColumn *self)
{
  GtkListItemFactory *factory = gtk_signal_list_item_factory_new ();
  GtkWidget *scrolled = gtk_scrolled_window_new ();
  GtkEventController *controller;

  g_signal_connect (factory, "setup", G_CALLBACK (cell_setup), NULL);
  g_signal_connect (factory, "bind", G_CALLBACK (cell_bind), self);
  g_signal_connect (factory, "unbind", G_CALLBACK (cell_unbind), NULL);
  self->view = gtk_list_view_new (NULL, factory);
  g_signal_connect_swapped (self->view, "activate", G_CALLBACK (column_activated), self);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), self->view);

  self->note = gtk_label_new (NULL);
  gtk_label_set_wrap (GTK_LABEL (self->note), TRUE);
  gtk_widget_add_css_class (self->note, "dim-label");

  self->stack = gtk_stack_new ();
  gtk_stack_add_child (GTK_STACK (self->stack), scrolled);
  gtk_stack_add_child (GTK_STACK (self->stack), self->note);
  gtk_widget_set_parent (self->stack, GTK_WIDGET (self));

  /* Before the list sees them: it has uses of its own for the arrows. */
  controller = gtk_event_controller_key_new ();
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "key-pressed", G_CALLBACK (column_key_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);
  controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "scroll", G_CALLBACK (column_scrolled), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);
}

GtkWidget *
banyan_column_new (GSettings *settings)
{
  BanyanColumn *self = g_object_new (BANYAN_TYPE_COLUMN, NULL);

  self->settings = g_object_ref (settings);
  return GTK_WIDGET (self);
}
