/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The files of one folder as a list model: read in a thread, kept in order, corrected one file at a time
 * as the folder changes on the disk.
 *
 * At most one job touches the list at a time: a reading (the whole folder) or a probe (a few names that
 * changed). Changes seen while a job runs wait for its end. What the disk says about a name is asked anew
 * after each change, so the order in which changes are reported does not matter. Two more jobs, each on
 * its own, wait for what may take long and must not hold the list: one reads the details of the files shown
 * by rows, and one begins to watch the folder, before it is first read.
 *
 * What the links lead to, and how that looks, is asked apart (banyan-links.c), for it may be on another disk.
 * A reading waits a moment for the answers, so that a folder of links is there as it is to stay; what comes
 * later finds its place in the list then, however late that is. Of what is asked about one name several times
 * only the answer to the last question counts.
 *
 * Nothing here asks a disk in the main thread: a disk that does not answer holds a thread, never the window.
 *
 * Signals, beside those of a list: "updated", all that one look at the disk brought is in the list, kinds
 * and names that changed in place too; "renamed", with the old name and the new one, at the moment the
 * disk says so and before the list knows.
 *
 * A file keeps its record as long as it is in the folder, through a new order and a rename: selections
 * and scroll positions of GTK hang on it.
 *
 * GLib does not tell when the kernel dropped changes because too many came at once. After a flood of
 * changes the folder is read again and the list is given the difference. Changes may also be lost to a
 * flood elsewhere, as every folder of the process shares one queue: once nothing has changed anywhere for
 * a moment, each folder is asked for the time of its last change, and read again when that is not the one
 * it had at the last reading. This finds files that came, left or got another name; that a file grew is
 * not seen in the time of its folder, so a size may stay old until the next change.
 *
 * What is put into a folder in here, or written to a file a link leads to, changes the time and the size this
 * one is sorted by, and nobody tells: whoever has a reason to think so says banyan_folder_look_again().
 */
#include "banyan-folder.h"
#include "banyan-links.h"
#include "banyan-reader.h"
#include "banyan-renames.h"

#include <string.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

/* Changes are collected for this long; while they keep coming, for up to the longest time. */
#define CHANGES_MSEC 80
#define CHANGES_MSEC_MAX 2000
/* The folder itself was moved or deleted: whoever knows its new name has this long to say so. */
#define SELF_MSEC 300
/* The folder changed and nothing was heard of it: so long the news may be on its way. */
#define NEWS_MSEC 200
/* More names than this changed at once: reading the folder again costs less than looking for each. */
#define FLOOD_NAMES 100
/* So many events may hide that others were dropped (the kernel's queue holds 16384 by default). */
#define FLOOD_EVENTS 4096
/* All folders are quiet when nothing changed for this long; without a quiet moment, after the longest time. */
#define QUIET_MSEC 1000
#define QUIET_MSEC_MAX 30000
/* How long after a folder was read or let go the memory freed by that is given back. */
#define TRIM_MSEC 500
/* Icons read by one job: those of the rows that fit on a screen. */
#define DETAILS_AT_ONCE 64
/* So long a reading waits for what the links lead to. */
#define LINKS_USEC (150 * 1000)

typedef struct
{
  gatomicrefcount ref_count;
  BanyanFolder *folder; /* main thread only; NULL: nobody wants the result any more */
  GMainContext *context;
  GCancellable *cancellable;
  GFile *dir;
  BanyanOrder order;
  BanyanKnown *known;  /* a reading: records to keep, NULL when the list was empty */
  GArray *probes;      /* a probe: BanyanProbe */
  BanyanRenames *renamed; /* a probe, a reading: since the list was right, until the job began */
  GPtrArray *links;    /* a probe: names of the links in the folder, NULL: they stay as they are */
  GArray *details;     /* BanyanDetail */
  GFileMonitor *monitor; /* a watch; NULL: the folder cannot be watched */
  guint64 stamp;       /* a reading, a check: banyan_folder_stamp() */
  BanyanWalk *walk;      /* a reading: over the links, from its thread on */
} Job;

/* From the thread of a job to the main one. */
typedef struct
{
  Job *job;
  GArray *entries;
  GError *error;
  gboolean last;
} Delivery;

struct _BanyanFolder
{
  GObject parent_instance;

  GFile *dir;
  GFileMonitor *monitor;
  BanyanOrder order;
  gboolean show_hidden;

  GPtrArray *all;   /* owned records, in order */
  GPtrArray *shown; /* those the model gives out, borrowed from ALL */
  BanyanFolderState state;
  GError *error;
  gboolean loaded; /* banyan_folder_load() was called */

  Job *job;
  GHashTable *changed; /* names to look at again */
  GHashTable *stale;   /* and those that may be older than they seem, though nothing was heard of them */
  BanyanRenames *renamed; /* since the last job began */
  gboolean put_off;    /* the last probe was not used: its names had changed hands meanwhile */
  guint n_events;
  gboolean read_again;
  gboolean self_changed; /* the folder itself was moved or deleted */
  gboolean came_or_left; /* some of the changed names, or what links go by: links may lead there */
  guint changes_id;
  guint changes_msec;
  gint64 changes_time; /* the end of the last job: how long it took is no quiet time */
  guint64 stamp;       /* from before the last reading; 0: not known */
  gboolean check;      /* the stamp is to be compared once there is no other job */
  gboolean doubted;    /* it was another one, and is compared once more */

  gboolean show_times; /* the rows show size and time, too */

  Job *details_job;
  GPtrArray *details_queue;
  guint details_id;

  GPtrArray *walks;        /* BanyanWalk: those with links that are still open */
  GHashTable *links_open;  /* name -> the last walk that asks about it */
  GHashTable *links_queue; /* names to ask about next -> whether the icon is wanted */
  gboolean disk_came;      /* while the folder was being read */

  Job *watch_job;
};

enum
{
  PROP_0,
  PROP_DIR,
  PROP_SHOW_HIDDEN,
  PROP_SORT_BY,
  PROP_SORT_REVERSED,
  PROP_FOLDERS_FIRST,
  PROP_STATE,
  N_PROPS
};

static GParamSpec *props[N_PROPS];

enum
{
  UPDATED,
  RENAMED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

static void banyan_folder_list_model_init (GListModelInterface *iface);
static void folder_schedule_changes (BanyanFolder *self);
static void folder_queue_details (BanyanFolder *self, BanyanFile *file);
static void folder_ask_links (BanyanFolder *self);
static void folder_want_link (BanyanFolder *self, BanyanFile *file);
static void folder_forget_links (BanyanFolder *self);
static void folder_follow_walk (BanyanFolder *self, BanyanWalk *walk);
static void links_answered (gpointer data);
static void links_may_lead (gpointer data);

G_DEFINE_ENUM_TYPE (BanyanFolderState, banyan_folder_state,
                    G_DEFINE_ENUM_VALUE (BANYAN_FOLDER_READING, "reading"),
                    G_DEFINE_ENUM_VALUE (BANYAN_FOLDER_READY, "ready"),
                    G_DEFINE_ENUM_VALUE (BANYAN_FOLDER_FAILED, "failed"))

G_DEFINE_FINAL_TYPE_WITH_CODE (BanyanFolder, banyan_folder, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (G_TYPE_LIST_MODEL, banyan_folder_list_model_init))

/* Jobs */

static Job *
job_new (BanyanFolder *self)
{
  Job *job = g_new0 (Job, 1);

  g_atomic_ref_count_init (&job->ref_count);
  job->folder = self;
  job->context = g_main_context_ref_thread_default ();
  job->cancellable = g_cancellable_new ();
  job->dir = g_object_ref (self->dir);
  job->order = self->order;
  return job;
}

static Job *
job_ref (Job *job)
{
  g_atomic_ref_count_inc (&job->ref_count);
  return job;
}

static void
job_unref (gpointer data)
{
  Job *job = data;

  if (!g_atomic_ref_count_dec (&job->ref_count))
    return;
  g_main_context_unref (job->context);
  g_object_unref (job->cancellable);
  g_object_unref (job->dir);
  g_clear_pointer (&job->known, banyan_known_free);
  g_clear_pointer (&job->probes, g_array_unref);
  g_clear_pointer (&job->renamed, banyan_renames_free);
  g_clear_pointer (&job->links, g_ptr_array_unref);
  g_clear_pointer (&job->details, g_array_unref);
  g_clear_object (&job->monitor);
  g_clear_pointer (&job->walk, banyan_walk_drop);
  g_free (job);
}

static void
job_start (Job *job, GTaskThreadFunc func)
{
  g_autoptr (GTask) task = g_task_new (NULL, NULL, NULL, NULL);

  g_task_set_task_data (task, job_ref (job), job_unref);
  g_task_run_in_thread (task, func);
}

/* The folder goes on without this job: its results are thrown away. */
static void
job_abandon (Job **job)
{
  if (*job == NULL)
    return;
  (*job)->folder = NULL;
  g_cancellable_cancel ((*job)->cancellable);
  /* Its thread may still be at it. */
  if ((*job)->walk != NULL)
    banyan_walk_drop (banyan_walk_ref ((*job)->walk));
  g_clear_pointer (job, job_unref);
}

static void
delivery_free (gpointer data)
{
  Delivery *delivery = data;

  job_unref (delivery->job);
  g_clear_pointer (&delivery->entries, g_array_unref);
  g_clear_error (&delivery->error);
  g_free (delivery);
}

/* Deliveries of a job arrive in the order they were sent. Drawing and input go before them. */
static void
job_deliver (Job *job, GSourceFunc func, GArray *entries, GError *error, gboolean last)
{
  g_autoptr (GSource) source = g_idle_source_new ();
  Delivery *delivery = g_new0 (Delivery, 1);

  delivery->job = job_ref (job);
  delivery->entries = entries;
  delivery->error = error;
  delivery->last = last;
  g_source_set_static_name (source, "[banyan] folder job");
  g_source_set_callback (source, func, delivery, delivery_free);
  g_source_attach (source, job->context);
}

/* Memory */

static gboolean trim_waits;

static gboolean
trim_once (gpointer data)
{
  trim_waits = FALSE;
#ifdef __GLIBC__
  malloc_trim (0);
#endif
  return G_SOURCE_REMOVE;
}

/* glibc keeps what is freed in small pieces: a hundred thousand records would stay with the process
 * until its end, and so would what GTK used once to draw the first files (tens of megabytes of shaders
 * under its GL renderer). Asked for whenever a folder has been read or let go, and done a moment later,
 * when the files are drawn; there is no timer when nothing happens. */
static void
trim_soon (void)
{
  if (trim_waits)
    return;
  trim_waits = TRUE;
  g_timeout_add_full (G_PRIORITY_LOW, TRIM_MSEC, trim_once, NULL, NULL);
}

/* The list */

static gboolean
folder_shows (BanyanFolder *self, BanyanFile *file)
{
  return self->show_hidden || !banyan_file_is_hidden (file);
}

/* Gives out SHOWN (taken) and tells what differs from before in one signal. */
static void
folder_show (BanyanFolder *self, GPtrArray *shown)
{
  g_autoptr (GPtrArray) old = self->shown;
  guint start = 0, end = 0, shorter = MIN (old->len, shown->len);

  while (start < shorter && old->pdata[start] == shown->pdata[start])
    start++;
  while (end < shorter - start && old->pdata[old->len - 1 - end] == shown->pdata[shown->len - 1 - end])
    end++;
  self->shown = shown;
  if (old->len != shown->len || start < shown->len)
    g_list_model_items_changed (G_LIST_MODEL (self), start, old->len - start - end, shown->len - start - end);
}

static GPtrArray *
folder_filter (BanyanFolder *self)
{
  guint n = 0;
  GPtrArray *shown;

  for (guint i = 0; i < self->all->len; i++)
    n += folder_shows (self, self->all->pdata[i]);
  shown = g_ptr_array_sized_new (n);
  for (guint i = 0; i < self->all->len; i++)
    if (folder_shows (self, self->all->pdata[i]))
      g_ptr_array_add (shown, self->all->pdata[i]);
  return shown;
}

/* The list becomes ENTRIES (NULL: empty). */
static void
folder_replace (BanyanFolder *self, GArray *entries)
{
  guint n = entries != NULL ? entries->len : 0;
  g_autoptr (GPtrArray) old = self->all;
  g_autoptr (GPtrArray) different = g_ptr_array_new_with_free_func (g_object_unref);

  self->all = g_ptr_array_new_full (n, g_object_unref);
  for (guint i = 0; i < n; i++)
    {
      const BanyanEntry *entry = &g_array_index (entries, BanyanEntry, i);

      if (banyan_file_is_wanted (entry->file) && banyan_file_get_kind (entry->file) != entry->facts.kind)
        g_ptr_array_add (different, g_object_ref (entry->file));
      banyan_file_set_facts (entry->file, &entry->facts);
      g_ptr_array_add (self->all, g_object_ref (entry->file));
    }
  folder_show (self, folder_filter (self));
  for (guint i = 0; i < different->len; i++)
    banyan_file_changed (different->pdata[i]);
}

/* Puts FILE where it belongs among all by its NAME (NULL: the same) and FACTS now; a file not there yet
 * is added. The model tells of it with the next folder_show(). */
static void
folder_place (BanyanFolder *self, BanyanFile *file, const char *name, const BanyanFacts *facts)
{
  g_autoptr (BanyanFile) keep = g_object_ref (file);

  g_ptr_array_remove (self->all, file);
  if (name != NULL)
    banyan_file_set_name (file, name);
  banyan_file_set_facts (file, facts);
  g_ptr_array_insert (self->all, (int) banyan_order_search (&self->order, self->all, file), g_object_ref (file));
}

static void
folder_set_state (BanyanFolder *self, BanyanFolderState state, const GError *error)
{
  g_clear_error (&self->error);
  if (error != NULL)
    self->error = g_error_copy (error);
  if (self->state == state && error == NULL)
    return;
  self->state = state;
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_STATE]);
}

/* NAME is what FILE was before: a link that still is one leads where it did, until that is known better. */
static void
keep_kind (const BanyanOrder *order, BanyanFile *file, const char *name, BanyanFacts *facts)
{
  if (facts->kind != BANYAN_KIND_LINK || !banyan_kind_is_link (banyan_file_get_kind (file)))
    return;
  *facts = *banyan_file_get_facts (file);
  if (order->by == BANYAN_SORT_TYPE)
    facts->type = banyan_type_of_name (name, facts->kind);
}

/* Reading the whole folder */

/* What a reading found under NAME is the record FILE. */
typedef struct
{
  BanyanEntry *entry;
  BanyanFile *file;
  char *name;
} Kept;

static void
kept_clear (gpointer data)
{
  Kept *kept = data;

  g_object_unref (kept->file);
  g_free (kept->name);
}

/* Adds to KEPT the ENTRIES that RENAMED tells of. BEFORE: name -> record, NOW: name -> entry. No record is to be two files,
 * nor an entry two records: TAKEN are those that have been found. ROUND: names that files have changed among themselves too. */
static void
find_renamed (const BanyanRenames *renamed, gboolean round, GArray *entries, GHashTable *before, GHashTable *now,
              GHashTable *taken, GArray *kept)
{
  for (guint i = 0; i < entries->len; i++)
    {
      BanyanEntry *entry = &g_array_index (entries, BanyanEntry, i);
      const char *name = banyan_file_get_name (entry->file);
      const char *listed = banyan_renames_get_listed (renamed, name);
      BanyanFile *file = listed != NULL ? g_hash_table_lookup (before, listed) : NULL;
      Kept found;

      if (file == NULL || g_hash_table_contains (taken, entry) || g_hash_table_contains (taken, file))
        continue;
      if (banyan_renames_go_round (renamed, name) ? !round : g_hash_table_contains (now, listed) || g_hash_table_contains (before, name))
        continue;
      g_hash_table_add (taken, entry);
      g_hash_table_add (taken, file);
      found = (Kept) { entry, g_object_ref (file), g_strdup (name) };
      g_array_append_val (kept, found);
    }
}

/* A file that got another name before the folder was read, EARLIER, or while it was, came out of the reading as a new one,
 * or as the one that had the name before: it is the record it was. */
static void
folder_keep_renamed (BanyanFolder *self, GArray *entries, const BanyanRenames *earlier)
{
  g_autoptr (GHashTable) before = NULL;
  g_autoptr (GHashTable) now = NULL;
  g_autoptr (GHashTable) taken = NULL;
  g_autoptr (GArray) kept = NULL;

  if (entries == NULL || (banyan_renames_is_empty (earlier) && banyan_renames_is_empty (self->renamed)))
    return;
  before = g_hash_table_new (g_str_hash, g_str_equal);
  now = g_hash_table_new (g_str_hash, g_str_equal);
  taken = g_hash_table_new (NULL, NULL);
  kept = g_array_new (FALSE, FALSE, sizeof (Kept));
  g_array_set_clear_func (kept, kept_clear);
  for (guint i = 0; i < self->all->len; i++)
    g_hash_table_insert (before, (gpointer) banyan_file_get_name (self->all->pdata[i]), self->all->pdata[i]);
  for (guint i = 0; i < entries->len; i++)
    {
      BanyanEntry *entry = &g_array_index (entries, BanyanEntry, i);

      g_hash_table_insert (now, (gpointer) banyan_file_get_name (entry->file), entry);
    }
  /* What was renamed while the folder was read was read before that or after it. Names that went round meanwhile look the
   * same both ways: the probe that follows sees to them. */
  if (!banyan_renames_is_empty (self->renamed))
    {
      g_autoptr (BanyanRenames) until_now = banyan_renames_join (banyan_renames_copy (earlier), banyan_renames_copy (self->renamed));

      find_renamed (until_now, FALSE, entries, before, now, taken, kept);
    }
  find_renamed (earlier, TRUE, entries, before, now, taken, kept);
  /* The tables borrow the names of the records: none of those is changed before all are found. */
  for (guint i = 0; i < kept->len; i++)
    {
      Kept *one = &g_array_index (kept, Kept, i);

      keep_kind (&self->order, one->file, one->name, &one->entry->facts);
      banyan_file_set_name (one->file, one->name);
      g_set_object (&one->entry->file, one->file);
    }
}

static gboolean
reading_delivered (gpointer data)
{
  Delivery *delivery = data;
  g_autoptr (BanyanFolder) self = NULL;
  g_autoptr (BanyanRenames) renamed = NULL;
  BanyanWalk *walk;

  if (delivery->job->folder == NULL)
    return G_SOURCE_REMOVE;
  self = g_object_ref (delivery->job->folder);
  if (!delivery->last)
    {
      folder_replace (self, delivery->entries);
      return G_SOURCE_REMOVE;
    }

  delivery->job->folder = NULL;
  walk = g_steal_pointer (&delivery->job->walk);
  renamed = g_steal_pointer (&delivery->job->renamed);
  self->stamp = delivery->error == NULL ? delivery->job->stamp : 0;
  g_clear_pointer (&self->job, job_unref);
  self->changes_time = g_get_monotonic_time ();
  folder_keep_renamed (self, delivery->entries, renamed);
  /* A folder that failed must not pass for an empty one, not for a moment. */
  if (delivery->error != NULL)
    folder_set_state (self, BANYAN_FOLDER_FAILED, delivery->error);
  folder_replace (self, delivery->entries);
  /* What a file holds may have changed with the rest. */
  for (guint i = 0; i < self->shown->len; i++)
    if (banyan_file_is_wanted (self->shown->pdata[i]))
      folder_queue_details (self, self->shown->pdata[i]);
  /* All that was asked before was asked again, or waits with the reading for the same answer. */
  folder_forget_links (self);
  if (walk != NULL)
    folder_follow_walk (self, walk);
  if (delivery->error == NULL)
    folder_set_state (self, BANYAN_FOLDER_READY, NULL);
  /* Some of the answers may have come before anybody listened. */
  links_answered (self);
  if (self->disk_came)
    links_may_lead (self);
  g_signal_emit (self, signals[UPDATED], 0);
  folder_schedule_changes (self);
  trim_soon ();
  return G_SOURCE_REMOVE;
}

static void
reading_part (GArray *entries, gpointer data)
{
  job_deliver (data, reading_delivered, entries, NULL, FALSE);
}

/* The answers that come soon are in the list from the start. */
static void
reading_links (GArray *entries, const char *names, gpointer data)
{
  Job *job = data;
  g_autoptr (GArray) asked = g_array_new (FALSE, FALSE, sizeof (guint));
  const BanyanLink *link;

  for (guint i = 0; i < entries->len; i++)
    {
      const BanyanEntry *entry = &g_array_index (entries, BanyanEntry, i);

      if (!banyan_kind_is_link (entry->facts.kind))
        continue;
      g_array_append_val (asked, i);
      banyan_walk_add (job->walk, names + entry->name, FALSE);
    }
  if (asked->len == 0)
    return;
  banyan_walk_start (job->walk);
  banyan_walk_wait (job->walk, LINKS_USEC);
  while ((link = banyan_walk_take (job->walk)) != NULL)
    if (link->state == BANYAN_LINK_FOUND && banyan_kind_is_link (link->facts.kind))
      {
        BanyanEntry *entry = &g_array_index (entries, BanyanEntry, g_array_index (asked, guint, link->index));

        entry->facts = link->facts;
        banyan_facts_fit (&entry->facts, link->name, &job->order);
      }
}

static void
reading_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Job *job = data;
  GError *error = NULL;
  GArray *entries;

  /* First: what changes while the folder is being read must not pass for known. */
  job->stamp = banyan_folder_stamp (job->dir, job->cancellable);
  entries = banyan_read_folder (job->dir, &job->order, job->known, job->known == NULL ? reading_part : NULL, reading_links, job,
                                job->cancellable, &error);
  job_deliver (job, reading_delivered, entries, error, TRUE);
  g_task_return_boolean (task, TRUE);
}

static void
folder_forget_changes (BanyanFolder *self)
{
  g_clear_handle_id (&self->changes_id, g_source_remove);
  g_hash_table_remove_all (self->changed);
  g_hash_table_remove_all (self->stale);
  self->n_events = 0;
  self->read_again = FALSE;
  self->self_changed = FALSE;
  self->came_or_left = FALSE;
}

static void
folder_forget_links (BanyanFolder *self)
{
  g_ptr_array_set_size (self->walks, 0);
  g_hash_table_remove_all (self->links_open);
  g_hash_table_remove_all (self->links_queue);
}

/* What was renamed until now goes with the job that is to find it in the list. */
static void
folder_hand_renames (BanyanFolder *self)
{
  self->job->renamed = g_steal_pointer (&self->renamed);
  self->renamed = banyan_renames_new ();
}

/* The list is as it was before the job, and so are the names in it. */
static void
folder_take_renames_back (BanyanFolder *self, Job *job)
{
  if (job->renamed != NULL)
    self->renamed = banyan_renames_join (g_steal_pointer (&job->renamed), self->renamed);
}

static void
folder_give_up_job (BanyanFolder *self)
{
  if (self->job == NULL)
    return;
  folder_take_renames_back (self, self->job);
  job_abandon (&self->job);
}

static void
folder_read (BanyanFolder *self)
{
  folder_give_up_job (self);
  /* The reading asks about every link. What is being asked goes on until then. */
  g_hash_table_remove_all (self->links_queue);
  folder_forget_changes (self);
  self->check = self->doubted = self->put_off = FALSE;
  self->job = job_new (self);
  folder_hand_renames (self);
  self->job->walk = banyan_walk_new (self->dir, links_answered, self);
  self->disk_came = FALSE;
  banyan_links_await (links_may_lead, self);
  if (self->all->len > 0)
    self->job->known = banyan_known_new (self->all);
  job_start (self->job, reading_thread);
}

/* Looking at a few names */

static gboolean
same_facts (const BanyanFacts *a, const BanyanFacts *b)
{
  return a->kind == b->kind && a->size == b->size && a->modified == b->modified && a->type == b->type;
}

/* Some of the names were given or taken while the probe looked at them: what it found may be from before that or after it. */
static gboolean
probe_is_outdated (const Job *job, const BanyanRenames *since)
{
  for (guint i = 0; i < job->probes->len && !banyan_renames_is_empty (since); i++)
    if (banyan_renames_knows (since, g_array_index (job->probes, BanyanProbe, i).name))
      return TRUE;
  return FALSE;
}

/* What the probe looked at is looked at once more. */
static void
folder_put_off (BanyanFolder *self, Job *job)
{
  self->put_off = TRUE;
  folder_take_renames_back (self, job);
  for (guint i = 0; i < job->probes->len; i++)
    g_hash_table_add (self->changed, g_strdup (g_array_index (job->probes, BanyanProbe, i).name));
  if (job->links != NULL)
    self->came_or_left = TRUE;
  folder_schedule_changes (self);
}

static gboolean
probe_delivered (gpointer data)
{
  Delivery *delivery = data;
  Job *job = delivery->job;
  g_autoptr (BanyanFolder) self = NULL;
  g_autoptr (GHashTable) files = NULL; /* name -> the record listed under it, NULL: none */
  g_autoptr (GHashTable) gone = NULL;
  /* Files that left the list, kept until the model has told so: their addresses must not come again
   * with new files. And files whose rows may show something else now. */
  g_autoptr (GPtrArray) removed = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GPtrArray) different = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GPtrArray) was = NULL; /* for each probe the record it is by another name, NULL: none */

  if (job->folder == NULL)
    return G_SOURCE_REMOVE;
  self = g_object_ref (job->folder);
  job->folder = NULL;
  g_clear_pointer (&self->job, job_unref);
  self->changes_time = g_get_monotonic_time ();
  /* But not for ever, should somebody do nothing but rename. */
  if (!self->put_off && probe_is_outdated (job, self->renamed))
    {
      folder_put_off (self, job);
      return G_SOURCE_REMOVE;
    }
  self->put_off = FALSE;

  files = g_hash_table_new (g_str_hash, g_str_equal);
  gone = g_hash_table_new (g_str_hash, g_str_equal);
  for (guint i = 0; i < job->probes->len; i++)
    {
      BanyanProbe *probe = &g_array_index (job->probes, BanyanProbe, i);

      g_hash_table_insert (files, probe->name, NULL);
      if (probe->result == BANYAN_PROBE_GONE)
        g_hash_table_add (gone, probe->name);
    }
  for (guint i = 0; i < self->all->len; i++)
    {
      gpointer name;

      if (g_hash_table_lookup_extended (files, banyan_file_get_name (self->all->pdata[i]), &name, NULL))
        g_hash_table_insert (files, name, self->all->pdata[i]);
    }

  /* Renames first: the file under a new name is the record of the old one. Of names that went round each is there as before,
   * with the record of another: those are looked up before any is given its name. */
  was = g_ptr_array_sized_new (job->probes->len);
  for (guint i = 0; i < job->probes->len; i++)
    {
      const char *name = g_array_index (job->probes, BanyanProbe, i).name;
      const char *listed = banyan_renames_get_listed (job->renamed, name);

      g_ptr_array_add (was, listed != NULL ? g_hash_table_lookup (files, listed) : NULL);
    }
  for (guint i = 0; i < job->probes->len; i++)
    {
      BanyanProbe *probe = &g_array_index (job->probes, BanyanProbe, i);
      const char *listed = banyan_renames_get_listed (job->renamed, probe->name);
      gboolean round = banyan_renames_go_round (job->renamed, probe->name);

      if (round)
        g_hash_table_insert (files, probe->name, was->pdata[i]);
      if (was->pdata[i] == NULL || probe->result != BANYAN_PROBE_FOUND
          || (!round && (!g_hash_table_contains (gone, listed) || g_hash_table_lookup (files, probe->name) != NULL)))
        continue;
      if (!round)
        {
          g_hash_table_insert (files, probe->name, was->pdata[i]);
          g_hash_table_remove (files, listed);
        }
      keep_kind (&self->order, was->pdata[i], probe->name, &probe->facts);
      folder_place (self, was->pdata[i], probe->name, &probe->facts);
      g_ptr_array_add (different, g_object_ref (was->pdata[i]));
    }

  for (guint i = 0; i < job->probes->len; i++)
    {
      BanyanProbe *probe = &g_array_index (job->probes, BanyanProbe, i);
      BanyanFile *file = g_hash_table_lookup (files, probe->name);

      if (probe->result == BANYAN_PROBE_GONE && file != NULL)
        {
          g_ptr_array_add (removed, g_object_ref (file));
          g_ptr_array_remove (self->all, file);
        }
      else if (probe->result != BANYAN_PROBE_GONE && file == NULL)
        {
          g_autoptr (BanyanFile) new = banyan_file_new (probe->name, &probe->facts);

          folder_place (self, new, NULL, &probe->facts);
        }
      else if (probe->result == BANYAN_PROBE_FOUND)
        {
          keep_kind (&self->order, file, probe->name, &probe->facts);
          if (!same_facts (banyan_file_get_facts (file), &probe->facts))
            folder_place (self, file, NULL, &probe->facts);
          g_ptr_array_add (different, g_object_ref (file));
        }
      if (probe->result == BANYAN_PROBE_FOUND && banyan_kind_is_link (probe->facts.kind))
        g_hash_table_replace (self->links_queue, g_strdup (probe->name),
                              GINT_TO_POINTER (file != NULL && banyan_file_is_wanted (file)));
    }

  /* All at once: GTK goes through what is selected at every change it is told of. */
  folder_show (self, folder_filter (self));
  for (guint i = 0; i < different->len; i++)
    if (banyan_file_is_wanted (different->pdata[i]))
      {
        banyan_file_changed (different->pdata[i]);
        folder_queue_details (self, different->pdata[i]);
      }
  folder_ask_links (self);
  g_signal_emit (self, signals[UPDATED], 0);
  folder_schedule_changes (self);
  return G_SOURCE_REMOVE;
}

static void
probe_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Job *job = data;

  banyan_probe (job->dir, &job->order, job->probes, job->cancellable);
  if (job->links != NULL)
    banyan_probe_links (job->dir, job->probes, job->links, job->cancellable);
  job_deliver (job, probe_delivered, NULL, NULL, TRUE);
  g_task_return_boolean (task, TRUE);
}

static void
folder_probe (BanyanFolder *self)
{
  GHashTableIter iter;
  gpointer name;

  self->job = job_new (self);
  self->job->probes = banyan_probes_new ();
  g_hash_table_iter_init (&iter, self->stale);
  while (g_hash_table_iter_next (&iter, &name, NULL))
    g_hash_table_add (self->changed, g_strdup (name));
  g_hash_table_iter_init (&iter, self->changed);
  while (g_hash_table_iter_next (&iter, &name, NULL))
    {
      BanyanProbe probe = { .name = g_strdup (name) };

      g_array_append_val (self->job->probes, probe);
    }
  if (self->came_or_left)
    {
      self->job->links = g_ptr_array_new_with_free_func (g_free);
      for (guint i = 0; i < self->all->len; i++)
        if (banyan_kind_is_link (banyan_file_get_kind (self->all->pdata[i])))
          g_ptr_array_add (self->job->links, g_strdup (banyan_file_get_name (self->all->pdata[i])));
    }
  folder_hand_renames (self);
  folder_forget_changes (self);
  job_start (self->job, probe_thread);
}

/* What the links lead to */

/* WALK, which has started, is followed until it has all its answers; it is taken. */
static void
folder_follow_walk (BanyanFolder *self, BanyanWalk *walk)
{
  g_autoptr (GPtrArray) names = banyan_walk_get_open (walk);

  if (banyan_walk_is_done (walk))
    {
      banyan_walk_drop (walk);
      return;
    }
  for (guint i = 0; i < names->len; i++)
    g_hash_table_replace (self->links_open, g_strdup (names->pdata[i]), walk);
  g_ptr_array_add (self->walks, walk);
}

/* Puts what the links are found to be, name -> BanyanLink, into the list. Whether a link is gone or no link
 * any more is not told by that: the folder says so itself, and knows whether the link only got another name. */
static void
folder_take_links (BanyanFolder *self, GHashTable *answers)
{
  g_autoptr (GPtrArray) moved = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GPtrArray) changed = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GArray) their = g_array_new (FALSE, FALSE, sizeof (BanyanFacts)); /* one for each that moved */

  for (guint i = 0; i < self->all->len && g_hash_table_size (answers) > 0; i++)
    {
      BanyanFile *file = self->all->pdata[i];
      const BanyanLink *link = g_hash_table_lookup (answers, banyan_file_get_name (file));
      BanyanFacts facts;

      if (link == NULL || !banyan_kind_is_link (banyan_file_get_kind (file)))
        continue;
      facts = link->facts;
      banyan_facts_fit (&facts, link->name, &self->order);
      if (!same_facts (banyan_file_get_facts (file), &facts))
        {
          g_ptr_array_add (moved, g_object_ref (file));
          g_array_append_val (their, facts);
        }
      if (!banyan_file_is_wanted (file))
        continue;
      if (link->details.icon != NULL)
        {
          BanyanDetails details = link->details;

          g_object_ref (details.icon);
          banyan_file_take_details (file, &details);
        }
      else if (!link->icon_asked)
        folder_want_link (self, file);
      g_ptr_array_add (changed, g_object_ref (file));
    }
  for (guint i = 0; i < moved->len; i++)
    folder_place (self, moved->pdata[i], NULL, &g_array_index (their, BanyanFacts, i));
  if (moved->len > 0)
    folder_show (self, folder_filter (self));
  for (guint i = 0; i < changed->len; i++)
    banyan_file_changed (changed->pdata[i]);
  if (moved->len > 0)
    g_signal_emit (self, signals[UPDATED], 0);
}

static void
links_answered (gpointer data)
{
  g_autoptr (BanyanFolder) self = g_object_ref (data);
  g_autoptr (GHashTable) answers = g_hash_table_new (g_str_hash, g_str_equal);
  /* The answers belong to them. */
  g_autoptr (GPtrArray) done = g_ptr_array_new_with_free_func ((GDestroyNotify) banyan_walk_drop);

  for (guint i = self->walks->len; i > 0; i--)
    {
      BanyanWalk *walk = self->walks->pdata[i - 1];
      const BanyanLink *link;

      while ((link = banyan_walk_take (walk)) != NULL)
        {
          /* It was asked about once more since then. */
          if (g_hash_table_lookup (self->links_open, link->name) != walk)
            continue;
          g_hash_table_remove (self->links_open, link->name);
          if (link->state == BANYAN_LINK_FOUND && banyan_kind_is_link (link->facts.kind))
            g_hash_table_insert (answers, link->name, (gpointer) link);
        }
      if (banyan_walk_is_done (walk))
        {
          g_ptr_array_add (done, banyan_walk_ref (walk));
          g_ptr_array_remove_index_fast (self->walks, i - 1);
        }
    }
  folder_take_links (self, answers);
  folder_ask_links (self);
}

/* A disk has come. The links that lead nowhere are asked about anew, and those whose answers are not here yet: they may
 * be from before. */
static void
links_may_lead (gpointer data)
{
  BanyanFolder *self = data;

  self->disk_came = self->job != NULL && self->job->walk != NULL;
  if (self->disk_came)
    return;
  for (guint i = 0; i < self->all->len; i++)
    {
      BanyanFile *file = self->all->pdata[i];

      if (banyan_file_get_kind (file) == BANYAN_KIND_LINK_BROKEN || g_hash_table_contains (self->links_open, banyan_file_get_name (file)))
        g_hash_table_replace (self->links_queue, g_strdup (banyan_file_get_name (file)), GINT_TO_POINTER (banyan_file_is_wanted (file)));
    }
  g_ptr_array_set_size (self->walks, 0);
  g_hash_table_remove_all (self->links_open);
  folder_ask_links (self);
}

/* What the links in the queue lead to is asked. */
static void
folder_ask_links (BanyanFolder *self)
{
  BanyanWalk *walk;
  GHashTableIter iter;
  gpointer name, icon;

  if (g_hash_table_size (self->links_queue) == 0)
    return;
  walk = banyan_walk_new (self->dir, links_answered, self);
  g_hash_table_iter_init (&iter, self->links_queue);
  while (g_hash_table_iter_next (&iter, &name, &icon))
    banyan_walk_add (walk, name, GPOINTER_TO_INT (icon));
  g_hash_table_remove_all (self->links_queue);
  banyan_walk_start (walk);
  folder_follow_walk (self, walk);
}

/* A row shows the link FILE: how it looks is known with what it leads to. When that is being asked, the answer
 * comes by here again. */
static void
folder_want_link (BanyanFolder *self, BanyanFile *file)
{
  if (!g_hash_table_contains (self->links_open, banyan_file_get_name (file)))
    g_hash_table_replace (self->links_queue, g_strdup (banyan_file_get_name (file)), GINT_TO_POINTER (TRUE));
}

/* Some of the links are not known yet, or not again. */
gboolean
banyan_folder_awaits_links (BanyanFolder *self)
{
  return self->walks->len > 0 || g_hash_table_size (self->links_queue) > 0;
}

/* Looking whether a change was missed */

static gboolean
check_delivered (gpointer data)
{
  Delivery *delivery = data;
  Job *job = delivery->job;
  g_autoptr (BanyanFolder) self = NULL;

  if (job->folder == NULL)
    return G_SOURCE_REMOVE;
  self = g_object_ref (job->folder);
  job->folder = NULL;
  g_clear_pointer (&self->job, job_unref);
  if (job->stamp == self->stamp)
    {
      self->doubted = FALSE;
      folder_schedule_changes (self);
    }
  else if (g_hash_table_size (self->changed) > 0 || !self->doubted)
    {
      /* What came meanwhile goes first, and what may be on its way is waited for: a reading alone does not know who got
       * which name. */
      self->check = self->doubted = TRUE;
      folder_schedule_changes (self);
    }
  else
    folder_read (self);
  return G_SOURCE_REMOVE;
}

static void
check_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Job *job = data;

  job->stamp = banyan_folder_stamp (job->dir, job->cancellable);
  job_deliver (job, check_delivered, NULL, NULL, TRUE);
  g_task_return_boolean (task, TRUE);
}

static void
folder_check (BanyanFolder *self)
{
  self->check = FALSE;
  /* A folder that could not be read says so until it is asked for again. */
  if (self->stamp == 0)
    return;
  self->job = job_new (self);
  job_start (self->job, check_thread);
}

/* Every folder that is watched; borrowed. */
static GPtrArray *watched;
static guint quiet_id;
static gint64 noise_first, noise_last;

static gboolean
quiet_now (gpointer data)
{
  gint64 now = g_get_monotonic_time ();
  gint64 left = QUIET_MSEC - (now - noise_last) / 1000;

  quiet_id = 0;
  if (left > 0 && now - noise_first < QUIET_MSEC_MAX * G_GINT64_CONSTANT (1000))
    {
      quiet_id = g_timeout_add ((guint) left, quiet_now, NULL);
      return G_SOURCE_REMOVE;
    }
  for (guint i = 0; i < watched->len; i++)
    {
      BanyanFolder *self = watched->pdata[i];

      self->check = TRUE;
      folder_schedule_changes (self);
    }
  return G_SOURCE_REMOVE;
}

/* The timer lives only from a change until all is quiet. */
static void
note_noise (void)
{
  noise_last = g_get_monotonic_time ();
  if (quiet_id != 0)
    return;
  noise_first = noise_last;
  quiet_id = g_timeout_add (QUIET_MSEC, quiet_now, NULL);
  g_source_set_name_by_id (quiet_id, "[banyan] folders quiet");
}

/* Changes on the disk */

static gboolean
folder_handle_changes (gpointer data)
{
  BanyanFolder *self = data;

  self->changes_id = 0;
  if (self->read_again || self->n_events >= FLOOD_EVENTS || g_hash_table_size (self->changed) > FLOOD_NAMES)
    folder_read (self);
  else if (g_hash_table_size (self->changed) > 0 || g_hash_table_size (self->stale) > 0)
    folder_probe (self);
  else if (self->check)
    folder_check (self);
  return G_SOURCE_REMOVE;
}

/* The next thing to do once no job runs. The timer lives only while there is something to look at. */
static void
folder_schedule_changes (BanyanFolder *self)
{
  gint64 quiet;

  if (self->job != NULL || self->changes_id != 0)
    return;
  if (g_hash_table_size (self->changed) == 0 && g_hash_table_size (self->stale) == 0 && !self->read_again)
    {
      if (self->check && self->doubted)
        self->changes_id = g_timeout_add (NEWS_MSEC, folder_handle_changes, self);
      else if (self->check)
        folder_check (self);
      return;
    }
  quiet = (g_get_monotonic_time () - self->changes_time) / 1000;
  if (quiet < 2 * (gint64) self->changes_msec)
    self->changes_msec = MIN (2 * self->changes_msec, CHANGES_MSEC_MAX);
  else
    self->changes_msec = CHANGES_MSEC;
  self->changes_id = g_timeout_add (self->self_changed ? MAX (SELF_MSEC, self->changes_msec) : self->changes_msec,
                                    folder_handle_changes, self);
  g_source_set_name_by_id (self->changes_id, "[banyan] folder changes");
}

static void
folder_note_change (BanyanFolder *self, GFile *file)
{
  if (file == NULL)
    return;
  if (g_file_equal (file, self->dir))
    {
      self->read_again = TRUE;
      self->self_changed = TRUE;
    }
  else
    g_hash_table_add (self->changed, g_file_get_basename (file));
}

static void
folder_monitor_changed (GFileMonitor *monitor, GFile *file, GFile *other, GFileMonitorEvent event, BanyanFolder *self)
{
  if (event == G_FILE_MONITOR_EVENT_RENAMED && other != NULL)
    {
      g_autoptr (BanyanFolder) keep = g_object_ref (self);
      g_autofree char *from = g_file_get_basename (file);
      g_autofree char *to = g_file_get_basename (other);

      g_signal_emit (self, signals[RENAMED], 0, from, to);
      /* Whoever heard it may have closed or moved this folder. */
      if (self->monitor != monitor)
        return;
    }
  if (!self->loaded)
    return;
  note_noise ();
  /* A file being written says so many times; the end of the writing has an event of its own. */
  if (event == G_FILE_MONITOR_EVENT_CHANGED || event == G_FILE_MONITOR_EVENT_PRE_UNMOUNT)
    return;
  self->n_events++;
  /* For a link that leads there it is another size and time, too. */
  if ((event != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT && event != G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED)
      || self->show_times || banyan_order_needs_facts (&self->order))
    self->came_or_left = TRUE;
  folder_note_change (self, file);
  folder_note_change (self, other);
  if (event == G_FILE_MONITOR_EVENT_RENAMED && other != NULL)
    {
      g_autofree char *from = g_file_get_basename (file);
      g_autofree char *to = g_file_get_basename (other);

      banyan_renames_note (self->renamed, from, to);
    }
  folder_schedule_changes (self);
}

/* Details for the rows on the screen */

static gboolean folder_start_details (gpointer data);

static void
folder_schedule_details (BanyanFolder *self)
{
  if (self->details_job != NULL || self->details_id != 0 || self->details_queue->len == 0)
    return;
  self->details_id = g_idle_add (folder_start_details, self);
  g_source_set_name_by_id (self->details_id, "[banyan] folder details");
}

static gboolean
details_delivered (gpointer data)
{
  Delivery *delivery = data;
  Job *job = delivery->job;
  g_autoptr (BanyanFolder) self = NULL;

  if (job->folder == NULL)
    return G_SOURCE_REMOVE;
  self = g_object_ref (job->folder);
  job->folder = NULL;
  g_clear_pointer (&self->details_job, job_unref);
  for (guint i = 0; i < job->details->len; i++)
    {
      BanyanDetail *detail = &g_array_index (job->details, BanyanDetail, i);

      if (detail->details.icon == NULL || !banyan_file_is_wanted (detail->file))
        continue;
      banyan_file_take_details (detail->file, &detail->details);
      banyan_file_changed (detail->file);
    }
  folder_schedule_details (self);
  return G_SOURCE_REMOVE;
}

static void
details_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Job *job = data;

  banyan_read_details (job->dir, job->details, job->cancellable);
  job_deliver (job, details_delivered, NULL, NULL, TRUE);
  g_task_return_boolean (task, TRUE);
}

static gboolean
folder_start_details (gpointer data)
{
  BanyanFolder *self = data;
  guint taken = 0;

  self->details_id = 0;
  self->details_job = job_new (self);
  self->details_job->details = banyan_details_new ();
  while (taken < self->details_queue->len && self->details_job->details->len < DETAILS_AT_ONCE)
    {
      BanyanFile *file = self->details_queue->pdata[taken++];
      BanyanDetail detail = { 0 };

      /* Its row went off the screen while it waited. */
      if (!banyan_file_is_wanted (file))
        continue;
      if (banyan_kind_is_link (banyan_file_get_kind (file)))
        {
          folder_want_link (self, file);
          continue;
        }
      detail.file = g_object_ref (file);
      detail.name = g_strdup (banyan_file_get_name (file));
      g_array_append_val (self->details_job->details, detail);
    }
  g_ptr_array_remove_range (self->details_queue, 0, taken);
  if (self->details_job->details->len > 0)
    job_start (self->details_job, details_thread);
  else
    job_abandon (&self->details_job);
  folder_ask_links (self);
  /* Links alone make no job: whatever is after them goes on. */
  folder_schedule_details (self);
  return G_SOURCE_REMOVE;
}

static void
folder_queue_details (BanyanFolder *self, BanyanFile *file)
{
  if (g_ptr_array_find (self->details_queue, file, NULL))
    return;
  g_ptr_array_add (self->details_queue, g_object_ref (file));
  folder_schedule_details (self);
}

/* A row shows FILE: its details are read, and kept until the last such row lets it go. */
void
banyan_folder_want_details (BanyanFolder *self, BanyanFile *file)
{
  g_return_if_fail (BANYAN_IS_FOLDER (self));

  banyan_file_want (file);
  if (!banyan_file_has_details (file))
    folder_queue_details (self, file);
}

void
banyan_folder_drop_details (BanyanFolder *self, BanyanFile *file)
{
  g_return_if_fail (BANYAN_IS_FOLDER (self));

  if (banyan_file_unwant (file) == 0)
    banyan_file_take_details (file, NULL);
}

/* The object */

static GType
banyan_folder_get_item_type (GListModel *model)
{
  return BANYAN_TYPE_FILE;
}

static guint
banyan_folder_get_n_items (GListModel *model)
{
  return BANYAN_FOLDER (model)->shown->len;
}

static gpointer
banyan_folder_get_item (GListModel *model, guint position)
{
  BanyanFolder *self = BANYAN_FOLDER (model);

  return position < self->shown->len ? g_object_ref (self->shown->pdata[position]) : NULL;
}

static void
banyan_folder_list_model_init (GListModelInterface *iface)
{
  iface->get_item_type = banyan_folder_get_item_type;
  iface->get_n_items = banyan_folder_get_n_items;
  iface->get_item = banyan_folder_get_item;
}

static void
banyan_folder_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
  BanyanFolder *self = BANYAN_FOLDER (object);

  switch (prop_id)
    {
    case PROP_DIR:
      g_value_set_object (value, self->dir);
      break;
    case PROP_SHOW_HIDDEN:
      g_value_set_boolean (value, self->show_hidden);
      break;
    case PROP_SORT_BY:
      g_value_set_enum (value, self->order.by);
      break;
    case PROP_SORT_REVERSED:
      g_value_set_boolean (value, self->order.reversed);
      break;
    case PROP_FOLDERS_FIRST:
      g_value_set_boolean (value, self->order.folders_first);
      break;
    case PROP_STATE:
      g_value_set_enum (value, self->state);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
banyan_folder_set_property (GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
  BanyanFolder *self = BANYAN_FOLDER (object);
  BanyanOrder order = self->order;
  gboolean show_hidden = self->show_hidden;

  switch (prop_id)
    {
    case PROP_DIR:
      self->dir = g_value_dup_object (value);
      return;
    case PROP_SHOW_HIDDEN:
      show_hidden = g_value_get_boolean (value);
      break;
    case PROP_SORT_BY:
      order.by = g_value_get_enum (value);
      break;
    case PROP_SORT_REVERSED:
      order.reversed = g_value_get_boolean (value);
      break;
    case PROP_FOLDERS_FIRST:
      order.folders_first = g_value_get_boolean (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      return;
    }

  if (show_hidden != self->show_hidden)
    {
      self->show_hidden = show_hidden;
      folder_show (self, folder_filter (self));
      g_signal_emit (self, signals[UPDATED], 0);
      g_object_notify_by_pspec (object, pspec);
    }
  else if (order.by != self->order.by || order.reversed != self->order.reversed
           || order.folders_first != self->order.folders_first)
    {
      self->order = order;
      /* Keys and facts are not kept, so a new order reads the folder again; the records stay. */
      if (self->loaded && self->watch_job == NULL)
        folder_read (self);
      g_object_notify_by_pspec (object, pspec);
    }
}

/* Watching */

static GFileMonitor *
watch_begin (GFile *dir)
{
  g_autoptr (GError) error = NULL;
  GFileMonitor *monitor = g_file_monitor_directory (dir, G_FILE_MONITOR_WATCH_MOVES, NULL, &error);

  if (monitor == NULL)
    g_debug ("the folder is not watched: %s", error->message);
  return monitor;
}

static void
folder_take_monitor (BanyanFolder *self, GFileMonitor *monitor)
{
  self->monitor = monitor;
  if (monitor == NULL)
    return;
  g_signal_connect (self->monitor, "changed", G_CALLBACK (folder_monitor_changed), self);
  if (watched == NULL)
    watched = g_ptr_array_new ();
  g_ptr_array_add (watched, self);
}

static gboolean
watch_delivered (gpointer data)
{
  Delivery *delivery = data;
  Job *job = delivery->job;
  g_autoptr (GFileMonitor) monitor = g_steal_pointer (&job->monitor);
  BanyanFolder *self = job->folder;

  /* A monitor nobody wants any more ends here, in the thread its changes would come to. */
  if (self == NULL)
    return G_SOURCE_REMOVE;
  job->folder = NULL;
  g_clear_pointer (&self->watch_job, job_unref);
  folder_take_monitor (self, g_steal_pointer (&monitor));
  if (self->loaded)
    folder_read (self);
  return G_SOURCE_REMOVE;
}

/* GLib begins to watch under a lock that ending any other watch needs as well: were it to wait for the disk
 * in there, so would the main thread. So the disk is asked something else first. */
static void
watch_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Job *job = data;

  g_file_query_file_type (job->dir, G_FILE_QUERY_INFO_NONE, job->cancellable);
  if (!g_cancellable_is_cancelled (job->cancellable))
    job->monitor = watch_begin (job->dir);
  job_deliver (job, watch_delivered, NULL, NULL, TRUE);
  g_task_return_boolean (task, TRUE);
}

/* Renames are told from soon on, also of a folder that is not read. */
void
banyan_folder_watch (BanyanFolder *self)
{
  g_return_if_fail (BANYAN_IS_FOLDER (self));

  if (self->monitor != NULL || self->watch_job != NULL)
    return;
  /* The changes of another kind of folder (the trash, one on the net) come over a connection that belongs to
   * the thread it was asked in; asking is a call to a program of this machine, not to the disk. */
  if (!g_file_is_native (self->dir))
    {
      folder_take_monitor (self, watch_begin (self->dir));
      return;
    }
  self->watch_job = job_new (self);
  job_start (self->watch_job, watch_thread);
}

static void
folder_unwatch (BanyanFolder *self)
{
  job_abandon (&self->watch_job);
  if (self->monitor == NULL)
    return;
  g_signal_handlers_disconnect_by_data (self->monitor, self);
  g_file_monitor_cancel (self->monitor);
  g_clear_object (&self->monitor);
  g_ptr_array_remove_fast (watched, self);
}

static void
banyan_folder_dispose (GObject *object)
{
  BanyanFolder *self = BANYAN_FOLDER (object);

  job_abandon (&self->job);
  job_abandon (&self->details_job);
  banyan_links_await_no_more (self);
  folder_forget_links (self);
  g_clear_handle_id (&self->changes_id, g_source_remove);
  g_clear_handle_id (&self->details_id, g_source_remove);
  folder_unwatch (self);
  G_OBJECT_CLASS (banyan_folder_parent_class)->dispose (object);
}

static void
banyan_folder_finalize (GObject *object)
{
  BanyanFolder *self = BANYAN_FOLDER (object);

  trim_soon ();
  g_ptr_array_unref (self->shown);
  g_ptr_array_unref (self->all);
  g_ptr_array_unref (self->details_queue);
  g_hash_table_unref (self->changed);
  g_hash_table_unref (self->stale);
  banyan_renames_free (self->renamed);
  g_ptr_array_unref (self->walks);
  g_hash_table_unref (self->links_open);
  g_hash_table_unref (self->links_queue);
  g_clear_error (&self->error);
  g_clear_object (&self->dir);
  G_OBJECT_CLASS (banyan_folder_parent_class)->finalize (object);
}

static void
banyan_folder_class_init (BanyanFolderClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

  object_class->get_property = banyan_folder_get_property;
  object_class->set_property = banyan_folder_set_property;
  object_class->dispose = banyan_folder_dispose;
  object_class->finalize = banyan_folder_finalize;

  props[PROP_DIR] = g_param_spec_object ("dir", NULL, NULL, G_TYPE_FILE,
                                         G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
  props[PROP_SHOW_HIDDEN] = g_param_spec_boolean ("show-hidden", NULL, NULL, FALSE, flags);
  props[PROP_SORT_BY] = g_param_spec_enum ("sort-by", NULL, NULL, BANYAN_TYPE_SORT_BY, BANYAN_SORT_NAME, flags);
  props[PROP_SORT_REVERSED] = g_param_spec_boolean ("sort-reversed", NULL, NULL, FALSE, flags);
  props[PROP_FOLDERS_FIRST] = g_param_spec_boolean ("folders-first", NULL, NULL, TRUE, flags);
  props[PROP_STATE] = g_param_spec_enum ("state", NULL, NULL, BANYAN_TYPE_FOLDER_STATE, BANYAN_FOLDER_READING,
                                         G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
  g_object_class_install_properties (object_class, N_PROPS, props);

  signals[UPDATED] = g_signal_new ("updated", BANYAN_TYPE_FOLDER, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
  signals[RENAMED] = g_signal_new ("renamed", BANYAN_TYPE_FOLDER, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
}

static void
banyan_folder_init (BanyanFolder *self)
{
  self->order.folders_first = TRUE;
  self->all = g_ptr_array_new_with_free_func (g_object_unref);
  self->shown = g_ptr_array_new ();
  self->details_queue = g_ptr_array_new_with_free_func (g_object_unref);
  self->changed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  self->stale = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  self->renamed = banyan_renames_new ();
  self->walks = g_ptr_array_new_with_free_func ((GDestroyNotify) banyan_walk_drop);
  self->links_open = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  self->links_queue = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  self->changes_msec = CHANGES_MSEC;
  self->changes_time = G_MININT64 / 2;
}

static void
folder_watch_and_read (BanyanFolder *self)
{
  banyan_folder_watch (self);
  /* Or once it is watched: watch_delivered(). */
  if (self->watch_job == NULL)
    folder_read (self);
}

/* The folder is not read yet: set the order first, then banyan_folder_load(). */
BanyanFolder *
banyan_folder_new (GFile *dir)
{
  return g_object_new (BANYAN_TYPE_FOLDER, "dir", dir, NULL);
}

void
banyan_folder_load (BanyanFolder *self)
{
  g_return_if_fail (BANYAN_IS_FOLDER (self) && !self->loaded);

  self->loaded = TRUE;
  /* Watched before it is read, so that no change falls between the two. */
  folder_watch_and_read (self);
}

/* The folder is DIR now, moved there or under another name: the files keep their records. */
void
banyan_folder_move (BanyanFolder *self, GFile *dir)
{
  gboolean watched_before = self->monitor != NULL || self->watch_job != NULL;

  g_return_if_fail (BANYAN_IS_FOLDER (self));

  if (g_file_equal (dir, self->dir))
    return;
  /* What was asked under the old name finds nothing any more. */
  folder_give_up_job (self);
  job_abandon (&self->details_job);
  folder_unwatch (self);
  g_set_object (&self->dir, dir);
  if (self->loaded)
    folder_watch_and_read (self);
  else if (watched_before)
    banyan_folder_watch (self);
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_DIR]);
}

/* Reads the folder once more, for one that could not be read. */
void
banyan_folder_reload (BanyanFolder *self)
{
  g_return_if_fail (BANYAN_IS_FOLDER (self) && self->loaded);

  folder_unwatch (self);
  folder_watch_and_read (self);
}

/* Whether the rows show the size and the time of a file: then those are to be right in any order. */
void
banyan_folder_set_show_times (BanyanFolder *self, gboolean show_times)
{
  g_return_if_fail (BANYAN_IS_FOLDER (self));

  self->show_times = show_times;
}

/* NAME, a folder in here or a link, may have another size or time by now, and this folder is not told of
 * that; NULL: any of them may. The disk is asked, when the order goes by it, or about those whose rows show it. */
void
banyan_folder_look_again (BanyanFolder *self, const char *name)
{
  gboolean ordered = banyan_order_needs_facts (&self->order);

  g_return_if_fail (BANYAN_IS_FOLDER (self));

  /* What is being read is read as it is now. */
  if (self->state != BANYAN_FOLDER_READY || !(ordered || self->show_times))
    return;
  for (guint i = 0; i < self->all->len; i++)
    {
      BanyanFile *file = self->all->pdata[i];
      gboolean link = banyan_kind_is_link (banyan_file_get_kind (file));

      if ((!link && !banyan_file_is_folder (file)) || (name != NULL && strcmp (banyan_file_get_name (file), name) != 0))
        continue;
      if (!ordered)
        {
          if (banyan_file_is_wanted (file))
            folder_queue_details (self, file);
        }
      else if (link)
        g_hash_table_replace (self->links_queue, g_strdup (banyan_file_get_name (file)), GINT_TO_POINTER (banyan_file_is_wanted (file)));
      else
        {
          g_hash_table_add (self->stale, g_strdup (banyan_file_get_name (file)));
          self->came_or_left = TRUE;
        }
    }
  folder_ask_links (self);
  folder_schedule_changes (self);
}

GFile *
banyan_folder_get_dir (BanyanFolder *self)
{
  return self->dir;
}

BanyanFolderState
banyan_folder_get_state (BanyanFolder *self)
{
  return self->state;
}

const GError *
banyan_folder_get_error (BanyanFolder *self)
{
  return self->error;
}

/* The list is what the disk was last heard to be: no change waits to be looked at. What the links lead to
 * may still be on its way. */
gboolean
banyan_folder_is_settled (BanyanFolder *self)
{
  return self->job == NULL && (self->watch_job == NULL || !self->loaded) && g_hash_table_size (self->changed) == 0
         && g_hash_table_size (self->stale) == 0 && !self->read_again;
}

/* The files the folder holds and the model does not give out. */
guint
banyan_folder_get_n_hidden (BanyanFolder *self)
{
  return self->all->len - self->shown->len;
}

gboolean
banyan_folder_find (BanyanFolder *self, const char *name, guint *position)
{
  for (guint i = 0; i < self->shown->len; i++)
    if (strcmp (banyan_file_get_name (self->shown->pdata[i]), name) == 0)
      {
        if (position != NULL)
          *position = i;
        return TRUE;
      }
  return FALSE;
}

/* Written the same way whatever the case, and however an accent was put in. */
static char *
fold (const char *text)
{
  g_autofree char *normal = g_utf8_normalize (text, -1, G_NORMALIZE_ALL_COMPOSE);

  return g_utf8_casefold (normal != NULL ? normal : text, -1);
}

/* The first file at START or after it, and then from the top, whose name begins with PREFIX in any case. */
gboolean
banyan_folder_find_prefix (BanyanFolder *self, const char *prefix, guint start, guint *position)
{
  g_autofree char *folded = fold (prefix);
  gboolean ascii = g_str_is_ascii (folded);
  gsize length = strlen (folded);

  for (guint i = 0; i < self->shown->len; i++)
    {
      guint at = (start + i) % self->shown->len;
      const char *name = banyan_file_get_name (self->shown->pdata[at]);
      gboolean found = FALSE;

      /* A folder may hold a hundred thousand names: most are told apart by their first letter. */
      if (ascii)
        found = g_ascii_strncasecmp (name, folded, length) == 0;
      else if (((guchar) name[0] & 0x80) != 0 || ((guchar) folded[0] & 0x80) == 0)
        {
          g_autofree char *display_name = g_filename_display_name (name);
          g_autofree char *its = fold (display_name);

          found = g_str_has_prefix (its, folded);
        }
      if (found)
        {
          *position = at;
          return TRUE;
        }
    }
  return FALSE;
}
