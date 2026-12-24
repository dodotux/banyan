/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What a pane needs of a view, whichever it is. Signals: "changed", another folder is shown, something
 * else is selected or the keys go to other files; "activate", with a file that is not a folder: it is to
 * be opened by its application.
 */
#include "banyan-view.h"

enum
{
  CHANGED,
  ACTIVATE,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_INTERFACE (BanyanView, banyan_view, GTK_TYPE_WIDGET)

static void
banyan_view_default_init (BanyanViewInterface *iface)
{
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
  signals[ACTIVATE] = g_signal_new ("activate", BANYAN_TYPE_VIEW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 1, G_TYPE_FILE);
}

/* Shows DIR; SELECT (NULL: none) is the name of a file in it to select. */
void
banyan_view_open (BanyanView *self, GFile *dir, const char *select)
{
  g_return_if_fail (BANYAN_IS_VIEW (self));

  BANYAN_VIEW_GET_IFACE (self)->open (self, dir, select);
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

void
banyan_view_changed (BanyanView *self)
{
  g_signal_emit (self, signals[CHANGED], 0);
}

void
banyan_view_activate (BanyanView *self, GFile *file)
{
  g_signal_emit (self, signals[ACTIVATE], 0, file);
}

/* What a folder is called on the screen. */
char *
banyan_dir_title (GFile *dir)
{
  g_autofree char *path = g_file_get_path (dir);
  g_autofree char *name = g_file_get_basename (dir);

  if (g_strcmp0 (path, "/") == 0)
    return g_strdup ("System");
  if (g_strcmp0 (path, g_get_home_dir ()) == 0)
    return g_strdup ("Home");
  return name != NULL ? g_filename_display_name (name) : g_file_get_uri (dir);
}
