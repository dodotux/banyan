/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#include "banyan-place.h"

BanyanPlace *
banyan_place_new (GFile *root, GFile *dir, const char *selected)
{
  BanyanPlace *self = g_new0 (BanyanPlace, 1);

  self->root = root != NULL ? g_object_ref (root) : NULL;
  self->dir = g_object_ref (dir);
  self->selected = g_strdup (selected);
  return self;
}

BanyanPlace *
banyan_place_copy (const BanyanPlace *self)
{
  BanyanPlace *copy = g_new (BanyanPlace, 1);

  *copy = *self;
  copy->root = self->root != NULL ? g_object_ref (self->root) : NULL;
  copy->dir = g_object_ref (self->dir);
  copy->selected = g_strdup (self->selected);
  return copy;
}

void
banyan_place_free (BanyanPlace *self)
{
  g_clear_object (&self->root);
  g_object_unref (self->dir);
  g_free (self->selected);
  g_free (self);
}

/* The folder whose files the keys go to. */
GFile *
banyan_place_dup_active (const BanyanPlace *self)
{
  GFile *dir = g_object_ref (self->dir);

  for (guint i = 0; i < self->above; i++)
    {
      GFile *up = g_file_get_parent (dir);

      if (up == NULL)
        break;
      g_object_unref (dir);
      dir = up;
    }
  return dir;
}

static void
file_move (GFile **file, GFile *from, GFile *to)
{
  g_autofree char *deeper = NULL;
  GFile *moved = NULL;

  if (g_file_equal (*file, from))
    moved = g_object_ref (to);
  else if ((deeper = g_file_get_relative_path (from, *file)) != NULL)
    moved = g_file_resolve_relative_path (to, deeper);
  if (moved == NULL)
    return;
  g_object_unref (*file);
  *file = moved;
}

/* What was FROM is TO now. */
void
banyan_place_move (BanyanPlace *self, GFile *from, GFile *to)
{
  if (self->selected != NULL)
    {
      g_autoptr (GFile) selected = g_file_get_child (self->dir, self->selected);

      if (g_file_equal (selected, from) && g_file_has_parent (to, self->dir))
        {
          g_free (self->selected);
          self->selected = g_file_get_basename (to);
        }
    }
  if (self->root != NULL)
    file_move (&self->root, from, to);
  file_move (&self->dir, from, to);
}
