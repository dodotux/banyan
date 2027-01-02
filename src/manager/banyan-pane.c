/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One place the user is in: a folder, the view that shows it, what is selected there and where the user has
 * been before. All of that belongs to the pane and nothing of it to the window, so that a second pane can
 * stand beside the first one day. Signal: "changed", another folder or another name for it, another
 * selection or other files the keys go to; "preview", what is selected is to be shown in a window of its own, by a key or
 * not.
 *
 * What is done to files is done here as well, one thing at a time, and the last of it is kept to be undone.
 */
#include "banyan-pane.h"
#include "banyan-columns.h"
#include "banyan-deed.h"
#include "banyan-file.h"
#include "banyan-history.h"
#include "banyan-look.h"
#include "banyan-menu.h"
#include "banyan-open.h"
#include "banyan-single.h"

#include <string.h>

/* On a touchpad: so far the fingers go for one step. */
#define WHEEL_PIXELS 40

struct _BanyanPane
{
  GtkWidget parent_instance;

  GSettings *settings;
  BanyanPlaces *places;
  BanyanState *state;
  GtkWidget *view;
  BanyanViewKind kind;
  /* The view was changed and the user has done nothing since: this is where that was done, whatever the views make of
   * it (a folder selected in the list is open in the columns). Any other view shows the same place, and the history
   * knows nothing of it. Owned; NULL: the user has gone on. */
  BanyanPlace *unmoved;
  gboolean changing; /* the view */
  GPtrArray *away;   /* Away: the disks that went while the pane was there and are not back, the last one last */
  GtkWidget *message; /* why the last thing asked for did not happen */
  GtkWidget *message_text;
  GtkWidget *message_button; /* shows hidden files, or undoes */
  gboolean message_undoes;
  BanyanHistory *history;
  GFile *hidden;             /* a file that was asked for and is not shown; NULL: none */
  GCancellable *cancellable; /* of the location being looked at */
  BanyanDeed *last;          /* what Undo undoes; NULL: nothing */
  gboolean busy;             /* something is being done to files, and has not been answered yet */
  gboolean trash_down;       /* a key held down is told again and again, and would take one file after the other */
  GPtrArray *menu_files;     /* BanyanFile: what the open menu is about */
  BanyanListing *menu_listing; /* and where they are; weak */
  double wheel;              /* how far it was turned with Ctrl beyond the last step */
};

typedef struct
{
  GFile *root;
  char *name;
} Away;

enum
{
  CHANGED,
  PREVIEW,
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
  self->message_undoes = FALSE;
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
  gtk_button_set_label (GTK_BUTTON (self->message_button), "Show Hidden Files");
  gtk_widget_set_visible (self->message_button, TRUE);
}

/* What was done, with a way back if there is one. */
static void
pane_say_done (BanyanPane *self, const char *text)
{
  pane_say (self, text);
  self->message_undoes = self->last != NULL;
  if (!self->message_undoes)
    return;
  gtk_button_set_label (GTK_BUTTON (self->message_button), "Undo");
  gtk_widget_set_visible (self->message_button, TRUE);
}

static void
pane_forget_location (BanyanPane *self)
{
  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
}

/* ROOT is where the way to DIR begins; NULL: where it does now, or else at home or at the top of its disk. */
static void
pane_open (BanyanPane *self, GFile *root, GFile *dir, const char *select)
{
  GFile *now = banyan_view_get_root (BANYAN_VIEW (self->view));
  gboolean goes_on = now != NULL && (g_file_equal (dir, now) || g_file_has_prefix (dir, now));
  g_autoptr (GFile) top = root == NULL && !goes_on ? banyan_places_dup_top (self->places, dir) : NULL;
  g_autoptr (BanyanPlace) place = banyan_place_new (root != NULL ? root : top, dir, select);

  banyan_view_open (BANYAN_VIEW (self->view), place);
}

static void pane_look (BanyanPane *self, GFile *location, gboolean is_place, gboolean connected);

/* What to do once a location or a disk has answered. */
typedef struct
{
  BanyanPane *pane; /* owned */
  gboolean is_place;  /* the way begins there */
  gboolean connected; /* it was connected for this: not tried again */
  char *name;
} Visit;

static Visit *
visit_new (BanyanPane *self, gboolean is_place, gboolean connected, const char *name)
{
  Visit *visit = g_new (Visit, 1);

  visit->pane = g_object_ref (self);
  visit->is_place = is_place;
  visit->connected = connected;
  visit->name = g_strdup (name);
  return visit;
}

static void
visit_free (Visit *visit)
{
  g_object_unref (visit->pane);
  g_free (visit->name);
  g_free (visit);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Visit, visit_free)

static void
pane_say_connecting (BanyanPane *self, const char *name)
{
  g_autofree char *text = g_strdup_printf ("Connecting “%s”…", name);

  pane_say (self, text);
}

/* FALSE: it did not come to it, and the user has been told unless that was the user's own doing. */
static gboolean
pane_connected (Visit *visit, const GError *error)
{
  g_autofree char *text = NULL;

  if (visit->pane->view == NULL || g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return FALSE;
  pane_say (visit->pane, NULL);
  if (error == NULL || g_error_matches (error, G_IO_ERROR, G_IO_ERROR_ALREADY_MOUNTED))
    return TRUE;
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED))
    return FALSE;
  /* udisks says this when the password was not given and when nobody may give it, and no more reaches us than
   * its words. Mostly it is the user who thought better of it: no reason to alarm anybody. */
  if (strstr (error->message, "Not authorized to perform operation") != NULL)
    text = g_strdup_printf ("“%s” was not connected", visit->name);
  else
    text = g_strdup_printf ("Cannot connect “%s”: %s", visit->name, error->message);
  pane_say (visit->pane, text);
  return FALSE;
}

static void
location_connected (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Visit) visit = data;
  g_autoptr (GError) error = NULL;

  g_file_mount_enclosing_volume_finish (G_FILE (source), result, &error);
  if (pane_connected (visit, error))
    pane_look (visit->pane, G_FILE (source), visit->is_place, TRUE);
}

static void
disk_connected (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Visit) visit = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GMount) mount = NULL;
  g_autoptr (GFile) location = NULL;

  g_volume_mount_finish (G_VOLUME (source), result, &error);
  if (!pane_connected (visit, error))
    return;
  mount = g_volume_get_mount (G_VOLUME (source));
  if (mount == NULL)
    return;
  location = g_mount_get_default_location (mount);
  pane_look (visit->pane, location, TRUE, TRUE);
}

static void
location_known (GObject *source, GAsyncResult *result, gpointer data)
{
  GFile *location = G_FILE (source);
  g_autoptr (Visit) visit = data;
  BanyanPane *self = visit->pane;
  g_autoptr (GError) error = NULL;
  g_autoptr (GFileInfo) info = g_file_query_info_finish (location, result, &error);
  g_autoptr (GFile) parent = g_file_get_parent (location);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED) || self->view == NULL)
    return;
  pane_say (self, NULL);
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_MOUNTED) && !visit->connected)
    {
      g_autoptr (GMountOperation) operation = gtk_mount_operation_new (NULL);

      pane_say_connecting (self, visit->name);
      g_file_mount_enclosing_volume (location, G_MOUNT_MOUNT_NONE, operation, self->cancellable, location_connected,
                                     g_steal_pointer (&visit));
      return;
    }
  /* What cannot be looked at is opened as a folder, which then says why it cannot be shown. */
  if (info != NULL && parent != NULL
      && g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) != G_FILE_TYPE_DIRECTORY)
    {
      g_autofree char *name = g_file_get_basename (location);

      pane_open (self, NULL, parent, name);
      if (banyan_name_is_hidden (name) && !g_settings_get_boolean (self->settings, "show-hidden"))
        pane_say_hidden (self, location, name);
    }
  else
    pane_open (self, visit->is_place ? location : NULL, location, NULL);
}

static void
pane_show_hidden (BanyanPane *self)
{
  g_settings_set_boolean (self->settings, "show-hidden", TRUE);
}

static void pane_undo (BanyanPane *self);

static void
message_clicked (BanyanPane *self)
{
  if (self->message_undoes)
    pane_undo (self);
  else
    pane_show_hidden (self);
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

static void
pane_look (BanyanPane *self, GFile *location, gboolean is_place, gboolean connected)
{
  g_autofree char *name = banyan_dir_title (location);

  pane_forget_location (self);
  self->cancellable = g_cancellable_new ();
  g_file_query_info_async (location, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT,
                           self->cancellable, location_known, visit_new (self, is_place, connected, name));
}

/* A folder is shown; of a file, the folder it is in, with the file selected. What is not connected is. */
void
banyan_pane_show_location (BanyanPane *self, GFile *location)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  pane_look (self, location, FALSE, FALSE);
}

/* The same for a place of the sidebar: the way begins there. */
void
banyan_pane_show_place (BanyanPane *self, GFile *place)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  pane_look (self, place, TRUE, FALSE);
}

/* The disk of that id (banyan-disks.h) is connected and shown. */
void
banyan_pane_connect (BanyanPane *self, const char *id)
{
  const BanyanDisk *disk;
  g_autoptr (GMountOperation) operation = NULL;

  g_return_if_fail (BANYAN_IS_PANE (self));

  disk = banyan_disks_find (banyan_places_get_disks (self->places), id);
  if (disk == NULL || disk->volume == NULL)
    return;
  pane_forget_location (self);
  self->cancellable = g_cancellable_new ();
  pane_say_connecting (self, disk->name);
  /* Without the window as its parent, for the reason pane_activate() gives. */
  operation = gtk_mount_operation_new (NULL);
  g_volume_mount (disk->volume, G_MOUNT_MOUNT_NONE, operation, self->cancellable, disk_connected,
                  visit_new (self, TRUE, TRUE, disk->name));
}

static void
away_free (gpointer data)
{
  Away *away = data;

  g_object_unref (away->root);
  g_free (away->name);
  g_free (away);
}

static void
pane_forget_away (BanyanPane *self, GFile *root)
{
  for (guint i = self->away->len; i-- > 0;)
    if (g_file_equal (((Away *) self->away->pdata[i])->root, root))
      g_ptr_array_remove_index (self->away, i);
}

static void
disk_gone (BanyanPane *self, const char *name, GFile *root)
{
  Away *away;

  if (self->view == NULL)
    return;
  pane_forget_away (self, root);
  away = g_new (Away, 1);
  away->root = g_object_ref (root);
  away->name = g_strdup (name);
  g_ptr_array_add (self->away, away);
  banyan_view_disk (BANYAN_VIEW (self->view), root, name);
}

static void
disk_came (BanyanPane *self, GFile *root)
{
  pane_forget_away (self, root);
  if (self->view != NULL)
    banyan_view_disk (BANYAN_VIEW (self->view), root, NULL);
}

/* The folder may have been opened before it was known to be the top of a disk. */
static void
disk_named (BanyanPane *self)
{
  if (self->view == NULL || banyan_view_get_dir (BANYAN_VIEW (self->view)) == NULL)
    return;
  banyan_view_retitle (BANYAN_VIEW (self->view));
  g_signal_emit (self, signals[CHANGED], 0);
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

/* The folder the user means: the one that is selected, or else the open one; NULL before the first. */
GFile *
banyan_pane_dup_folder (BanyanPane *self)
{
  g_autoptr (BanyanPlace) place = NULL;
  g_autoptr (GtkBitset) selected = NULL;
  g_autoptr (GFile) active = NULL;
  g_autoptr (BanyanFile) file = NULL;
  GtkSelectionModel *selection;

  g_return_val_if_fail (BANYAN_IS_PANE (self), NULL);

  place = banyan_view_get_place (BANYAN_VIEW (self->view));
  if (place == NULL)
    return NULL;
  selection = banyan_view_get_selection (BANYAN_VIEW (self->view));
  selected = gtk_selection_model_get_selection (selection);
  if (gtk_bitset_get_size (selected) == 1)
    file = g_list_model_get_item (G_LIST_MODEL (selection), gtk_bitset_get_minimum (selected));
  if (file == NULL || !banyan_file_is_folder (file))
    return g_object_ref (place->dir);
  active = banyan_place_dup_active (place);
  return g_file_get_child (active, banyan_file_get_name (file));
}

/* The user is back in the window. */
void
banyan_pane_refresh (BanyanPane *self)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  banyan_view_refresh (BANYAN_VIEW (self->view));
}

/* Something the user asked for did not happen, and this is why. */
void
banyan_pane_say (BanyanPane *self, const char *text)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  pane_say (self, text);
}

/* The files are shown larger by so many steps, less than 0: smaller; 0: as at first. In this view, in all windows. */
void
banyan_pane_zoom (BanyanPane *self, int by)
{
  g_autoptr (GSettings) settings = NULL;
  const char *key;
  BanyanLookKind look;

  g_return_if_fail (BANYAN_IS_PANE (self));

  settings = banyan_view_settings_new (banyan_view_kind_name (self->kind));
  key = self->kind == BANYAN_VIEW_KIND_ICONS || self->kind == BANYAN_VIEW_KIND_GALLERY ? "icon-size" : "row-height";
  look = self->kind == BANYAN_VIEW_KIND_ICONS  ? BANYAN_LOOK_ICONS
         : self->kind == BANYAN_VIEW_KIND_GALLERY ? BANYAN_LOOK_STRIP
         : self->kind == BANYAN_VIEW_KIND_LIST ? BANYAN_LOOK_LIST
                                               : BANYAN_LOOK_COLUMN;
  if (by == 0)
    g_settings_reset (settings, key);
  else
    g_settings_set_int (settings, key, banyan_look_zoom (look, g_settings_get_int (settings, key), by));
}

/* With Ctrl held the wheel does the same, by a step for each of its clicks. */
static gboolean
pane_wheel (GtkEventControllerScroll *controller, double dx, double dy, BanyanPane *self)
{
  GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (controller));
  int steps;

  if ((state & gtk_accelerator_get_default_mod_mask ()) != GDK_CONTROL_MASK)
    {
      self->wheel = 0;
      return GDK_EVENT_PROPAGATE;
    }
  if (gtk_event_controller_scroll_get_unit (controller) != GDK_SCROLL_UNIT_WHEEL)
    dy /= WHEEL_PIXELS;
  /* Who turns back does not have to undo what was no step yet. */
  self->wheel = self->wheel * dy < 0 ? dy : self->wheel + dy;
  steps = (int) self->wheel;
  self->wheel -= steps;
  if (steps != 0)
    banyan_pane_zoom (self, -steps);
  return GDK_EVENT_STOP;
}

/* The edge of one is held, or let go: banyan_view_hold(). */
void
banyan_pane_hold (BanyanPane *self, int width, int x)
{
  banyan_view_hold (BANYAN_VIEW (self->view), width, x);
}

/* A panel beside the pane is on its way: banyan_view_slide(). */
void
banyan_pane_slide (BanyanPane *self, int from, int to, double done)
{
  banyan_view_slide (BANYAN_VIEW (self->view), from, to, done);
}

/* Where the user is, for the history. A view knows only that a folder cannot be found, or that it was told of its disk:
 * whether the disk is away is known here, and what is on it was not deleted. What was selected there the view keeps to
 * itself, to have it again when the disk is back: as a step it would lead on into a folder of that name. */
static BanyanPlace *
pane_dup_place (BanyanPane *self)
{
  BanyanPlace *place = banyan_view_get_place (BANYAN_VIEW (self->view));

  if (place == NULL)
    return NULL;
  if (place->disk_gone)
    g_clear_pointer (&place->selected, g_free);
  for (guint i = 0; i < self->away->len && place->gone; i++)
    {
      GFile *root = ((Away *) self->away->pdata[i])->root;

      place->gone = !(g_file_equal (place->dir, root) || g_file_has_prefix (place->dir, root));
    }
  return place;
}

static void
pane_leaving (BanyanPane *self)
{
  g_autoptr (BanyanPlace) place = pane_dup_place (self);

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
  if (self->unmoved != NULL)
    banyan_place_move (self->unmoved, from, to);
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
  /* Back from a folder to the one it is in: with the first one open beside it nobody would see a difference. */
  if (self->kind == BANYAN_VIEW_KIND_COLUMNS && place->selected_opens)
    g_clear_pointer (&place->selected, g_free);
  banyan_view_open (BANYAN_VIEW (self->view), place);
}

static void
pane_changed (BanyanPane *self, int how)
{
  g_autoptr (BanyanPlace) place = pane_dup_place (self);
  gboolean by_user = how == BANYAN_CHANGE_GO || how == BANYAN_CHANGE_WALK;

  /* The view that was chosen comes to where the user is, now or when the folder is read. What the user opened there
   * and is known to be a folder only now is another place. */
  if (self->changing
      || (self->unmoved != NULL && !by_user && how != BANYAN_CHANGE_CAME
          && (g_file_equal (place->dir, self->unmoved->dir) || g_file_has_prefix (place->dir, self->unmoved->dir))))
    {
      g_signal_emit (self, signals[CHANGED], 0);
      return;
    }
  g_clear_pointer (&self->unmoved, banyan_place_free);
  banyan_history_visit (self->history, place, (BanyanChange) how);
  /* The user went on: what was still being looked at is not wanted any more, nor what was said. */
  if (by_user)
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
  g_autofree char *name = g_file_get_basename (G_FILE (source));
  g_autofree char *display_name = g_filename_display_name (name);
  g_autofree char *text = NULL;

  if (banyan_open_finish (result, &error)
      || g_error_matches (error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) || self->view == NULL)
    return;
  text = g_strdup_printf ("Cannot open “%s”: %s", display_name, error->message);
  pane_say (self, text);
}

static void
pane_activate (BanyanPane *self, GFile *file)
{
  pane_say (self, NULL);
  banyan_open_file (GTK_WIDGET (self), file, file_launched, g_object_ref (self));
}

/* The window that shows what is selected */

static void
pane_preview (BanyanPane *self)
{
  g_signal_emit (self, signals[PREVIEW], 0, TRUE);
}

/* As banyan_view_step(). */
void
banyan_pane_step_file (BanyanPane *self, GtkDirectionType direction)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  banyan_view_step (BANYAN_VIEW (self->view), direction);
}

/* Into the folder that is selected. */
void
banyan_pane_enter (BanyanPane *self)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  banyan_view_enter (BANYAN_VIEW (self->view));
}

/* What is done to files */

/* What to do once the disk has answered. */
typedef struct
{
  BanyanPane *pane; /* owned */
  GWeakRef listing; /* where the files were shown */
  GPtrArray *files; /* to the trash: BanyanFile, if they were selected; NULL: they were not */
  char *beside;     /* what is selected after them */
  char *name;       /* of the one that is renamed: what it is to be called */
} Asked;

static Asked *
asked_new (BanyanPane *self, BanyanListing *listing)
{
  Asked *asked = g_new0 (Asked, 1);

  asked->pane = g_object_ref (self);
  g_weak_ref_init (&asked->listing, listing);
  self->busy = TRUE;
  /* What was asked for last is done, though the last window is closed meanwhile. */
  g_application_hold (g_application_get_default ());
  return asked;
}

/* FALSE: there is no window any more that wants to know. */
static gboolean
asked_done (Asked *asked)
{
  asked->pane->busy = FALSE;
  g_application_release (g_application_get_default ());
  return asked->pane->view != NULL;
}

static void
asked_free (Asked *asked)
{
  g_object_unref (asked->pane);
  g_weak_ref_clear (&asked->listing);
  g_clear_pointer (&asked->files, g_ptr_array_unref);
  g_free (asked->beside);
  g_free (asked->name);
  g_free (asked);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Asked, asked_free)

static char *
display_name_of (GFile *file)
{
  g_autofree char *name = g_file_get_basename (file);

  return g_filename_display_name (name);
}

/* DEED can be undone from now on, and no other. */
static void
pane_keep (BanyanPane *self, BanyanDeed *deed)
{
  g_clear_pointer (&self->last, banyan_deed_unref);
  if (deed != NULL && banyan_deed_can_undo (deed))
    self->last = banyan_deed_ref (deed);
}

/* In the trash files have neither another name nor another way to the trash. */
static gboolean
is_in_trash (BanyanListing *listing)
{
  return g_file_has_uri_scheme (banyan_listing_get_dir (listing), "trash");
}

static void
trash_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Asked) asked = data;
  g_autoptr (BanyanDeed) deed = banyan_deed_finish (result);
  g_autoptr (BanyanListing) listing = g_weak_ref_get (&asked->listing);
  BanyanPane *self = asked->pane;
  GFile *failed = NULL;
  const GError *error = banyan_deed_get_error (deed, &failed);
  guint n = banyan_deed_get_n_done (deed), n_failed = banyan_deed_get_n_failed (deed);
  g_autofree char *name = NULL, *text = NULL;

  if (!asked_done (asked))
    return;
  /* Unless the user has gone on to another file meanwhile. What did not go stays selected. */
  if (listing != NULL && asked->files != NULL && n_failed == 0 && asked->files->len > 0
      && banyan_listing_has_selected (listing, asked->files->pdata[0]))
    banyan_listing_select (listing, asked->beside);
  if (n > 0)
    pane_keep (self, deed);
  if (n_failed > 0)
    {
      name = display_name_of (failed);
      if (n > 0)
        text = g_strdup_printf ("Moved %u to the Trash, but not %u: “%s”, %s", n, n_failed, name, error->message);
      else if (n_failed > 1)
        text = g_strdup_printf ("Cannot move %u items to the Trash: “%s”, %s", n_failed, name, error->message);
      else
        text = g_strdup_printf ("Cannot move “%s” to the Trash: %s", name, error->message);
    }
  else if (n == 1)
    {
      name = display_name_of (banyan_deed_get_was (deed, 0));
      text = g_strdup_printf ("Moved “%s” to the Trash", name);
    }
  else if (n > 1)
    text = g_strdup_printf ("Moved %u items to the Trash", n);
  if (n > 0)
    pane_say_done (self, text);
  else if (text != NULL)
    pane_say (self, text);
}

/* FILES of LISTING, BanyanFile, go to the trash. */
static void
pane_trash (BanyanPane *self, BanyanListing *listing, GPtrArray *files)
{
  g_autoptr (GPtrArray) locations = g_ptr_array_new_with_free_func (g_object_unref);
  Asked *asked;

  if (self->busy || files->len == 0 || is_in_trash (listing))
    return;
  for (guint i = 0; i < files->len; i++)
    g_ptr_array_add (locations, g_file_get_child (banyan_listing_get_dir (listing), banyan_file_get_name (files->pdata[i])));
  pane_say (self, NULL);
  asked = asked_new (self, listing);
  if (banyan_listing_has_selected (listing, files->pdata[0]))
    {
      asked->files = g_ptr_array_ref (files);
      asked->beside = banyan_listing_dup_name_beside (listing, files);
    }
  banyan_deed_trash (locations, trash_done, asked);
}

static void
rename_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Asked) asked = data;
  g_autoptr (BanyanDeed) deed = banyan_deed_finish (result);
  g_autoptr (BanyanListing) listing = g_weak_ref_get (&asked->listing);
  BanyanPane *self = asked->pane;
  GFile *failed = NULL;
  const GError *error = banyan_deed_get_error (deed, &failed);
  g_autofree char *text = NULL, *name = NULL;

  if (!asked_done (asked))
    return;
  if (error != NULL)
    {
      if (listing != NULL && banyan_listing_name_given (listing, NULL, error->message))
        return;
      name = display_name_of (failed);
      text = g_strdup_printf ("Cannot rename “%s”: %s", name, error->message);
      pane_say (self, text);
      return;
    }
  name = g_file_get_basename (banyan_deed_get_is (deed, 0));
  pane_keep (self, deed);
  if (listing != NULL)
    banyan_listing_name_given (listing, name, NULL);
  if (banyan_name_is_hidden (name) && !g_settings_get_boolean (self->settings, "show-hidden"))
    {
      pane_say_hidden (self, banyan_deed_get_is (deed, 0), name);
      return;
    }
  text = g_strdup_printf ("Renamed to “%s”", asked->name);
  pane_say_done (self, text);
}

static void
name_typed (BanyanListing *listing, GFile *file, const char *name, gpointer data)
{
  BanyanPane *self = data;
  Asked *asked = asked_new (self, listing);

  pane_say (self, NULL);
  asked->name = g_strdup (name);
  banyan_deed_rename (file, name, rename_done, asked);
}

static void
pane_type_name (BanyanPane *self, BanyanListing *listing, GPtrArray *files)
{
  if (!self->busy && files->len == 1 && !is_in_trash (listing))
    banyan_listing_rename (listing, files->pdata[0], name_typed, self);
}

static void
undo_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Asked) asked = data;
  g_autoptr (BanyanDeed) undone = banyan_deed_finish (result);
  BanyanPane *self = asked->pane;
  GFile *failed = NULL;
  const GError *error = banyan_deed_get_error (undone, &failed);
  g_autofree char *name = NULL, *text = NULL;

  if (!asked_done (asked))
    return;
  for (guint i = 0; i < banyan_deed_get_n_done (undone); i++)
    {
      GFile *file = banyan_deed_get_is (undone, i);
      g_autoptr (GFile) folder = g_file_get_parent (file);
      BanyanListing *listing = banyan_view_find_listing (BANYAN_VIEW (self->view), folder);
      g_autofree char *its_name = g_file_get_basename (file);

      g_debug ("'%s' is back", its_name);
      /* The first one of them is what the user sees. */
      if (listing != NULL && i + 1 == banyan_deed_get_n_done (undone))
        banyan_listing_expect (listing, its_name);
    }
  if (error == NULL)
    return;
  name = display_name_of (failed);
  text = banyan_deed_get_kind (undone) == BANYAN_DEED_TRASH ? g_strdup_printf ("Cannot bring back “%s”: %s", name, error->message)
                                                            : g_strdup_printf ("Cannot call it “%s” again: %s", name, error->message);
  pane_say (self, text);
}

static void
pane_undo (BanyanPane *self)
{
  g_autoptr (BanyanDeed) deed = NULL;

  if (self->busy || self->last == NULL)
    return;
  deed = g_steal_pointer (&self->last);
  pane_say (self, NULL);
  banyan_deed_undo (deed, undo_done, asked_new (self, NULL));
}

/* What is selected among the files the keys go to; *LISTING: where; NULL: nowhere yet. */
static GPtrArray *
pane_dup_meant (BanyanPane *self, BanyanListing **listing)
{
  *listing = banyan_view_find_listing (BANYAN_VIEW (self->view), NULL);
  return *listing != NULL ? banyan_listing_dup_meant (*listing, NULL) : g_ptr_array_new ();
}

void
banyan_pane_rename (BanyanPane *self)
{
  BanyanListing *listing;
  g_autoptr (GPtrArray) files = NULL;

  g_return_if_fail (BANYAN_IS_PANE (self));

  files = pane_dup_meant (self, &listing);
  if (listing != NULL)
    pane_type_name (self, listing, files);
}

void
banyan_pane_trash (BanyanPane *self)
{
  BanyanListing *listing;
  g_autoptr (GPtrArray) files = NULL;

  g_return_if_fail (BANYAN_IS_PANE (self));

  files = pane_dup_meant (self, &listing);
  if (listing != NULL)
    pane_trash (self, listing, files);
}

/* One file is selected, and it may have another name. */
gboolean
banyan_pane_can_rename (BanyanPane *self)
{
  BanyanListing *listing = banyan_view_find_listing (BANYAN_VIEW (self->view), NULL);
  g_autoptr (BanyanFile) file = listing != NULL ? banyan_listing_get_selected (listing) : NULL;

  return file != NULL && !is_in_trash (listing);
}

gboolean
banyan_pane_can_trash (BanyanPane *self)
{
  BanyanListing *listing = banyan_view_find_listing (BANYAN_VIEW (self->view), NULL);
  g_autoptr (GtkBitset) selected = listing != NULL ? gtk_selection_model_get_selection (banyan_listing_get_selection (listing)) : NULL;

  return selected != NULL && !gtk_bitset_is_empty (selected) && !is_in_trash (listing);
}

/* By a key, in the files. */
static void
pane_asked (BanyanPane *self, const char *what)
{
  if (g_str_equal (what, "rename"))
    banyan_pane_rename (self);
  else if (g_str_equal (what, "undo"))
    pane_undo (self);
  else if (!self->trash_down)
    {
      self->trash_down = TRUE;
      banyan_pane_trash (self);
    }
}

/* KEYVAL: 0 is any, for who cannot know: the window has lost the keys. */
void
banyan_pane_key_released (BanyanPane *self, guint keyval)
{
  g_return_if_fail (BANYAN_IS_PANE (self));

  if (keyval == 0 || keyval == GDK_KEY_Delete || keyval == GDK_KEY_KP_Delete)
    self->trash_down = FALSE;
}

/* The menu of a file, or of several */

static void
menu_closed (BanyanPane *self)
{
  if (self->menu_listing != NULL)
    banyan_listing_mark (self->menu_listing, NULL);
  if (self->view != NULL)
    banyan_view_take_focus (BANYAN_VIEW (self->view));
}

static void
menu_open_file (BanyanPane *self)
{
  BanyanFile *file = self->menu_files->pdata[0];
  g_autoptr (GFile) location = NULL;

  if (self->menu_listing == NULL)
    return;
  location = g_file_get_child (banyan_listing_get_dir (self->menu_listing), banyan_file_get_name (file));
  if (banyan_file_is_folder (file))
    pane_look (self, location, FALSE, FALSE);
  else
    pane_activate (self, location);
}

static void
menu_preview (BanyanPane *self)
{
  BanyanFile *file = self->menu_files->pdata[0];

  if (self->menu_listing == NULL)
    return;
  /* The window shows what is selected, and goes on from there. */
  if (!banyan_listing_has_selected (self->menu_listing, file))
    banyan_listing_select (self->menu_listing, banyan_file_get_name (file));
  banyan_listing_take_focus_back (self->menu_listing);
  g_signal_emit (self, signals[PREVIEW], 0, FALSE);
}

static void
menu_rename (BanyanPane *self)
{
  if (self->menu_listing != NULL)
    pane_type_name (self, self->menu_listing, self->menu_files);
}

static void
menu_trash (BanyanPane *self)
{
  if (self->menu_listing != NULL)
    pane_trash (self, self->menu_listing, self->menu_files);
}

/* FUNC is called after the menu has closed and the files have the keys again. */
static GtkWidget *
menu_add (BanyanPane *self, GtkWidget *menu, const char *text, const char *key, void (*func) (BanyanPane *self))
{
  GtkWidget *button = key != NULL ? banyan_menu_add_button_with_key (menu, text, key) : banyan_menu_add_button (menu, text);

  if (func != NULL)
    g_signal_connect_object (button, "clicked", G_CALLBACK (func), self, G_CONNECT_SWAPPED);
  return button;
}

static void
menu_add_action (BanyanPane *self, GtkWidget *menu, const char *text, const char *key, const char *action, const char *uri)
{
  GtkWidget *button = menu_add (self, menu, text, key, NULL);

  gtk_actionable_set_action_target (GTK_ACTIONABLE (button), "s", uri);
  gtk_actionable_set_action_name (GTK_ACTIONABLE (button), action);
}

static void
menu_fill (BanyanPane *self, GtkWidget *menu, BanyanListing *listing)
{
  BanyanFile *file = self->menu_files->pdata[0];
  gboolean many = self->menu_files->len > 1;

  if (!many)
    {
      menu_add (self, menu, "Open", "Enter", menu_open_file);
      menu_add (self, menu, "Preview", "Space", menu_preview);
    }
  if (!is_in_trash (listing))
    {
      g_autofree char *text = many ? g_strdup_printf ("Move %u Items to Trash", self->menu_files->len) : g_strdup ("Move to Trash");
      GtkWidget *rename;

      banyan_menu_add_line (menu);
      rename = menu_add (self, menu, "Rename…", "F2", menu_rename);
      gtk_widget_set_sensitive (rename, !many);
      menu_add (self, menu, text, "Del", menu_trash);
    }
  if (!many && banyan_file_is_folder (file))
    {
      g_autoptr (GFile) folder = g_file_get_child (banyan_listing_get_dir (listing), banyan_file_get_name (file));
      g_autofree char *uri = g_file_get_uri (folder);

      banyan_menu_add_line (menu);
      menu_add_action (self, menu, "Add to Favorites", "Ctrl+D", "win.add-favorite", uri);
      menu_add_action (self, menu, "Add to Places", NULL, "win.add-place", uri);
    }
}

static void
pane_open_menu (BanyanPane *self, BanyanListing *listing, BanyanFile *file, double x, double y)
{
  GtkWidget *menu = banyan_menu_new ();
  graphene_point_t there;

  g_clear_pointer (&self->menu_files, g_ptr_array_unref);
  self->menu_files = banyan_listing_dup_meant (listing, file);
  g_set_weak_pointer (&self->menu_listing, listing);
  if (!gtk_widget_compute_point (self->view, GTK_WIDGET (self), &GRAPHENE_POINT_INIT ((float) x, (float) y), &there))
    there = GRAPHENE_POINT_INIT (0, 0);
  menu_fill (self, menu, listing);
  g_signal_connect_object (menu, "closed", G_CALLBACK (menu_closed), self, G_CONNECT_SWAPPED);
  banyan_menu_open (menu, GTK_WIDGET (self), there.x, there.y);
  if (self->menu_files->len > 1)
    g_debug ("menu of %u items", self->menu_files->len);
  else
    {
      g_autofree char *name = banyan_file_dup_display_name (file);

      if (!banyan_listing_has_selected (listing, file))
        banyan_listing_mark (listing, file);
      g_debug ("menu of '%s'", name);
    }
}

/* GTK asks this too when Shift+Tab leaves the first of the files: to say yes with the focus there already
 * would keep it there for ever. */
static gboolean
banyan_pane_grab_focus (GtkWidget *widget)
{
  BanyanPane *self = BANYAN_PANE (widget);
  GtkRoot *root = gtk_widget_get_root (widget);
  GtkWidget *focus = root != NULL ? gtk_root_get_focus (root) : NULL;

  if (focus != NULL && gtk_widget_is_ancestor (focus, self->view))
    return FALSE;
  banyan_view_take_focus (BANYAN_VIEW (self->view));
  return TRUE;
}

static void
banyan_pane_dispose (GObject *object)
{
  BanyanPane *self = BANYAN_PANE (object);
  GtkWidget *menu;

  pane_forget_location (self);
  g_clear_pointer (&self->view, gtk_widget_unparent);
  g_clear_pointer (&self->message, gtk_widget_unparent);
  /* An open menu, and one that is closed and not gone yet. */
  while ((menu = gtk_widget_get_first_child (GTK_WIDGET (self))) != NULL)
    gtk_widget_unparent (menu);
  g_clear_object (&self->hidden);
  g_clear_pointer (&self->menu_files, g_ptr_array_unref);
  g_clear_weak_pointer (&self->menu_listing);
  g_clear_pointer (&self->last, banyan_deed_unref);
  g_clear_object (&self->places);
  g_clear_object (&self->state);
  g_clear_object (&self->settings);
  G_OBJECT_CLASS (banyan_pane_parent_class)->dispose (object);
}

static void
banyan_pane_finalize (GObject *object)
{
  g_clear_pointer (&BANYAN_PANE (object)->unmoved, banyan_place_free);
  g_ptr_array_unref (BANYAN_PANE (object)->away);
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
  signals[PREVIEW] = g_signal_new ("preview", BANYAN_TYPE_PANE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
}

static void
banyan_pane_init (BanyanPane *self)
{
  GtkEventController *wheel = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);

  /* Before the lists, which would scroll. */
  gtk_event_controller_set_propagation_phase (wheel, GTK_PHASE_CAPTURE);
  g_signal_connect (wheel, "scroll", G_CALLBACK (pane_wheel), self);
  gtk_widget_add_controller (GTK_WIDGET (self), wheel);
  self->history = banyan_history_new ();
  self->away = g_ptr_array_new_with_free_func (away_free);
  gtk_orientable_set_orientation (GTK_ORIENTABLE (gtk_widget_get_layout_manager (GTK_WIDGET (self))),
                                  GTK_ORIENTATION_VERTICAL);
}

static GtkWidget *
pane_view_new (BanyanPane *self)
{
  GtkWidget *view = self->kind == BANYAN_VIEW_KIND_COLUMNS ? banyan_columns_new (self->settings)
                                                           : banyan_single_new (self->kind, self->settings, self->state);

  gtk_widget_set_vexpand (view, TRUE);
  gtk_widget_set_hexpand (view, TRUE);
  g_signal_connect_swapped (view, "changed", G_CALLBACK (pane_changed), self);
  g_signal_connect_swapped (view, "leaving", G_CALLBACK (pane_leaving), self);
  g_signal_connect_swapped (view, "moved", G_CALLBACK (pane_moved), self);
  g_signal_connect_swapped (view, "activate", G_CALLBACK (pane_activate), self);
  g_signal_connect_swapped (view, "menu", G_CALLBACK (pane_open_menu), self);
  g_signal_connect_swapped (view, "preview", G_CALLBACK (pane_preview), self);
  g_signal_connect_swapped (view, "ask", G_CALLBACK (pane_asked), self);
  return view;
}

/* The view shows a large picture of what is selected. */
gboolean
banyan_pane_shows_picture (BanyanPane *self)
{
  g_return_val_if_fail (BANYAN_IS_PANE (self), FALSE);

  return self->kind == BANYAN_VIEW_KIND_GALLERY;
}

/* The same folder in another view, with the same file selected. Who has done nothing there finds the view before, or
 * a third one, at the same place. */
void
banyan_pane_set_view (BanyanPane *self, BanyanViewKind kind)
{
  GtkWidget *before;
  g_autoptr (BanyanPlace) place = NULL;

  g_return_if_fail (BANYAN_IS_PANE (self));

  if (kind == self->kind)
    return;
  before = self->view;
  place = banyan_view_get_place (BANYAN_VIEW (before));
  if (self->unmoved == NULL && place != NULL)
    {
      pane_leaving (self);
      self->unmoved = banyan_place_copy (place);
    }
  self->kind = kind;
  self->view = pane_view_new (self);
  gtk_widget_insert_after (self->view, GTK_WIDGET (self), before);
  g_signal_handlers_disconnect_by_data (before, self);
  /* It takes the focus before the other one goes. */
  if (self->unmoved != NULL)
    {
      self->changing = TRUE;
      banyan_view_open (BANYAN_VIEW (self->view), self->unmoved);
      /* It has not been told. */
      for (guint i = 0; i < self->away->len && place->disk_gone; i++)
        {
          const Away *away = self->away->pdata[i];

          banyan_view_disk (BANYAN_VIEW (self->view), away->root, away->name);
        }
      self->changing = FALSE;
    }
  gtk_widget_unparent (before);
}

GtkWidget *
banyan_pane_new (GSettings *settings, BanyanPlaces *places, BanyanState *state, BanyanViewKind kind)
{
  BanyanPane *self = g_object_new (BANYAN_TYPE_PANE, NULL);

  self->settings = g_object_ref (settings);
  self->places = g_object_ref (places);
  self->state = g_object_ref (state);
  g_signal_connect_object (banyan_places_get_disks (places), "named", G_CALLBACK (disk_named), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (banyan_places_get_disks (places), "gone", G_CALLBACK (disk_gone), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (banyan_places_get_disks (places), "came", G_CALLBACK (disk_came), self, G_CONNECT_SWAPPED);
  self->kind = kind;
  self->view = pane_view_new (self);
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
  g_signal_connect_swapped (self->message_button, "clicked", G_CALLBACK (message_clicked), self);
  gtk_box_append (GTK_BOX (self->message), self->message_text);
  gtk_box_append (GTK_BOX (self->message), self->message_button);
  gtk_widget_set_visible (self->message, FALSE);
  gtk_widget_set_parent (self->message, GTK_WIDGET (self));
  /* After the folders, which learn of it by the same signal, have their files in sight. */
  g_signal_connect_object (settings, "changed::show-hidden", G_CALLBACK (show_hidden_changed), self,
                           G_CONNECT_SWAPPED | G_CONNECT_AFTER);
  return GTK_WIDGET (self);
}
