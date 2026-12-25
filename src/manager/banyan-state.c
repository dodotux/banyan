/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What Banyan remembers by itself from one time to the next, the width of the sidebar: no setting, but a file
 * under $XDG_STATE_HOME, in a form promised to nobody (docs/interface.md, "Settings and state"). One for all
 * windows. It is read once; without it, or with one that makes no sense, everything is as at first, and when it
 * cannot be written the windows that are open go by it all the same.
 *
 * Signal: "changed".
 */
#include "banyan-state.h"
#include "banyan-room.h"

#define GROUP "window"
#define SIDEBAR "sidebar-width"

struct _BanyanState
{
  GObject parent_instance;

  char *path;
  GKeyFile *file;
  int sidebar;
};

enum
{
  CHANGED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanState, banyan_state, G_TYPE_OBJECT)

/* The width the user gave the sidebar, for BanyanPanels. */
int
banyan_state_get_sidebar (BanyanState *self)
{
  g_return_val_if_fail (BANYAN_IS_STATE (self), BANYAN_SIDEBAR_WIDTH);

  return self->sidebar;
}

void
banyan_state_set_sidebar (BanyanState *self, int width)
{
  g_autofree char *dir = NULL;
  g_autoptr (GError) error = NULL;

  g_return_if_fail (BANYAN_IS_STATE (self));

  if (width == self->sidebar)
    return;
  self->sidebar = width;
  g_key_file_set_integer (self->file, GROUP, SIDEBAR, width);
  dir = g_path_get_dirname (self->path);
  g_mkdir_with_parents (dir, 0700);
  if (!g_key_file_save_to_file (self->file, self->path, &error))
    g_debug ("state not written: %s", error->message);
  g_signal_emit (self, signals[CHANGED], 0);
}

static void
banyan_state_finalize (GObject *object)
{
  g_free (BANYAN_STATE (object)->path);
  g_key_file_unref (BANYAN_STATE (object)->file);
  G_OBJECT_CLASS (banyan_state_parent_class)->finalize (object);
}

static void
banyan_state_class_init (BanyanStateClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = banyan_state_finalize;
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_STATE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
banyan_state_init (BanyanState *self)
{
  self->path = g_build_filename (g_get_user_state_dir (), "dodo", "banyan", "state", NULL);
  self->file = g_key_file_new ();
  g_key_file_load_from_file (self->file, self->path, G_KEY_FILE_KEEP_COMMENTS, NULL);
  self->sidebar = g_key_file_get_integer (self->file, GROUP, SIDEBAR, NULL);
  if (self->sidebar < BANYAN_SIDEBAR_ICONS || self->sidebar > BANYAN_SIDEBAR_MAX)
    self->sidebar = BANYAN_SIDEBAR_WIDTH;
}

BanyanState *
banyan_state_new (void)
{
  return g_object_new (BANYAN_TYPE_STATE, NULL);
}
