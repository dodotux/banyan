/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Everything that waits for the disk. These functions block: BanyanFolder calls them in a thread.
 *
 * A folder is read by names and kinds alone. On a local disk the kind comes with the name, so nothing is
 * asked about each file (GLib leaves out the stat when only the name and the type are wanted, and gives a
 * symbolic link as a link when told not to follow it). Sizes and times are read only for an order that
 * needs them, file by file after the names: one that cannot be looked at is still listed.
 *
 * What a link leads to is not asked for here either: it may be on a disk that does not answer, and the
 * folder is not to wait for that. A link stays BANYAN_KIND_LINK, or what it was found to be before, until
 * banyan_follow_link() has its answer.
 */
#include "banyan-reader.h"

#include <string.h>

/* A folder that takes longer than this to read is shown in parts, each twice the size of the last. */
#define PART_USEC (100 * 1000)
/* The clock is looked at once in so many files. */
#define PART_FILES 256

/* What a listing alone tells. */
#define NAME_AND_TYPE G_FILE_ATTRIBUTE_STANDARD_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE
/* The farthest time that fits in microseconds, in seconds. */
#define LAST_SECOND (G_MAXINT64 / G_USEC_PER_SEC - 1)

static gboolean
needs_facts (const BanyanOrder *order)
{
  return order->by == BANYAN_SORT_SIZE || order->by == BANYAN_SORT_MODIFIED;
}

static const char *
attributes_for (const BanyanOrder *order)
{
  if (needs_facts (order))
    return NAME_AND_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE ","
           G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC;
  return NAME_AND_TYPE;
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
  gint64 seconds;

  facts->kind = kind_of_type (g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE));
  facts->size = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_STANDARD_SIZE);
  /* Times before 1970 are negative in there. */
  seconds = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
  facts->modified = CLAMP (seconds, -LAST_SECOND, LAST_SECOND) * G_USEC_PER_SEC
                    + g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);
}

/* Asks the disk about NAME itself: a link is a link. FACTS stay as they are when it cannot be looked at. */
static gboolean
look_at (GFile *dir, const char *name, const BanyanOrder *order, BanyanFacts *facts, GCancellable *cancellable,
         GError **error)
{
  g_autoptr (GFile) file = g_file_get_child (dir, name);
  g_autoptr (GFileInfo) info = g_file_query_info (file, attributes_for (order), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                  cancellable, error);

  if (info == NULL)
    return FALSE;
  facts_from_info (facts, info);
  return TRUE;
}

/* What the link NAME leads to. It takes the size and time of its target; a broken one keeps its own. */
static void
look_behind (GFile *dir, const char *name, const BanyanOrder *order, BanyanFacts *facts, GCancellable *cancellable)
{
  g_autoptr (GFile) file = g_file_get_child (dir, name);
  g_autoptr (GFileInfo) target_info = NULL;
  BanyanFacts target = { 0 };

  target_info = g_file_query_info (file, attributes_for (order), G_FILE_QUERY_INFO_NONE, cancellable, NULL);
  if (target_info != NULL)
    facts_from_info (&target, target_info);
  if (target_info == NULL || target.kind == BANYAN_KIND_LINK)
    {
      facts->kind = BANYAN_KIND_LINK_BROKEN;
      return;
    }
  target.kind = target.kind == BANYAN_KIND_FOLDER ? BANYAN_KIND_LINK_FOLDER : BANYAN_KIND_LINK_FILE;
  *facts = target;
}

/* A number that is another one once a file has come to DIR, left it or changed its name there: the time
 * of that, as far as the file system keeps it. 0: not known. */
guint64
banyan_folder_stamp (GFile *dir, GCancellable *cancellable)
{
  g_autoptr (GFileInfo) info = g_file_query_info (dir,
                                                  G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_NSEC,
                                                  G_FILE_QUERY_INFO_NONE, cancellable, NULL);

  if (info == NULL)
    return 0;
  return g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED) * G_GUINT64_CONSTANT (1000000000)
         + g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_NSEC);
}

BanyanKnown *
banyan_known_new (GPtrArray *files)
{
  BanyanKnown *known = g_new (BanyanKnown, 1);

  known->files = g_ptr_array_new_full (files->len, g_object_unref);
  known->names = g_string_sized_new (32 * (gsize) files->len);
  known->links = g_hash_table_new_full (NULL, NULL, NULL, g_free);
  for (guint i = 0; i < files->len; i++)
    {
      const char *name = banyan_file_get_name (files->pdata[i]);

      g_ptr_array_add (known->files, g_object_ref (files->pdata[i]));
      g_string_append_len (known->names, name, (gssize) strlen (name) + 1);
      if (banyan_kind_is_link (banyan_file_get_kind (files->pdata[i])))
        g_hash_table_insert (known->links, files->pdata[i],
                             g_memdup2 (banyan_file_get_facts (files->pdata[i]), sizeof (BanyanFacts)));
    }
  return known;
}

void
banyan_known_free (BanyanKnown *known)
{
  g_ptr_array_unref (known->files);
  g_string_free (known->names, TRUE);
  g_hash_table_unref (known->links);
  g_free (known);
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
 * PART (NULL: not wanted) is given the files read so far, sorted, when the reading takes long, and all of
 * them before the first is looked at. A link that is KNOWN is what it was before. Returns
 * NULL with ERROR when the folder cannot be opened or the reading was cancelled; when it stops halfway,
 * returns the files read before that and sets ERROR too.
 */
GArray *
banyan_read_folder (GFile *dir, const BanyanOrder *order, const BanyanKnown *known,
                    BanyanPartFunc part, gpointer data,
                    GCancellable *cancellable, GError **error)
{
  g_autoptr (GFileEnumerator) enumerator = NULL;
  g_autoptr (GHashTable) by_name = NULL;
  g_autoptr (GArray) entries = NULL;
  g_autoptr (GString) keys = NULL;
  gint64 start = g_get_monotonic_time ();
  GError *failure = NULL;
  guint given = 0;

  enumerator = g_file_enumerate_children (dir, NAME_AND_TYPE, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, error);
  if (enumerator == NULL)
    return NULL;

  if (known != NULL)
    {
      char *name = known->names->str;

      by_name = g_hash_table_new (g_str_hash, g_str_equal);
      for (guint i = 0; i < known->files->len; i++, name += strlen (name) + 1)
        g_hash_table_insert (by_name, name, known->files->pdata[i]);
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
      if (by_name != NULL)
        entry.file = g_hash_table_lookup (by_name, name);
      if (entry.facts.kind == BANYAN_KIND_LINK && entry.file != NULL
          && g_hash_table_contains (known->links, entry.file))
        entry.facts = *(const BanyanFacts *) g_hash_table_lookup (known->links, entry.file);
      if (order->by == BANYAN_SORT_TYPE)
        entry.facts.type = banyan_type_of_name (name, entry.facts.kind);
      if (entry.file != NULL)
        g_object_ref (entry.file);
      else
        entry.file = banyan_file_new (name, &entry.facts);
      entry.name = keys->len;
      g_string_append_len (keys, name, (gssize) strlen (name) + 1);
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

  /* A file may take its time to answer: the names are shown before any is looked at. */
  if (needs_facts (order) && failure == NULL)
    {
      if (part != NULL && given < entries->len)
        give_part (entries, order, keys, part, data);
      for (guint i = 0; i < entries->len && !g_cancellable_is_cancelled (cancellable); i++)
        {
          BanyanEntry *entry = &g_array_index (entries, BanyanEntry, i);
          const char *name = keys->str + entry->name;

          if (!banyan_kind_is_link (entry->facts.kind))
            look_at (dir, name, order, &entry->facts, cancellable, NULL);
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

/* Fills in what the name of PROBE is in DIR now; a link is a link. */
static void
probe_one (GFile *dir, const BanyanOrder *order, BanyanProbe *probe, GCancellable *cancellable)
{
  g_autoptr (GError) error = NULL;

  /* What a file is that cannot be looked at. */
  probe->facts.kind = BANYAN_KIND_OTHER;
  if (look_at (dir, probe->name, order, &probe->facts, cancellable, &error))
    probe->result = BANYAN_PROBE_FOUND;
  else
    probe->result = g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND) ? BANYAN_PROBE_GONE
                                                                             : BANYAN_PROBE_FAILED;
  if (order->by == BANYAN_SORT_TYPE)
    probe->facts.type = banyan_type_of_name (probe->name, probe->facts.kind);
}

/* Fills in what each name of PROBES is in DIR now. */
void
banyan_probe (GFile *dir, const BanyanOrder *order, GArray *probes, GCancellable *cancellable)
{
  for (guint i = 0; i < probes->len; i++)
    probe_one (dir, order, &g_array_index (probes, BanyanProbe, i), cancellable);
}

/* The name in DIR that the target of its link NAME begins with; NULL: it leads elsewhere. */
static char *
link_leads_to (GFile *dir, const char *name, GCancellable *cancellable)
{
  g_autoptr (GFile) file = g_file_get_child (dir, name);
  g_autoptr (GFileInfo) info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET,
                                                  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, NULL);
  const char *target = info != NULL
                           ? g_file_info_get_attribute_byte_string (info, G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET)
                           : NULL;
  g_autoptr (GFile) end = NULL;
  char *path;

  if (target == NULL)
    return NULL;
  end = g_file_resolve_relative_path (dir, target);
  path = g_file_get_relative_path (dir, end);
  if (path != NULL && strchr (path, '/') != NULL)
    *strchr (path, '/') = '\0';
  return path;
}

/* The same, and when it is a link, what it leads to: that may be on a disk that does not answer. */
void
banyan_follow_link (GFile *dir, const BanyanOrder *order, BanyanProbe *probe, GCancellable *cancellable)
{
  probe_one (dir, order, probe, cancellable);
  if (probe->result != BANYAN_PROBE_FOUND || probe->facts.kind != BANYAN_KIND_LINK)
    return;
  look_behind (dir, probe->name, order, &probe->facts, cancellable);
  if (order->by == BANYAN_SORT_TYPE)
    probe->facts.type = banyan_type_of_name (probe->name, probe->facts.kind);
}

/* Adds to PROBES those of LINKS (names in DIR) that lead to a name there, by way of other links too. */
void
banyan_probe_links (GFile *dir, GArray *probes, GPtrArray *links, GCancellable *cancellable)
{
  g_autoptr (GHashTable) changed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autoptr (GPtrArray) ends = g_ptr_array_new_full (links->len, g_free);
  gboolean more = TRUE;

  for (guint i = 0; i < probes->len; i++)
    g_hash_table_add (changed, g_strdup (g_array_index (probes, BanyanProbe, i).name));
  for (guint i = 0; i < links->len && !g_cancellable_is_cancelled (cancellable); i++)
    g_ptr_array_add (ends, link_leads_to (dir, links->pdata[i], cancellable));
  while (more)
    {
      more = FALSE;
      for (guint i = 0; i < ends->len; i++)
        {
          BanyanProbe probe = { .result = BANYAN_PROBE_FOUND, .facts = { .kind = BANYAN_KIND_LINK } };

          if (ends->pdata[i] == NULL || !g_hash_table_contains (changed, ends->pdata[i])
              || !g_hash_table_add (changed, g_strdup (links->pdata[i])))
            continue;
          probe.name = g_strdup (links->pdata[i]);
          g_array_append_val (probes, probe);
          more = TRUE;
        }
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
