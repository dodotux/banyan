/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
/*
 * Who got which name in a folder. A name is either the one a list still has for a file, or the one the file has on the
 * disk by now: a became b, then b became c, and c is what the list calls a. A file the list never had is not followed,
 * whatever it is called on the way: a new a, made after the first one was moved away, is another file.
 */
#include "banyan-renames.h"

struct _BanyanRenames
{
  GHashTable *listed; /* the name now -> the name in the list */
  GHashTable *now;    /* the name in the list -> the name now; NULL: another file has taken its place */
};

BanyanRenames *
banyan_renames_new (void)
{
  BanyanRenames *self = g_new (BanyanRenames, 1);

  self->listed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
  self->now = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
  return self;
}

static void
copy_names (GHashTable *from, GHashTable *to)
{
  GHashTableIter iter;
  gpointer key, value;

  g_hash_table_iter_init (&iter, from);
  while (g_hash_table_iter_next (&iter, &key, &value))
    g_hash_table_insert (to, g_strdup (key), g_strdup (value));
}

BanyanRenames *
banyan_renames_copy (const BanyanRenames *self)
{
  BanyanRenames *copy = banyan_renames_new ();

  copy_names (self->listed, copy->listed);
  copy_names (self->now, copy->now);
  return copy;
}

void
banyan_renames_free (BanyanRenames *self)
{
  g_hash_table_unref (self->listed);
  g_hash_table_unref (self->now);
  g_free (self);
}

/* What the list calls the file that is NAME now; NULL: the list does not have it. */
static char *
dup_origin (const BanyanRenames *self, const char *name)
{
  const char *listed = g_hash_table_lookup (self->listed, name);

  if (listed != NULL)
    return g_strdup (listed);
  return g_hash_table_contains (self->now, name) ? NULL : g_strdup (name);
}

/* The file the list calls LISTED is NAME now; NULL: it is no more. */
static void
put (BanyanRenames *self, const char *listed, const char *name)
{
  const char *lost = name != NULL ? g_hash_table_lookup (self->listed, name) : NULL;

  if (lost != NULL)
    g_hash_table_replace (self->now, g_strdup (lost), NULL);
  if (name != NULL)
    g_hash_table_remove (self->listed, name);
  if (listed == NULL)
    return;
  if (g_strcmp0 (listed, name) == 0)
    {
      g_hash_table_remove (self->now, listed);
      return;
    }
  if (name != NULL)
    g_hash_table_replace (self->listed, g_strdup (name), g_strdup (listed));
  g_hash_table_replace (self->now, g_strdup (listed), g_strdup (name));
}

void
banyan_renames_note (BanyanRenames *self, const char *from, const char *to)
{
  g_autofree char *listed = dup_origin (self, from);

  g_hash_table_remove (self->listed, from);
  put (self, listed, to);
}

/* One after the other: what LATER calls the name in the list is what it was after EARLIER. Both are taken. */
BanyanRenames *
banyan_renames_join (BanyanRenames *earlier, BanyanRenames *later)
{
  g_autoptr (GPtrArray) listed = g_ptr_array_new_with_free_func (g_free);
  GHashTableIter iter;
  gpointer before, name;

  /* All at once: two files may have changed their names with each other. */
  g_hash_table_iter_init (&iter, later->now);
  while (g_hash_table_iter_next (&iter, &before, NULL))
    g_ptr_array_add (listed, dup_origin (earlier, before));
  g_hash_table_iter_init (&iter, later->now);
  while (g_hash_table_iter_next (&iter, &before, NULL))
    g_hash_table_remove (earlier->listed, before);
  g_hash_table_iter_init (&iter, later->now);
  for (guint i = 0; g_hash_table_iter_next (&iter, NULL, &name); i++)
    put (earlier, listed->pdata[i], name);
  banyan_renames_free (later);
  return earlier;
}

gboolean
banyan_renames_is_empty (const BanyanRenames *self)
{
  return g_hash_table_size (self->now) == 0;
}

/* What the list calls the file that got the name NAME; NULL: none did that the list has. */
const char *
banyan_renames_get_listed (const BanyanRenames *self, const char *name)
{
  return g_hash_table_lookup (self->listed, name);
}

/* NAME was given to a file or taken from one. */
gboolean
banyan_renames_knows (const BanyanRenames *self, const char *name)
{
  return g_hash_table_contains (self->listed, name) || g_hash_table_contains (self->now, name);
}

/* The file called NAME is one of several that have changed their names among themselves: each of the names is there as
 * before, with another file. */
gboolean
banyan_renames_go_round (const BanyanRenames *self, const char *name)
{
  const char *at = name;

  for (guint i = g_hash_table_size (self->listed); i > 0; i--)
    {
      at = g_hash_table_lookup (self->listed, at);
      if (at == NULL)
        return FALSE;
      if (g_str_equal (at, name))
        return TRUE;
    }
  return FALSE;
}
