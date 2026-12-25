/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Where the user has been, for "back" and "forward". A step is another folder; files are none, but each
 * step knows what was selected and how far the columns were scrolled when it was left.
 *
 * Going through the files of one folder with the keys opens and closes a folder at every other row: all of
 * that is one step, the last folder of it. And what the disk does is no step of the user: a folder that is
 * deleted while it is open is replaced by the one the user finds himself in, one that gets another name is
 * found under it. A view that goes on showing a deleted folder says so in the place: that one is a step until
 * the user leaves it.
 */
#include "banyan-history.h"

#include <string.h>

#define STEPS_MAX 100

struct _BanyanHistory
{
  GPtrArray *steps; /* BanyanPlace */
  int at;           /* -1: there is none yet */

  GFile *walked;      /* the folder whose files the keys go through; NULL: they do not */
  gboolean walk_step; /* the step at AT is of that walk, and the next one takes its place */
};

BanyanHistory *
banyan_history_new (void)
{
  BanyanHistory *self = g_new0 (BanyanHistory, 1);

  self->steps = g_ptr_array_new_with_free_func ((GDestroyNotify) banyan_place_free);
  self->at = -1;
  return self;
}

void
banyan_history_free (BanyanHistory *self)
{
  g_ptr_array_unref (self->steps);
  g_clear_object (&self->walked);
  g_free (self);
}

static BanyanPlace *
step_at (const BanyanHistory *self, int i)
{
  return i >= 0 && i < (int) self->steps->len ? g_ptr_array_index (self->steps, i) : NULL;
}

static gboolean
is_at (const BanyanHistory *self, int i, const BanyanPlace *place)
{
  BanyanPlace *step = step_at (self, i);

  return step != NULL && g_file_equal (step->dir, place->dir);
}

static void
put (BanyanHistory *self, int i, const BanyanPlace *place)
{
  banyan_place_free (self->steps->pdata[i]);
  self->steps->pdata[i] = banyan_place_copy (place);
}

/* Steps to one folder side by side would make "back" do nothing: one of them stays, the one the user is at. */
static void
join (BanyanHistory *self)
{
  for (int i = 1; i < (int) self->steps->len;)
    {
      int gone = i == self->at ? i - 1 : i;

      if (!is_at (self, i - 1, step_at (self, i)))
        {
          i++;
          continue;
        }
      g_ptr_array_remove_index (self->steps, (guint) gone);
      if (gone < self->at)
        self->at--;
    }
}

/* The step the user is leaving goes when its folder is deleted. FALSE: it stays. */
static gboolean
drop_gone (BanyanHistory *self, int left)
{
  BanyanPlace *step = step_at (self, left);

  if (step == NULL || !step->gone)
    return FALSE;
  g_ptr_array_remove_index (self->steps, (guint) left);
  if (left <= self->at)
    self->at--;
  self->walk_step = FALSE;
  return TRUE;
}

/* The view shows PLACE now. */
void
banyan_history_visit (BanyanHistory *self, const BanyanPlace *place, BanyanChange how)
{
  /* The first file of a folder that was entered is selected when the folder is read: part of that walk. */
  gboolean walk = how == BANYAN_CHANGE_WALK || how == BANYAN_CHANGE_ARRIVED;
  g_autoptr (GFile) active = walk ? banyan_place_dup_active (place) : NULL;
  gboolean same_walk = active != NULL && self->walked != NULL && g_file_equal (active, self->walked);

  if (how == BANYAN_CHANGE_DISK && self->at >= 0)
    {
      put (self, self->at, place);
      join (self);
      return;
    }
  g_set_object (&self->walked, active);
  if (is_at (self, self->at, place))
    {
      put (self, self->at, place);
      self->walk_step = self->walk_step && same_walk;
      return;
    }
  if (same_walk && self->walk_step)
    {
      g_ptr_array_remove_index (self->steps, (guint) self->at);
      self->at--;
      /* Back where the walk began. */
      if (is_at (self, self->at, place))
        {
          put (self, self->at, place);
          self->walk_step = FALSE;
          return;
        }
    }
  else if (drop_gone (self, self->at) && is_at (self, self->at, place))
    {
      g_ptr_array_set_size (self->steps, self->at + 1);
      put (self, self->at, place);
      return;
    }
  g_ptr_array_set_size (self->steps, self->at + 1);
  g_ptr_array_add (self->steps, banyan_place_copy (place));
  self->at++;
  self->walk_step = walk;
  if (self->steps->len > STEPS_MAX)
    {
      g_ptr_array_remove_index (self->steps, 0);
      self->at--;
    }
}

/* How far the columns of PLACE are scrolled when the user leaves it, and whether it is still there. Nothing else
 * of it is taken: what is selected by then may be the folder the user is leaving for. Of another folder than the
 * one the history is at it tells nothing. */
void
banyan_history_remember (BanyanHistory *self, const BanyanPlace *place)
{
  BanyanPlace *step = step_at (self, self->at);

  if (!is_at (self, self->at, place))
    return;
  memcpy (step->offsets, place->offsets, sizeof step->offsets);
  step->n_offsets = place->n_offsets;
  step->seen_in = place->seen_in;
  step->gone = place->gone;
}

/* The folder or file FROM is TO now. */
void
banyan_history_move (BanyanHistory *self, GFile *from, GFile *to)
{
  for (guint i = 0; i < self->steps->len; i++)
    banyan_place_move (self->steps->pdata[i], from, to);
  join (self);
}

gboolean
banyan_history_can_step (const BanyanHistory *self, int by)
{
  return step_at (self, self->at + by) != NULL;
}

/* Goes BY steps, less than 0: back. The place there, which is good until the next call; NULL: there is none. */
const BanyanPlace *
banyan_history_step (BanyanHistory *self, int by)
{
  int left = self->at;

  if (!banyan_history_can_step (self, by))
    return NULL;
  self->at += by;
  if (by != 0 && drop_gone (self, left))
    join (self);
  self->walk_step = FALSE;
  g_clear_object (&self->walked);
  return step_at (self, self->at);
}
