/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the links of a folder lead to. That may be on a disk that does not answer for a while, or never, and
 * whoever asks it waits as long: so this has threads of its own, not the few GIO has for everything else.
 *
 * A link goes its way in steps, as the kernel does: is this name a link, where to, and so on to what is at the end.
 * The first link of a walk goes the way of the folder itself before its own, for that may be a link too, and it has
 * to be known which disk is asked. (A folder that is not of this machine is asked for each link as a whole.)
 * A step is made once at a time. Who comes to one that is being made waits for its result, which is as good for all
 * of them, and goes on from there; so a disk that hangs at one place holds one thread, however many links come by it
 * and however often their folders are read, and nobody has to guess which links have a disk in common.
 *
 * A link without its answer is always in one of these places:
 *   - in the queue of its walk (fresh or AGAIN), and then there is a thread that will come to it;
 *   - at a step, as the one it is made for or as one that waits for it;
 *   - PARKED: so many steps hang that no other is begun on a disk where one does.
 * The end of a step sends on all who are at it, and with one that hung all that are parked. When what is mounted at
 * the place of a step has changed, it is OLD: it may wait for a disk that is gone, for ever. All who are at it begin
 * their way anew, and its thread is left to itself; the like happens only when a disk that hangs is connected anew.
 * When a disk has come, whoever has links that lead nowhere is told (banyan_links_await()): they may lead there.
 *
 * All of this is under one lock, which is never held while a disk is asked.
 */
#include "banyan-links.h"
#include "banyan-mounts.h"
#include "banyan-reader.h"

#include <errno.h>
#include <gio/gunixmounts.h>
#include <limits.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* A step that takes longer than this hangs: its thread does nothing else, and another one goes on with the rest. */
#define HANGS_USEC (100 * 1000)
/* How often that is looked for, while there is something to do. */
#define LOOK_MSEC 50
/* With so many that hang no step is begun on a disk where one does; of those begun at the same time a few may pass. */
#define HUNG_MAX 64
/* So many threads go on at once with all the walks there are. */
#define THREADS_MAX 4
/* So many links one after the other are a circle. */
#define LINKS_MAX 40

typedef enum
{
  STEP_OWN,    /* what the link itself is, and its text */
  STEP_LINK,   /* where the name leads, if it is a link */
  STEP_FOLDER, /* whether it is a folder */
  STEP_END,    /* what is there at the end */
  STEP_ASK,    /* the same by the link itself, where its way could not be gone */
} StepKind;

typedef struct
{
  BanyanLink link; /* what is given out: the first */
  StepKind next;
  gboolean to_folder; /* it goes the way of its folder */
  /* How far it has come, a path without links ("": the top), and what is left of the way. */
  char *at;
  char *rest;
  gboolean at_folder; /* AT is known to be a folder */
  guint n_links;
} Item;

struct _BanyanWalk
{
  gatomicrefcount ref_count;
  GMainContext *context;
  BanyanWalkFunc func;
  gpointer data;
  GFile *dir;
  char *path;    /* of DIR; NULL: it is not of this machine */
  GArray *items; /* Item; no more are added once it has started */

  /* Under the lock. */
  char *real;     /* PATH without links, once that is known */
  guint n_fresh;  /* so many at the end of ITEMS have not begun */
  GArray *again;  /* guint: those that go on */
  gboolean queued; /* it is in QUEUE */
  gboolean dropped; /* nobody wants the answers any more */
  gboolean told;    /* FUNC is about to be called */
  GArray *ready;    /* guint: the links that are not open any more, in the order they were answered */
  guint n_taken;    /* so many of them */
};

typedef struct
{
  BanyanWalk *walk; /* that takes itself out when it is dropped */
  guint index;
} Waiter;

/* One that is being made. It belongs to its thread. */
typedef struct
{
  StepKind kind;
  char *place;
  char *self; /* STEP_ASK: the link; else "" */
  BanyanMounts *mounts; /* from before it was begun */
  gint64 since;
  gboolean hangs;
  gboolean old;
  GArray *wait; /* Waiter: the first is the one it is made for */
} Step;

/* What a step has found. */
typedef struct
{
  GFileInfo *info;
  char *text; /* of the link; NULL: it is none */
  gboolean fine;
  BanyanDetails details; /* only for the one it was made for; without an icon: not known */
} Result;

static GMutex lock;
static GCond changed;       /* a step has ended or hangs, or a walk has all its answers */
static GPtrArray *steps;    /* Step */
static GPtrArray *queue;    /* BanyanWalk: those with something in their queue */
static GArray *parked;      /* Waiter */
static guint n_threads;     /* those whose step does not hang */
static guint n_busy;        /* of them, those that have a link */
static gboolean looking;    /* links_look() is on */
static BanyanMounts *mounts;
static GHashTable *awaiting; /* the main thread's alone: data -> BanyanWalkFunc */

static void pump (void);

/* Walks */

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
  g_free (self->path);
  g_free (self->real);
  g_array_unref (self->items);
  g_array_unref (self->again);
  g_array_unref (self->ready);
  g_free (self);
}

static Item *
walk_item (BanyanWalk *self, guint index)
{
  return &g_array_index (self->items, Item, index);
}

static void
item_forget_way (Item *item)
{
  g_clear_pointer (&item->at, g_free);
  g_clear_pointer (&item->rest, g_free);
  item->n_links = 0;
  item->to_folder = FALSE;
  item->next = STEP_OWN;
}

static void
item_clear (gpointer data)
{
  Item *item = data;

  item_forget_way (item);
  g_free (item->link.name);
  g_clear_object (&item->link.details.icon);
}

static gboolean
walk_tells (gpointer data)
{
  BanyanWalk *self = data;
  gboolean dropped;

  g_mutex_lock (&lock);
  self->told = FALSE;
  dropped = self->dropped;
  g_mutex_unlock (&lock);
  /* It is dropped in this same thread. */
  if (!dropped)
    self->func (self->data);
  return G_SOURCE_REMOVE;
}

/* Drawing and input go before it. */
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
walk_queue (BanyanWalk *self)
{
  if (self->queued)
    return;
  self->queued = TRUE;
  g_ptr_array_add (queue, self);
}

/* The link goes on when its turn comes. */
static void
walk_go_on (BanyanWalk *self, guint index)
{
  if (self->dropped)
    return;
  g_array_append_val (self->again, index);
  walk_queue (self);
}

static void
walk_settle (BanyanWalk *self, guint index, int state)
{
  Item *item = walk_item (self, index);

  item->link.state = state;
  item_forget_way (item);
  g_array_append_val (self->ready, index);
  if (self->ready->len == self->items->len)
    g_cond_broadcast (&changed);
  walk_tell (self);
}

/* The way of a link */

/* The folder is there where the way of ITEM has come to; NULL: that way could not be gone, and it is taken by its name. */
static void
walk_find_real (BanyanWalk *self, Item *item, const char *at)
{
  if (self->real == NULL)
    self->real = g_strdup (at != NULL ? at : self->path);
  item_forget_way (item);
}

/* Goes on with what needs no disk, up to the next step. */
static void
item_go_on (BanyanWalk *walk, Item *item)
{
  char *rest = item->rest;
  g_autofree char *keep = item->rest;

  for (;;)
    {
      gsize length;

      /* A name with a "/" after it is that of a folder; if another name comes after it, that one tells. */
      if (*rest == '/')
        {
          rest += strspn (rest, "/");
          if (*rest == '\0' && !item->at_folder)
            {
              item->next = STEP_FOLDER;
              break;
            }
        }
      if (*rest == '\0')
        {
          item->next = STEP_END;
          break;
        }
      length = strcspn (rest, "/");
      if (rest[0] == '.' && (length == 1 || (length == 2 && rest[1] == '.')))
        {
          if (!item->at_folder)
            {
              item->next = STEP_FOLDER;
              break;
            }
          if (length == 2 && *item->at != '\0')
            *strrchr (item->at, '/') = '\0';
          rest += length;
          continue;
        }
      {
        g_autofree char *before = item->at;

        item->at = g_strdup_printf ("%s/%.*s", before, (int) length, rest);
      }
      rest += length;
      item->next = STEP_LINK;
      break;
    }
  item->rest = g_strdup (rest);
  if (item->to_folder && item->next == STEP_END)
    {
      g_autofree char *at = g_strdup (item->at);

      walk_find_real (walk, item, at);
    }
}

static void
item_go_to_folder (BanyanWalk *walk, Item *item)
{
  item->to_folder = TRUE;
  item->at_folder = TRUE;
  item->at = g_strdup ("");
  item->rest = g_strdup (walk->path);
  item_go_on (walk, item);
}

/* It leads to TEXT, seen from AT. */
static void
item_follow (BanyanWalk *walk, Item *item, const char *text)
{
  g_autofree char *before = item->rest;

  if (++item->n_links > LINKS_MAX)
    {
      item->rest = g_steal_pointer (&before);
      item->next = STEP_ASK;
      return;
    }
  if (*text == '/')
    *item->at = '\0';
  item->at_folder = TRUE;
  item->rest = g_strconcat (text, before, NULL);
  item_go_on (walk, item);
}

/* All there is to know, whatever the list is sorted by when the answer comes. */
static const BanyanOrder all_facts = { .by = BANYAN_SORT_SIZE };

/* TARGET is what the link leads to; NULL: it leads nowhere. A link takes the size and time of its target; a broken one
 * keeps its own. */
static void
item_answer (BanyanLink *link, GFileInfo *target)
{
  BanyanFacts facts = { .kind = BANYAN_KIND_LINK };

  if (target != NULL)
    banyan_facts_from_info (&facts, target, &all_facts);
  if (facts.kind == BANYAN_KIND_LINK)
    {
      link->facts.kind = BANYAN_KIND_LINK_BROKEN;
      return;
    }
  facts.kind = facts.kind == BANYAN_KIND_FOLDER ? BANYAN_KIND_LINK_FOLDER : BANYAN_KIND_LINK_FILE;
  link->facts = facts;
}

/* The link has made its step, with that RESULT: it has its answer or knows its next one. */
static void
walk_take_step (BanyanWalk *self, guint index, const Result *result)
{
  Item *item = walk_item (self, index);

  if (item->to_folder && !result->fine)
    {
      walk_find_real (self, item, NULL);
      return;
    }
  switch (item->next)
    {
    case STEP_OWN:
      if (result->info == NULL)
        {
          walk_settle (self, index, BANYAN_LINK_FAILED);
          return;
        }
      banyan_facts_from_info (&item->link.facts, result->info, &all_facts);
      if (item->link.facts.kind != BANYAN_KIND_LINK)
        {
          walk_settle (self, index, BANYAN_LINK_FOUND);
          return;
        }
      item->at = g_strdup (self->real != NULL ? self->real : "");
      item->rest = g_strdup ("");
      if (result->text == NULL || self->real == NULL)
        item->next = STEP_ASK;
      else
        item_follow (self, item, result->text);
      return;
    case STEP_LINK:
      if (!result->fine)
        item->next = STEP_ASK;
      else if (result->text != NULL)
        {
          *strrchr (item->at, '/') = '\0';
          item_follow (self, item, result->text);
        }
      else
        {
          item->at_folder = FALSE;
          item_go_on (self, item);
        }
      return;
    case STEP_FOLDER:
      item->at_folder = result->fine;
      if (result->fine)
        item_go_on (self, item);
      else
        item->next = STEP_ASK;
      return;
    case STEP_END:
    case STEP_ASK:
    default:
      item_answer (&item->link, result->info);
      if (result->details.icon != NULL)
        {
          item->link.details = result->details;
          g_object_ref (item->link.details.icon);
        }
      walk_settle (self, index, BANYAN_LINK_FOUND);
      return;
    }
}

/* Steps */

static void
step_free (Step *step)
{
  g_free (step->place);
  g_free (step->self);
  banyan_mounts_unref (step->mounts);
  g_array_unref (step->wait);
  g_free (step);
}

/* Asks the disk; without the lock. */
static void
step_make (const Step *step, GFile *file, gboolean want_icon, Result *result)
{
  const char *path = *step->place != '\0' ? step->place : "/";
  struct stat status;
  char text[PATH_MAX];
  ssize_t length;

  switch (step->kind)
    {
    case STEP_OWN:
      result->info = g_file_query_info (file, BANYAN_FACTS "," G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET,
                                        G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
      if (result->info != NULL)
        result->text = g_strdup (g_file_info_get_attribute_byte_string (result->info, G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET));
      break;
    case STEP_LINK:
      length = readlink (path, text, sizeof text);
      if (length >= 0)
        result->text = g_strndup (text, (gsize) length);
      result->fine = length >= 0 || errno == EINVAL;
      break;
    case STEP_FOLDER:
      result->fine = lstat (path, &status) == 0 && S_ISDIR (status.st_mode);
      break;
    case STEP_END:
      {
        g_autoptr (GFile) end = g_file_new_for_path (path);

        result->info = g_file_query_info (end, BANYAN_FACTS, G_FILE_QUERY_INFO_NONE, NULL, NULL);
        break;
      }
    case STEP_ASK:
    default:
      result->info = g_file_query_info (file, BANYAN_FACTS, G_FILE_QUERY_INFO_NONE, NULL, NULL);
      break;
    }
  /* By the name of the link, which says what kind of file it is as much as that of its target. */
  if (want_icon && (step->kind == STEP_END || step->kind == STEP_ASK))
    {
      g_autoptr (GFileInfo) info = g_file_query_info (file, BANYAN_DETAILS, G_FILE_QUERY_INFO_NONE, NULL, NULL);

      banyan_details_from_info (&result->details, info);
    }
}

/* The one that is being made there, by whatever thread. */
static Step *
find_step (StepKind kind, const char *place, const char *self)
{
  for (guint i = 0; i < steps->len; i++)
    {
      Step *step = steps->pdata[i];

      if (!step->old && step->kind == kind && g_str_equal (step->place, place) && g_str_equal (step->self, self))
        return step;
    }
  return NULL;
}

/* So many hang that no other is begun at PLACE, where one does. */
static gboolean
has_no_room (const char *place)
{
  const char *line;
  guint n_hung = 0;

  for (guint i = 0; i < steps->len; i++)
    n_hung += ((Step *) steps->pdata[i])->hangs && !((Step *) steps->pdata[i])->old;
  if (n_hung < HUNG_MAX)
    return FALSE;
  line = banyan_mounts_find (mounts, place);
  for (guint i = 0; i < steps->len; i++)
    {
      const Step *step = steps->pdata[i];

      if (step->hangs && !step->old && g_str_equal (banyan_mounts_find (step->mounts, step->place), line))
        return TRUE;
    }
  return FALSE;
}

static void
go_on_all (GArray *waiters)
{
  for (guint i = 0; i < waiters->len; i++)
    walk_go_on (g_array_index (waiters, Waiter, i).walk, g_array_index (waiters, Waiter, i).index);
  g_array_set_size (waiters, 0);
}

/* The thread of STEP is not counted on any more. */
static void
step_hangs (Step *step)
{
  if (step->hangs)
    return;
  step->hangs = TRUE;
  n_threads--;
  n_busy--;
  g_cond_broadcast (&changed);
}

/* The link goes its way until it has its answer or has to wait. FALSE: a step hung, the thread is not needed now. */
static gboolean
thread_go (BanyanWalk *walk, guint index)
{
  Waiter waiter = { .walk = walk, .index = index };
  Item *item = walk_item (walk, index);
  g_autoptr (GFile) file = g_file_get_child (walk->dir, item->link.name);
  g_autofree char *self = g_file_get_uri (file);

  while (!walk->dropped && item->link.state == BANYAN_LINK_OPEN)
    {
      g_autofree char *own = NULL;
      const char *place, *whose;
      Step *step;
      Result result = { 0 };
      gboolean hung, old;

      if (item->next == STEP_OWN && walk->path != NULL && walk->real == NULL)
        {
          item_go_to_folder (walk, item);
          continue;
        }
      if (item->next == STEP_OWN && walk->real != NULL)
        own = g_strconcat (walk->real, "/", item->link.name, NULL);
      place = item->next != STEP_OWN ? item->at : own != NULL ? own : self;
      whose = item->next == STEP_ASK ? self : "";
      step = find_step (item->next, place, whose);

      if (step != NULL && !step->hangs)
        {
          g_cond_wait (&changed, &lock);
          continue;
        }
      if (step != NULL || has_no_room (place))
        {
          g_array_append_val (step != NULL ? step->wait : parked, waiter);
          return TRUE;
        }

      step = g_new0 (Step, 1);
      step->kind = item->next;
      step->place = g_strdup (place);
      step->self = g_strdup (whose);
      step->mounts = banyan_mounts_ref (mounts);
      step->since = g_get_monotonic_time ();
      step->wait = g_array_new (FALSE, FALSE, sizeof (Waiter));
      g_array_append_val (step->wait, waiter);
      g_ptr_array_add (steps, step);
      g_mutex_unlock (&lock);
      step_make (step, file, item->link.want_icon, &result);
      g_mutex_lock (&lock);
      g_ptr_array_remove_fast (steps, step);
      hung = step->hangs;
      old = step->old;
      for (guint i = 0; i < step->wait->len; i++)
        {
          const Waiter *who = &g_array_index (step->wait, Waiter, i);
          Item *its = walk_item (who->walk, who->index);
          gboolean mine = who->walk == walk && who->index == index;
          GIcon *icon = result.details.icon;

          if (!mine)
            result.details.icon = NULL;
          its->link.icon_asked = mine && item->link.want_icon;
          walk_take_step (who->walk, who->index, &result);
          result.details.icon = icon;
          if ((hung || !mine) && its->link.state == BANYAN_LINK_OPEN)
            walk_go_on (who->walk, who->index);
        }
      if (hung && !old)
        go_on_all (parked);
      g_cond_broadcast (&changed);
      step_free (step);
      g_clear_object (&result.info);
      g_clear_object (&result.details.icon);
      g_free (result.text);
      if (hung)
        return FALSE;
    }
  return TRUE;
}

static gpointer
thread_main (gpointer data)
{
  gboolean needed = TRUE;

  g_mutex_lock (&lock);
  while (needed && queue->len > 0)
    {
      BanyanWalk *walk = banyan_walk_ref (queue->pdata[0]);
      guint index;

      /* One after the other, so that a long walk does not keep the others waiting. */
      g_ptr_array_remove_index (queue, 0);
      walk->queued = FALSE;
      if (walk->again->len > 0)
        {
          index = g_array_index (walk->again, guint, walk->again->len - 1);
          g_array_set_size (walk->again, walk->again->len - 1);
        }
      else
        index = walk->items->len - walk->n_fresh--;
      if (walk->again->len > 0 || walk->n_fresh > 0)
        walk_queue (walk);
      n_busy++;
      needed = thread_go (walk, index);
      n_busy -= needed;
      walk_unref (walk);
    }
  if (needed)
    n_threads--;
  pump ();
  g_mutex_unlock (&lock);
  return NULL;
}

/* While there is something to do: whether a step hangs, and whether there are threads enough. */
static gboolean
links_look (gpointer data)
{
  gint64 now = g_get_monotonic_time ();
  gboolean more;

  g_mutex_lock (&lock);
  for (guint i = 0; i < steps->len; i++)
    if (now - ((Step *) steps->pdata[i])->since >= HANGS_USEC)
      step_hangs (steps->pdata[i]);
  pump ();
  more = looking = n_threads > 0 || queue->len > 0;
  g_mutex_unlock (&lock);
  return more ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

/* What is in the queue has a thread that comes to it: one that has no link now, or a new one. */
static void
pump (void)
{
  while (n_threads < THREADS_MAX && n_threads - n_busy < queue->len)
    {
      GThread *thread = g_thread_try_new ("banyan links", thread_main, NULL, NULL);

      /* links_look() tries again. */
      if (thread == NULL)
        break;
      g_thread_unref (thread);
      n_threads++;
    }
  if (!looking && (n_threads > 0 || queue->len > 0))
    {
      g_autoptr (GSource) source = g_timeout_source_new (LOOK_MSEC);

      looking = TRUE;
      g_source_set_static_name (source, "[banyan] links that hang");
      g_source_set_callback (source, links_look, NULL, NULL);
      g_source_attach (source, NULL);
    }
}

/* In the main thread. */
static void
mounts_changed (void)
{
  BanyanMounts *now = banyan_mounts_read ();
  gboolean any = FALSE, come = banyan_mounts_have_come (now, mounts);
  g_autoptr (GPtrArray) all = g_ptr_array_new ();
  GHashTableIter iter;
  gpointer who;

  g_mutex_lock (&lock);
  for (guint i = 0; i < steps->len; i++)
    {
      Step *step = steps->pdata[i];

      if (step->old)
        continue;
      if (g_str_equal (banyan_mounts_find (step->mounts, step->place), banyan_mounts_find (now, step->place)))
        {
          banyan_mounts_unref (step->mounts);
          step->mounts = banyan_mounts_ref (now);
          continue;
        }
      any = step->old = TRUE;
      step_hangs (step);
      for (guint k = 0; k < step->wait->len; k++)
        {
          const Waiter *waiter = &g_array_index (step->wait, Waiter, k);

          item_forget_way (walk_item (waiter->walk, waiter->index));
        }
      go_on_all (step->wait);
    }
  if (any)
    go_on_all (parked);
  banyan_mounts_unref (mounts);
  mounts = now;
  pump ();
  g_mutex_unlock (&lock);
  if (!come)
    return;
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

/* From before the first step on, for as long as the program runs: what has changed since then must be known. */
static void
links_begin (void)
{
  if (steps != NULL)
    return;
  steps = g_ptr_array_new ();
  queue = g_ptr_array_new ();
  parked = g_array_new (FALSE, FALSE, sizeof (Waiter));
  awaiting = g_hash_table_new (NULL, NULL);
  g_signal_connect (g_unix_mount_monitor_get (), "mounts-changed", G_CALLBACK (mounts_changed), NULL);
  mounts = banyan_mounts_read ();
}

/* FUNC is called with DATA, in the main thread, whenever a disk has come: a link that led nowhere may lead there. */
void
banyan_links_await (BanyanWalkFunc func, gpointer data)
{
  links_begin ();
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

  links_begin ();
  g_atomic_ref_count_init (&self->ref_count);
  self->context = g_main_context_ref_thread_default ();
  self->func = func;
  self->data = data;
  self->dir = g_object_ref (dir);
  /* A folder on the net may have a path here as well, but its links lead to places over there. */
  self->path = g_file_is_native (dir) ? g_file_get_path (dir) : NULL;
  self->items = g_array_new (FALSE, TRUE, sizeof (Item));
  g_array_set_clear_func (self->items, item_clear);
  self->again = g_array_new (FALSE, FALSE, sizeof (guint));
  self->ready = g_array_new (FALSE, FALSE, sizeof (guint));
  return self;
}

static void
take_out (GArray *waiters, BanyanWalk *walk)
{
  for (guint i = waiters->len; i > 0; i--)
    if (g_array_index (waiters, Waiter, i - 1).walk == walk)
      g_array_remove_index_fast (waiters, i - 1);
}

/* Lets it go: FUNC is not called any more. A step that is being made for it goes on, for others who come there. */
void
banyan_walk_drop (BanyanWalk *self)
{
  g_mutex_lock (&lock);
  self->dropped = TRUE;
  for (guint i = 0; i < steps->len; i++)
    take_out (((Step *) steps->pdata[i])->wait, self);
  take_out (parked, self);
  if (self->queued)
    g_ptr_array_remove (queue, self);
  self->queued = FALSE;
  g_mutex_unlock (&lock);
  walk_unref (self);
}

void
banyan_walk_add (BanyanWalk *self, const char *name, gboolean want_icon)
{
  Item item = { .link = { .name = g_strdup (name), .index = self->items->len, .want_icon = want_icon } };

  g_array_append_val (self->items, item);
}

void
banyan_walk_start (BanyanWalk *self)
{
  g_mutex_lock (&lock);
  self->n_fresh = self->items->len;
  if (self->n_fresh > 0 && !self->dropped)
    walk_queue (self);
  pump ();
  g_mutex_unlock (&lock);
}

/* Until each link has its answer, but for so long at most. */
void
banyan_walk_wait (BanyanWalk *self, gint64 usec)
{
  gint64 end = g_get_monotonic_time () + usec;

  g_mutex_lock (&lock);
  while (self->ready->len < self->items->len && !self->dropped && g_cond_wait_until (&changed, &lock, end))
    ;
  g_mutex_unlock (&lock);
}

/* The next link that is not open any more, good as long as the walk; NULL: there is none now. */
const BanyanLink *
banyan_walk_take (BanyanWalk *self)
{
  const BanyanLink *link = NULL;

  g_mutex_lock (&lock);
  if (self->n_taken < self->ready->len)
    link = &walk_item (self, g_array_index (self->ready, guint, self->n_taken++))->link;
  g_mutex_unlock (&lock);
  return link;
}

/* Every answer has been taken. */
gboolean
banyan_walk_is_done (BanyanWalk *self)
{
  gboolean done;

  g_mutex_lock (&lock);
  done = self->n_taken == self->items->len;
  g_mutex_unlock (&lock);
  return done;
}

/* The names of the links that have not been taken; they belong to the walk. */
GPtrArray *
banyan_walk_get_open (BanyanWalk *self)
{
  GPtrArray *names = g_ptr_array_new ();
  g_autofree gboolean *taken = g_new0 (gboolean, self->items->len + 1);

  g_mutex_lock (&lock);
  for (guint i = 0; i < self->n_taken; i++)
    taken[g_array_index (self->ready, guint, i)] = TRUE;
  g_mutex_unlock (&lock);
  for (guint i = 0; i < self->items->len; i++)
    if (!taken[i])
      g_ptr_array_add (names, walk_item (self, i)->link.name);
  return names;
}
