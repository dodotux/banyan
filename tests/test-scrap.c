/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What a program may leave in the folder it was given to write to goes with that folder, and nothing else does: neither
 * what a link in it leads to, nor for want of descriptors a folder in a folder in a folder.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib/gstdio.h>

#include "banyan-scrap.h"

static char *top, *dir, *own;

static char *
in_dir (const char *name)
{
  return g_build_filename (dir, name, NULL);
}

static void
file_new (const char *path)
{
  g_assert_true (g_file_set_contents (path, "x", 1, NULL));
}

static void
is_gone (void)
{
  banyan_scrap_dir (dir);
  g_assert_false (g_file_test (dir, G_FILE_TEST_EXISTS));
}

static void
test_empty (void)
{
  is_gone ();
  /* Not there at all. */
  is_gone ();
}

static void
test_links (void)
{
  g_autofree char *to_file = in_dir ("file"), *to_dir = in_dir ("dir"), *below = in_dir ("below"), *deeper = in_dir ("below/dir");
  g_autofree char *kept = g_build_filename (own, "kept", NULL);

  file_new (kept);
  g_assert_cmpint (g_mkdir (below, 0700), ==, 0);
  g_assert_cmpint (symlink (kept, to_file), ==, 0);
  g_assert_cmpint (symlink (own, to_dir), ==, 0);
  g_assert_cmpint (symlink (own, deeper), ==, 0);
  is_gone ();
  g_assert_true (g_file_test (kept, G_FILE_TEST_EXISTS));
}

static void
test_shut (void)
{
  g_autofree char *below = in_dir ("below"), *file = in_dir ("below/file");

  g_assert_cmpint (g_mkdir (below, 0700), ==, 0);
  file_new (file);
  g_assert_cmpint (g_chmod (below, 0), ==, 0);
  g_assert_cmpint (g_chmod (dir, 0), ==, 0);
  is_gone ();
}

/* More folders in one another than a process may have descriptors, each with a file. */
static void
test_deep (void)
{
  int at = open (dir, O_PATH | O_CLOEXEC);

  for (int i = 0; i < 3000; i++)
    {
      int file = openat (at, "file", O_CREAT | O_WRONLY | O_CLOEXEC, 0600), next;

      g_assert_cmpint (file, >=, 0);
      close (file);
      g_assert_cmpint (mkdirat (at, "d", 0700), ==, 0);
      next = openat (at, "d", O_PATH | O_CLOEXEC);
      g_assert_cmpint (next, >=, 0);
      close (at);
      at = next;
    }
  close (at);
  is_gone ();
}

static void
run (gconstpointer data)
{
  void (*test) (void) = data;

  g_assert_cmpint (g_mkdir (dir, 0700), ==, 0);
  test ();
}

int
main (int argc, char **argv)
{
  g_autofree char *clean = NULL;
  int status;

  top = g_dir_make_tmp ("banyan-scrap.XXXXXX", NULL);
  dir = g_build_filename (top, "dir", NULL);
  own = g_build_filename (top, "own", NULL);
  g_assert_cmpint (g_mkdir (own, 0700), ==, 0);
  g_test_init (&argc, &argv, NULL);
#define ADD(name, func) g_test_add_data_func ("/scrap/" name, (gconstpointer) func, run)
  ADD ("empty", test_empty);
  ADD ("links", test_links);
  ADD ("shut", test_shut);
  ADD ("deep", test_deep);
  status = g_test_run ();
  clean = g_strdup_printf ("chmod -R u+rwx '%s'; rm -rf '%s'", top, top);
  if (system (clean) != 0)
    g_printerr ("test-scrap: %s is left\n", top);
  return status;
}
