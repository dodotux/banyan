/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The window of Banyan: for now one column, which every folder opens in. The columns side by side, the
 * path and the toolbar come next.
 */
#include "banyan-window.h"
#include "banyan-column.h"

struct _BanyanWindow
{
  GtkApplicationWindow parent_instance;

  GSettings *settings;
  GtkWidget *column;
  GtkWidget *message; /* why the last thing asked for did not happen */
  GFile *dir;
  GCancellable *cancellable; /* of the location being looked at */
};

G_DEFINE_FINAL_TYPE (BanyanWindow, banyan_window, GTK_TYPE_APPLICATION_WINDOW)

static void
window_say (BanyanWindow *self, const char *text)
{
  gtk_label_set_label (GTK_LABEL (self->message), text != NULL ? text : "");
  gtk_widget_set_visible (self->message, text != NULL);
}

static void
window_show_folder (BanyanWindow *self, GFile *dir, const char *select)
{
  g_autofree char *name = g_file_get_basename (dir);
  g_autofree char *title = name != NULL ? g_filename_display_name (name) : g_file_get_uri (dir);

  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
  g_set_object (&self->dir, dir);
  gtk_window_set_title (GTK_WINDOW (self), title);
  window_say (self, NULL);
  banyan_column_show_folder (BANYAN_COLUMN (self->column), dir, select);
}

static void
location_known (GObject *source, GAsyncResult *result, gpointer data)
{
  GFile *location = G_FILE (source);
  g_autoptr (BanyanWindow) self = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GFileInfo) info = g_file_query_info_finish (location, result, &error);
  g_autoptr (GFile) parent = g_file_get_parent (location);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  /* What cannot be looked at is opened as a folder, which then says why it cannot be shown. */
  if (info != NULL && parent != NULL
      && g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) != G_FILE_TYPE_DIRECTORY)
    {
      g_autofree char *name = g_file_get_basename (location);

      window_show_folder (self, parent, name);
    }
  else
    window_show_folder (self, location, NULL);
}

/* A folder is shown; of a file, the folder it is in, with the file selected. */
void
banyan_window_show_location (BanyanWindow *self, GFile *location)
{
  g_return_if_fail (BANYAN_IS_WINDOW (self));

  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
  self->cancellable = g_cancellable_new ();
  g_file_query_info_async (location, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT,
                           self->cancellable, location_known, g_object_ref (self));
}

static void
file_launched (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (BanyanWindow) self = data;
  g_autoptr (GError) error = NULL;
  g_autofree char *name = g_file_get_basename (gtk_file_launcher_get_file (GTK_FILE_LAUNCHER (source)));
  g_autofree char *display_name = g_filename_display_name (name);
  g_autofree char *text = NULL;

  if (gtk_file_launcher_launch_finish (GTK_FILE_LAUNCHER (source), result, &error)
      || g_error_matches (error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED))
    return;
  text = g_strdup_printf ("Cannot open “%s”: %s", display_name, error->message);
  window_say (self, text);
  g_debug ("cannot open '%s'", name);
}

static void
window_open (BanyanWindow *self, GFile *file, gboolean is_folder)
{
  g_autoptr (GtkFileLauncher) launcher = NULL;

  if (is_folder)
    {
      window_show_folder (self, file, NULL);
      return;
    }
  window_say (self, NULL);
  launcher = gtk_file_launcher_new (file);
  gtk_file_launcher_launch (launcher, GTK_WINDOW (self), NULL, file_launched, g_object_ref (self));
}

static void
window_leave (BanyanWindow *self)
{
  g_autoptr (GFile) parent = g_file_get_parent (self->dir);
  g_autofree char *name = g_file_get_basename (self->dir);

  if (parent != NULL)
    window_show_folder (self, parent, name);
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

  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
  g_clear_object (&self->dir);
  g_clear_object (&self->settings);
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
  gtk_window_set_title (GTK_WINDOW (self), "Banyan");
  gtk_window_set_default_size (GTK_WINDOW (self), 960, 600);
}

BanyanWindow *
banyan_window_new (GtkApplication *application, GSettings *settings)
{
  BanyanWindow *self = g_object_new (BANYAN_TYPE_WINDOW, "application", application, NULL);
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  g_autoptr (GAction) show_hidden = g_settings_create_action (settings, "show-hidden");

  self->settings = g_object_ref (settings);
  self->column = banyan_column_new (settings);
  gtk_widget_set_vexpand (self->column, TRUE);
  g_signal_connect_swapped (self->column, "open", G_CALLBACK (window_open), self);
  g_signal_connect_swapped (self->column, "leave", G_CALLBACK (window_leave), self);
  self->message = gtk_label_new (NULL);
  gtk_label_set_wrap (GTK_LABEL (self->message), TRUE);
  gtk_widget_set_visible (self->message, FALSE);
  gtk_box_append (GTK_BOX (box), self->column);
  gtk_box_append (GTK_BOX (box), self->message);
  gtk_window_set_child (GTK_WINDOW (self), box);
  g_action_map_add_action (G_ACTION_MAP (self), show_hidden);
  return self;
}
