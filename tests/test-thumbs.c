/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * How many thumbnails are kept (docs/interface.md, "Thumbnails"): one for all who show it, those out of sight up to a
 * limit, all of them together up to another, even when all are asked for at once, none once the folder is left; and none is
 * larger than the place it is for. The files are of a cache of this test's own,
 * where their thumbnails are already: nobody makes any. What is counted is the textures that live. A disk of the net is made
 * as in test-thumb-queue.c.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <glib/gstdio.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include "banyan-thumbs.h"

#define N_FILES 200
/* 256 KiB each. */
#define SIDE 256

static char *dir;
static BanyanStamp stamps[N_FILES];
static GWeakRef seen[N_FILES];
static BanyanStamp large_stamp, square_stamp, small_stamp, deep_stamp;
static int n_came;
static const char *mounts; /* what is read instead of the kernel's list */

int
stat (const char *restrict path, struct stat *restrict result)
{
  int status = fstatat (AT_FDCWD, path, result, 0);

  if (status == 0 && strstr (path, "/remote") != NULL)
    result->st_dev = makedev (0, 999);
  return status;
}

int
open (const char *path, int flags, ...)
{
  int mode = 0;

  if ((flags & (O_CREAT | O_TMPFILE)) != 0)
    {
      va_list list;

      va_start (list, flags);
      mode = va_arg (list, int);
      va_end (list);
    }
  if (mounts != NULL && strcmp (path, "/proc/self/mountinfo") == 0)
    path = mounts;
  return (int) syscall (SYS_openat, AT_FDCWD, path, flags, mode);
}

static BanyanStamp picture_new (const char *name, int width, int height, gboolean deep);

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

  return banyan_thumb_hold (file, stamps[i], SIDE, FALSE, came, NULL);
}

/* As it is after a change. */
static BanyanStamp
later (BanyanStamp stamp)
{
  stamp.modified++;
  return stamp;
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

static gboolean
wait_over (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static void wait_msec (guint msec);

/* For one place: how large it has come, and that nothing of it stays. */
static void
test_once (void)
{
  static const struct
  {
    const char *name;
    int pixels, width;
    gboolean whole;
  } places[] = { { "large.jpg", 900, 900, FALSE }, { "large.jpg", 1000, 1000, FALSE }, { "large.jpg", 1010, 1000, TRUE }, { "square.jpg", 900, 900, FALSE }, { "small.jpg", 900, 100, TRUE } };

  for (guint i = 0; i < G_N_ELEMENTS (places); i++)
    {
      g_autoptr (GFile) file = g_file_new_build_filename (dir, places[i].name, NULL);
      BanyanStamp stamp = i < 3 ? large_stamp : i == 3 ? square_stamp : small_stamp;
      BanyanThumb *thumb, *other;
      GdkTexture *texture;
      GWeakRef there;

      n_came = 0;
      thumb = banyan_thumb_hold_once (file, stamp, places[i].pixels, came, NULL);
      other = banyan_thumb_hold_once (file, stamp, places[i].pixels, came, NULL);
      g_assert_false (banyan_thumb_is_over (thumb));
      until_come (2);
      texture = banyan_thumb_get_texture (thumb);
      g_assert_true (banyan_thumb_is_over (thumb) && texture != NULL && texture == banyan_thumb_get_texture (other));
      g_assert_cmpint (gdk_texture_get_width (texture), ==, places[i].width);
      g_assert_true (banyan_thumb_is_whole (texture) == places[i].whole);
      g_weak_ref_init (&there, texture);
      banyan_thumb_let_go (thumb);
      g_assert_true (banyan_thumb_get_texture (other) == texture);
      banyan_thumb_let_go (other);
      texture = g_weak_ref_get (&there);
      g_assert_null (texture);
      g_weak_ref_clear (&there);
    }
}

/* There is none: whoever asked is told that as well. */
static void
test_once_none (void)
{
  g_autoptr (GFile) file = g_file_new_build_filename (dir, "none.jpg", NULL);
  BanyanThumb *thumb;

  n_came = 0;
  thumb = banyan_thumb_hold_once (file, large_stamp, 900, came, NULL);
  until_come (1);
  g_assert_true (banyan_thumb_is_over (thumb));
  g_assert_null (banyan_thumb_get_texture (thumb));
  banyan_thumb_let_go (thumb);
}

/* Pictures for one place count beside the thumbnails, up to a limit of their own for all together: beyond it one is told that there
 * is no room, and has it when others have gone. The thumbnails get no more than before for that. */
static void
test_once_room (void)
{
  g_autoptr (GFile) file = g_file_new_build_filename (dir, "square.jpg", NULL);
  BanyanThumb *thumbs[132], *some[6];

  n_came = 0;
  for (guint i = 0; i < 116; i++)
    thumbs[i] = hold (i);
  until_come (116);
  /* 29 MiB; and 3.5 or more each. */
  n_came = 0;
  for (guint i = 0; i < 5; i++)
    {
      some[i] = banyan_thumb_hold_once (file, square_stamp, 960 + (int) i, came, NULL);
      until_come ((int) i + 1);
      g_assert_nonnull (banyan_thumb_get_texture (some[i]));
    }
  some[5] = banyan_thumb_hold_once (file, square_stamp, 990, came, NULL);
  until_come (6);
  g_assert_true (banyan_thumb_is_over (some[5]));
  g_assert_null (banyan_thumb_get_texture (some[5]));
  banyan_thumb_let_go (some[5]);
  for (guint i = 1; i < 5; i++)
    banyan_thumb_let_go (some[i]);
  some[5] = banyan_thumb_hold_once (file, square_stamp, 990, came, NULL);
  until_come (7);
  g_assert_nonnull (banyan_thumb_get_texture (some[5]));
  /* With seven of the 48 taken by those there is room for all 32 of the thumbnails, and for no more. */
  n_came = 0;
  for (guint i = 116; i < 132; i++)
    thumbs[i] = hold (i);
  until_come (12);
  wait_msec (300);
  g_assert_cmpint (n_came, ==, 12);
  for (guint i = 0; i < 132; i++)
    banyan_thumb_let_go (thumbs[i]);
  banyan_thumb_let_go (some[0]);
  banyan_thumb_let_go (some[5]);
  banyan_thumbs_forget ();
}

/* Thumbnails that found no room beside a picture for one place come when that has gone. */
static void
test_once_gives_way (void)
{
  g_autoptr (GFile) file = g_file_new_build_filename (dir, "square.jpg", NULL);
  BanyanThumb *thumbs[128], *some[5];

  n_came = 0;
  for (guint i = 0; i < 5; i++)
    some[i] = banyan_thumb_hold_once (file, square_stamp, 960 + (int) i, came, NULL);
  until_come (5);
  n_came = 0;
  for (guint i = 0; i < 128; i++)
    thumbs[i] = hold (i);
  wait_msec (1000);
  g_assert_cmpint (n_came, <, 128);
  for (guint i = 0; i < 5; i++)
    banyan_thumb_let_go (some[i]);
  until_come (128);
  for (guint i = 0; i < 128; i++)
    banyan_thumb_let_go (thumbs[i]);
  banyan_thumbs_forget ();
}

static void
wait_msec (guint msec)
{
  gboolean over = FALSE;

  g_timeout_add (msec, wait_over, &over);
  while (!over)
    g_main_context_iteration (NULL, TRUE);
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
  g_autoptr (GFile) file = file_get (0), next = file_get (1);

  n_came = 0;
  g_assert_null (banyan_thumb_get_texture (one));
  until_come (2);
  texture = banyan_thumb_get_texture (one);
  g_assert_nonnull (texture);
  g_assert_true (banyan_thumb_get_texture (other) == texture);
  g_assert_true (banyan_thumb_is_of (one, file, stamps[0], SIDE));
  g_assert_false (banyan_thumb_is_of (one, file, later (stamps[0]), SIDE));
  g_assert_false (banyan_thumb_is_of (one, file, stamps[0], SIDE / 2));
  g_assert_false (banyan_thumb_is_of (one, next, stamps[0], SIDE));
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
  while (n < 128)
    {
      guint before = n;

      while (n < before + 32)
        {
          thumbs[n] = hold (n);
          n++;
        }
      until_come ((int) n);
      for (guint i = before; i < n; i++)
        look (thumbs[i], i);
    }
  /* There is no room for one more, until one of them goes. */
  thumbs[n] = hold (n);
  wait_msec (300);
  g_assert_null (banyan_thumb_get_texture (thumbs[n]));
  banyan_thumb_let_go (thumbs[0]);
  until_come ((int) n + 1);
  g_assert_nonnull (banyan_thumb_get_texture (thumbs[n]));
  banyan_thumb_let_go (thumbs[n]);
  thumbs[0] = hold (0);
  until_come ((int) n + 2);
  look (thumbs[0], 0);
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

/* All that is in memory, whoever has it. */
static gsize
bytes_shown (BanyanThumb **thumbs, guint n)
{
  g_autoptr (GHashTable) textures = g_hash_table_new (NULL, NULL);
  gsize bytes = 0;

  for (guint i = 0; i < n; i++)
    {
      GdkTexture *texture = banyan_thumb_get_shown (thumbs[i]);

      if (texture != NULL && g_hash_table_add (textures, texture))
        bytes += 4 * (gsize) gdk_texture_get_width (texture) * (gsize) gdk_texture_get_height (texture);
    }
  return bytes;
}

/* Two windows full of small ones are to have large ones: 200 of them would be 50 MiB. Each file has the one or the other,
 * and together they take no more than all may; when some go, large ones come for others. */
static void
test_stand_in (void)
{
  BanyanThumb *thumbs[N_FILES];
  guint large = 0, n = 0;

  n_came = 0;
  for (guint i = 0; i < N_FILES; i++)
    {
      g_autoptr (GFile) file = file_get (i);

      thumbs[i] = banyan_thumb_hold (file, stamps[i], SIDE / 2, FALSE, came, NULL);
    }
  until_come (N_FILES);
  for (guint i = 0; i < N_FILES; i++)
    {
      BanyanThumb *before = thumbs[i];

      thumbs[i] = hold (i);
      g_assert_true (banyan_thumb_stand_in (thumbs[i], before));
      g_assert_nonnull (banyan_thumb_get_shown (thumbs[i]));
    }
  /* 104 of them find room, and those that have none are not told of. */
  until_come (N_FILES + 104);
  wait_msec (300);
  for (guint i = 0; i < N_FILES; i++)
    {
      g_assert_nonnull (banyan_thumb_get_shown (thumbs[i]));
      large += banyan_thumb_get_texture (thumbs[i]) != NULL;
    }
  g_assert_cmpuint (bytes_shown (thumbs, N_FILES), <=, 32 * 1024 * 1024);
  g_assert_cmpuint (bytes_shown (thumbs, N_FILES), >, 31 * 1024 * 1024);
  g_assert_cmpuint (large, ==, 104);
  /* One of the windows is closed. */
  for (guint i = 0; i < N_FILES / 2; i++)
    banyan_thumb_let_go (thumbs[i]);
  for (guint i = N_FILES / 2; i < N_FILES; i++)
    n += banyan_thumb_get_texture (thumbs[i]) != NULL;
  until_come (N_FILES + 104 + N_FILES / 2 - (int) n);
  n = 0;
  for (guint i = N_FILES / 2; i < N_FILES; i++)
    n += banyan_thumb_get_texture (thumbs[i]) != NULL;
  g_assert_cmpuint (n, ==, N_FILES / 2);
  for (guint i = N_FILES / 2; i < N_FILES; i++)
    banyan_thumb_let_go (thumbs[i]);
  banyan_thumbs_forget ();
}

/* Turned to another size and back on the way, what was there first is there still; without one another size is taken that is
 * in memory; and nothing stands in for a file that was changed. */
static void
test_stand_in_twice (void)
{
  g_autoptr (GFile) file = file_get (3);
  BanyanThumb *first = hold (3), *second, *third, *other, *changed;
  GdkTexture *texture;

  n_came = 0;
  until_come (1);
  texture = banyan_thumb_get_texture (first);
  second = banyan_thumb_hold (file, stamps[3], 100, FALSE, came, NULL);
  g_assert_true (banyan_thumb_stand_in (second, first));
  third = banyan_thumb_hold (file, stamps[3], 300, FALSE, came, NULL);
  g_assert_true (banyan_thumb_stand_in (third, second));
  g_assert_true (banyan_thumb_get_shown (third) == texture);
  other = banyan_thumb_hold (file, stamps[3], 100, FALSE, came, NULL);
  g_assert_true (banyan_thumb_stand_in (other, NULL));
  g_assert_true (banyan_thumb_get_shown (other) == texture);
  changed = banyan_thumb_hold (file, later (stamps[3]), SIDE, FALSE, came, NULL);
  g_assert_false (banyan_thumb_stand_in (changed, third));
  g_assert_null (banyan_thumb_get_shown (changed));
  banyan_thumb_let_go (changed);
  banyan_thumb_let_go (other);
  banyan_thumbs_forget ();
}

/* Another file has taken the name of one, changed at the same moment: only its size is another. What there is of the first
 * is none of the second, by whatever way. */
static void
test_alike (void)
{
  g_autoptr (GFile) file = file_get (5);
  BanyanStamp larger = stamps[5];
  BanyanThumb *one = hold (5), *before = hold (5), *other, *another;

  larger.bytes++;
  n_came = 0;
  until_come (2);
  g_assert_nonnull (banyan_thumb_peek (file, stamps[5]));
  g_assert_null (banyan_thumb_peek (file, larger));
  g_assert_false (banyan_thumb_is_of (one, file, larger, SIDE));
  other = banyan_thumb_hold (file, larger, SIDE, FALSE, came, NULL);
  g_assert_null (banyan_thumb_get_texture (other));
  g_assert_false (banyan_thumb_stand_in (other, before));
  another = banyan_thumb_hold (file, larger, SIDE / 2, FALSE, came, NULL);
  g_assert_false (banyan_thumb_stand_in (another, NULL));
  banyan_thumb_let_go (another);
  banyan_thumb_let_go (other);
  banyan_thumb_let_go (one);
  banyan_thumbs_forget ();
}

/* One of 16 bits is kept with 8: what is counted is what it takes. */
static void
test_deep (void)
{
  g_autoptr (GFile) file = g_file_new_build_filename (dir, "deep.jpg", NULL);
  BanyanThumb *thumb = banyan_thumb_hold (file, deep_stamp, 128, FALSE, came, NULL);

  n_came = 0;
  until_come (1);
  g_assert_cmpint (gdk_texture_get_width (banyan_thumb_get_texture (thumb)), ==, 100);
  g_assert_cmpint (gdk_texture_get_format (banyan_thumb_get_texture (thumb)), ==, GDK_MEMORY_DEFAULT);
  banyan_thumb_let_go (thumb);
  banyan_thumbs_forget ();
}

/* A window full of them, asked for before the first has come. */
static void
test_at_once (void)
{
  BanyanThumb *thumbs[N_FILES];
  guint n = 0;

  n_came = 0;
  for (guint i = 0; i < N_FILES; i++)
    g_assert_nonnull (thumbs[i] = hold (i));
  until_come (128);
  for (int turn = 0; turn < 200; turn++)
    {
      g_usleep (2000);
      g_main_context_iteration (NULL, FALSE);
    }
  for (guint i = 0; i < N_FILES; i++)
    n += banyan_thumb_get_texture (thumbs[i]) != NULL;
  g_assert_cmpuint (n, ==, 128);
  for (guint i = 0; i < N_FILES; i++)
    banyan_thumb_let_go (thumbs[i]);
  banyan_thumbs_forget ();
}

/* Of the file "large.jpg" there is a thumbnail of 1000 by 750 and no other, of "square.jpg" one of 1000 by 1000. */
static void
check_size (gboolean square, int pixels, int width, int height)
{
  g_autoptr (GFile) file = g_file_new_build_filename (dir, square ? "square.jpg" : "large.jpg", NULL);
  BanyanStamp its = square ? square_stamp : large_stamp;
  BanyanThumb *thumb = banyan_thumb_hold (file, its, pixels, FALSE, came, NULL);
  GdkTexture *texture;
  g_autofree guint32 *data = g_new0 (guint32, 1000 * 1000);

  n_came = 0;
  until_come (1);
  texture = banyan_thumb_get_texture (thumb);
  g_assert_cmpint (gdk_texture_get_width (texture), ==, width);
  g_assert_cmpint (gdk_texture_get_height (texture), ==, height);
  /* The picture is one colour, to its very corners. */
  gdk_texture_download (texture, (guchar *) data, (gsize) width * 4);
  g_assert_cmphex (data[0], ==, 0xff336699);
  g_assert_cmphex (data[width * height / 2 + width / 2], ==, 0xff336699);
  g_assert_cmphex (data[width * height - 1], ==, 0xff336699);
  g_assert_true (banyan_thumb_is_of (thumb, file, its, pixels));
  banyan_thumb_let_go (thumb);
  banyan_thumbs_forget ();
}

static void
test_size (void)
{
  check_size (FALSE, 100, 128, 96);
  check_size (FALSE, 256, 256, 192);
  /* Beyond the usual ones, in steps of 64. */
  check_size (FALSE, 257, 320, 240);
  check_size (FALSE, 330, 384, 288);
  check_size (FALSE, 5000, 1000, 750);
  /* No picture takes more than one of the usual shape: its place is not as high as it is wide. */
  check_size (TRUE, 256, 256, 256);
  check_size (TRUE, 330, 333, 333);
}

/* How large the thumbnail is drawn in a place of 600 by 400. */
static void
check_place (const char *name, BanyanStamp its, int pixels, int width, int height)
{
  g_autoptr (GFile) file = g_file_new_build_filename (dir, name, NULL);
  BanyanThumb *thumb = banyan_thumb_hold (file, its, pixels, FALSE, came, NULL);
  graphene_rect_t place;

  n_came = 0;
  until_come (1);
  banyan_thumb_place (banyan_thumb_get_texture (thumb), &GRAPHENE_RECT_INIT (0, 0, 600, 400), &place);
  g_assert_cmpfloat (place.size.width, ==, width);
  g_assert_cmpfloat (place.size.height, ==, height);
  banyan_thumb_let_go (thumb);
  banyan_thumbs_forget ();
}

/* One that was made for a smaller place fills a larger one, until a better one comes; a small picture stays small. */
static void
test_place (void)
{
  check_place ("large.jpg", large_stamp, 128, 533, 400);
  check_place ("large.jpg", large_stamp, 330, 533, 400);
  check_place ("square.jpg", square_stamp, 330, 400, 400);
  check_place ("large.jpg", large_stamp, 1024, 533, 400);
  check_place ("0.jpg", stamps[0], SIDE, 400, 400);
  check_place ("small.jpg", small_stamp, 128, 100, 75);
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

/* What is asked for before all others does not wait until nothing new comes into sight, though it was in sight before. */
static void
test_first (void)
{
  BanyanThumb *others[60], *first = NULL;
  guint n = 0;

  n_came = 0;
  while (n < G_N_ELEMENTS (others) && (first == NULL || banyan_thumb_get_texture (first) == NULL))
    {
      others[n] = hold (n);
      if (n++ == 0)
        {
          g_autoptr (GFile) file = file_get (0);

          first = banyan_thumb_hold (file, stamps[0], SIDE, TRUE, came, NULL);
        }
      for (int turn = 0; turn < 10; turn++)
        {
          g_usleep (2000);
          g_main_context_iteration (NULL, FALSE);
        }
    }
  g_assert_nonnull (banyan_thumb_get_texture (first));
  /* Both of the same file, and nobody else. */
  g_assert_cmpint (n_came, ==, 2);
  banyan_thumb_let_go (first);
  while (n > 0)
    banyan_thumb_let_go (others[--n]);
  banyan_thumbs_forget ();
}

/* A file on the disk of another computer is in sight when the settings begin to want its thumbnail: it comes without anybody
 * asking for it once more. */
static void
test_where (void)
{
  g_autofree char *list = g_build_filename (dir, "mounts", NULL), *disk = g_build_filename (dir, "remote", NULL);
  g_autoptr (GFile) far_file = g_file_new_build_filename (disk, "far.jpg", NULL);
  BanyanStamp far_stamp;
  BanyanThumb *thumb;

  g_assert_cmpint (g_mkdir (disk, 0700), ==, 0);
  far_stamp = picture_new ("remote/far.jpg", 100, 75, FALSE);
  mounts = list;
  g_assert_true (g_file_set_contents (list, "23 22 0:999 / /far rw - nfs4 host:/far rw\n", -1, NULL));
  banyan_thumbs_set_where (BANYAN_THUMBS_LOCAL);
  n_came = 0;
  thumb = banyan_thumb_hold (far_file, far_stamp, SIDE, FALSE, came, NULL);
  wait_msec (400);
  g_assert_cmpint (n_came, ==, 0);
  g_assert_null (banyan_thumb_get_shown (thumb));
  banyan_thumbs_set_where (BANYAN_THUMBS_ALWAYS);
  until_come (1);
  g_assert_nonnull (banyan_thumb_get_shown (thumb));
  banyan_thumb_let_go (thumb);
  banyan_thumbs_forget ();
  mounts = NULL;
}

static void
test_never (void)
{
  g_autoptr (GFile) file = file_get (1);
  BanyanThumb *thumb;

  n_came = 0;
  thumb = hold (1);
  until_come (1);
  g_assert_true (banyan_thumb_peek (file, stamps[1]) == banyan_thumb_get_texture (thumb));
  g_assert_null (banyan_thumb_peek (file, later (stamps[1])));
  banyan_thumbs_set_where (BANYAN_THUMBS_NEVER);
  g_assert_null (hold (1));
  g_assert_null (banyan_thumb_peek (file, stamps[1]));
  /* Whoever has one lets go of it. */
  g_assert_false (banyan_thumb_is_of (thumb, file, stamps[1], SIDE));
  banyan_thumb_let_go (thumb);
  banyan_thumbs_forget ();
  banyan_thumbs_set_where (BANYAN_THUMBS_ALWAYS);
  n_came = 0;
  thumb = hold (1);
  until_come (1);
  banyan_thumb_let_go (thumb);
  banyan_thumbs_forget ();
}

/* When it was changed. */
static BanyanStamp
file_new (GFile *file)
{
  struct stat its;

  g_assert_true (g_file_set_contents (g_file_peek_path (file), "x", 1, NULL));
  g_assert_cmpint (g_stat (g_file_peek_path (file), &its), ==, 0);
  return (BanyanStamp) { (gint64) its.st_mtim.tv_sec * G_USEC_PER_SEC + its.st_mtim.tv_nsec / 1000, its.st_size };
}

/* DEEP: with 16 bits for a colour. */
static BanyanStamp
picture_new (const char *name, int width, int height, gboolean deep)
{
  g_autoptr (GFile) file = g_file_new_build_filename (dir, name, NULL);
  BanyanStamp its = file_new (file);
  g_autofree char *uri = g_file_get_uri (file);
  gsize wide = (gsize) width * (deep ? 8 : 4);
  guint32 *pixels = g_malloc (wide * (gsize) height);
  g_autoptr (GBytes) bytes = NULL, png = NULL;
  g_autoptr (GdkTexture) texture = NULL;

  for (gsize i = 0; i < wide * (gsize) height / 4; i++)
    pixels[i] = 0xff336699;
  bytes = g_bytes_new_take (pixels, wide * (gsize) height);
  texture = gdk_memory_texture_new (width, height, deep ? GDK_MEMORY_R16G16B16A16 : GDK_MEMORY_DEFAULT, bytes, wide);
  png = gdk_texture_save_to_png_bytes (texture);
  g_assert_true (banyan_thumb_write (uri, its, BANYAN_THUMB_XX_LARGE, png, NULL));
  return its;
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

      stamps[i] = file_new (file);
      g_assert_true (banyan_thumb_write (uri, stamps[i], BANYAN_THUMB_LARGE, png, NULL));
      g_weak_ref_init (&seen[i], NULL);
    }
  large_stamp = picture_new ("large.jpg", 1000, 750, FALSE);
  square_stamp = picture_new ("square.jpg", 1000, 1000, FALSE);
  small_stamp = picture_new ("small.jpg", 100, 75, FALSE);
  deep_stamp = picture_new ("deep.jpg", 100, 75, TRUE);
  g_test_add_func ("/thumbs/shared", test_shared);
  g_test_add_func ("/thumbs/limits", test_limits);
  g_test_add_func ("/thumbs/at-once", test_at_once);
  g_test_add_func ("/thumbs/stand-in", test_stand_in);
  g_test_add_func ("/thumbs/stand-in-twice", test_stand_in_twice);
  g_test_add_func ("/thumbs/alike", test_alike);
  g_test_add_func ("/thumbs/deep", test_deep);
  g_test_add_func ("/thumbs/size", test_size);
  g_test_add_func ("/thumbs/place", test_place);
  g_test_add_func ("/thumbs/passing", test_passing);
  g_test_add_func ("/thumbs/first", test_first);
  g_test_add_func ("/thumbs/once", test_once);
  g_test_add_func ("/thumbs/once-none", test_once_none);
  g_test_add_func ("/thumbs/once-room", test_once_room);
  g_test_add_func ("/thumbs/once-gives-way", test_once_gives_way);
  g_test_add_func ("/thumbs/where", test_where);
  g_test_add_func ("/thumbs/never", test_never);
  status = g_test_run ();
  banyan_thumbs_finish ();
  clean = g_strdup_printf ("rm -rf '%s'", dir);
  if (system (clean) != 0)
    g_printerr ("test-thumbs: %s is left\n", dir);
  return status;
}
