/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* Where the user has been: no window and no disk needed. */
#include "banyan-history.h"

#define GO BANYAN_CHANGE_GO
#define WALK BANYAN_CHANGE_WALK
#define DISK BANYAN_CHANGE_DISK

/* PATH is open, and the keys are ABOVE levels higher. */
static void
visit (BanyanHistory *history, const char *path, guint above, BanyanChange how)
{
  g_autoptr (GFile) root = g_file_new_for_path ("/h");
  g_autoptr (GFile) dir = g_file_new_for_path (path);
  g_autoptr (BanyanPlace) place = banyan_place_new (root, dir, NULL);

  place->above = above;
  banyan_history_visit (history, place, how);
}

static void
move (BanyanHistory *history, const char *from, const char *to)
{
  g_autoptr (GFile) a = g_file_new_for_path (from);
  g_autoptr (GFile) b = g_file_new_for_path (to);

  banyan_history_move (history, a, b);
}

/* The steps from the first to the last, the one the user is at in brackets; the history stays there. */
static char *
steps (BanyanHistory *history)
{
  GString *text = g_string_new (NULL);
  int back = 0, n = 0;

  while (banyan_history_step (history, -1) != NULL)
    back++;
  for (const BanyanPlace *place = banyan_history_step (history, 0); place != NULL; place = banyan_history_step (history, 1))
    {
      g_autofree char *path = g_file_get_path (place->dir);

      g_string_append_printf (text, n == back ? "%s[%s]" : "%s%s", n > 0 ? " " : "", path);
      n++;
    }
  banyan_history_step (history, back - n + 1);
  return g_string_free (text, FALSE);
}

#define ASSERT_STEPS(history, expected) \
  G_STMT_START { \
    g_autofree char *have_ = steps (history); \
    g_assert_cmpstr (have_, ==, expected); \
  } G_STMT_END

static void
test_steps (void)
{
  g_autoptr (BanyanHistory) history = banyan_history_new ();

  g_assert_false (banyan_history_can_step (history, 0));
  g_assert_null (banyan_history_step (history, -1));
  visit (history, "/h", 0, GO);
  g_assert_false (banyan_history_can_step (history, -1));
  visit (history, "/h/a", 0, GO);
  visit (history, "/h/a", 0, GO);
  visit (history, "/h/b", 0, GO);
  ASSERT_STEPS (history, "/h /h/a [/h/b]");
  g_assert_nonnull (banyan_history_step (history, -2));
  g_assert_false (banyan_history_can_step (history, -1));
  g_assert_true (banyan_history_can_step (history, 2));
  g_assert_false (banyan_history_can_step (history, 3));
  ASSERT_STEPS (history, "[/h] /h/a /h/b");
  /* What was ahead is forgotten when the user goes another way. */
  visit (history, "/h/c", 0, GO);
  ASSERT_STEPS (history, "/h [/h/c]");
}

/* The keys go over folders and files of /h: one step. */
static void
test_walk (void)
{
  g_autoptr (BanyanHistory) history = banyan_history_new ();

  visit (history, "/h", 0, GO);
  visit (history, "/h/a", 1, WALK);
  visit (history, "/h/b", 1, WALK);
  visit (history, "/h/c", 1, WALK);
  g_assert_true (banyan_history_can_step (history, -1));
  g_assert_false (banyan_history_can_step (history, -2));
  /* A file: only /h is open. Then folders again. */
  visit (history, "/h", 0, WALK);
  g_assert_false (banyan_history_can_step (history, -1));
  visit (history, "/h", 0, WALK);
  visit (history, "/h/d", 1, WALK);
  visit (history, "/h", 0, WALK);
  visit (history, "/h/e", 1, WALK);
  /* Into it, over its files and its folder, and back out: the keys go through other files each time. */
  visit (history, "/h/e", 0, WALK);
  visit (history, "/h/e/x", 1, WALK);
  visit (history, "/h/e/y", 1, WALK);
  visit (history, "/h/e/y", 2, WALK);
  visit (history, "/h/f", 1, WALK);
  visit (history, "/h/g", 1, WALK);
  ASSERT_STEPS (history, "/h /h/e /h/e/y [/h/g]");
}

/* A click, or a step back, ends the walk. */
static void
test_walk_ends (void)
{
  g_autoptr (BanyanHistory) history = banyan_history_new ();

  visit (history, "/h", 0, GO);
  visit (history, "/h/a", 1, WALK);
  visit (history, "/h/b", 1, GO);
  visit (history, "/h/c", 1, WALK);
  ASSERT_STEPS (history, "/h /h/a /h/b [/h/c]");
  visit (history, "/h/d", 1, WALK);
  banyan_history_step (history, -1);
  visit (history, "/h/e", 1, WALK);
  ASSERT_STEPS (history, "/h /h/a /h/b /h/c [/h/e]");
}

static void
test_disk (void)
{
  g_autoptr (BanyanHistory) history = banyan_history_new ();

  visit (history, "/h", 0, GO);
  visit (history, "/h/a", 0, GO);
  visit (history, "/h/a/b", 0, GO);
  visit (history, "/h/a/b/c", 0, GO);
  /* The open folder is deleted. */
  visit (history, "/h/a/b", 0, DISK);
  ASSERT_STEPS (history, "/h /h/a [/h/a/b]");
  /* So is one with a way ahead. */
  banyan_history_step (history, -1);
  visit (history, "/h", 0, DISK);
  ASSERT_STEPS (history, "[/h] /h/a/b");
  banyan_history_step (history, 1);
  /* Another name for a folder on the way of several steps, and no other for one like it. */
  visit (history, "/h/ab", 0, GO);
  move (history, "/h/a", "/h/z");
  ASSERT_STEPS (history, "/h /h/z/b [/h/ab]");
  /* A folder that takes the name of others beside it in the history: one step is left of all of them. */
  visit (history, "/h/y", 0, GO);
  visit (history, "/h/ab", 0, GO);
  visit (history, "/h/y", 0, GO);
  banyan_history_step (history, -1);
  move (history, "/h/y", "/h/ab");
  ASSERT_STEPS (history, "/h /h/z/b [/h/ab]");
}

static void
test_remember (void)
{
  g_autoptr (BanyanHistory) history = banyan_history_new ();
  g_autoptr (GFile) dir = g_file_new_for_path ("/h/a");
  g_autoptr (GFile) other = g_file_new_for_path ("/h/other");
  g_autoptr (BanyanPlace) place = banyan_place_new (NULL, dir, "file");
  g_autoptr (BanyanPlace) leaving = banyan_place_new (NULL, dir, "next");
  g_autoptr (BanyanPlace) elsewhere = banyan_place_new (NULL, other, "wrong");
  const BanyanPlace *there;

  banyan_history_visit (history, place, GO);
  leaving->offsets[0] = 120;
  leaving->n_offsets = 1;
  banyan_history_remember (history, leaving);
  banyan_history_remember (history, elsewhere);
  visit (history, "/h/b", 0, GO);
  move (history, "/h/a/file", "/h/a/renamed");
  there = banyan_history_step (history, -1);
  g_assert_cmpstr (there->selected, ==, "renamed");
  g_assert_cmpuint (there->n_offsets, ==, 1);
  g_assert_cmpfloat (there->offsets[0], ==, 120);
}

static void
visit_deleted (BanyanHistory *history, const char *path, BanyanChange how)
{
  g_autoptr (GFile) dir = g_file_new_for_path (path);
  g_autoptr (BanyanPlace) place = banyan_place_new (NULL, dir, NULL);

  place->gone = TRUE;
  if (how == DISK)
    banyan_history_visit (history, place, how);
  else
    banyan_history_remember (history, place);
}

/* A folder that is deleted while it is open is a step until the user leaves it. */
static void
test_deleted (void)
{
  g_autoptr (BanyanHistory) history = banyan_history_new ();

  visit (history, "/h", 0, GO);
  visit (history, "/h/a", 0, GO);
  visit (history, "/h/b", 0, GO);
  banyan_history_step (history, -1);
  visit_deleted (history, "/h/a", DISK);
  g_assert_true (banyan_history_can_step (history, 1));
  banyan_history_step (history, 1);
  ASSERT_STEPS (history, "/h [/h/b]");

  /* Said only when it is left; the steps beside it are to one folder. */
  visit (history, "/h/a", 0, GO);
  visit (history, "/h/b", 0, GO);
  banyan_history_step (history, -1);
  visit_deleted (history, "/h/a", GO);
  banyan_history_step (history, -1);
  ASSERT_STEPS (history, "/h [/h/b]");

  visit (history, "/h/a", 0, GO);
  visit_deleted (history, "/h/a", DISK);
  visit (history, "/h/c", 0, GO);
  ASSERT_STEPS (history, "/h /h/b [/h/c]");
  visit_deleted (history, "/h/c", DISK);
  visit (history, "/h/b", 0, GO);
  ASSERT_STEPS (history, "/h [/h/b]");

  /* It is there again before the user leaves. */
  visit (history, "/h/c", 0, GO);
  visit_deleted (history, "/h/c", DISK);
  visit (history, "/h/c", 0, DISK);
  visit (history, "/h/d", 0, GO);
  ASSERT_STEPS (history, "/h /h/b /h/c [/h/d]");

  /* The first of all. */
  while (banyan_history_step (history, -1) != NULL)
    ;
  visit_deleted (history, "/h", DISK);
  visit (history, "/h/e", 0, GO);
  ASSERT_STEPS (history, "[/h/e]");
}

static void
test_ceiling (void)
{
  g_autoptr (BanyanHistory) history = banyan_history_new ();

  for (int i = 0; i < 250; i++)
    {
      g_autofree char *path = g_strdup_printf ("/h/%d", i);

      visit (history, path, 0, GO);
    }
  g_assert_true (banyan_history_can_step (history, -99));
  g_assert_false (banyan_history_can_step (history, -100));
  g_assert_false (banyan_history_can_step (history, 1));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/history/steps", test_steps);
  g_test_add_func ("/history/walk", test_walk);
  g_test_add_func ("/history/walk-ends", test_walk_ends);
  g_test_add_func ("/history/disk", test_disk);
  g_test_add_func ("/history/remember", test_remember);
  g_test_add_func ("/history/deleted", test_deleted);
  g_test_add_func ("/history/ceiling", test_ceiling);
  return g_test_run ();
}
