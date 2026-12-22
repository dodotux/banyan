/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Everything that waits for the disk. These functions block: BanyanFolder calls them in a thread.
 *
 * A folder is read by names and kinds alone. On a local disk the kind comes with the name, so nothing is
 * asked about each file (GLib leaves out the stat when only the name and the type are wanted, and gives a
 * symbolic link as a link when told not to follow it). Sizes and times are read only for an order that
 * needs them.
 */
#include "banyan-reader.h"

#include <string.h>

/* A folder that takes longer than this to read is shown in parts, each twice the size of the last. */
#define PART_USEC (100 * 1000)
/* The clock is looked at once in so many files. */
#define PART_FILES 256

static const char *
attributes_for (const BanyanOrder *order)
{
  if (order->by == BANYAN_SORT_SIZE || order->by == BANYAN_SORT_MODIFIED)
    return G_FILE_ATTRIBUTE_STANDARD_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE ","
           G_FILE_ATTRIBUTE_STANDARD_SIZE ","
           G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC;
  return G_FILE_ATTRIBUTE_STANDARD_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE;
}

static BanyanKind
kind_of_type (GFileType type)
{
  switch (type)
    {
    case G_FILE_TYPE_REGULAR:
      return BANYAN_KIND_FILE;
    case G_FILE_TYPE_DIRECTORY:
    case G_FILE_TYPE_SHORTCUT:
    case G_FILE_TYPE_MOUNTABLE:
      return BANYAN_KIND_FOLDER;
    case G_FILE_TYPE_SYMBOLIC_LINK:
      return BANYAN_KIND_LINK;
    case G_FILE_TYPE_SPECIAL:
    case G_FILE_TYPE_UNKNOWN:
    default:
      return BANYAN_KIND_OTHER;
    }
}

static void
facts_from_info (BanyanFacts *facts, GFileInfo *info)
{
  facts->kind = kind_of_type (g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE));
  facts->size = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_STANDARD_SIZE);
  facts->modified = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED) * G_USEC_PER_SEC
                    + g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);
}

/* A link takes the size and time of its target; a broken one keeps its own. */
static void
resolve_link (GFile *dir, const char *name, const BanyanOrder *order, BanyanFacts *facts, GCancellable *cancellable)
{
  g_autoptr (GFile) file = g_file_get_child (dir, name);
  g_autoptr (GFileInfo) info = g_file_query_info (file, attributes_for (order), G_FILE_QUERY_INFO_NONE,
                                                  cancellable, NULL);
  BanyanFacts target = { 0 };

  if (info != NULL)
    facts_from_info (&target, info);
  if (info == NULL || target.kind == BANYAN_KIND_LINK)
    {
      facts->kind = BANYAN_KIND_LINK_BROKEN;
      return;
    }
  target.kind = target.kind == BANYAN_KIND_FOLDER ? BANYAN_KIND_LINK_FOLDER : BANYAN_KIND_LINK_FILE;
  *facts = target;
}

static GArray *
copy_entries (GArray *entries)
{
  GArray *copy = banyan_entries_new ();

  if (entries->len > 0)
    g_array_append_vals (copy, entries->data, entries->len);
  for (guint i = 0; i < copy->len; i++)
    g_object_ref (g_array_index (copy, BanyanEntry, i).file);
  return copy;
}

static void
give_part (GArray *entries, const BanyanOrder *order, GString *keys, BanyanPartFunc part, gpointer data)
{
  banyan_order_sort (order, entries, keys->str);
  part (copy_entries (entries), data);
}

/*
 * Reads DIR and returns its files in ORDER. A file whose name is in KNOWN (NULL: none) keeps its record.
 * PART (NULL: not wanted) is given the files read so far, sorted, when the reading takes long. Returns
 * NULL with ERROR when the folder cannot be opened or the reading was cancelled; when it stops halfway,
 * returns the files read before that and sets ERROR too.
 */
GArray *
banyan_read_folder (GFile *dir, const BanyanOrder *order, GPtrArray *known,
                    BanyanPartFunc part, gpointer data,
                    GCancellable *cancellable, GError **error)
{
  g_autoptr (GFileEnumerator) enumerator = NULL;
  g_autoptr (GHashTable) by_name = NULL;
  g_autoptr (GArray) entries = NULL;
  g_autoptr (GString) keys = NULL;
  gint64 start = g_get_monotonic_time ();
  GError *failure = NULL;
  guint given = 0, links = 0;

  enumerator = g_file_enumerate_children (dir, attributes_for (order), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                          cancellable, error);
  if (enumerator == NULL)
    return NULL;

  if (known != NULL && known->len > 0)
    {
      by_name = g_hash_table_new (g_str_hash, g_str_equal);
      for (guint i = 0; i < known->len; i++)
        {
          BanyanFile *file = g_ptr_array_index (known, i);

          g_hash_table_insert (by_name, (gpointer) banyan_file_get_name (file), file);
        }
    }

  entries = banyan_entries_new ();
  keys = g_string_new (NULL);
  while (TRUE)
    {
      g_autoptr (GFileInfo) info = g_file_enumerator_next_file (enumerator, cancellable, &failure);
      BanyanEntry entry = { 0 };
      const char *name;
      g_autofree char *key = NULL;

      if (info == NULL)
        break;
      name = g_file_info_get_name (info);
      facts_from_info (&entry.facts, info);
      if (entry.facts.kind == BANYAN_KIND_LINK)
        links++;
      if (order->by == BANYAN_SORT_TYPE)
        entry.facts.type = banyan_type_of_name (name, entry.facts.kind);
      if (by_name != NULL)
        entry.file = g_hash_table_lookup (by_name, name);
      if (entry.file != NULL)
        g_object_ref (entry.file);
      else
        entry.file = banyan_file_new (name, &entry.facts);
      key = banyan_sort_key (name);
      entry.key = keys->len;
      g_string_append_len (keys, key, (gssize) strlen (key) + 1);
      g_array_append_val (entries, entry);

      if (part != NULL && entries->len % PART_FILES == 0 && entries->len >= 2 * given
          && g_get_monotonic_time () - start >= PART_USEC)
        {
          given = entries->len;
          give_part (entries, order, keys, part, data);
        }
    }

  /* A link may lead to a disk that does not answer. The names are shown before the first is followed. */
  if (links > 0 && failure == NULL)
    {
      if (part != NULL && given < entries->len)
        give_part (entries, order, keys, part, data);
      for (guint i = 0; i < entries->len && !g_cancellable_is_cancelled (cancellable); i++)
        {
          BanyanEntry *entry = &g_array_index (entries, BanyanEntry, i);

          if (entry->facts.kind != BANYAN_KIND_LINK)
            continue;
          resolve_link (dir, banyan_file_get_name (entry->file), order, &entry->facts, cancellable);
          if (order->by == BANYAN_SORT_TYPE)
            entry->facts.type = banyan_type_of_name (banyan_file_get_name (entry->file), entry->facts.kind);
        }
    }

  if (failure == NULL)
    g_cancellable_set_error_if_cancelled (cancellable, &failure);
  if (g_error_matches (failure, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    {
      g_propagate_error (error, failure);
      return NULL;
    }
  if (failure != NULL)
    g_propagate_error (error, failure);
  banyan_order_sort (order, entries, keys->str);
  return g_steal_pointer (&entries);
}

static void
probe_clear (gpointer data)
{
  g_free (((BanyanProbe *) data)->name);
}

GArray *
banyan_probes_new (void)
{
  GArray *probes = g_array_new (FALSE, TRUE, sizeof (BanyanProbe));

  g_array_set_clear_func (probes, probe_clear);
  return probes;
}

/* Fills in what each name of PROBES is in DIR now. */
void
banyan_probe (GFile *dir, const BanyanOrder *order, GArray *probes, GCancellable *cancellable)
{
  for (guint i = 0; i < probes->len; i++)
    {
      BanyanProbe *probe = &g_array_index (probes, BanyanProbe, i);
      g_autoptr (GFile) file = g_file_get_child (dir, probe->name);
      g_autoptr (GError) error = NULL;
      g_autoptr (GFileInfo) info = g_file_query_info (file, attributes_for (order),
                                                      G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &error);

      if (info == NULL)
        {
          probe->result = g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND) ? BANYAN_PROBE_GONE
                                                                                   : BANYAN_PROBE_FAILED;
          continue;
        }
      probe->result = BANYAN_PROBE_FOUND;
      facts_from_info (&probe->facts, info);
      if (probe->facts.kind == BANYAN_KIND_LINK)
        resolve_link (dir, probe->name, order, &probe->facts, cancellable);
      if (order->by == BANYAN_SORT_TYPE)
        probe->facts.type = banyan_type_of_name (probe->name, probe->facts.kind);
    }
}

static void
detail_clear (gpointer data)
{
  BanyanDetail *detail = data;

  g_clear_object (&detail->file);
  g_clear_object (&detail->icon);
  g_free (detail->name);
}

GArray *
banyan_details_new (void)
{
  GArray *details = g_array_new (FALSE, TRUE, sizeof (BanyanDetail));

  g_array_set_clear_func (details, detail_clear);
  return details;
}

void
banyan_read_details (GFile *dir, GArray *details, GCancellable *cancellable)
{
  for (guint i = 0; i < details->len && !g_cancellable_is_cancelled (cancellable); i++)
    {
      BanyanDetail *detail = &g_array_index (details, BanyanDetail, i);
      g_autoptr (GFile) file = g_file_get_child (dir, detail->name);
      g_autoptr (GFileInfo) info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_ICON,
                                                      G_FILE_QUERY_INFO_NONE, cancellable, NULL);
      GIcon *icon = info != NULL
                        ? G_ICON (g_file_info_get_attribute_object (info, G_FILE_ATTRIBUTE_STANDARD_ICON))
                        : NULL;

      if (icon != NULL)
        detail->icon = g_object_ref (icon);
    }
}
