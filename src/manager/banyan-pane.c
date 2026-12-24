/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One place the user is in: a folder, the view that shows it, what is selected there and where the user has
 * been before. All of that belongs to the pane and nothing of it to the window, so that a second pane can
 * stand beside the first one day. Signal: "changed", another folder, another selection or other files the keys go to.
 */
#include "banyan-pane.h"
#include "banyan-columns.h"
#include "banyan-file.h"
#include "banyan-history.h"

struct _BanyanPane
{
  GtkWidget parent_instance;

  GSettings *settings;
  GtkWidget *view;
  GtkWidget *message; /* why the last thing asked for did not happen */
  GtkWidget *message_text;
  GtkWidget *message_button; /* shows hidden files */
  BanyanHistory *history;
  GFile *hidden;             /* a file that was asked for and is not shown; NULL: none */
  GCancellable *cancellable; /* of the location being looked at */
};

enum
{
  CHANGED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanPane, banyan_pane, GTK_TYPE_WIDGET)

static void
pane_say (BanyanPane *self, const char *text)
{
  if (text == NULL && gtk_widget_get_visible (self->message))
    g_debug ("message gone");
  g_clear_object (&self->hidden);
  gtk_label_set_label (GTK_LABEL (self->message_text), text != NULL ? text : "");
  gtk_widget_set_visible (self->message_button, FALSE);
  gtk_widget_set_visible (self->message, text != NULL);
  if (text != NULL)
    g_debug ("message '%s'", text);
}

/* FILE is there, but files like it are not shown: said, with a way to see it. */
static void
pane_say_hidden (BanyanPane *self, GFile *file, const char *name)
{
  g_autofree char *display_name = g_filename_display_name (name);
  g_autofree char *text = g_strdup_printf ("“%s” is a hidden file", display_name);

  pane_say (self, text);
  self->hidden = g_object_ref (file);
  gtk_widget_set_visible (self->message_button, TRUE);
}

static void
pane_forget_location (BanyanPane *self)
{
  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
}

static void
pane_open (BanyanPane *self, GFile *dir, const char *select)
{
  g_autoptr (BanyanPlace) place = banyan_place_new (NULL, dir, select);

  banyan_view_open (BANYAN_VIEW (self->view), place);
}

static void
location_known (GObject *source, GAsyncResult *result, gpointer data)
{
  GFile *location = G_FILE (source);
  g_autoptr (BanyanPane) self = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GFileInfo) info = g_file_query_info_finish (location, result, &error);
  g_autoptr (GFile) parent = g_file_get_parent (location);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED) || self->view == NULL)
    return;
  pane_say (self, NULL);
  /* What cannot be looked at is opened as a folder, which then says why it cannot be shown. */
  if (info != NULL && parent != NULL
      && g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) != G_FILE_TYPE_DIRECTORY)
    {
      g_autofree char *name = g_file_get_basename (location);

      pane_open (self, parent, name);
      if (banyan_name_is_hidden (name) && !g_settings_get_boolean (self->settings, "show-hidden"))
        pane_say_hidden (self, location, name);
    }
  else
    pane_open (self, location, NULL);
}

static void
pane_show_hidden (BanyanPane *self)
{
  g_settings_set_boolean (self->settings, "show-hidden", TRUE);
}

/* By the button, Ctrl+H or in another window: the file that was asked for can be selected now. */
static void
show_hidden_changed (BanyanPane *self)
{
  g_autoptr (GFile) file = g_steal_pointer (&self->hidden);

  if (file == NULL)
    return;
  pane_say (self, NULL);
  banyan_pane_show_location (self, file);
}

/* A folder is shown; of a file, the folder it is in, with the file selected. */
void
banyan_pane_show_location (BanyanPane *self, GFile *location)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  pane_forget_location (self);
  self->cancellable = g_cancellable_new ();
  g_file_query_info_async (location, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT,
                           self->cancellable, location_known, g_object_ref (self));
}

/* Where the way to the folder the user is in begins; NULL before the first. */
GFile *
banyan_pane_get_root (BanyanPane *self)
{
  g_return_val_if_fail (BANYAN_IS_PANE (self), NULL);

  return banyan_view_get_root (BANYAN_VIEW (self->view));
}

/* The folder the user is in; NULL before the first. */
GFile *
banyan_pane_get_dir (BanyanPane *self)
{
  g_return_val_if_fail (BANYAN_IS_PANE (self), NULL);

  return banyan_view_get_dir (BANYAN_VIEW (self->view));
}

/* The files of the active column. */
GtkSelectionModel *
banyan_pane_get_selection (BanyanPane *self)
{
  g_return_val_if_fail (BANYAN_IS_PANE (self), NULL);

  return banyan_view_get_selection (BANYAN_VIEW (self->view));
}

/* A panel beside the pane is on its way: banyan_view_slide(). */
void
banyan_pane_slide (BanyanPane *self, int from, int to, double done)
{
  banyan_view_slide (BANYAN_VIEW (self->view), from, to, done);
}

static void
pane_leaving (BanyanPane *self)
{
  g_autoptr (BanyanPlace) place = banyan_view_get_place (BANYAN_VIEW (self->view));

  double far = 0;

  if (place == NULL)
    return;
  banyan_history_remember (self->history, place);
  for (guint i = 0; i < place->n_offsets; i++)
    far = MAX (far, place->offsets[i]);
  /* Tests read this line (G_MESSAGES_DEBUG=banyan); it is no interface. */
  g_debug ("left, scrolled to %d", (int) far);
}

static void
pane_moved (BanyanPane *self, GFile *from, GFile *to)
{
  banyan_history_move (self->history, from, to);
}

gboolean
banyan_pane_can_step (BanyanPane *self, int by)
{
  g_return_val_if_fail (BANYAN_IS_PANE (self), FALSE);

  return banyan_history_can_step (self->history, by);
}

/* So many folders forward in the history; less than 0: back. */
void
banyan_pane_step (BanyanPane *self, int by)
{
  const BanyanPlace *there;
  g_autoptr (BanyanPlace) place = NULL;

  g_return_if_fail (BANYAN_IS_PANE (self));

  if (!banyan_history_can_step (self->history, by))
    return;
  pane_leaving (self);
  there = banyan_history_step (self->history, by);
  /* The history changes while the view goes there. */
  place = banyan_place_copy (there);
  banyan_view_open (BANYAN_VIEW (self->view), place);
}

static void
pane_changed (BanyanPane *self, int how)
{
  g_autoptr (BanyanPlace) place = banyan_view_get_place (BANYAN_VIEW (self->view));

  banyan_history_visit (self->history, place, (BanyanChange) how);
  /* The user went on: what was still being looked at is not wanted any more, nor what was said. */
  if (how == BANYAN_CHANGE_GO || how == BANYAN_CHANGE_WALK)
    {
      pane_forget_location (self);
      pane_say (self, NULL);
    }
  g_signal_emit (self, signals[CHANGED], 0);
}

static void
file_launched (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (BanyanPane) self = data;
  g_autoptr (GError) error = NULL;
  g_autofree char *name = g_file_get_basename (gtk_file_launcher_get_file (GTK_FILE_LAUNCHER (source)));
  g_autofree char *display_name = g_filename_display_name (name);
  g_autofree char *text = NULL;

  if (gtk_file_launcher_launch_finish (GTK_FILE_LAUNCHER (source), result, &error)
      || g_error_matches (error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) || self->view == NULL)
    return;
  text = g_strdup_printf ("Cannot open “%s”: %s", display_name, error->message);
  pane_say (self, text);
}

static void
pane_activate (BanyanPane *self, GFile *file)
{
  g_autoptr (GtkFileLauncher) launcher = gtk_file_launcher_new (file);

  pane_say (self, NULL);
  /* Without the window as its parent: GTK asks the compositor for a handle of that, and crashes when the
   * window is closed before the answer. */
  gtk_file_launcher_launch (launcher, NULL, NULL, file_launched, g_object_ref (self));
}

static gboolean
banyan_pane_grab_focus (GtkWidget *widget)
{
  banyan_view_take_focus (BANYAN_VIEW (BANYAN_PANE (widget)->view));
  return TRUE;
}

static void
banyan_pane_dispose (GObject *object)
{
  BanyanPane *self = BANYAN_PANE (object);

  pane_forget_location (self);
  g_clear_pointer (&self->view, gtk_widget_unparent);
  g_clear_pointer (&self->message, gtk_widget_unparent);
  g_clear_object (&self->hidden);
  g_clear_object (&self->settings);
  G_OBJECT_CLASS (banyan_pane_parent_class)->dispose (object);
}

static void
banyan_pane_finalize (GObject *object)
{
  banyan_history_free (BANYAN_PANE (object)->history);
  G_OBJECT_CLASS (banyan_pane_parent_class)->finalize (object);
}

static void
banyan_pane_class_init (BanyanPaneClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_pane_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_pane_finalize;
  widget_class->grab_focus = banyan_pane_grab_focus;
  gtk_widget_class_set_layout_manager_type (widget_class, GTK_TYPE_BOX_LAYOUT);
  gtk_widget_class_set_css_name (widget_class, "pane");

  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_PANE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
}

static void
banyan_pane_init (BanyanPane *self)
{
  self->history = banyan_history_new ();
  gtk_orientable_set_orientation (GTK_ORIENTABLE (gtk_widget_get_layout_manager (GTK_WIDGET (self))),
                                  GTK_ORIENTATION_VERTICAL);
}

GtkWidget *
banyan_pane_new (GSettings *settings)
{
  BanyanPane *self = g_object_new (BANYAN_TYPE_PANE, NULL);

  self->settings = g_object_ref (settings);
  self->view = banyan_columns_new (settings);
  gtk_widget_set_vexpand (self->view, TRUE);
  gtk_widget_set_hexpand (self->view, TRUE);
  g_signal_connect_swapped (self->view, "changed", G_CALLBACK (pane_changed), self);
  g_signal_connect_swapped (self->view, "leaving", G_CALLBACK (pane_leaving), self);
  g_signal_connect_swapped (self->view, "moved", G_CALLBACK (pane_moved), self);
  g_signal_connect_swapped (self->view, "activate", G_CALLBACK (pane_activate), self);
  gtk_widget_set_parent (self->view, GTK_WIDGET (self));
  self->message = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (self->message, "message");
  self->message_text = gtk_label_new (NULL);
  gtk_label_set_wrap (GTK_LABEL (self->message_text), TRUE);
  /* A name may be one long word. */
  gtk_label_set_wrap_mode (GTK_LABEL (self->message_text), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign (GTK_LABEL (self->message_text), 0);
  gtk_widget_set_hexpand (self->message_text, TRUE);
  self->message_button = gtk_button_new_with_label ("Show Hidden Files");
  gtk_widget_set_valign (self->message_button, GTK_ALIGN_CENTER);
  g_signal_connect_swapped (self->message_button, "clicked", G_CALLBACK (pane_show_hidden), self);
  gtk_box_append (GTK_BOX (self->message), self->message_text);
  gtk_box_append (GTK_BOX (self->message), self->message_button);
  gtk_widget_set_visible (self->message, FALSE);
  gtk_widget_set_parent (self->message, GTK_WIDGET (self));
  /* After the folders, which learn of it by the same signal, have their files in sight. */
  g_signal_connect_object (settings, "changed::show-hidden", G_CALLBACK (show_hidden_changed), self,
                           G_CONNECT_SWAPPED | G_CONNECT_AFTER);
  return GTK_WIDGET (self);
}
