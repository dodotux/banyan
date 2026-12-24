/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Writing the bookmarks of GTK, a file of the user that other programs share: what is asked for is done to the
 * one line it is about, and whatever goes wrong, the file is the old one or the new one. Another program that
 * writes in between is made by this program's own read() and fsync(), which GLib then calls in place of
 * libc's, a disk that is full and a program that is killed by its own write(), and an owner that cannot be
 * kept by its own fchown().
 *
 * Each check is proven by a needle of its own (docs/shell.md, rule 33).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <glib/gstdio.h>

#include "banyan-bookmarks.h"

/* Written over the bookmarks the first so many times that moment comes; NULL: nobody does. */
static const char *others_text;
static enum { WHILE_WRITTEN, ONCE_READ } others_when;
static int others_times;
static char *others_path;
static gboolean disk_full, killed, owner_lost;
static int n_written; /* files put in place */

static void
other_program (int when)
{
  /* A test may end while a thread still reads: both are looked at once. */
  const char *words = g_atomic_pointer_get (&others_text), *where = g_atomic_pointer_get (&others_path);

  if (words == NULL || where == NULL || others_times <= 0 || when != (int) others_when)
    return;
  others_times--;
  {
    int fd = (int) syscall (SYS_openat, AT_FDCWD, where, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    /* Something else every time. */
    g_autofree char *text = g_strdup_printf ("%s# %d\n", words, others_times);
    ssize_t size = (ssize_t) strlen (text);

    g_assert_cmpint (syscall (SYS_write, fd, text, size), ==, size);
    close (fd);
  }
}

/* What FD is open on, for the files of this test; NULL: something else. */
static char *
ours (int fd)
{
  g_autofree char *link = g_strdup_printf ("/proc/self/fd/%d", fd);
  char *path = g_file_read_link (link, NULL);

  if (path != NULL && strstr (path, "banyan-bookmarks.") == NULL)
    g_clear_pointer (&path, g_free);
  return path;
}

ssize_t
write (int fd, const void *data, size_t size)
{
  g_autofree char *path = disk_full || killed ? ours (fd) : NULL;

  if (path != NULL && killed)
    kill (getpid (), SIGKILL);
  if (path != NULL)
    {
      errno = ENOSPC;
      return -1;
    }
  return syscall (SYS_write, fd, data, size);
}

/* The file has been read. */
ssize_t
read (int fd, void *data, size_t size)
{
  ssize_t length = syscall (SYS_read, fd, data, size);
  const char *where = g_atomic_pointer_get (&others_path);
  g_autofree char *path = length > 0 && where != NULL ? ours (fd) : NULL;

  if (path != NULL && g_str_equal (path, where))
    other_program (ONCE_READ);
  return length;
}

int
fsync (int fd)
{
  g_autofree char *path = ours (fd);

  if (path != NULL)
    other_program (WHILE_WRITTEN);
  return (int) syscall (SYS_fsync, fd);
}

int
fchown (int fd, uid_t owner, gid_t group)
{
  if (owner_lost)
    {
      errno = EPERM;
      return -1;
    }
  return (int) syscall (SYS_fchown, fd, owner, group);
}

int
rename (const char *from, const char *to)
{
  n_written++;
  return (int) syscall (SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, 0);
}

#define TWO "file:///a A\nfile:///b\n"

typedef struct
{
  char *dir;
  char *path;
  BanyanBookmarks *bookmarks;
  GString *failed;
} Fixture;

static void
failed (BanyanBookmarks *bookmarks, const char *text, Fixture *f)
{
  g_string_append (f->failed, text);
}

static gboolean
out_of_time (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static void
settle (guint msec)
{
  gboolean done = FALSE;

  g_timeout_add (msec, out_of_time, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

/* DATA: what the file holds; NULL: there is none, nor the folder it is in. */
static void
setup (Fixture *f, gconstpointer data)
{
  g_autofree char *config = NULL;

  f->dir = g_dir_make_tmp ("banyan-bookmarks.XXXXXX", NULL);
  f->path = g_build_filename (f->dir, "gtk-3.0", "bookmarks", NULL);
  config = g_path_get_dirname (f->path);
  if (data != NULL)
    {
      g_assert_no_errno (g_mkdir (config, 0700));
      g_assert_true (g_file_set_contents (f->path, data, -1, NULL));
    }
  f->failed = g_string_new (NULL);
  f->bookmarks = banyan_bookmarks_new (f->path);
  g_signal_connect (f->bookmarks, "failed", G_CALLBACK (failed), f);
  banyan_bookmarks_refresh (f->bookmarks);
  settle (50);
  n_written = 0;
}

static void
teardown (Fixture *f, gconstpointer data)
{
  g_autofree char *clean = g_strdup_printf ("sh -c 'chmod -R u+rwx %s; rm -r %s'", f->dir, f->dir);

  g_atomic_pointer_set (&others_text, NULL);
  g_atomic_pointer_set (&others_path, NULL);
  disk_full = owner_lost = FALSE;
  others_when = WHILE_WRITTEN;
  g_object_unref (f->bookmarks);
  settle (20);
  g_assert_true (g_spawn_command_line_sync (clean, NULL, NULL, NULL, NULL));
  g_string_free (f->failed, TRUE);
  g_free (f->dir);
  g_free (f->path);
}

static void
ask (Fixture *f, BanyanBookmarkEdit how, const char *uri, const char *before)
{
  g_autoptr (GFile) file = g_file_new_for_uri (uri);
  g_autoptr (GFile) other = before != NULL ? g_file_new_for_uri (before) : NULL;

  if (how == BANYAN_BOOKMARK_LAST || other != NULL)
    banyan_bookmarks_move (f->bookmarks, file, other);
  else if (how == BANYAN_BOOKMARK_PUT)
    banyan_bookmarks_add (f->bookmarks, file);
  else
    banyan_bookmarks_remove (f->bookmarks, file);
}

#define PUT BANYAN_BOOKMARK_PUT
#define LAST BANYAN_BOOKMARK_LAST
#define REMOVE BANYAN_BOOKMARK_REMOVE

#define assert_file(expected) \
  G_STMT_START { \
    g_autofree char *have_ = NULL; \
    banyan_bookmarks_finish (f->bookmarks); \
    g_assert_true (g_file_get_contents (f->path, &have_, NULL, NULL)); \
    g_assert_cmpstr (have_, ==, expected); \
  } G_STMT_END

/* What becomes of a text; "=": nothing is to be done. */
static void
test_edit (void)
{
  static const struct
  {
    const char *what, *text;
    BanyanBookmarkEdit how;
    const char *file, *before, *result;
  } cases[] = {
    { "the first one", "", PUT, "file:///a", NULL, "file:///a\n" },
    { "at the end", "file:///a\n", PUT, "file:///b", NULL, "file:///a\nfile:///b\n" },
    { "after a line without an end", "file:///a", PUT, "file:///b", NULL, "file:///a\nfile:///b\n" },
    { "before another one", "file:///a\nfile:///b B\n", PUT, "file:///c", "file:///b", "file:///a\nfile:///c\nfile:///b B\n" },
    { "before one that is not there", "file:///a\n", PUT, "file:///c", "file:///z", "file:///a\nfile:///c\n" },
    { "one that is there", "file:///a A\nfile:///b\n", PUT, "file:///a", NULL, "=" },
    { "the same address written otherwise", "file:///a%62\n", PUT, "file:///ab", NULL, "=" },
    { "moved up with its label", "file:///a\nfile:///b B b\n", PUT, "file:///b", "file:///a", "file:///b B b\nfile:///a\n" },
    { "moved up from an end without an end", "file:///a\nfile:///b", PUT, "file:///b", "file:///a", "file:///b\nfile:///a\n" },
    { "moved down", "file:///a A\nfile:///b\nfile:///c\n", PUT, "file:///a", "file:///c", "file:///b\nfile:///a A\nfile:///c\n" },
    { "moved to the end", "file:///a A\nfile:///b", LAST, "file:///a", NULL, "file:///b\nfile:///a A\n" },
    { "at the end already", "file:///a\nfile:///b\n", LAST, "file:///b", NULL, "=" },
    { "before itself", "file:///a\nfile:///b\n", PUT, "file:///a", "file:///a", "=" },
    { "where it is", "file:///a\nfile:///b\n", PUT, "file:///a", "file:///b", "=" },
    { "over what stands between", "file:///a\n# note\n\nfile:///b\n", PUT, "file:///b", "file:///a", "file:///b\nfile:///a\n# note\n\n" },
    { "taken out alone", "file:///a\nfile:///b B\nfile:///bb\n", REMOVE, "file:///b", NULL, "file:///a\nfile:///bb\n" },
    { "taken out wherever it stands", "file:///b\nfile:///a\nfile:///b twice\n", REMOVE, "file:///b", NULL, "file:///a\n" },
    { "the last one", "file:///a", REMOVE, "file:///a", NULL, "" },
    { "one that is not there", "file:///a\n", REMOVE, "file:///b", NULL, "=" },
    { "what is not understood stays", "\n junk\n\xff\xfe x\nfile:///a\n:// \nfile:///b \xff", REMOVE, "file:///a", NULL,
      "\n junk\n\xff\xfe x\n:// \nfile:///b \xff" },
    { "spaces and letters", "file:///x\n", PUT, "file:///%D0%B4%D0%B0%20%23%25", NULL, "file:///x\nfile:///%D0%B4%D0%B0%20%23%25\n" },
  };

  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
    {
      g_autoptr (GFile) file = g_file_new_for_uri (cases[i].file);
      g_autoptr (GFile) before = cases[i].before != NULL ? g_file_new_for_uri (cases[i].before) : NULL;
      g_autoptr (GBytes) result = banyan_bookmarks_edit (cases[i].text, strlen (cases[i].text), cases[i].how, file, before);
      g_autofree char *have = result == NULL ? g_strdup ("=")
                                             : g_strndup (g_bytes_get_data (result, NULL) ?: "", g_bytes_get_size (result));

      /* All of them, and not up to the first that is wrong. */
      if (strcmp (have, cases[i].result) == 0)
        continue;
      g_test_message ("wrong: %s: '%s'", cases[i].what, have);
      g_test_fail ();
    }
}

/* There is no file, nor its folder: both are made, the folder for the user alone. */
static void
test_new (Fixture *f, gconstpointer data)
{
  g_autofree char *config = g_path_get_dirname (f->path);
  GStatBuf info;

  ask (f, PUT, "file:///a", NULL);
  assert_file ("file:///a\n");
  g_assert_no_errno (g_stat (config, &info));
  g_assert_cmpint (info.st_mode & 0777, ==, 0700);
  settle (100);
  g_assert_cmpuint (banyan_bookmarks_get (f->bookmarks)->len, ==, 1);
}

/* To take out what is not there writes nothing and makes nothing. */
static void
test_nothing (Fixture *f, gconstpointer data)
{
  g_autofree char *config = g_path_get_dirname (f->path);

  ask (f, REMOVE, "file:///a", NULL);
  banyan_bookmarks_finish (f->bookmarks);
  g_assert_false (g_file_test (config, G_FILE_TEST_EXISTS));
  g_assert_cmpstr (f->failed->str, ==, "");
}

/* The file is not touched when there is nothing to change in it. */
static void
test_untouched (Fixture *f, gconstpointer data)
{
  ask (f, PUT, "file:///a", NULL);
  ask (f, REMOVE, "file:///z", NULL);
  assert_file ("file:///a A\nfile:///b\n");
  g_assert_cmpint (n_written, ==, 0);
}

/* One thing after the other, each to what the one before has made. */
static void
test_queue (Fixture *f, gconstpointer data)
{
  ask (f, PUT, "file:///c", NULL);
  ask (f, PUT, "file:///d", "file:///c");
  ask (f, REMOVE, "file:///a", NULL);
  ask (f, PUT, "file:///b", NULL);
  ask (f, PUT, "file:///c", "file:///b");
  ask (f, LAST, "file:///b", NULL);
  assert_file ("file:///c\nfile:///d\nfile:///b\n");
}

static guint
n_files (Fixture *f)
{
  g_autofree char *config = g_path_get_dirname (f->path);
  g_autoptr (GDir) dir = g_dir_open (config, 0, NULL);
  guint n = 0;

  while (g_dir_read_name (dir) != NULL)
    n++;
  return n;
}

/* Another program writes while this one does, up to the last moment: both changes are there. */
static void
test_both (Fixture *f, gconstpointer data)
{
  others_path = f->path;
  others_text = "file:///a A\nfile:///theirs\n";
  others_times = 2;
  ask (f, PUT, "file:///ours", "file:///a");
  assert_file ("file:///ours\nfile:///a A\nfile:///theirs\n# 0\n");
  g_assert_cmpint (others_times, ==, 0);
}

/* Or as soon as this one has read the file, before anything is asked about it. */
static void
test_both_read (Fixture *f, gconstpointer data)
{
  others_path = f->path;
  others_when = ONCE_READ;
  others_text = "file:///a A\nfile:///theirs\n";
  others_times = 1;
  ask (f, PUT, "file:///ours", NULL);
  assert_file ("file:///a A\nfile:///theirs\n# 0\nfile:///ours\n");
  g_assert_cmpint (others_times, ==, 0);
}

/* One that never stops is not waited for for ever: the user is told, and its file stays. */
static void
test_never (Fixture *f, gconstpointer data)
{
  g_autofree char *last = NULL;

  others_path = f->path;
  others_text = "file:///theirs\n";
  others_times = 1000;
  ask (f, PUT, "file:///ours", NULL);
  banyan_bookmarks_finish (f->bookmarks);
  last = g_strdup_printf ("file:///theirs\n# %d\n", others_times);
  assert_file (last);
  g_assert_cmpint (others_times, >, 900);
  g_assert_true (g_str_has_prefix (f->failed->str, "Cannot change the favorites: "));
  g_assert_cmpuint (n_files (f), ==, 1);
}

/* A link to where the user keeps the settings stays one, the file keeps who may read it. */
static void
test_link (Fixture *f, gconstpointer data)
{
  g_autofree char *kept = g_build_filename (f->dir, "kept", NULL);
  g_autofree char *middle = g_build_filename (f->dir, "gtk-3.0", "middle", NULL);
  g_autofree char *target = NULL, *text = NULL;
  GStatBuf info;

  g_assert_no_errno (g_rename (f->path, kept));
  g_assert_no_errno (symlink ("../kept", middle));
  g_assert_no_errno (symlink ("middle", f->path));
  g_assert_no_errno (g_chmod (kept, 0640));
  ask (f, PUT, "file:///c", NULL);
  assert_file ("file:///a A\nfile:///b\nfile:///c\n");
  target = g_file_read_link (f->path, NULL);
  g_assert_cmpstr (target, ==, "middle");
  g_assert_true (g_file_get_contents (kept, &text, NULL, NULL));
  g_assert_cmpstr (text, ==, "file:///a A\nfile:///b\nfile:///c\n");
  g_assert_no_errno (g_lstat (kept, &info));
  g_assert_true (S_ISREG (info.st_mode));
  g_assert_cmpint (info.st_mode & 0777, ==, 0640);
}

static gboolean
come_to (Fixture *f, guint n)
{
  for (int i = 0; i < 50 && banyan_bookmarks_get (f->bookmarks)->len != n; i++)
    settle (100);
  return banyan_bookmarks_get (f->bookmarks)->len == n;
}

/* The folder is a link, and the file in it one that goes up from where that leads: the same file is read, watched
 * and replaced, not the one that would be there if ".." were taken for the name before it. */
static void
test_up (Fixture *f, gconstpointer data)
{
  g_autofree char *config = g_path_get_dirname (f->path);
  g_autofree char *dot = g_build_filename (f->dir, "dot", "gtk-3.0", NULL);
  g_autofree char *shared = g_build_filename (f->dir, "dot", "shared", NULL);
  g_autofree char *kept = g_build_filename (shared, "bookmarks", NULL);
  g_autofree char *beside = g_build_filename (f->dir, "shared", NULL);
  g_autofree char *decoy = g_build_filename (beside, "bookmarks", NULL);
  g_autofree char *text = NULL;

  g_assert_no_errno (g_mkdir_with_parents (dot, 0700));
  g_assert_no_errno (g_mkdir (beside, 0700));
  g_assert_no_errno (g_unlink (f->path));
  g_assert_no_errno (g_rmdir (config));
  g_assert_no_errno (symlink ("dot/gtk-3.0", config));
  g_assert_no_errno (symlink ("../shared/bookmarks", f->path));
  g_assert_true (g_file_set_contents (decoy, "file:///decoy\n", -1, NULL));

  /* The folder it leads to is not there yet. */
  ask (f, PUT, "file:///a", NULL);
  assert_file ("file:///a\n");
  g_assert_true (g_file_get_contents (kept, &text, NULL, NULL));
  g_assert_cmpstr (text, ==, "file:///a\n");
  g_assert_cmpstr (f->failed->str, ==, "");

  banyan_bookmarks_refresh (f->bookmarks);
  settle (300);
  g_assert_cmpuint (banyan_bookmarks_get (f->bookmarks)->len, ==, 1);
  g_assert_true (g_file_set_contents (kept, TWO, -1, NULL));
  g_assert_true (come_to (f, 2));
  ask (f, PUT, "file:///c", NULL);
  assert_file (TWO "file:///c\n");
  g_clear_pointer (&text, g_free);
  g_assert_true (g_file_get_contents (decoy, &text, NULL, NULL));
  g_assert_cmpstr (text, ==, "file:///decoy\n");
}

/* No room on the disk: the user is told and the old file is whole, or there is none; nor is anything left
 * beside it. */
static void
test_full (Fixture *f, gconstpointer data)
{
  disk_full = TRUE;
  ask (f, PUT, "file:///c", NULL);
  banyan_bookmarks_finish (f->bookmarks);
  disk_full = FALSE;
  g_assert_true (g_str_has_prefix (f->failed->str, "Cannot change the favorites: "));
  if (data != NULL)
    assert_file (data);
  else
    g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
  g_assert_cmpuint (n_files (f), ==, data != NULL ? 1 : 0);
}

/* The same by way of a link: what it leads to is replaced as a whole too, not written over. */
static void
test_full_link (Fixture *f, gconstpointer data)
{
  g_autofree char *kept = g_build_filename (f->dir, "kept", NULL);

  g_assert_no_errno (g_rename (f->path, kept));
  g_assert_no_errno (symlink ("../kept", f->path));
  disk_full = TRUE;
  ask (f, PUT, "file:///c", NULL);
  banyan_bookmarks_finish (f->bookmarks);
  disk_full = FALSE;
  g_assert_cmpstr (f->failed->str, !=, "");
  assert_file (data);
}

/* A link to a file that is not there yet: that one is made. */
static void
test_new_link (Fixture *f, gconstpointer data)
{
  g_autofree char *kept = g_build_filename (f->dir, "kept", NULL);

  g_assert_no_errno (g_unlink (f->path));
  g_assert_no_errno (symlink (kept, f->path));
  ask (f, PUT, "file:///c", NULL);
  assert_file ("file:///c\n");
  g_assert_true (g_file_test (kept, G_FILE_TEST_IS_REGULAR));
  g_assert_true (g_file_test (f->path, G_FILE_TEST_IS_SYMLINK));
}

/* A file that cannot be read is not taken for an empty one, and the user is told that this is why. */
static void
test_closed (Fixture *f, gconstpointer data)
{
  if (geteuid () == 0)
    {
      g_test_skip ("root may read any file");
      return;
    }
  g_assert_no_errno (g_chmod (f->path, 0200));
  ask (f, PUT, "file:///c", NULL);
  banyan_bookmarks_finish (f->bookmarks);
  g_assert_true (g_str_has_prefix (f->failed->str, "Cannot change the favorites: "));
  g_assert_nonnull (strstr (f->failed->str, "Permission denied"));
  g_assert_no_errno (g_chmod (f->path, 0600));
  assert_file (data);
}

/* What cannot be replaced is not written over: the user is told, the file is what it was, nothing lies beside it. */
#define assert_refused(why) \
  G_STMT_START { \
    ask (f, PUT, "file:///c", NULL); \
    banyan_bookmarks_finish (f->bookmarks); \
    g_assert_true (g_str_has_prefix (f->failed->str, "Cannot change the favorites: ")); \
    g_assert_nonnull (strstr (f->failed->str, why)); \
    g_assert_cmpint (n_written, ==, 0); \
    g_assert_cmpuint (n_files (f), ==, 1); \
  } G_STMT_END

/* A second name would go on with the old list. */
static void
test_second_name (Fixture *f, gconstpointer data)
{
  g_autofree char *other = g_build_filename (f->dir, "other", NULL);

  g_assert_no_errno (link (f->path, other));
  assert_refused ("a second name (a hard link)");
  assert_file (data);
  /* What is so already is no reason to complain. */
  g_string_truncate (f->failed, 0);
  ask (f, PUT, "file:///a", NULL);
  banyan_bookmarks_finish (f->bookmarks);
  g_assert_cmpstr (f->failed->str, ==, "");
}

static void
test_closed_folder (Fixture *f, gconstpointer data)
{
  g_autofree char *config = g_path_get_dirname (f->path);

  if (geteuid () == 0)
    {
      g_test_skip ("root may write anywhere");
      return;
    }
  g_assert_no_errno (g_chmod (config, 0500));
  assert_refused ("Permission denied");
  assert_file (data);
}

/* The folder would let it be replaced; the user has closed the file. */
static void
test_read_only (Fixture *f, gconstpointer data)
{
  if (geteuid () == 0)
    {
      g_test_skip ("root may write anywhere");
      return;
    }
  g_assert_no_errno (g_chmod (f->path, 0400));
  assert_refused ("Permission denied");
  assert_file (data);
}

static void
test_owner (Fixture *f, gconstpointer data)
{
  owner_lost = TRUE;
  assert_refused ("Operation not permitted");
  assert_file (data);
}

/* Reading one would wait for ever. */
static void
test_no_file (Fixture *f, gconstpointer data)
{
  GStatBuf info;

  g_assert_no_errno (g_unlink (f->path));
  g_assert_no_errno (mkfifo (f->path, 0600));
  assert_refused ("not a regular file");
  g_assert_no_errno (g_lstat (f->path, &info));
  g_assert_true (S_ISFIFO (info.st_mode));
}

/* The program is killed while it writes. */
static void
test_killed_there (void)
{
  g_autoptr (BanyanBookmarks) bookmarks = banyan_bookmarks_new (g_getenv ("BANYAN_TEST_FILE"));
  g_autoptr (GFile) file = g_file_new_for_uri ("file:///c");

  killed = TRUE;
  banyan_bookmarks_add (bookmarks, file);
  banyan_bookmarks_finish (bookmarks);
}

static void
test_killed (Fixture *f, gconstpointer data)
{
  g_setenv ("BANYAN_TEST_FILE", f->path, TRUE);
  g_test_trap_subprocess ("/bookmarks/killed-there/subprocess", 0, 0);
  g_test_trap_assert_failed ();
  assert_file (data);
}

/* Another program writes the file that a link leads to, and by way of another link; then the way is another. */
static void
test_watch (Fixture *f, gconstpointer data)
{
  g_autofree char *kept = g_build_filename (f->dir, "kept", NULL);
  g_autofree char *other = g_build_filename (f->dir, "other", NULL);
  g_autofree char *middle = g_build_filename (f->dir, "middle", NULL);

  g_assert_true (g_file_set_contents (other, "file:///x\n", -1, NULL));
  g_assert_no_errno (g_rename (f->path, kept));
  g_assert_no_errno (symlink ("kept", middle));
  g_assert_no_errno (symlink ("../middle", f->path));
  banyan_bookmarks_refresh (f->bookmarks);
  settle (300);
  g_assert_true (come_to (f, 2));
  g_assert_true (g_file_set_contents (kept, TWO "file:///c\n", -1, NULL));
  g_assert_true (come_to (f, 3));
  g_assert_no_errno (g_unlink (middle));
  g_assert_no_errno (symlink ("other", middle));
  g_assert_true (come_to (f, 1));
  g_assert_true (g_file_set_contents (other, TWO "file:///c\nfile:///d\n", -1, NULL));
  g_assert_true (come_to (f, 4));
}

#define ADD(name_, func_, text_) g_test_add ("/bookmarks/" name_, Fixture, text_, setup, func_, teardown)

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C.UTF-8");
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/bookmarks/edit", test_edit);
  ADD ("new", test_new, NULL);
  ADD ("nothing", test_nothing, NULL);
  ADD ("untouched", test_untouched, TWO);
  ADD ("queue", test_queue, TWO);
  ADD ("both", test_both, TWO);
  ADD ("both-read", test_both_read, TWO);
  ADD ("never", test_never, TWO);
  ADD ("link", test_link, TWO);
  ADD ("full", test_full, TWO);
  ADD ("full-new", test_full, NULL);
  ADD ("full-link", test_full_link, TWO);
  ADD ("new-link", test_new_link, TWO);
  ADD ("closed", test_closed, TWO);
  ADD ("closed-folder", test_closed_folder, TWO);
  ADD ("read-only", test_read_only, TWO);
  ADD ("second-name", test_second_name, TWO);
  ADD ("owner", test_owner, TWO);
  ADD ("no-file", test_no_file, TWO);
  ADD ("killed", test_killed, TWO);
  g_test_add_func ("/bookmarks/killed-there/subprocess", test_killed_there);
  ADD ("watch", test_watch, TWO);
  ADD ("up", test_up, TWO);
  return g_test_run ();
}
