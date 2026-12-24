/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The folders above the first column. No column shows them, but when one of them gets another name every
 * column is somewhere else: without word of it the first would go on by a path that leads nowhere, or to
 * a stranger that has the old name by then. They are watched and never read.
 */
#include "banyan-above.h"
#include "banyan-folder.h"

struct _BanyanAbove
{
  GPtrArray *folders; /* BanyanFolder, the nearest first */
  BanyanMovedFunc moved;
  gpointer data;
};

static void
above_renamed (BanyanAbove *self, const char *old_name, const char *new_name, BanyanFolder *folder)
{
  g_autoptr (GFile) from = g_file_get_child (banyan_folder_get_dir (folder), old_name);
  g_autoptr (GFile) to = g_file_get_child (banyan_folder_get_dir (folder), new_name);

  self->moved (from, to, self->data);
}

BanyanAbove *
banyan_above_new (BanyanMovedFunc moved, gpointer data)
{
  BanyanAbove *self = g_new0 (BanyanAbove, 1);

  self->folders = g_ptr_array_new_with_free_func (g_object_unref);
  self->moved = moved;
  self->data = data;
  return self;
}

static void
above_forget (BanyanAbove *self, GPtrArray *folders)
{
  for (guint i = 0; i < folders->len; i++)
    g_signal_handlers_disconnect_by_data (folders->pdata[i], self);
  g_ptr_array_unref (folders);
}

void
banyan_above_free (BanyanAbove *self)
{
  above_forget (self, self->folders);
  g_free (self);
}

static BanyanFolder *
take_same (GPtrArray *folders, GFile *dir)
{
  for (guint i = 0; i < folders->len; i++)
    if (g_file_equal (banyan_folder_get_dir (folders->pdata[i]), dir))
      return g_ptr_array_steal_index (folders, i);
  return NULL;
}

/* FIRST is the folder of the first column. A folder that is not on a disk of this machine has nothing above
 * it that tells of names. */
void
banyan_above_set (BanyanAbove *self, GFile *first)
{
  GPtrArray *before = self->folders;
  GFile *up;

  self->folders = g_ptr_array_new_with_free_func (g_object_unref);
  if (g_file_is_native (first))
    for (GFile *at = g_file_get_parent (first); at != NULL; at = up)
      {
        BanyanFolder *folder = take_same (before, at);

        if (folder == NULL)
          {
            folder = banyan_folder_new (at);
            g_signal_connect_swapped (folder, "renamed", G_CALLBACK (above_renamed), self);
            banyan_folder_watch (folder);
          }
        g_ptr_array_add (self->folders, folder);
        up = g_file_get_parent (at);
        g_object_unref (at);
      }
  above_forget (self, before);
}
