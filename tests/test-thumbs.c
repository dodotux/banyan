/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * How many thumbnails are kept (docs/interface.md, "Thumbnails"): one for all who show it, those out of sight up to a
 * limit, all of them together up to another, none once the folder is left. The files are of a cache of this test's own,
 * where their thumbnails are already: nobody makes any. What is counted is the textures that live.
 */
#include <glib/gstdio.h>
#include <sys/stat.h>

#include "banyan-thumbs.h"

#define N_FILES 200
/* 256 KiB each. */
#define SIDE 256

static char *dir;
static gint64 modified[N_FILES];
static GWeakRef seen[N_FILES];
static int n_came;

static GFile *
file_get (guint i)
{
  g_autofree char *name = g_strdup_printf ("%u.jpg", i);

  return g_file_new_build_filename (dir, name, NULL);
}

static void
came (gpointer data)
{
  n_came++;
}

static BanyanThumb *
hold (guint i)
{
  g_autoptr (GFile) file = file_get (i);

  return banyan_thumb_hold (file, modified[i], SIDE, FALSE, came, NULL);
}

static void
until_come (int n)
{
  gint64 end = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

  while (n_came < n)
    {
      g_assert_cmpint (g_get_monotonic_time (), <, end);
      g_main_context_iteration (NULL, FALSE);
    }
}

static guint
n_alive (void)
{
  guint n = 0;

  for (guint i = 0; i < N_FILES; i++)
    {
      g_autoptr (GObject) texture = g_weak_ref_get (&seen[i]);

      n += texture != NULL;
    }
  return n;
}

static void
look (BanyanThumb *thumb, guint i)
{
  g_assert_nonnull (banyan_thumb_get_texture (thumb));
  g_weak_ref_set (&seen[i], banyan_thumb_get_texture (thumb));
}

static void
test_shared (void)
{
  BanyanThumb *one = hold (0), *other = hold (0), *again;
  GdkTexture *texture;

  n_came = 0;
  g_assert_null (banyan_thumb_get_texture (one));
  until_come (2);
  texture = banyan_thumb_get_texture (one);
  g_assert_nonnull (texture);
  g_assert_true (banyan_thumb_get_texture (other) == texture);
  g_assert_true (banyan_thumb_is_of (one, modified[0], SIDE));
  g_assert_false (banyan_thumb_is_of (one, modified[0] + 1, SIDE));
  g_assert_false (banyan_thumb_is_of (one, modified[0], SIDE / 2));
  banyan_thumb_let_go (one);
  banyan_thumb_let_go (other);
  /* On the way back it is there at once. */
  again = hold (0);
  g_assert_true (banyan_thumb_get_texture (again) == texture);
  look (again, 0);
  banyan_thumbs_forget ();
  g_assert_cmpuint (n_alive (), ==, 1);
  banyan_thumb_let_go (again);
  banyan_thumbs_forget ();
  g_assert_cmpuint (n_alive (), ==, 0);
}

static void
test_limits (void)
{
  BanyanThumb *thumbs[N_FILES] = { NULL };
  guint n = 0;

  n_came = 0;
  /* As they come into sight, so many at a time: 128 of them are 32 MiB. */
  while (n < N_FILES)
    {
      guint before = n;

      while (n < N_FILES && n < before + 32 && (thumbs[n] = hold (n)) != NULL)
        n++;
      if (n == before)
        break;
      until_come ((int) n);
      for (guint i = before; i < n; i++)
        look (thumbs[i], i);
    }
  g_assert_cmpuint (n, ==, 128);
  /* Out of sight: 32 of them are 8 MiB, those seen last. */
  for (guint i = 0; i < n; i++)
    banyan_thumb_let_go (thumbs[i]);
  g_assert_cmpuint (n_alive (), ==, 32);
  thumbs[0] = hold (n - 1);
  g_assert_nonnull (banyan_thumb_get_texture (thumbs[0]));
  thumbs[1] = hold (0);
  g_assert_null (banyan_thumb_get_texture (thumbs[1]));
  /* Nobody waits for it any more. */
  banyan_thumb_let_go (thumbs[1]);
  banyan_thumb_let_go (thumbs[0]);
  banyan_thumbs_forget ();
  g_assert_cmpuint (n_alive (), ==, 0);
}

/* What is in sight for a moment, while a list is scrolled, costs no question. */
static void
test_passing (void)
{
  n_came = 0;
  for (guint i = 0; i < 8; i++)
    {
      BanyanThumb *thumb = hold (i);

      for (int turn = 0; turn < 20; turn++)
        {
          g_usleep (2000);
          g_main_context_iteration (NULL, FALSE);
        }
      banyan_thumb_let_go (thumb);
    }
  g_assert_cmpint (n_came, ==, 0);
}

static void
test_never (void)
{
  BanyanThumb *thumb;

  banyan_thumbs_set_where (BANYAN_THUMBS_NEVER);
  g_assert_null (hold (1));
  banyan_thumbs_set_where (BANYAN_THUMBS_ALWAYS);
  n_came = 0;
  thumb = hold (1);
  until_come (1);
  banyan_thumb_let_go (thumb);
  banyan_thumbs_forget ();
}

int
main (int argc, char **argv)
{
  g_autofree guint8 *pixels = g_malloc0 (SIDE * SIDE * 4);
  g_autoptr (GBytes) bytes = g_bytes_new_static (pixels, SIDE * SIDE * 4), png = NULL;
  g_autoptr (GdkTexture) texture = NULL;
  g_autofree char *cache = NULL, *clean = NULL;
  int status;

  dir = g_dir_make_tmp ("banyan-thumbs.XXXXXX", NULL);
  cache = g_build_filename (dir, "cache", NULL);
  g_setenv ("XDG_CACHE_HOME", cache, TRUE);
  g_test_init (&argc, &argv, NULL);
  texture = gdk_memory_texture_new (SIDE, SIDE, GDK_MEMORY_R8G8B8A8, bytes, SIDE * 4);
  png = gdk_texture_save_to_png_bytes (texture);
  for (guint i = 0; i < N_FILES; i++)
    {
      g_autoptr (GFile) file = file_get (i);
      g_autofree char *uri = g_file_get_uri (file);
      struct stat its;

      g_assert_true (g_file_set_contents (g_file_peek_path (file), "x", 1, NULL));
      g_assert_cmpint (g_stat (g_file_peek_path (file), &its), ==, 0);
      modified[i] = (gint64) its.st_mtim.tv_sec * G_USEC_PER_SEC + its.st_mtim.tv_nsec / 1000;
      g_assert_true (banyan_thumb_write (uri, modified[i], BANYAN_THUMB_LARGE, png, NULL));
      g_weak_ref_init (&seen[i], NULL);
    }
  g_test_add_func ("/thumbs/shared", test_shared);
  g_test_add_func ("/thumbs/limits", test_limits);
  g_test_add_func ("/thumbs/passing", test_passing);
  g_test_add_func ("/thumbs/never", test_never);
  status = g_test_run ();
  banyan_thumbs_finish ();
  clean = g_strdup_printf ("rm -rf '%s'", dir);
  if (system (clean) != 0)
    g_printerr ("test-thumbs: %s is left\n", dir);
  return status;
}
