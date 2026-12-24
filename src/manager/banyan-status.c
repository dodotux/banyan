/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The line at the foot of the window: how many files the active column shows, how many of them are
 * selected, and the free space of the disk the open folder is on. That is asked of the disk when another
 * folder is opened and when the user comes back to the window; nothing runs in between.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-status.h"
#include "banyan-folder.h"

struct _BanyanStatus
{
  GtkWidget parent_instance;

  GtkWidget *box;
  GtkWidget *items;
  GtkWidget *selected;
  GtkWidget *free;

  GFile *dir;
  GtkSelectionModel *selection;
  BanyanFolder *folder; /* that SELECTION is of */
  GCancellable *cancellable;
};

G_DEFINE_FINAL_TYPE (BanyanStatus, banyan_status, GTK_TYPE_WIDGET)

static void
say (GtkWidget *label, const char *text)
{
  if (g_strcmp0 (gtk_label_get_label (GTK_LABEL (label)), text) == 0)
    return;
  gtk_label_set_label (GTK_LABEL (label), text);
  g_debug ("status '%s'", text);
}

static void
status_update (BanyanStatus *self)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  guint n = g_list_model_get_n_items (G_LIST_MODEL (self->selection));
  guint64 n_selected = gtk_bitset_get_size (selected);
  g_autofree char *items = NULL, *chosen = NULL;

  /* Of a folder that could not be read, or not yet, nothing is known. */
  if (n > 0 || banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY)
    items = g_strdup_printf ("%u item%s", n, n == 1 ? "" : "s");
  if (n_selected > 0)
    chosen = g_strdup_printf ("%" G_GUINT64_FORMAT " selected", n_selected);
  say (self->items, items != NULL ? items : "");
  say (self->selected, chosen != NULL ? chosen : "");
}

static void
free_known (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (BanyanStatus) self = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GFileInfo) info = g_file_query_filesystem_info_finish (G_FILE (source), result, &error);
  g_autofree char *size = NULL;
  g_autofree char *text = NULL;

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED) || self->free == NULL)
    return;
  if (info != NULL && g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE))
    {
      size = g_format_size (g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE));
      text = g_strdup_printf ("%s free", size);
    }
  say (self->free, text != NULL ? text : "");
}

static void
status_forget (BanyanStatus *self)
{
  if (self->selection != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->selection, self);
      g_signal_handlers_disconnect_by_data (self->folder, self);
    }
  g_clear_object (&self->selection);
  g_clear_object (&self->folder);
}

/* DIR is the folder that is open, SELECTION the files of the active column. */
void
banyan_status_follow (BanyanStatus *self, GFile *dir, GtkSelectionModel *selection)
{
  g_return_if_fail (BANYAN_IS_STATUS (self));

  if (selection != self->selection)
    {
      status_forget (self);
      self->selection = g_object_ref (selection);
      self->folder = BANYAN_FOLDER (g_object_ref (gtk_multi_selection_get_model (GTK_MULTI_SELECTION (selection))));
      g_signal_connect_swapped (selection, "items-changed", G_CALLBACK (status_update), self);
      g_signal_connect_swapped (selection, "selection-changed", G_CALLBACK (status_update), self);
      g_signal_connect_swapped (self->folder, "notify::state", G_CALLBACK (status_update), self);
    }
  status_update (self);
  if (self->dir != NULL && g_file_equal (dir, self->dir))
    return;
  g_set_object (&self->dir, dir);
  banyan_status_refresh (self);
}

/* Asks the disk for its free space again. */
void
banyan_status_refresh (BanyanStatus *self)
{
  g_return_if_fail (BANYAN_IS_STATUS (self));

  if (self->dir == NULL)
    return;
  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
  self->cancellable = g_cancellable_new ();
  g_file_query_filesystem_info_async (self->dir, G_FILE_ATTRIBUTE_FILESYSTEM_FREE, G_PRIORITY_LOW, self->cancellable,
                                      free_known, g_object_ref (self));
}

static void
banyan_status_dispose (GObject *object)
{
  BanyanStatus *self = BANYAN_STATUS (object);

  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
  status_forget (self);
  g_clear_object (&self->dir);
  g_clear_pointer (&self->box, gtk_widget_unparent);
  self->items = self->selected = self->free = NULL;
  G_OBJECT_CLASS (banyan_status_parent_class)->dispose (object);
}

static void
banyan_status_class_init (BanyanStatusClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_status_dispose;
  gtk_widget_class_set_layout_manager_type (GTK_WIDGET_CLASS (klass), GTK_TYPE_BIN_LAYOUT);
  gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "status");
}

static GtkWidget *
part_new (void)
{
  GtkWidget *label = gtk_label_new ("");

  gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
  return label;
}

static void
banyan_status_init (BanyanStatus *self)
{
  self->items = part_new ();
  self->selected = part_new ();
  self->free = part_new ();
  self->box = gtk_center_box_new ();
  gtk_center_box_set_start_widget (GTK_CENTER_BOX (self->box), self->items);
  gtk_center_box_set_center_widget (GTK_CENTER_BOX (self->box), self->selected);
  gtk_center_box_set_end_widget (GTK_CENTER_BOX (self->box), self->free);
  gtk_widget_set_parent (self->box, GTK_WIDGET (self));
}

GtkWidget *
banyan_status_new (void)
{
  return g_object_new (BANYAN_TYPE_STATUS, NULL);
}
