/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the links of a folder lead to. That may be on a disk that does not answer for a while, or never, and
 * whoever asks it waits as long: so each walk over some links goes on in a thread of its own, not in one of
 * the few GIO has for everything else.
 *
 * A question lives until it is answered. While it does, nobody puts it a second time: a walk that comes to a
 * link that is being asked about, for this folder read once more or opened anew, waits for the same answer
 * and goes on to the next link. So the threads that wait are as many as there are links that hang, however
 * often the folder changes or is visited, and no more than HUNG_MAX for one folder: links that would come on
 * top are left, to be asked about once one of those has its answer.
 */
#include "banyan-links.h"
#include "banyan-reader.h"

/* A question without an answer for so long is one that hangs. */
#define HANGS_USEC (3 * G_USEC_PER_SEC)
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
  gint64 since;
  gboolean icon;
  GArray *waiting; /* Waiter; the first is whoever asks */
} Question;

typedef struct
{
  BanyanWalk *walk;
  guint index;
} Waiter;

/* The folder and the text of a link -> Question. This lock is taken before that of a walk. */
static GMutex questions_lock;
static GHashTable *questions;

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

static void
waiter_clear (gpointer data)
{
  walk_unref (((Waiter *) data)->walk);
}

static void
question_free (gpointer data)
{
  Question *question = data;

  g_free (question->dir);
  g_array_unref (question->waiting);
  g_free (question);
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

/* With the lock of the questions held. */
static guint
count_hung (const char *dir)
{
  gint64 now = g_get_monotonic_time ();
  GHashTableIter iter;
  gpointer value;
  guint n = 0;

  g_hash_table_iter_init (&iter, questions);
  while (g_hash_table_iter_next (&iter, NULL, &value))
    if (now - ((Question *) value)->since >= HANGS_USEC && g_str_equal (((Question *) value)->dir, dir))
      n++;
  return n;
}

/* TRUE: the question KEY is to be put now; else it is being put already, or not at all. */
static gboolean
walk_may_ask (BanyanWalk *self, guint index, const char *dir, const char *key)
{
  const Waiter waiter = { self, index };
  Question *question;
  gboolean may;

  g_mutex_lock (&questions_lock);
  if (questions == NULL)
    questions = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, question_free);
  question = g_hash_table_lookup (questions, key);
  may = question == NULL && count_hung (dir) < HUNG_MAX;
  if (may)
    {
      question = g_new0 (Question, 1);
      question->dir = g_strdup (dir);
      question->since = g_get_monotonic_time ();
      question->icon = g_array_index (self->links, BanyanLink, index).want_icon;
      question->waiting = g_array_new (FALSE, FALSE, sizeof (Waiter));
      g_array_set_clear_func (question->waiting, waiter_clear);
      g_hash_table_insert (questions, g_strdup (key), question);
      g_mutex_lock (&self->lock);
      self->since = question->since;
      g_mutex_unlock (&self->lock);
    }
  if (question != NULL)
    {
      banyan_walk_ref (self);
      g_array_append_val (question->waiting, waiter);
    }
  else
    walk_settle (self, index, BANYAN_LINK_LEFT);
  g_mutex_unlock (&questions_lock);
  return may;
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
  gpointer its_key, its_question;
  const char *text;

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
  if (!walk_may_ask (self, index, dir, key))
    return;
  target = g_file_query_info (file, about[link->want_icon], G_FILE_QUERY_INFO_NONE, NULL, NULL);

  g_mutex_lock (&questions_lock);
  g_hash_table_steal_extended (questions, key, &its_key, &its_question);
  for (guint i = 0; i < ((Question *) its_question)->waiting->len; i++)
    {
      const Waiter *waiter = &g_array_index (((Question *) its_question)->waiting, Waiter, i);

      walk_answer (waiter->walk, waiter->index, target, ((Question *) its_question)->icon);
    }
  g_mutex_unlock (&questions_lock);
  g_free (its_key);
  question_free (its_question);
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
