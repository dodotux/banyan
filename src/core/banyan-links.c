/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the links of a folder lead to. That may be on a disk that does not answer for a while, or never, and
 * whoever asks it waits as long: so each walk over some links goes on in a thread of its own, not in one of
 * the few GIO has for everything else.
 *
 * Each link is asked about by itself, and no guess is made at which of them would wait for the same disk: one that
 * hangs keeps its thread until it is answered, and whoever follows the walk goes on with the links after it
 * (banyan_walk_split()). Nobody asks what is being asked already: a link of the same folder with the same text gets
 * the answer of the question that is open, so a folder that is read or opened again and again adds nothing.
 *
 * Only a disk that has been connected since may answer what the old one does not: then all is asked anew
 * (banyan_links_await()), and what was asked before is left to itself.
 *
 * So many threads may hang at once and no more; beyond that a folder still gets a few of its own. The links there is
 * no room for are left.
 */
#include "banyan-links.h"
#include "banyan-reader.h"

#include <gio/gunixmounts.h>
#include <string.h>

/* A question without an answer for so long is one that hangs. */
#define HANGS_USEC (100 * 1000)
#define HUNG_MAX 64
#define HUNG_OWN 4

struct _BanyanWalk
{
  gatomicrefcount ref_count;
  GMainContext *context;
  BanyanWalkFunc func;
  gpointer data;
  GFile *dir;
  guint epoch;   /* of the disks, when it was made */
  GArray *links; /* BanyanLink; no more are added once it has started */

  GMutex lock; /* for what follows, and the answers in LINKS */
  GCond ended;
  gboolean dropped; /* nobody wants the answers any more */
  gboolean goes_on;
  gboolean told;  /* FUNC is about to be called */
  guint at;       /* the link the thread is at */
  gint64 since;   /* when it began to wait for where that leads to; 0: it does not */
  guint end;      /* the thread stops before this one */
  GArray *ready;  /* guint: the links that are not open any more, in the order they were answered */
  guint n_taken;  /* so many of them */
};

/* What a link leads to, being asked. */
typedef struct
{
  char *dir;
  char *key;   /* DIR and the text of the link */
  guint epoch; /* of the walk that asks */
  gint64 since;
  GArray *wait; /* Waiter: the links it is asked for */
} Question;

typedef struct
{
  BanyanWalk *walk; /* owned */
  guint index;
} Waiter;

static GMutex questions_lock; /* taken before that of a walk */
static GPtrArray *questions;  /* Question: those without an answer; they belong to their threads */

/* The main thread's alone. */
static guint epoch;           /* goes on with each disk that is connected */
static GHashTable *disks;     /* the numbers of those there are */
static GHashTable *awaiting;  /* who wants to know: data -> BanyanWalkFunc */

BanyanWalk *
banyan_walk_ref (BanyanWalk *self)
{
  g_atomic_ref_count_inc (&self->ref_count);
  return self;
}

static void
walk_unref (gpointer data)
{
  BanyanWalk *self = data;

  if (!g_atomic_ref_count_dec (&self->ref_count))
    return;
  g_main_context_unref (self->context);
  g_object_unref (self->dir);
  g_array_unref (self->links);
  g_array_unref (self->ready);
  g_mutex_clear (&self->lock);
  g_cond_clear (&self->ended);
  g_free (self);
}

static void
link_clear (gpointer data)
{
  BanyanLink *link = data;

  g_free (link->name);
  g_clear_object (&link->icon);
}

/* The numbers the kernel gives to what is mounted, each time another one; but not what is no disk and comes and goes
 * with the programs of the system. */
static GHashTable *
read_disks (void)
{
  GHashTable *ids = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autofree char *text = NULL;
  g_auto (GStrv) lines = NULL;

  if (!g_file_get_contents ("/proc/self/mountinfo", &text, NULL, NULL))
    return ids;
  lines = g_strsplit (text, "\n", -1);
  /* "ID PARENT … - TYPE SOURCE …" */
  for (char **line = lines; *line != NULL; line++)
    {
      const char *rest = strstr (*line, " - ");
      g_autofree char *type = NULL;

      if (rest == NULL)
        continue;
      type = g_strndup (rest + 3, strcspn (rest + 3, " "));
      if (!g_unix_is_system_fs_type (type) && !g_str_equal (type, "nsfs"))
        g_hash_table_add (ids, g_strndup (*line, strcspn (*line, " ")));
    }
  return ids;
}

static void
mounts_changed (void)
{
  g_autoptr (GHashTable) before = disks;
  g_autoptr (GPtrArray) all = g_ptr_array_new ();
  GHashTableIter iter;
  gpointer id, who;
  gboolean came = FALSE;

  disks = read_disks ();
  g_hash_table_iter_init (&iter, disks);
  while (g_hash_table_iter_next (&iter, &id, NULL))
    came = came || !g_hash_table_contains (before, id);
  if (!came)
    return;
  epoch++;
  g_hash_table_iter_init (&iter, awaiting);
  while (g_hash_table_iter_next (&iter, &who, NULL))
    g_ptr_array_add (all, who);
  for (guint i = 0; i < all->len; i++)
    {
      /* One of those told before may have ended it. */
      BanyanWalkFunc func = (BanyanWalkFunc) g_hash_table_lookup (awaiting, all->pdata[i]);

      if (func != NULL)
        func (all->pdata[i]);
    }
}

/* From before the first question on, for as long as the program runs: what has changed since then must be known. */
static void
watch_disks (void)
{
  if (disks != NULL)
    return;
  awaiting = g_hash_table_new (NULL, NULL);
  g_signal_connect (g_unix_mount_monitor_get (), "mounts-changed", G_CALLBACK (mounts_changed), NULL);
  disks = read_disks ();
}

/* FUNC is called with DATA, in the main thread, when a disk has been connected: what is still open or was left may have
 * an answer now, but only a new walk gets it. */
void
banyan_links_await (BanyanWalkFunc func, gpointer data)
{
  watch_disks ();
  g_hash_table_insert (awaiting, data, (gpointer) func);
}

void
banyan_links_await_no_more (gpointer data)
{
  if (awaiting != NULL)
    g_hash_table_remove (awaiting, data);
}

/* FUNC is called with DATA until banyan_walk_drop(). In the main thread. */
BanyanWalk *
banyan_walk_new (GFile *dir, BanyanWalkFunc func, gpointer data)
{
  BanyanWalk *self = g_new0 (BanyanWalk, 1);

  watch_disks ();
  g_atomic_ref_count_init (&self->ref_count);
  self->context = g_main_context_ref_thread_default ();
  self->func = func;
  self->data = data;
  self->dir = g_object_ref (dir);
  self->epoch = epoch;
  self->links = g_array_new (FALSE, TRUE, sizeof (BanyanLink));
  g_array_set_clear_func (self->links, link_clear);
  self->ready = g_array_new (FALSE, FALSE, sizeof (guint));
  g_mutex_init (&self->lock);
  g_cond_init (&self->ended);
  return self;
}

/* A disk has been connected since it was made: it may wait for one that is gone. */
gboolean
banyan_walk_is_outdated (BanyanWalk *self)
{
  return self->epoch != epoch;
}

static void
waiter_clear (gpointer data)
{
  walk_unref (((Waiter *) data)->walk);
}

/* Lets it go: FUNC is not called any more. What it has asked goes on until it is answered, for others who may
 * want to know. */
void
banyan_walk_drop (BanyanWalk *self)
{
  g_mutex_lock (&questions_lock);
  g_mutex_lock (&self->lock);
  self->dropped = TRUE;
  g_mutex_unlock (&self->lock);
  for (guint i = 0; questions != NULL && i < questions->len; i++)
    {
      GArray *wait = ((Question *) questions->pdata[i])->wait;

      for (guint k = wait->len; k > 0; k--)
        if (g_array_index (wait, Waiter, k - 1).walk == self)
          g_array_remove_index_fast (wait, k - 1);
    }
  g_mutex_unlock (&questions_lock);
  walk_unref (self);
}

void
banyan_walk_add (BanyanWalk *self, const char *name, gboolean want_icon)
{
  BanyanLink link = { .name = g_strdup (name), .index = self->links->len, .want_icon = want_icon };

  g_array_append_val (self->links, link);
}

static gboolean
walk_tells (gpointer data)
{
  BanyanWalk *self = data;
  gboolean dropped;

  g_mutex_lock (&self->lock);
  self->told = FALSE;
  dropped = self->dropped;
  g_mutex_unlock (&self->lock);
  /* It is dropped in this same thread. */
  if (!dropped)
    self->func (self->data);
  return G_SOURCE_REMOVE;
}

/* With the lock held. Drawing and input go before it. */
static void
walk_tell (BanyanWalk *self)
{
  g_autoptr (GSource) source = NULL;

  if (self->told || self->dropped)
    return;
  self->told = TRUE;
  source = g_idle_source_new ();
  g_source_set_static_name (source, "[banyan] links");
  g_source_set_callback (source, walk_tells, banyan_walk_ref (self), walk_unref);
  g_source_attach (source, self->context);
}

static void
walk_settle (BanyanWalk *self, guint index, int state)
{
  g_mutex_lock (&self->lock);
  g_array_index (self->links, BanyanLink, index).state = state;
  g_array_append_val (self->ready, index);
  walk_tell (self);
  g_mutex_unlock (&self->lock);
}

/* All there is to know, whatever the list is sorted by when the answer comes. */
static const BanyanOrder all_facts = { .by = BANYAN_SORT_SIZE };

/* TARGET is what the link leads to, asked with its icon or without; NULL: it leads nowhere. A link takes the
 * size and time of its target; a broken one keeps its own. */
static void
walk_answer (BanyanWalk *self, guint index, GFileInfo *target, gboolean icon)
{
  BanyanLink *link = &g_array_index (self->links, BanyanLink, index);
  BanyanFacts facts = { .kind = BANYAN_KIND_LINK };

  if (target != NULL)
    banyan_facts_from_info (&facts, target, &all_facts);
  if (facts.kind == BANYAN_KIND_LINK)
    link->facts.kind = BANYAN_KIND_LINK_BROKEN;
  else
    {
      facts.kind = facts.kind == BANYAN_KIND_FOLDER ? BANYAN_KIND_LINK_FOLDER : BANYAN_KIND_LINK_FILE;
      link->facts = facts;
    }
  link->icon_asked = icon;
  if (icon && target != NULL)
    {
      GObject *object = g_file_info_get_attribute_object (target, G_FILE_ATTRIBUTE_STANDARD_ICON);

      link->icon = object != NULL ? G_ICON (g_object_ref (object)) : NULL;
    }
  walk_settle (self, index, BANYAN_LINK_FOUND);
}

/* What KEY leads to is to be asked for that link by whoever gets a question here. NULL: there is nothing to ask, for
 * it is being asked, or the link is left. */
static Question *
walk_may_ask (BanyanWalk *self, guint index, const char *dir, const char *key)
{
  gint64 now = g_get_monotonic_time ();
  Waiter waiter = { .walk = self, .index = index };
  Question *question = NULL;
  guint n_hung = 0, n_own = 0;
  gboolean dropped, left;

  g_mutex_lock (&questions_lock);
  g_mutex_lock (&self->lock);
  dropped = self->dropped;
  g_mutex_unlock (&self->lock);
  if (questions == NULL)
    questions = g_ptr_array_new ();
  for (guint i = 0; i < questions->len && question == NULL; i++)
    {
      Question *other = questions->pdata[i];
      gboolean hangs = now - other->since >= HANGS_USEC;

      n_hung += hangs;
      n_own += hangs && g_str_equal (other->dir, dir);
      if (other->epoch == self->epoch && g_str_equal (other->key, key))
        question = other;
    }
  if (question != NULL)
    {
      if (!dropped)
        {
          banyan_walk_ref (self);
          g_array_append_val (question->wait, waiter);
        }
      g_mutex_unlock (&questions_lock);
      return NULL;
    }
  left = n_hung >= HUNG_MAX && n_own >= HUNG_OWN;
  if (!left && !dropped)
    {
      question = g_new0 (Question, 1);
      question->dir = g_strdup (dir);
      question->key = g_strdup (key);
      question->epoch = self->epoch;
      question->since = now;
      question->wait = g_array_new (FALSE, FALSE, sizeof (Waiter));
      g_array_set_clear_func (question->wait, waiter_clear);
      banyan_walk_ref (self);
      g_array_append_val (question->wait, waiter);
      g_ptr_array_add (questions, question);
    }
  g_mutex_unlock (&questions_lock);
  if (left)
    walk_settle (self, index, BANYAN_LINK_LEFT);
  return question;
}

/* The answer goes to all who wait for it by now. */
static void
question_answer (Question *question, GFileInfo *target, gboolean icon)
{
  g_mutex_lock (&questions_lock);
  g_ptr_array_remove_fast (questions, question);
  g_mutex_unlock (&questions_lock);
  for (guint i = 0; i < question->wait->len; i++)
    {
      const Waiter *waiter = &g_array_index (question->wait, Waiter, i);

      walk_answer (waiter->walk, waiter->index, target, icon);
    }
  g_array_unref (question->wait);
  g_free (question->dir);
  g_free (question->key);
  g_free (question);
}

static void
walk_set_since (BanyanWalk *self, gint64 since)
{
  g_mutex_lock (&self->lock);
  self->since = since;
  g_mutex_unlock (&self->lock);
}

static void
walk_link (BanyanWalk *self, guint index, const char *dir)
{
  static const char *const about[] = { BANYAN_FACTS, BANYAN_FACTS "," G_FILE_ATTRIBUTE_STANDARD_ICON };
  BanyanLink *link = &g_array_index (self->links, BanyanLink, index);
  g_autoptr (GFile) file = g_file_get_child (self->dir, link->name);
  /* The link itself is on the disk of its folder. */
  g_autoptr (GFileInfo) info = g_file_query_info (file, BANYAN_FACTS "," G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET,
                                                  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
  g_autoptr (GFileInfo) target = NULL;
  g_autofree char *key = NULL;
  Question *question;
  const char *text;

  if (info == NULL)
    {
      walk_settle (self, index, BANYAN_LINK_FAILED);
      return;
    }
  banyan_facts_from_info (&link->facts, info, &all_facts);
  if (link->facts.kind != BANYAN_KIND_LINK)
    {
      walk_settle (self, index, BANYAN_LINK_FOUND);
      return;
    }
  text = g_file_info_get_attribute_byte_string (info, G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET);
  /* No name holds a zero nor any address a line end. A link without a text goes by its own name. */
  key = g_strconcat (dir, text != NULL ? "\n>" : "\n", text != NULL ? text : link->name, NULL);
  question = walk_may_ask (self, index, dir, key);
  if (question == NULL)
    return;
  walk_set_since (self, question->since);
  target = g_file_query_info (file, about[link->want_icon], G_FILE_QUERY_INFO_NONE, NULL, NULL);
  walk_set_since (self, 0);
  question_answer (question, target, link->want_icon);
}

static gpointer
walk_thread (gpointer data)
{
  BanyanWalk *self = data;
  g_autofree char *dir = g_file_get_uri (self->dir);

  for (guint i = 0;; i++)
    {
      g_mutex_lock (&self->lock);
      self->at = i;
      self->since = 0;
      if (i >= self->end || self->dropped)
        break;
      g_mutex_unlock (&self->lock);
      walk_link (self, i, dir);
    }
  self->goes_on = FALSE;
  g_cond_signal (&self->ended);
  walk_tell (self);
  g_mutex_unlock (&self->lock);
  walk_unref (self);
  return NULL;
}

void
banyan_walk_start (BanyanWalk *self)
{
  GThread *thread;

  self->end = self->links->len;
  self->goes_on = TRUE;
  if (self->end > 0)
    {
      thread = g_thread_try_new ("banyan links", walk_thread, banyan_walk_ref (self), NULL);
      if (thread != NULL)
        {
          g_thread_unref (thread);
          return;
        }
      walk_unref (self);
    }
  self->goes_on = FALSE;
  for (guint i = 0; i < self->end; i++)
    walk_settle (self, i, BANYAN_LINK_FAILED);
}

/* Until it has been at every link, but for so long at most. */
void
banyan_walk_wait (BanyanWalk *self, gint64 usec)
{
  gint64 end = g_get_monotonic_time () + usec;

  g_mutex_lock (&self->lock);
  while (self->goes_on && g_cond_wait_until (&self->ended, &self->lock, end))
    ;
  g_mutex_unlock (&self->lock);
}

/* The next link that is not open any more, good as long as the walk; NULL: there is none now. */
const BanyanLink *
banyan_walk_take (BanyanWalk *self)
{
  const BanyanLink *link = NULL;

  g_mutex_lock (&self->lock);
  if (self->n_taken < self->ready->len)
    link = &g_array_index (self->links, BanyanLink, g_array_index (self->ready, guint, self->n_taken++));
  g_mutex_unlock (&self->lock);
  return link;
}

/* It has been at every link, and every answer has been taken. */
gboolean
banyan_walk_is_done (BanyanWalk *self)
{
  gboolean done;

  g_mutex_lock (&self->lock);
  done = !self->goes_on && self->n_taken == self->end;
  g_mutex_unlock (&self->lock);
  return done;
}

/* The names of the links that have not been taken, once it has started; they belong to the walk. */
GPtrArray *
banyan_walk_get_open (BanyanWalk *self)
{
  GPtrArray *names = g_ptr_array_new ();
  g_autofree gboolean *taken = g_new0 (gboolean, self->links->len + 1);
  guint end;

  g_mutex_lock (&self->lock);
  for (guint i = 0; i < self->n_taken; i++)
    taken[g_array_index (self->ready, guint, i)] = TRUE;
  end = self->end;
  g_mutex_unlock (&self->lock);
  for (guint i = 0; i < end; i++)
    if (!taken[i])
      g_ptr_array_add (names, g_array_index (self->links, BanyanLink, i).name);
  return names;
}

/* It has not been at every link yet. */
gboolean
banyan_walk_goes_on (BanyanWalk *self)
{
  gboolean goes_on;

  g_mutex_lock (&self->lock);
  goes_on = self->goes_on;
  g_mutex_unlock (&self->lock);
  return goes_on;
}

/* The link it is at does not answer. */
gboolean
banyan_walk_hangs (BanyanWalk *self)
{
  gboolean hangs;

  g_mutex_lock (&self->lock);
  hangs = self->goes_on && self->since != 0 && g_get_monotonic_time () - self->since >= HANGS_USEC;
  g_mutex_unlock (&self->lock);
  return hangs;
}

/* It ends with the link it is at; the links after that are those of another walk, still to be started. */
BanyanWalk *
banyan_walk_split (BanyanWalk *self)
{
  BanyanWalk *rest = banyan_walk_new (self->dir, self->func, self->data);
  guint end;

  g_mutex_lock (&self->lock);
  end = self->end;
  self->end = MIN (end, self->at + 1);
  for (guint i = self->end; i < end; i++)
    banyan_walk_add (rest, g_array_index (self->links, BanyanLink, i).name, g_array_index (self->links, BanyanLink, i).want_icon);
  g_mutex_unlock (&self->lock);
  return rest;
}
