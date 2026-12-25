/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The order of a folder. Names compare as people read them (file2 before file10) by the keys of GLib.
 * A key weighs more than the rest of a record, up to eight times its name, so keys are never kept: a
 * whole folder is sorted with its keys in one buffer that is then freed, and the place of a single file
 * is found with the keys of the few files it is compared with.
 */
#include "banyan-sort.h"

#include <string.h>

G_DEFINE_ENUM_TYPE (BanyanSortBy, banyan_sort_by,
                    G_DEFINE_ENUM_VALUE (BANYAN_SORT_NAME, "name"),
                    G_DEFINE_ENUM_VALUE (BANYAN_SORT_SIZE, "size"),
                    G_DEFINE_ENUM_VALUE (BANYAN_SORT_MODIFIED, "modified"),
                    G_DEFINE_ENUM_VALUE (BANYAN_SORT_TYPE, "type"))

static void
entry_clear (gpointer data)
{
  BanyanEntry *entry = data;

  g_clear_object (&entry->file);
}

GArray *
banyan_entries_new (void)
{
  GArray *entries = g_array_new (FALSE, FALSE, sizeof (BanyanEntry));

  g_array_set_clear_func (entries, entry_clear);
  return entries;
}

/* Whether ORDER goes by what the disk has to be asked for file by file, the size or the time. */
gboolean
banyan_order_needs_facts (const BanyanOrder *order)
{
  return order->by == BANYAN_SORT_SIZE || order->by == BANYAN_SORT_MODIFIED;
}

char *
banyan_sort_key (const char *name)
{
  g_autofree char *display = g_filename_display_name (name);

  return g_utf8_collate_key_for_filename (display, -1);
}

/* Names in a folder differ, so two files never compare equal. Equal sizes, times or types fall back to
 * the name, always ascending. */
int
banyan_order_compare (const BanyanOrder *order,
                      const char *name_a, const char *key_a, const BanyanFacts *facts_a,
                      const char *name_b, const char *key_b, const BanyanFacts *facts_b)
{
  gboolean folder_a = banyan_kind_is_folder (facts_a->kind);
  gboolean folder_b = banyan_kind_is_folder (facts_b->kind);
  int by_name, result = 0;

  if (order->folders_first && folder_a != folder_b)
    return folder_a ? -1 : 1;

  by_name = strcmp (key_a, key_b);
  if (by_name == 0)
    by_name = strcmp (name_a, name_b);

  switch (order->by)
    {
    case BANYAN_SORT_SIZE:
      /* A folder has no size of its own: it counts as the smallest. */
      if (folder_a || folder_b)
        result = (int) folder_b - (int) folder_a;
      else
        result = (facts_a->size > facts_b->size) - (facts_a->size < facts_b->size);
      break;
    case BANYAN_SORT_MODIFIED:
      result = (facts_a->modified > facts_b->modified) - (facts_a->modified < facts_b->modified);
      break;
    case BANYAN_SORT_TYPE:
      if (facts_a->type != facts_b->type)
        result = g_strcmp0 (facts_a->type, facts_b->type);
      break;
    case BANYAN_SORT_NAME:
    default:
      result = by_name;
      break;
    }
  if (result == 0)
    return by_name;
  return order->reversed ? -result : result;
}

typedef struct
{
  const BanyanOrder *order;
  const char *keys;
} SortData;

static int
compare_entries (gconstpointer a, gconstpointer b, gpointer data)
{
  const BanyanEntry *entry_a = a, *entry_b = b;
  const SortData *sort = data;

  return banyan_order_compare (sort->order,
                               sort->keys + entry_a->name, sort->keys + entry_a->key, &entry_a->facts,
                               sort->keys + entry_b->name, sort->keys + entry_b->key, &entry_b->facts);
}

void
banyan_order_sort (const BanyanOrder *order, GArray *entries, const char *keys)
{
  SortData sort = { order, keys };

  g_array_sort_with_data (entries, compare_entries, &sort);
}

/* Where FILE belongs among FILES, which are in this order and do not hold it. */
guint
banyan_order_search (const BanyanOrder *order, GPtrArray *files, BanyanFile *file)
{
  const char *name = banyan_file_get_name (file);
  g_autofree char *key = banyan_sort_key (name);
  guint low = 0, high = files->len;

  while (low < high)
    {
      guint middle = low + (high - low) / 2;
      BanyanFile *other = g_ptr_array_index (files, middle);
      const char *other_name = banyan_file_get_name (other);
      g_autofree char *other_key = banyan_sort_key (other_name);

      if (banyan_order_compare (order, name, key, banyan_file_get_facts (file),
                                other_name, other_key, banyan_file_get_facts (other)) < 0)
        high = middle;
      else
        low = middle + 1;
    }
  return low;
}
