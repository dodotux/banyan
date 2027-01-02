/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What a pane needs of a view, whichever it is. Signals: "changed", with a BanyanChange that says what did
 * it: another folder is shown, something else is selected or the keys go to other files; "leaving", the open
 * folder is about to be another one; "moved", a file was the first and is the second now; "activate", with
 * a file that is not a folder: it is to be opened by its application; "menu", with a listing, a file in it and a point in
 * the view: what can be done with it is asked for there; "preview": what is selected is to be shown in a window of its own;
 * "ask", with what is to be done to what is selected, "rename" or "trash", or "undo".
 */
#include "banyan-view.h"

enum
{
  CHANGED,
  LEAVING,
  MOVED,
  ACTIVATE,
  MENU,
  PREVIEW,
  ASK,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_INTERFACE (BanyanView, banyan_view, GTK_TYPE_WIDGET)

static void
banyan_view_default_init (BanyanViewInterface *iface)
{
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 1, G_TYPE_INT);
  signals[LEAVING] = g_signal_new ("leaving", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
  signals[MOVED] = g_signal_new ("moved", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                 G_TYPE_NONE, 2, G_TYPE_FILE, G_TYPE_FILE);
  signals[ACTIVATE] = g_signal_new ("activate", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 1, G_TYPE_FILE);
  signals[MENU] = g_signal_new ("menu", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                G_TYPE_NONE, 4, BANYAN_TYPE_LISTING, BANYAN_TYPE_FILE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
  signals[PREVIEW] = g_signal_new ("preview", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[ASK] = g_signal_new ("ask", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

void
banyan_view_open (BanyanView *self, const BanyanPlace *place)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->open (self, place);
}

/* Where the user is now, for banyan_view_open() later; NULL before the first folder. */
BanyanPlace *
banyan_view_get_place (BanyanView *self)
{
  g_return_val_if_fail (BANYAN_IS_VIEW (self), NULL);

  return BANYAN_VIEW_GET_IFACE (self)->get_place (self);
}

/* The folder where the way to the open one begins; NULL before the first. */
GFile *
banyan_view_get_root (BanyanView *self)
{
  g_return_val_if_fail (BANYAN_IS_VIEW (self), NULL);

  return BANYAN_VIEW_GET_IFACE (self)->get_root (self);
}

/* The folder the user is in; NULL before the first. */
GFile *
banyan_view_get_dir (BanyanView *self)
{
  g_return_val_if_fail (BANYAN_IS_VIEW (self), NULL);

  return BANYAN_VIEW_GET_IFACE (self)->get_dir (self);
}

/* The files what the user does now is done to: BanyanFile items; NULL before the first folder. */
GtkSelectionModel *
banyan_view_get_selection (BanyanView *self)
{
  g_return_val_if_fail (BANYAN_IS_VIEW (self), NULL);

  return BANYAN_VIEW_GET_IFACE (self)->get_selection (self);
}

void
banyan_view_take_focus (BanyanView *self)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->take_focus (self);
}

/* A panel beside the view is on its way: the view had the width FROM and will have TO, and so much of that
 * is DONE, 1 for all of it. */
void
banyan_view_slide (BanyanView *self, int from, int to, double done)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->slide (self, from, to, done);
}

/* The edge of a panel beside the view is held: whatever width the view gets, its files stand as in one of WIDTH that begins
 * at X. 0 and 0: it was let go. */
void
banyan_view_hold (BanyanView *self, int width, int x)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->hold (self, width, x);
}

/* The disk whose top folder is ROOT is not there any more: GONE is its name. NULL: it is there again. */
void
banyan_view_disk (BanyanView *self, GFile *root, const char *gone)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->disk (self, root, gone);
}

/* banyan_dir_title() may give other names than before. */
void
banyan_view_retitle (BanyanView *self)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->retitle (self);
}

/* The user is back: what the folders in sight were not told of is looked at now. */
void
banyan_view_refresh (BanyanView *self)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->refresh (self);
}

/* From the file that is selected to the one before or after it; among icons UP and DOWN lead to the row above or below. */
void
banyan_view_step (BanyanView *self, GtkDirectionType direction)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->step (self, direction);
}

/* Into the folder that is selected. */
void
banyan_view_enter (BanyanView *self)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->enter (self);
}

/* The listing of the folder DIR, if it is shown; NULL: the one the keys go to. */
BanyanListing *
banyan_view_find_listing (BanyanView *self, GFile *dir)
{
  g_return_val_if_fail (BANYAN_IS_VIEW (self), NULL);

  return BANYAN_VIEW_GET_IFACE (self)->find_listing (self, dir);
}

void
banyan_view_changed (BanyanView *self, BanyanChange how)
{
  g_signal_emit (self, signals[CHANGED], 0, (int) how);
}

void
banyan_view_preview (BanyanView *self)
{
  g_signal_emit (self, signals[PREVIEW], 0);
}

void
banyan_view_leaving (BanyanView *self)
{
  g_signal_emit (self, signals[LEAVING], 0);
}

void
banyan_view_moved (BanyanView *self, GFile *from, GFile *to)
{
  g_signal_emit (self, signals[MOVED], 0, from, to);
}

void
banyan_view_activate (BanyanView *self, GFile *file)
{
  g_signal_emit (self, signals[ACTIVATE], 0, file);
}

void
banyan_view_menu (BanyanView *self, BanyanListing *listing, BanyanFile *file, double x, double y)
{
  g_signal_emit (self, signals[MENU], 0, listing, file, x, y);
}

/* The keys that do something to files. They are no keys of the window: while a text is typed anywhere in it they belong to
 * that. FALSE: it is another one. */
gboolean
banyan_view_take_key (BanyanView *self, GtkEventController *controller, guint keyval, GdkModifierType state)
{
  GdkEvent *event = gtk_event_controller_get_current_event (controller);
  const char *what = NULL;

  if (state == 0 && keyval == GDK_KEY_F2)
    what = "rename";
  else if (state == 0 && (keyval == GDK_KEY_Delete || keyval == GDK_KEY_KP_Delete))
    what = "trash";
  /* The key that has the letter in another layout will do. */
  else if (event != NULL && gdk_key_event_matches (event, GDK_KEY_z, GDK_CONTROL_MASK) != GDK_KEY_MATCH_NONE)
    what = "undo";
  if (what == NULL)
    return FALSE;
  g_signal_emit (self, signals[ASK], 0, what);
  return TRUE;
}

static const char *const kind_names[BANYAN_N_VIEW_KINDS] = {
  [BANYAN_VIEW_KIND_ICONS] = "icons",
  [BANYAN_VIEW_KIND_LIST] = "list",
  [BANYAN_VIEW_KIND_COLUMNS] = "columns",
  [BANYAN_VIEW_KIND_GALLERY] = "gallery",
};

/* As the settings and the action of the window call it. */
const char *
banyan_view_kind_name (BanyanViewKind kind)
{
  return kind_names[kind];
}

/* The columns for a name nobody knows. */
BanyanViewKind
banyan_view_kind_from_name (const char *name)
{
  for (int i = 0; i < BANYAN_N_VIEW_KINDS; i++)
    if (g_strcmp0 (kind_names[i], name) == 0)
      return i;
  return BANYAN_VIEW_KIND_COLUMNS;
}

/* The settings of the view of that name (docs/interface.md, "Settings and state"). */
GSettings *
banyan_view_settings_new (const char *view)
{
  g_autofree char *path = g_strdup_printf ("/org/dodotux/banyan/views/%s/", view);

  return g_settings_new_with_path ("org.dodotux.banyan.view", path);
}

/* Not owned; NULL: none are known. */
static BanyanDisks *title_disks;

/* From now on the top folder of a disk is called as DISKS call that: once, for all windows. */
void
banyan_dir_title_use (BanyanDisks *disks)
{
  g_set_weak_pointer (&title_disks, disks);
}

/* What a folder is called on the screen. */
char *
banyan_dir_title (GFile *dir)
{
  g_autofree char *path = g_file_get_path (dir);
  g_autofree char *name = g_file_get_basename (dir);
  const char *of_disk = title_disks != NULL ? banyan_disks_get_name (title_disks, dir) : NULL;

  if (g_strcmp0 (path, "/") == 0)
    return g_strdup ("System");
  if (g_strcmp0 (path, g_get_home_dir ()) == 0)
    return g_strdup ("Home");
  if (of_disk != NULL)
    return g_strdup (of_disk);
  if (path == NULL && g_file_has_uri_scheme (dir, "trash") && g_strcmp0 (name, "/") == 0)
    return g_strdup ("Trash");
  /* The top of a place on the net goes by its machine. */
  if (path == NULL && g_strcmp0 (name, "/") == 0)
    {
      g_autofree char *uri = g_file_get_uri (dir);
      g_autoptr (GUri) parts = g_uri_parse (uri, G_URI_FLAGS_NON_DNS, NULL);

      if (parts != NULL && g_uri_get_host (parts) != NULL && *g_uri_get_host (parts) != '\0')
        return g_strdup (g_uri_get_host (parts));
    }
  return name != NULL ? g_filename_display_name (name) : g_file_get_uri (dir);
}
