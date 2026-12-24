/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the links of a folder lead to. That may be on a disk that does not answer for a while, or never, and
 * whoever asks it waits as long: so each walk over some links goes on in a thread of its own, not in one of
 * the few GIO has for everything else.
 *
 * A disk that owes an answer is not asked for another one: on which disk a link ends is known from the table of
 * the kernel (banyan-mounts.c), looked at before every step of the way, by way of other links too, so a disk that
 * hangs holds one thread however many links lead to it and however often their folder is read or opened. Those
 * links are left; whoever has some is told when a disk has answered at last or other disks are there
 * (banyan_links_await()), and asks again. A disk that is connected anew is another one, and is asked at once.
 *
 * What hangs on the disk of the folder itself, which has just been read, cannot be told by its disk: there each
 * link is asked about once, and of one folder no more than HUNG_MAX hang.
 */
#include "banyan-links.h"
#include "banyan-mounts.h"
#include "banyan-reader.h"

#include <gio/gunixmounts.h>
#include <stdlib.h>
#include <string.h>

/* A question without an answer for so long is one that hangs. */
#define HANGS_USEC (3 * G_USEC_PER_SEC)
/* One that takes longer than this keeps its disk from being asked by others. */
#define OWES_USEC (100 * 1000)
/* So old the table of the mounts may be. */
#define MOUNTS_USEC (100 * 1000)
/* So many links one after the other are a circle. */
#define LINKS_MAX 40
#define HUNG_MAX 4

struct _BanyanWalk
{
  gatomicrefcount ref_count;
  GMainContext *context;
  BanyanWalkFunc func;
  gpointer data;
  GFile *dir;
  BanyanOrder order;
  GArray *links; /* BanyanLink; no more are added once it has started */

  /* Of its thread alone. */
  char *real; /* DIR without links; NULL: it is no folder of this machine */
  BanyanMounts *mounts;
  gint64 mounts_time;
  int own; /* what DIR is on */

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
  guint time;     /* the TIME of the first link that was left */
  gboolean left;
};

/* What a link leads to, being asked. */
typedef struct
{
  char *key;    /* the folder and the text of the link */
  char *dir;
  int mount;    /* what is being asked now */
  gint64 since; /* and since when */
  guint time;   /* the TIME it was begun at */
} Question;

static GMutex questions_lock; /* taken before that of a walk */
static GPtrArray *questions;  /* Question: those without an answer; they belong to their threads */
static guint now_is;          /* TIME: goes on whenever something may be asked that could not be before */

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
  g_free (self->real);
  g_clear_pointer (&self->mounts, banyan_mounts_free);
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

/* FUNC is called with DATA until banyan_walk_drop(). */
BanyanWalk *
banyan_walk_new (GFile *dir, const BanyanOrder *order, BanyanWalkFunc func, gpointer data)
{
  BanyanWalk *self = g_new0 (BanyanWalk, 1);

  g_atomic_ref_count_init (&self->ref_count);
  self->context = g_main_context_ref_thread_default ();
  self->func = func;
  self->data = data;
  self->dir = g_object_ref (dir);
  self->order = *order;
  self->links = g_array_new (FALSE, TRUE, sizeof (BanyanLink));
  g_array_set_clear_func (self->links, link_clear);
  self->ready = g_array_new (FALSE, FALSE, sizeof (guint));
  g_mutex_init (&self->lock);
  g_cond_init (&self->ended);
  return self;
}

/* Lets it go: FUNC is not called any more. What it has asked goes on until it is answered, for others who may
 * want to know. */
void
banyan_walk_drop (BanyanWalk *self)
{
  g_mutex_lock (&self->lock);
  self->dropped = TRUE;
  g_mutex_unlock (&self->lock);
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

/* TARGET is what the link leads to, asked with its icon or without; NULL: it leads nowhere. A link takes the
 * size and time of its target; a broken one keeps its own. */
static void
walk_answer (BanyanWalk *self, guint index, GFileInfo *target, gboolean icon)
{
  BanyanLink *link = &g_array_index (self->links, BanyanLink, index);
  BanyanFacts facts = { .kind = BANYAN_KIND_LINK };

  if (target != NULL)
    banyan_facts_from_info (&facts, target, &self->order);
  if (facts.kind == BANYAN_KIND_LINK)
    link->facts.kind = BANYAN_KIND_LINK_BROKEN;
  else
    {
      facts.kind = facts.kind == BANYAN_KIND_FOLDER ? BANYAN_KIND_LINK_FOLDER : BANYAN_KIND_LINK_FILE;
      link->facts = facts;
    }
  if (self->order.by == BANYAN_SORT_TYPE)
    link->facts.type = banyan_type_of_name (link->name, link->facts.kind);
  link->icon_asked = icon;
  if (icon && target != NULL)
    {
      GObject *object = g_file_info_get_attribute_object (target, G_FILE_ATTRIBUTE_STANDARD_ICON);

      link->icon = object != NULL ? G_ICON (g_object_ref (object)) : NULL;
    }
  walk_settle (self, index, BANYAN_LINK_FOUND);
}

/* Who wants to know when there is something to ask again: data -> BanyanWalkFunc. The main thread's alone. */
static GHashTable *awaiting;
static GUnixMountMonitor *mount_monitor;
static guint awake_id;

static gboolean
tell_awaiting (gpointer data)
{
  g_autoptr (GPtrArray) all = g_ptr_array_new ();
  GHashTableIter iter;
  gpointer who;

  awake_id = 0;
  if (awaiting == NULL)
    return G_SOURCE_REMOVE;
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
  return G_SOURCE_REMOVE;
}

static void
wake (void)
{
  if (awake_id == 0)
    awake_id = g_idle_add (tell_awaiting, NULL);
}

static gboolean
wake_once (gpointer data)
{
  wake ();
  return G_SOURCE_REMOVE;
}

/* FUNC is called with DATA, in the main thread, whenever a link that was left may be asked about again: a disk that
 * owed an answer has given it, or other disks are there. With LEFT what has happened from SINCE on counts too, the
 * banyan_walk_get_time() of the walk that left it. */
void
banyan_links_await (BanyanWalkFunc func, gpointer data, guint since, gboolean left)
{
  gboolean late;

  if (awaiting == NULL)
    awaiting = g_hash_table_new (NULL, NULL);
  g_hash_table_insert (awaiting, data, (gpointer) func);
  if (mount_monitor == NULL)
    {
      mount_monitor = g_unix_mount_monitor_get ();
      g_signal_connect (mount_monitor, "mounts-changed", G_CALLBACK (wake), NULL);
    }
  g_mutex_lock (&questions_lock);
  late = left && now_is != since;
  g_mutex_unlock (&questions_lock);
  if (late)
    wake ();
}

void
banyan_links_await_no_more (gpointer data)
{
  if (awaiting == NULL || !g_hash_table_remove (awaiting, data) || g_hash_table_size (awaiting) > 0)
    return;
  g_signal_handlers_disconnect_by_func (mount_monitor, wake, NULL);
  g_clear_object (&mount_monitor);
}

/* With the lock of the questions held. */
static gboolean
owes (const Question *question, gint64 now)
{
  return now - question->since >= OWES_USEC;
}

static Question *
question_new (BanyanWalk *self, const char *dir, const char *key)
{
  Question *question = g_new0 (Question, 1);

  question->key = g_strdup (key);
  question->dir = g_strdup (dir);
  question->mount = self->own;
  question->since = g_get_monotonic_time ();
  g_mutex_lock (&questions_lock);
  if (questions == NULL)
    questions = g_ptr_array_new ();
  g_ptr_array_add (questions, question);
  question->time = now_is;
  g_mutex_unlock (&questions_lock);
  return question;
}

/* ANSWERED: else only others on another disk than that of the folder may have been kept from asking by it. */
static void
question_free (BanyanWalk *self, Question *question, gboolean answered)
{
  gboolean owed;

  g_mutex_lock (&questions_lock);
  owed = owes (question, g_get_monotonic_time ()) && (answered || question->mount != self->own);
  now_is += owed;
  g_ptr_array_remove_fast (questions, question);
  g_mutex_unlock (&questions_lock);
  if (owed)
    g_idle_add (wake_once, NULL);
  g_free (question->key);
  g_free (question->dir);
  g_free (question);
}

/* The way goes on to MOUNT; FALSE: that owes an answer. */
static gboolean
question_enter (BanyanWalk *self, Question *question, int mount)
{
  gint64 now = g_get_monotonic_time ();
  gboolean may = TRUE;

  if (mount == question->mount)
    return TRUE;
  g_mutex_lock (&questions_lock);
  for (guint i = 0; i < questions->len && mount != self->own; i++)
    may = may && (((Question *) questions->pdata[i])->mount != mount || !owes (questions->pdata[i], now));
  if (may)
    {
      question->mount = mount;
      question->since = now;
    }
  g_mutex_unlock (&questions_lock);
  return may;
}

/* The end of the way is on the disk of the folder, or it is not known where; FALSE: this link hangs there already,
 * or too many others of the folder do. */
static gboolean
question_may_stay (BanyanWalk *self, Question *question)
{
  gint64 now = g_get_monotonic_time ();
  guint n_hung = 0;
  gboolean may = TRUE;

  g_mutex_lock (&questions_lock);
  for (guint i = 0; i < questions->len && question->mount == self->own; i++)
    {
      const Question *other = questions->pdata[i];

      if (other == question || other->mount != self->own || !owes (other, now) || !g_str_equal (other->dir, question->dir))
        continue;
      n_hung++;
      may = may && !g_str_equal (other->key, question->key);
    }
  may = may && n_hung < HUNG_MAX;
  if (may)
    question->since = now;
  g_mutex_unlock (&questions_lock);
  return may;
}

static void
walk_read_mounts (BanyanWalk *self)
{
  gint64 now = g_get_monotonic_time ();

  if (self->mounts != NULL && now - self->mounts_time < MOUNTS_USEC)
    return;
  g_clear_pointer (&self->mounts, banyan_mounts_free);
  self->mounts = banyan_mounts_read ();
  self->mounts_time = now;
  self->own = self->real != NULL ? banyan_mounts_find (self->mounts, self->real) : 0;
}

/* Goes the way of a link with that TEXT, step by step, and looks before each on which disk it is; FALSE: on one
 * that owes an answer. */
static gboolean
walk_go_along (BanyanWalk *self, Question *question, const char *text)
{
  g_autoptr (GString) at = g_string_new (*text == '/' ? "" : self->real);
  g_autofree char *rest = g_strdup (text);
  guint n_links = 0;

  /* The top of all is written without its slash here. */
  if (g_str_equal (at->str, "/"))
    g_string_truncate (at, 0);
  for (char *step = rest; *step != '\0';)
    {
      gsize length = strcspn (step, "/"), before = at->len;
      g_autofree char *target = NULL;
      char *left;

      if (length == 0 || (length == 1 && step[0] == '.'))
        {
          step += MAX (length, 1);
          continue;
        }
      if (length == 2 && step[0] == '.' && step[1] == '.')
        {
          char *slash = strrchr (at->str, '/');

          g_string_truncate (at, slash != NULL ? (gsize) (slash - at->str) : 0);
          step += length;
          continue;
        }
      g_string_append_c (at, '/');
      g_string_append_len (at, step, (gssize) length);
      if (!question_enter (self, question, banyan_mounts_find (self->mounts, at->str)))
        return FALSE;
      step += length;
      target = g_file_read_link (at->str, NULL);
      if (target == NULL)
        continue;
      if (++n_links > LINKS_MAX)
        break;
      g_string_truncate (at, *target == '/' ? 0 : before);
      left = g_strconcat (target, "/", step, NULL);
      g_free (rest);
      rest = step = left;
    }
  return TRUE;
}

static void
walk_leave (BanyanWalk *self, guint index, guint time)
{
  g_mutex_lock (&self->lock);
  if (!self->left)
    self->time = time;
  self->left = TRUE;
  g_mutex_unlock (&self->lock);
  walk_settle (self, index, BANYAN_LINK_LEFT);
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
  gboolean may;

  if (info == NULL)
    {
      walk_settle (self, index, BANYAN_LINK_FAILED);
      return;
    }
  banyan_facts_from_info (&link->facts, info, &self->order);
  if (link->facts.kind != BANYAN_KIND_LINK)
    {
      walk_settle (self, index, BANYAN_LINK_FOUND);
      return;
    }
  text = g_file_info_get_attribute_byte_string (info, G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET);
  /* No name holds a zero nor any address a line end. A link without a text goes by its own name. */
  key = g_strconcat (dir, text != NULL ? "\n>" : "\n", text != NULL ? text : link->name, NULL);
  walk_read_mounts (self);
  question = question_new (self, dir, key);
  g_mutex_lock (&self->lock);
  self->since = question->since;
  g_mutex_unlock (&self->lock);
  may = (text == NULL || self->real == NULL || walk_go_along (self, question, text)) && question_may_stay (self, question);
  if (may)
    {
      target = g_file_query_info (file, about[link->want_icon], G_FILE_QUERY_INFO_NONE, NULL, NULL);
      walk_answer (self, index, target, link->want_icon);
    }
  else
    walk_leave (self, index, question->time);
  question_free (self, question, may);
}

static gpointer
walk_thread (gpointer data)
{
  BanyanWalk *self = data;
  g_autofree char *dir = g_file_get_uri (self->dir);
  char *real = g_file_peek_path (self->dir) != NULL ? realpath (g_file_peek_path (self->dir), NULL) : NULL;

  self->real = g_strdup (real);
  free (real);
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
  BanyanWalk *rest = banyan_walk_new (self->dir, &self->order, self->func, self->data);
  guint end;

  g_mutex_lock (&self->lock);
  end = self->end;
  self->end = MIN (end, self->at + 1);
  for (guint i = self->end; i < end; i++)
    banyan_walk_add (rest, g_array_index (self->links, BanyanLink, i).name, g_array_index (self->links, BanyanLink, i).want_icon);
  g_mutex_unlock (&self->lock);
  return rest;
}

/* For banyan_links_await(): when it left the first of the links it did. */
guint
banyan_walk_get_time (BanyanWalk *self)
{
  guint time;

  g_mutex_lock (&self->lock);
  time = self->time;
  g_mutex_unlock (&self->lock);
  return time;
}
