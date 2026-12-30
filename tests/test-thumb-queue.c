/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Who makes thumbnails and when (docs/interface.md, "Thumbnails"), with a thumbnailer that does as the file says
 * (fake-thumbnailer.sh) and a bwrap that notes what it is asked for (fake-bwrap/bwrap): each file once, what is
 * wanted and no more, never too many at a time; a thumbnailer that crashes, hangs or writes nonsense costs its own
 * file its thumbnail and nothing else; nothing of it is left behind. A disk of the net is made by this program's own
 * stat() and open(), which are called in place of libc's: a folder "remote" with a number of its own, and a list of
 * what is mounted that has it.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <utime.h>

#include <glib/gstdio.h>

#include "banyan-thumb-queue.h"
#include "png-parts.h"

static char *top, *log_path, *files, *temporary;
static BanyanThumbQueue *queue;

static char *mounts; /* what is read instead of the kernel's list */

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

/* The side the last picture was to be handed out with. */
static int decoded_side;

typedef struct
{
  BanyanThumbAsk *ask;
  int told;
  gboolean has_thumb;
} Wait;

static GObject *
decode (GBytes *png, int side, gboolean once)
{
  g_atomic_int_set (&decoded_side, side);
  return g_object_new (G_TYPE_OBJECT, NULL);
}

static void
told (GObject *thumb, gpointer data)
{
  Wait *wait = data;

  wait->ask = NULL;
  wait->told++;
  wait->has_thumb = thumb != NULL;
}

/* A file that says WHAT, changed so many SECONDS ago. */
static GFile *
file_new (const char *name, const char *what, int seconds)
{
  g_autofree char *path = g_build_filename (files, name, NULL);
  struct utimbuf times;

  g_assert_true (g_file_set_contents (path, what, -1, NULL));
  times.actime = times.modtime = time (NULL) - seconds;
  g_assert_cmpint (utime (path, &times), ==, 0);
  return g_file_new_for_path (path);
}

static void
ask (Wait *wait, GFile *file, gboolean first)
{
  wait->told = 0;
  wait->ask = banyan_thumb_queue_ask (queue, file, 256, first, told, wait);
}

static void
ask_once (Wait *wait, GFile *file, int side)
{
  wait->told = 0;
  wait->ask = banyan_thumb_queue_ask_once (queue, file, side, told, wait);
}

static gboolean
too_late (gpointer data)
{
  g_error ("nobody was told within 10 s");
}

/* What a program has made is never in the folder for temporary files, where some of it might stay: not in the end, and not
 * while it runs. */
static void
nothing_temporary (void)
{
  g_autoptr (GDir) dir = g_dir_open (temporary, 0, NULL);

  g_assert_cmpstr (g_dir_read_name (dir), ==, NULL);
}

static void
until_told (Wait *waits, guint n)
{
  guint id = g_timeout_add_seconds (10, too_late, NULL);

  for (guint i = 0; i < n; i++)
    while (waits[i].told == 0)
      {
        g_main_context_iteration (NULL, TRUE);
        nothing_temporary ();
      }
  g_source_remove (id);
}

static gboolean
has_thumb (GFile *file)
{
  Wait wait;

  ask (&wait, file, FALSE);
  until_told (&wait, 1);
  g_assert_cmpint (wait.told, ==, 1);
  return wait.has_thumb;
}

static gboolean
has_picture (GFile *file, int side)
{
  Wait wait;

  ask_once (&wait, file, side);
  until_told (&wait, 1);
  return wait.has_thumb;
}

static char *
log_dup (void)
{
  char *text = NULL;

  if (!g_file_get_contents (log_path, &text, NULL, NULL))
    return g_strdup ("");
  return text;
}

static guint
n_lines (const char *begin)
{
  g_autofree char *text = log_dup ();
  g_auto (GStrv) lines = g_strsplit (text, "\n", -1);
  guint n = 0;

  for (guint i = 0; lines[i] != NULL; i++)
    n += g_str_has_prefix (lines[i], begin);
  return n;
}

static void
begin (void)
{
  g_unlink (log_path);
  queue = banyan_thumb_queue_new (decode);
}

static void
end (void)
{
  g_assert_finalize_object (g_steal_pointer (&queue));
  nothing_temporary ();
}

static void
test_made (void)
{
  g_autoptr (GFile) file = file_new ("one.jpg", "good one", 60);
  g_autofree char *uri = g_file_get_uri (file);
  g_autofree char *kept = banyan_thumb_path (uri, BANYAN_THUMB_LARGE);
  g_autofree char *text = NULL;

  g_assert_true (has_thumb (file));
  g_assert_true (g_file_test (kept, G_FILE_TEST_EXISTS));
  g_assert_true (has_thumb (file));
  g_assert_cmpuint (n_lines ("run"), ==, 1);
  text = log_dup ();
  /* What the program is told of the file: not its name. */
  g_assert_nonnull (strstr (text, " /run/thumb/file.jpg /run/thumb/made/thumb.png 256\n"));
  g_assert_nonnull (strstr (text, "begin one 256\n"));
}

/* Neither memory nor the disk is all for one picture. */
static void
test_limits (void)
{
  g_autoptr (GFile) file = file_new ("limits.jpg", "limits limits", 60);

  g_assert_true (has_thumb (file));
#ifndef __SANITIZE_ADDRESS__
  g_assert_cmpuint (n_lines ("limit data size 1342177280"), ==, 1);
#endif
  g_assert_cmpuint (n_lines ("limit file size 671088640"), ==, 1);
  /* A film takes many addresses, and little of what is behind them. */
  g_assert_cmpuint (n_lines ("limit address space unlimited"), ==, 1);
  g_assert_cmpuint (n_lines ("limit core file size 0"), ==, 1);
}

static void
test_changed (void)
{
  g_autoptr (GFile) file = file_new ("again.jpg", "good first", 60);

  g_assert_true (has_thumb (file));
  g_object_unref (file_new ("again.jpg", "good second", 30));
  g_assert_true (has_thumb (file));
  g_assert_cmpuint (n_lines ("begin second"), ==, 1);
}

static void
test_together (void)
{
  g_autoptr (GFile) file = file_new ("both.jpg", "slow both", 60);
  Wait waits[3];

  for (guint i = 0; i < 3; i++)
    ask (&waits[i], file, FALSE);
  banyan_thumb_ask_drop (waits[1].ask);
  until_told (&waits[0], 1);
  until_told (&waits[2], 1);
  g_assert_true (waits[0].has_thumb && waits[2].has_thumb);
  g_assert_cmpint (waits[1].told, ==, 0);
  g_assert_cmpuint (n_lines ("run"), ==, 1);
}

/* What is not wanted any more before its turn is not made; never more at a time than half the processors, and 4. */
static void
test_many (void)
{
  Wait waits[16];
  g_autofree char *text = NULL;
  g_auto (GStrv) lines = NULL;
  int now = 0, most = 0, may = CLAMP ((int) g_get_num_processors () / 2, 1, 4);

  for (guint i = 0; i < 16; i++)
    {
      g_autofree char *name = g_strdup_printf ("many%u.jpg", i);
      g_autofree char *what = g_strdup_printf ("slow m%u", i);
      g_autoptr (GFile) file = file_new (name, what, 60);

      ask (&waits[i], file, FALSE);
    }
  until_told (waits, 1);
  for (guint i = 10; i < 16; i++)
    banyan_thumb_ask_drop (waits[i].ask);
  until_told (waits, 10);
  g_assert_cmpuint (n_lines ("run"), ==, 10);
  text = log_dup ();
  lines = g_strsplit (text, "\n", -1);
  for (guint i = 0; lines[i] != NULL; i++)
    {
      now += g_str_has_prefix (lines[i], "begin") - g_str_has_prefix (lines[i], "end");
      most = MAX (most, now);
    }
  g_assert_cmpint (most, ==, may);
}

/* What the user looks at just now goes before the rest. */
static void
test_first (void)
{
  Wait waits[8];
  g_autofree char *text = NULL;

  for (guint i = 0; i < 8; i++)
    {
      g_autofree char *name = g_strdup_printf ("turn%u.jpg", i);
      g_autofree char *what = g_strdup_printf ("slow t%u", i);
      g_autoptr (GFile) file = file_new (name, what, 60);

      ask (&waits[i], file, i == 7);
      /* So that all of them wait for the thumbnailer by then. */
      for (int turn = 0; turn < 20; turn++)
        {
          g_usleep (1000);
          while (g_main_context_iteration (NULL, FALSE))
            ;
        }
    }
  until_told (waits, 8);
  text = log_dup ();
  /* With a queue there is one to go before. */
  g_assert_cmpint (strstr (text, "begin t7") - text, <, strstr (text, "begin t6") - text);
}

/* Each costs its own file the thumbnail, and is not tried again until the file is changed. */
static void
test_bad (void)
{
  static const char *const bad[] = { "crash", "nothing", "garbage", "big", "hang", "pipe", "folder", "litterhang", "flood", "trickle", "late" };
  g_autoptr (GFile) good = file_new ("fine.jpg", "good fine", 60);

  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      g_autofree char *name = g_strconcat (bad[i], ".jpg", NULL);
      g_autofree char *line = g_strconcat ("begin ", bad[i], NULL);
      g_autofree char *what = g_strdup_printf ("%s %s", bad[i], bad[i]);
      g_autofree char *better = g_strdup_printf ("good %s", bad[i]);
      g_autoptr (GFile) file = file_new (name, what, 60);

      g_assert_false (has_thumb (file));
      g_assert_false (has_thumb (file));
      g_assert_cmpuint (n_lines (line), ==, 1);
      g_object_unref (file_new (name, better, 30));
      g_assert_true (has_thumb (file));
    }
  g_assert_true (has_thumb (good));
}

/* It may have been the fault of something else: once that is over the file has its thumbnail, if not at once. */
static void
test_again (void)
{
  g_autoptr (GFile) file = file_new ("again.jpg", "good again", 60);
  g_autofree char *png = g_strdup (g_getenv ("FAKE_PNG"));

  g_setenv ("FAKE_PNG", "/none", TRUE);
  g_assert_false (has_thumb (file));
  g_setenv ("FAKE_PNG", png, TRUE);
  g_assert_false (has_thumb (file));
  g_assert_cmpuint (n_lines ("run"), ==, 1);
  g_usleep (3 * G_USEC_PER_SEC);
  g_assert_true (has_thumb (file));
}

/* A time that does not fit in microseconds; not every file system keeps it. */
static void
test_far (void)
{
  g_autoptr (GFile) file = file_new ("far.jpg", "good far", 60);
  struct timespec times[2] = { { 0, UTIME_OMIT }, { G_GINT64_CONSTANT (9000000000000000), 0 } };
  struct stat its;

  if (utimensat (AT_FDCWD, g_file_peek_path (file), times, 0) != 0 || fstatat (AT_FDCWD, g_file_peek_path (file), &its, 0) != 0
      || its.st_mtim.tv_sec != times[1].tv_sec)
    {
      g_test_skip ("the file system keeps no such time");
      return;
    }
  g_assert_true (has_thumb (file));
}

/* What it writes beside the thumbnail goes with the folder: end() looks. */
static void
test_litter (void)
{
  g_autoptr (GFile) file = file_new ("litter.jpg", "litter litter", 60), shut = file_new ("shut.jpg", "shut shut", 60);

  g_assert_true (has_thumb (file));
  g_assert_true (has_thumb (shut));
}

static void
test_nobody (void)
{
  g_autoptr (GFile) text = file_new ("notes.txt", "good text", 60);
  g_autoptr (GFile) empty = file_new ("empty.jpg", "", 60);
  g_autoptr (GFile) none = g_file_get_child (text, "none.jpg");
  g_autoptr (GFile) folder = g_file_new_for_path (files);
  g_autofree char *cached = g_build_filename (g_get_user_cache_dir (), "thumbnails", "large", "0.jpg", NULL);
  g_autofree char *dir = g_path_get_dirname (cached), *way = NULL;
  g_autoptr (GFile) thumbnail = g_file_new_for_path (cached);
  struct utimbuf times = { 1, 1 };

  g_assert_false (has_thumb (text));
  g_assert_false (has_thumb (empty));
  g_assert_false (has_thumb (none));
  g_assert_false (has_thumb (folder));
  g_assert_cmpint (g_mkdir_with_parents (dir, 0700), ==, 0);
  g_assert_true (g_file_set_contents (cached, "good cached", -1, NULL));
  g_assert_cmpint (utime (cached, &times), ==, 0);
  g_assert_false (has_thumb (thumbnail));
  /* Nor by another way there. */
  way = g_build_filename (files, "way", NULL);
  g_assert_cmpint (symlink (dir, way), ==, 0);
  g_object_unref (thumbnail);
  thumbnail = g_file_new_build_filename (way, "0.jpg", NULL);
  g_assert_false (has_thumb (thumbnail));
  g_unlink (way);
  g_unlink (cached);
  g_assert_cmpuint (n_lines ("run"), ==, 0);
}

static void
test_where (void)
{
  g_autofree char *dir = g_build_filename (files, "remote", NULL);
  g_autoptr (GFile) file = NULL, here = file_new ("here.jpg", "good here", 60);

  g_assert_cmpint (g_mkdir (dir, 0700), ==, 0);
  file = file_new ("remote/there.jpg", "good there", 60);
  mounts = g_build_filename (top, "mounts", NULL);
  g_assert_true (g_file_set_contents (mounts, "22 1 0:998 / / rw shared:1 - ext4 /dev/x rw\n"
                                              "23 22 0:999 / /far rw,noatime shared:2 master:1 - nfs4 host:/far rw\n", -1, NULL));
  /* GIO knows that the first time only. */
  g_assert_false (has_thumb (file));
  g_assert_false (has_thumb (file));
  g_assert_cmpuint (n_lines ("run"), ==, 0);
  banyan_thumb_queue_set_where (queue, BANYAN_THUMBS_NEVER);
  g_assert_false (has_thumb (here));
  g_assert_cmpuint (n_lines ("run"), ==, 0);
  banyan_thumb_queue_set_where (queue, BANYAN_THUMBS_ALWAYS);
  g_assert_true (has_thumb (file));
  g_assert_true (has_thumb (here));
  /* Other kinds of them. */
  banyan_thumb_queue_set_where (queue, BANYAN_THUMBS_LOCAL);
  g_assert_true (g_file_set_contents (mounts, "23 22 0:999 / /far rw - fuse.gcsfuse bucket rw\n", -1, NULL));
  g_object_unref (file);
  file = file_new ("remote/another.jpg", "good another", 60);
  g_assert_false (has_thumb (file));
  /* A disk of the computer that comes by the same way. */
  g_assert_true (g_file_set_contents (mounts, "23 22 0:999 / /near rw - fuseblk /dev/y rw\n", -1, NULL));
  g_assert_true (has_thumb (file));
  g_clear_pointer (&mounts, g_free);
}

static void
test_no_sandbox (void)
{
  g_autoptr (GFile) file = file_new ("bare.jpg", "good bare", 60);
  g_autofree char *path = g_strdup (g_getenv ("PATH"));

  g_setenv ("PATH", files, TRUE);
  g_assert_false (has_thumb (file));
  g_setenv ("PATH", path, TRUE);
  /* That was no fault of the file. */
  g_assert_true (has_thumb (file));
}

/* A file that is being written is left alone until it has rested. */
static void
test_rest (void)
{
  g_autoptr (GFile) file = file_new ("young.jpg", "good young", 0);
  gint64 began = g_get_monotonic_time ();

  g_assert_true (has_thumb (file));
  g_assert_cmpint (g_get_monotonic_time () - began, >, 900 * 1000);
  g_assert_cmpuint (n_lines ("run"), ==, 1);
}

/* Changed while its thumbnail is made: that one is of a file that is no more. */
static void
test_changed_meanwhile (void)
{
  g_autoptr (GFile) file = file_new ("meanwhile.jpg", "slow before", 60);
  Wait wait;

  ask (&wait, file, FALSE);
  while (n_lines ("begin before") == 0)
    g_main_context_iteration (NULL, FALSE);
  g_object_unref (file_new ("meanwhile.jpg", "good after", 30));
  until_told (&wait, 1);
  g_assert_true (wait.has_thumb);
  g_assert_cmpuint (n_lines ("begin after"), ==, 1);
  g_assert_true (has_thumb (file));
  g_assert_cmpuint (n_lines ("run"), ==, 2);
}

/* Another file that says WHAT takes the place of FILE, changed at the same moment, as those of an archive may be. */
static void
file_replace (GFile *file, const char *what)
{
  g_autoptr (GFile) other = file_new ("other.jpg", what, 60);
  struct stat its;
  struct timespec times[2];

  g_assert_cmpint (fstatat (AT_FDCWD, g_file_peek_path (file), &its, 0), ==, 0);
  times[0] = times[1] = its.st_mtim;
  g_assert_cmpint (utimensat (AT_FDCWD, g_file_peek_path (other), times, 0), ==, 0);
  g_assert_cmpint (g_rename (g_file_peek_path (other), g_file_peek_path (file)), ==, 0);
}

/* The time does not tell them apart, but the size does: neither is one's thumbnail that of the other, nor its failure. */
static void
test_replaced (void)
{
  g_autoptr (GFile) file = file_new ("replaced.jpg", "slow early", 60), bad = file_new ("replaced-bad.jpg", "crash bad", 60);
  Wait wait;

  ask (&wait, file, FALSE);
  while (n_lines ("begin early") == 0)
    g_main_context_iteration (NULL, FALSE);
  file_replace (file, "good much-later");
  until_told (&wait, 1);
  g_assert_true (wait.has_thumb);
  g_assert_cmpuint (n_lines ("begin much-later"), ==, 1);
  g_assert_false (has_thumb (bad));
  file_replace (bad, "good better-by-far");
  g_assert_true (has_thumb (bad));
}

/* Banyan itself has stood still, longer than a program may take: what that has made meanwhile is not thrown away. */
static void
test_stood_still (void)
{
  g_autoptr (GFile) file = file_new ("still.jpg", "slow still", 60);
  Wait wait;

  ask (&wait, file, FALSE);
  while (n_lines ("begin still") == 0)
    g_main_context_iteration (NULL, FALSE);
  g_usleep (1500 * 1000);
  until_told (&wait, 1);
  g_assert_true (wait.has_thumb);
}

/* A dead one that nobody has waited for, as in a container without init, does not run. */
static gboolean
runs (pid_t pid)
{
  g_autofree char *path = g_strdup_printf ("/proc/%d/stat", (int) pid), *text = NULL;

  return g_file_get_contents (path, &text, NULL, NULL) && strstr (text, ") Z ") == NULL;
}

/* The program goes with whoever asked for it. */
static void
test_left (void)
{
  g_autoptr (GFile) file = file_new ("left.jpg", "hang left", 60);
  g_autoptr (GFile) waiting = file_new ("waiting.jpg", "good waiting", 0);
  g_autofree char *text = NULL;
  Wait waits[2];
  pid_t pid;

  ask (&waits[0], file, FALSE);
  ask (&waits[1], waiting, FALSE);
  while (n_lines ("pid") == 0)
    g_main_context_iteration (NULL, FALSE);
  g_assert_finalize_object (g_steal_pointer (&queue));
  text = log_dup ();
  pid = (pid_t) atoi (strstr (text, "pid ") + 4);
  g_assert_cmpint (kill (pid, 0), ==, -1);
  /* And what that has begun, which a real sandbox takes along only once it stands. */
  pid = (pid_t) atoi (strstr (text, "own ") + 4);
  for (int turn = 0; turn < 100 && runs (pid); turn++)
    g_usleep (5000);
  g_assert_false (runs (pid));
  g_assert_cmpint (waits[0].told + waits[1].told, ==, 0);
  /* What was on its way finds nobody. */
  for (int turn = 0; turn < 50; turn++)
    {
      g_usleep (2000);
      while (g_main_context_iteration (NULL, FALSE))
        ;
    }
  g_assert_cmpint (waits[0].told + waits[1].told, ==, 0);
  queue = banyan_thumb_queue_new (decode);
}

/* Nor does anybody read what one gives out by then. */
static void
test_left_reading (void)
{
  static const char *const what[] = { "flood", "trickle" };

  for (guint i = 0; i < 10; i++)
    {
      g_autofree char *name = g_strdup_printf ("leaving%u.jpg", i);
      g_autoptr (GFile) file = file_new (name, what[i % 2], 60);
      guint before = n_lines ("pid");
      Wait wait;

      ask (&wait, file, FALSE);
      while (n_lines ("pid") == before)
        g_main_context_iteration (NULL, FALSE);
      for (guint turn = 0; turn < i * 3; turn++)
        g_main_context_iteration (NULL, FALSE);
      g_assert_finalize_object (g_steal_pointer (&queue));
      g_assert_cmpint (wait.told, ==, 0);
      for (int turn = 0; turn < 20; turn++)
        {
          g_usleep (1000);
          while (g_main_context_iteration (NULL, FALSE))
            ;
        }
      g_assert_cmpint (wait.told, ==, 0);
      queue = banyan_thumb_queue_new (decode);
    }
}

/* For how many sizes there is a thumbnail of FILE. */
static guint
n_kept (GFile *file)
{
  g_autofree char *uri = g_file_get_uri (file);
  guint n = 0;

  for (guint i = 0; i < BANYAN_N_THUMB_SIZES; i++)
    {
      g_autofree char *path = banyan_thumb_path (uri, (BanyanThumbSize) i);

      n += g_file_test (path, G_FILE_TEST_EXISTS);
    }
  return n;
}

/* A picture for one place is of just that size, larger than any thumbnail if need be, and nothing is kept of it. */
static void
test_once (void)
{
  g_autoptr (GFile) file = file_new ("place.jpg", "large place", 60), small = file_new ("small.jpg", "good small", 60);

  g_assert_true (has_picture (file, 2376));
  g_assert_cmpuint (n_lines ("begin place 2376"), ==, 1);
  g_assert_cmpint (g_atomic_int_get (&decoded_side), ==, 2376);
  g_assert_cmpuint (n_kept (file), ==, 0);
  g_assert_true (has_picture (small, 700));
  g_assert_cmpuint (n_lines ("begin small 700"), ==, 1);
  g_assert_cmpuint (n_kept (small), ==, 0);
  /* A thumbnail of no more pixels than are in the place is made as ever, and does for a place as large as that. */
  g_assert_true (has_thumb (small));
  g_assert_cmpuint (n_kept (small), ==, 1);
  g_assert_true (has_picture (small, 200));
  g_assert_cmpuint (n_lines ("begin small"), ==, 2);
}

/* There is one of 1024 pixels: a larger place needs more. */
static void
test_once_beyond (void)
{
  g_autoptr (GFile) file = file_new ("beyond.jpg", "large beyond", 60);
  g_autofree char *uri = g_file_get_uri (file), *png = NULL;
  g_autoptr (GError) error = NULL;
  g_autoptr (GBytes) bytes = NULL;
  gsize length;

  g_assert_true (g_file_get_contents (g_getenv ("FAKE_PNG"), &png, &length, NULL));
  bytes = g_bytes_new (png, length);
  banyan_thumb_write (uri, (BanyanStamp) { (gint64) (time (NULL) - 60) * G_USEC_PER_SEC, (gint64) strlen ("large beyond") },
                      BANYAN_THUMB_XX_LARGE, bytes, &error);
  g_assert_no_error (error);
  g_object_unref (file_new ("beyond.jpg", "large beyond", 60));
  g_assert_true (has_picture (file, 1500));
  g_assert_cmpuint (n_lines ("begin beyond 1500"), ==, 1);
}

/* No program makes thumbnails of such files, but another one has left a small one: better than none, in any place. */
static void
test_left_by_others (void)
{
  g_autoptr (GFile) file = file_new ("paper.pdf", "paper", 60);
  g_autofree char *uri = g_file_get_uri (file), *png = NULL;
  g_autoptr (GBytes) bytes = NULL;
  struct stat its;
  gsize length;

  g_assert_false (has_thumb (file));
  g_assert_true (g_file_get_contents (g_getenv ("FAKE_PNG"), &png, &length, NULL));
  bytes = g_bytes_new (png, length);
  g_assert_cmpint (fstatat (AT_FDCWD, g_file_peek_path (file), &its, 0), ==, 0);
  g_assert_true (banyan_thumb_write (uri, (BanyanStamp) { (gint64) its.st_mtim.tv_sec * G_USEC_PER_SEC, its.st_size }, BANYAN_THUMB_NORMAL, bytes, NULL));
  g_assert_true (has_thumb (file));
  g_assert_true (has_picture (file, 2000));
  g_assert_cmpuint (n_lines ("run"), ==, 0);
}

/* Nobody wants it any more, and it would not be kept: its program goes at once, and is no failure of the file. */
static void
test_once_dropped (void)
{
  g_autoptr (GFile) file = file_new ("passed.jpg", "hang passed", 60);
  g_autofree char *text = NULL;
  Wait wait, again;
  gint64 until;
  pid_t pid;

  ask_once (&wait, file, 2000);
  while (n_lines ("pid") == 0)
    g_main_context_iteration (NULL, FALSE);
  text = log_dup ();
  pid = (pid_t) atoi (strstr (text, "own ") + 4);
  /* From here, for a busy machine may take long to begin it; and sooner than the end of its time, which would kill it too. */
  until = g_get_monotonic_time () + 700 * 1000;
  banyan_thumb_ask_drop (wait.ask);
  /* The user is back before it is gone. */
  ask_once (&again, file, 2000);
  while (runs (pid) && g_get_monotonic_time () < until)
    g_main_context_iteration (NULL, FALSE);
  g_assert_false (runs (pid));
  while (n_lines ("begin passed") < 2)
    g_main_context_iteration (NULL, FALSE);
  banyan_thumb_ask_drop (again.ask);
  g_object_unref (file_new ("passed.jpg", "good passed", 60));
  g_assert_true (has_picture (file, 2000));
  g_assert_cmpint (wait.told + again.told, ==, 0);
}

/* As many as the user goes past: each leaves its place to the next. */
static void
test_once_many (void)
{
  g_autoptr (GFile) last = file_new ("last.jpg", "good last", 60);

  for (guint i = 0; i < 12; i++)
    {
      g_autofree char *name = g_strdup_printf ("past%u.jpg", i);
      g_autoptr (GFile) file = file_new (name, "hang past", 60);
      guint before = n_lines ("begin past");
      Wait wait;

      ask_once (&wait, file, 2000);
      while (n_lines ("begin past") == before)
        g_main_context_iteration (NULL, FALSE);
      banyan_thumb_ask_drop (wait.ask);
    }
  g_assert_true (has_picture (last, 2000));
}

/* That there is no large one says nothing of the thumbnail; the large one is not tried again and again. Without a thumbnail
 * there is no large one either. */
static void
test_once_failed (void)
{
  g_autoptr (GFile) file = file_new ("half.jpg", "small half", 60), bad = file_new ("bad.jpg", "crash bad", 60);

  g_assert_false (has_picture (file, 2000));
  g_assert_false (has_picture (file, 1800));
  g_assert_cmpuint (n_lines ("begin half"), ==, 1);
  /* One of no more pixels than a thumbnail may have is another matter. */
  g_assert_true (has_picture (file, 1024));
  g_assert_cmpuint (n_lines ("begin half"), ==, 2);
  g_assert_true (has_thumb (file));
  g_assert_cmpuint (n_lines ("begin half"), ==, 3);
  g_assert_false (has_thumb (bad));
  g_assert_false (has_picture (bad, 2000));
  g_assert_cmpuint (n_lines ("begin bad"), ==, 1);
}

static void
run (gconstpointer data)
{
  void (*test) (void) = data;

  begin ();
  test ();
  end ();
}

static void
png_write (const char *path, guint32 side)
{
  g_autoptr (GByteArray) png = g_byte_array_new ();

  add_header (png, side, side);
  add_part (png, "IDAT", "x", 1);
  add_part (png, "IEND", NULL, 0);
  g_assert_true (g_file_set_contents (path, (const char *) png->data, (gssize) png->len, NULL));
}

int
main (int argc, char **argv)
{
  const char *tests = g_getenv ("TESTS_DIR");
  g_autofree char *share = NULL, *thumbnailers = NULL, *entry = NULL, *text = NULL, *path = NULL, *png = NULL, *big = NULL,
                  *mime = NULL, *cache = NULL, *data = NULL, *clean = NULL;
  int status;

  if (tests == NULL)
    {
      g_printerr ("test-thumb-queue: TESTS_DIR is to be the folder tests/\n");
      return 2;
    }
  /* Not by g_get_tmp_dir(), which would remember a folder before it is given another one below. */
  top = g_mkdtemp (g_build_filename (g_getenv ("TMPDIR") != NULL ? g_getenv ("TMPDIR") : "/tmp", "banyan-queue.XXXXXX", NULL));
  log_path = g_build_filename (top, "log", NULL);
  files = g_build_filename (top, "files", NULL);
  temporary = g_build_filename (top, "tmp", NULL);
  share = g_build_filename (top, "share", NULL);
  cache = g_build_filename (top, "cache", NULL);
  data = g_build_filename (top, "data", NULL);
  thumbnailers = g_build_filename (share, "thumbnailers", NULL);
  g_mkdir_with_parents (thumbnailers, 0700);
  g_mkdir_with_parents (files, 0700);
  g_mkdir_with_parents (temporary, 0700);
  mime = g_build_filename (share, "mime", NULL);
  g_assert_cmpint (symlink ("/usr/share/mime", mime), ==, 0);
  entry = g_build_filename (thumbnailers, "fake.thumbnailer", NULL);
  text = g_strdup_printf ("[Thumbnailer Entry]\nExec=%s/fake-thumbnailer.sh %%i %%o %%s\nMimeType=image/jpeg;image/png;\n", tests);
  g_assert_true (g_file_set_contents (entry, text, -1, NULL));
  /* One that is not there takes nothing from it, though its name comes first. */
  g_free (entry);
  entry = g_build_filename (thumbnailers, "absent.thumbnailer", NULL);
  g_assert_true (g_file_set_contents (entry, "[Thumbnailer Entry]\nTryExec=/none\nExec=cp %i %o\nMimeType=image/jpeg;\n", -1, NULL));
  png = g_build_filename (top, "fake.png", NULL);
  big = g_strconcat (png, ".big", NULL);
  png_write (png, 200);
  png_write (big, 2000);
  path = g_strdup_printf ("%s/fake-bwrap:%s", tests, g_getenv ("PATH"));
  g_setenv ("PATH", path, TRUE);
  g_setenv ("BWRAP_LOG", log_path, TRUE);
  g_setenv ("FAKE_PNG", png, TRUE);
  g_setenv ("TMPDIR", temporary, TRUE);
  g_setenv ("XDG_CACHE_HOME", cache, TRUE);
  g_setenv ("XDG_DATA_HOME", data, TRUE);
  g_setenv ("XDG_DATA_DIRS", share, TRUE);
  g_test_init (&argc, &argv, NULL);
#define ADD(name, func) g_test_add_data_func ("/thumb-queue/" name, (gconstpointer) func, run)
  ADD ("made", test_made);
  ADD ("limits", test_limits);
  ADD ("changed", test_changed);
  ADD ("together", test_together);
  ADD ("many", test_many);
  ADD ("first", test_first);
  ADD ("bad", test_bad);
  ADD ("again", test_again);
  ADD ("far", test_far);
  ADD ("litter", test_litter);
  ADD ("nobody", test_nobody);
  ADD ("where", test_where);
  ADD ("no-sandbox", test_no_sandbox);
  ADD ("rest", test_rest);
  ADD ("changed-meanwhile", test_changed_meanwhile);
  ADD ("replaced", test_replaced);
  ADD ("stood-still", test_stood_still);
  ADD ("left", test_left);
  ADD ("left-reading", test_left_reading);
  ADD ("once", test_once);
  ADD ("once-beyond", test_once_beyond);
  ADD ("left-by-others", test_left_by_others);
  ADD ("once-dropped", test_once_dropped);
  ADD ("once-many", test_once_many);
  ADD ("once-failed", test_once_failed);
  status = g_test_run ();
  clean = g_strdup_printf ("chmod -R u+rwx '%s'; rm -rf '%s'", top, top);
  if (system (clean) != 0)
    g_printerr ("test-thumb-queue: %s is left\n", top);
  return status;
}
