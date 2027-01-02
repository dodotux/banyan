/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The model of a folder against folders of its own on the disk. A disk that is slow or fails for one file
 * is made by this program's own statx(), which GLib then calls in place of libc's; a kernel that drops
 * changes, by its own read(); and its own opendir() counts how often a folder is read. A mirror of the
 * list is kept from the items-changed signals alone, as GTK keeps its own, and is compared with the model
 * after every signal: a wrong range is caught where it is sent.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <pthread.h>
#include <stdarg.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <gio/gunixmounts.h>
#include <glib/gstdio.h>

#include "banyan-folder.h"
#include "banyan-links.h"
#include "banyan-mounts.h"

/* The name of a file whose stat takes so long, and of one whose stat fails; both NULL: a good disk. */
static const char *slow_name, *bad_name;
static int slow_msec;
static int slow_times; /* only for the first so many questions */
static int n_slow;     /* times the slow file was asked about */
/* A disk that does not answer until it is let go: a folder outside whose name begins with "mute". */
static gboolean hung;
static int n_hanging; /* those that wait for it now */
static int n_hung;    /* times it was asked */
static int hung_let_go; /* the first so many wait no longer */
static int hung_until = G_MAXINT;  /* nor those from this one on */
/* What of it waits: all, or not where a name leads, or only what is there behind a link, or all but only for the threads
 * that go the ways of links. */
static enum { HUNG_ALL, HUNG_STAT, HUNG_FOLLOW, HUNG_LINKS } hung_what;
static int n_by_name;             /* times it was asked what is there behind a name that begins with "way" */

static void
wait_if_hung (const char *name)
{
  int nth;

  if (!g_atomic_int_get (&hung) || !g_str_has_prefix (name, "mute"))
    return;
  if (g_atomic_int_get (&hung_what) == HUNG_LINKS)
    {
      char thread[32] = "";

      pthread_getname_np (pthread_self (), thread, sizeof thread);
      if (!g_str_equal (thread, "banyan links"))
        return;
    }
  nth = g_atomic_int_add (&n_hung, 1);
  g_atomic_int_inc (&n_hanging);
  while (g_atomic_int_get (&hung) && nth >= g_atomic_int_get (&hung_let_go) && nth < g_atomic_int_get (&hung_until))
    g_usleep (5000);
  g_atomic_int_add (&n_hanging, -1);
}

ssize_t
readlink (const char *restrict path, char *restrict text, size_t size)
{
  const char *slash = strrchr (path, '/');

  if (g_atomic_int_get (&hung_what) == HUNG_ALL || g_atomic_int_get (&hung_what) == HUNG_LINKS)
    wait_if_hung (slash != NULL ? slash + 1 : path);
  return syscall (SYS_readlinkat, AT_FDCWD, path, text, size);
}
/* Who asks when this folder was changed waits before the disk is asked, until it is NULL; and how many do. */
static const char *held_path;
static int n_held;
/* A disk that sleeps: who asks about a file named so waits for it, and wakes it for the next one. */
static const char *asleep_name;

int
statx (int fd, const char *restrict path, int flags, unsigned int mask, struct statx *restrict result)
{
  const char *slash = strrchr (path, '/');
  const char *name = slash != NULL ? slash + 1 : path;

  int status;

  if (g_strcmp0 (name, g_atomic_pointer_get (&bad_name)) == 0)
    {
      errno = EIO;
      return -1;
    }
  if (g_strcmp0 (name, g_atomic_pointer_get (&asleep_name)) == 0)
    {
      g_usleep (700 * 1000);
      g_atomic_pointer_set (&asleep_name, NULL);
    }
  if (g_strcmp0 (path, g_atomic_pointer_get (&held_path)) == 0)
    {
      g_atomic_int_inc (&n_held);
      while (g_atomic_pointer_get (&held_path) != NULL)
        g_usleep (1000);
    }
  /* The answer is from before the wait: the file may be gone, or another, by the time it is given. */
  status = (int) syscall (SYS_statx, fd, path, flags, mask, result);
  if ((flags & AT_SYMLINK_NOFOLLOW) == 0 || g_atomic_int_get (&hung_what) != HUNG_FOLLOW)
    wait_if_hung (name);
  if ((flags & AT_SYMLINK_NOFOLLOW) == 0 && g_str_has_prefix (name, "way"))
    g_atomic_int_inc (&n_by_name);
  if (g_strcmp0 (name, g_atomic_pointer_get (&slow_name)) == 0
      && g_atomic_int_add (&n_slow, 1) < slow_times)
    g_usleep ((gulong) slow_msec * 1000);
  return status;
}

/* What the kernel is taken to have mounted, beside what it has; NULL: nothing. */
static const char *fake_mounts;

int
open (const char *path, int flags, ...)
{
  const char *more = g_atomic_pointer_get (&fake_mounts);
  int mode = 0;

  if ((flags & (O_CREAT | O_TMPFILE)) != 0)
    {
      va_list list;

      va_start (list, flags);
      mode = va_arg (list, int);
      va_end (list);
    }
  if (more != NULL && strcmp (path, "/proc/self/mountinfo") == 0)
    {
      char buffer[4096];
      int from = (int) syscall (SYS_openat, AT_FDCWD, path, O_RDONLY | O_CLOEXEC, 0), to = memfd_create ("mounts", MFD_CLOEXEC);
      ssize_t n;

      while ((n = syscall (SYS_read, from, buffer, sizeof buffer)) > 0)
        g_assert_cmpint (syscall (SYS_write, to, buffer, n), ==, n);
      close (from);
      g_assert_cmpint (syscall (SYS_write, to, more, strlen (more)), ==, strlen (more));
      lseek (to, 0, SEEK_SET);
      return to;
    }
  return (int) syscall (SYS_openat, AT_FDCWD, path, flags, mode);
}

/* GLib's descriptor of inotify, and what the names begin with whose changes are dropped (NULL: none). */
static int inotify_fd = -1;
static const char *lost_prefix;
static gboolean lost_all; /* every change */
static int n_lost;
static int late_msec; /* so long after they happened changes are told of */

int
inotify_init1 (int flags)
{
  int fd = (int) syscall (SYS_inotify_init1, flags);

  /* The first is that of the folders; who watches the mounts has one too. */
  g_atomic_int_compare_and_exchange (&inotify_fd, -1, fd);
  return fd;
}

/* What the kernel says in place of the changes it had no room for. */
ssize_t
read (int fd, void *buffer, size_t count)
{
  ssize_t length = syscall (SYS_read, fd, buffer, count);
  const char *prefix = g_atomic_pointer_get (&lost_prefix);

  if (length > 0 && fd == g_atomic_int_get (&inotify_fd) && g_atomic_int_get (&late_msec) > 0)
    g_usleep ((gulong) g_atomic_int_get (&late_msec) * 1000);
  if (length <= 0 || fd != g_atomic_int_get (&inotify_fd) || (prefix == NULL && !g_atomic_int_get (&lost_all)))
    return length;
  for (char *at = buffer; at < (char *) buffer + length;)
    {
      struct inotify_event *event = (struct inotify_event *) at;

      /* That a watch has ended is never dropped. */
      if (g_atomic_int_get (&lost_all) ? (event->mask & IN_IGNORED) == 0
                                       : event->len > 0 && g_str_has_prefix (event->name, prefix))
        {
          event->wd = -1;
          event->mask = IN_Q_OVERFLOW;
          g_atomic_int_inc (&n_lost);
        }
      at += sizeof *event + event->len;
    }
  return length;
}

static int n_watched_asleep; /* a watch was begun while it slept */

int
inotify_add_watch (int fd, const char *path, uint32_t mask)
{
  const char *slash = strrchr (path, '/');

  if (g_strcmp0 (slash != NULL ? slash + 1 : path, g_atomic_pointer_get (&asleep_name)) == 0)
    {
      g_atomic_int_inc (&n_watched_asleep);
      g_usleep (700 * 1000);
    }
  return (int) syscall (SYS_inotify_add_watch, fd, path, mask);
}

static const char *counted_path;
static int n_readings;

DIR *
opendir (const char *path)
{
  DIR *(*real) (const char *) = (DIR * (*) (const char *) ) dlsym (RTLD_NEXT, "opendir");

  if (g_strcmp0 (path, g_atomic_pointer_get (&counted_path)) == 0)
    g_atomic_int_inc (&n_readings);
  return real (path);
}

typedef struct
{
  char *path;
  char *disk; /* another folder, for what links lead to */
  BanyanFolder *folder;
  GPtrArray *mirror;
  guint n_signals;
} Fixture;

static void
items_changed (GListModel *model, guint position, guint removed, guint added, gpointer data)
{
  Fixture *f = data;

  f->n_signals++;
  g_assert_cmpuint (position + removed, <=, f->mirror->len);
  if (removed > 0)
    g_ptr_array_remove_range (f->mirror, position, removed);
  for (guint i = 0; i < added; i++)
    g_ptr_array_insert (f->mirror, (int) (position + i), g_list_model_get_item (model, position + i));
  g_assert_cmpuint (f->mirror->len, ==, g_list_model_get_n_items (model));
  for (guint i = 0; i < f->mirror->len; i++)
    {
      g_autoptr (BanyanFile) file = g_list_model_get_item (model, i);

      g_assert_true (file == g_ptr_array_index (f->mirror, i));
    }
}

static void
setup (Fixture *f, gconstpointer data)
{
  g_autoptr (GFile) dir = NULL;

  f->path = g_dir_make_tmp ("banyan-folder.XXXXXX", NULL);
  g_assert_nonnull (f->path);
  f->disk = g_dir_make_tmp ("banyan-disk.XXXXXX", NULL);
  g_assert_nonnull (f->disk);
  dir = g_file_new_for_path (f->path);
  f->folder = banyan_folder_new (dir);
  f->mirror = g_ptr_array_new_with_free_func (g_object_unref);
  g_signal_connect (f->folder, "items-changed", G_CALLBACK (items_changed), f);
}

static void
remove_tree (const char *path)
{
  g_autoptr (GDir) dir = NULL;
  const char *name;

  g_chmod (path, 0700);
  dir = g_dir_open (path, 0, NULL);
  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    {
      g_autofree char *child = g_build_filename (path, name, NULL);

      if (g_file_test (child, G_FILE_TEST_IS_DIR) && !g_file_test (child, G_FILE_TEST_IS_SYMLINK))
        remove_tree (child);
      else
        g_unlink (child);
    }
  g_rmdir (path);
}

static void
teardown (Fixture *f, gconstpointer data)
{
  g_atomic_pointer_set (&slow_name, NULL);
  g_atomic_pointer_set (&bad_name, NULL);
  g_atomic_pointer_set (&asleep_name, NULL);
  g_atomic_pointer_set (&held_path, NULL);
  g_atomic_int_set (&late_msec, 0);
  g_atomic_int_set (&hung, FALSE);
  while (g_atomic_int_get (&n_hanging) > 0)
    g_usleep (1000);
  g_atomic_pointer_set (&fake_mounts, NULL);
  g_atomic_int_set (&hung_let_go, 0);
  g_atomic_int_set (&hung_until, G_MAXINT);
  g_atomic_int_set (&hung_what, HUNG_ALL);
  g_atomic_pointer_set (&lost_prefix, NULL);
  g_atomic_int_set (&lost_all, FALSE);
  g_atomic_pointer_set (&counted_path, NULL);
  g_clear_object (&f->folder);
  g_ptr_array_unref (f->mirror);
  remove_tree (f->path);
  g_free (f->path);
  remove_tree (f->disk);
  g_free (f->disk);
}

static void
tell_mounts (const char *mounts)
{
  g_autoptr (GUnixMountMonitor) monitor = g_unix_mount_monitor_get ();

  g_atomic_pointer_set (&fake_mounts, mounts);
  g_signal_emit_by_name (monitor, "mounts-changed");
}

static void
touch (Fixture *f, const char *name, gsize size)
{
  g_autofree char *path = g_build_filename (f->path, name, NULL);
  g_autofree char *content = g_malloc0 (size + 1);
  g_autoptr (GError) error = NULL;

  g_file_set_contents_full (path, content, (gssize) size, G_FILE_SET_CONTENTS_NONE, 0644, &error);
  g_assert_no_error (error);
}

static void
make_folder (Fixture *f, const char *name)
{
  g_autofree char *path = g_build_filename (f->path, name, NULL);

  g_assert_no_errno (g_mkdir (path, 0755));
}

static void
make_link (Fixture *f, const char *target, const char *name)
{
  g_autofree char *path = g_build_filename (f->path, name, NULL);

  g_assert_no_errno (symlink (target, path));
}

/* A link in the folder to PATH on the disk NAME, where there is a folder "c" and a file "a". */
static void
make_link_to (Fixture *f, const char *disk, const char *path, const char *name)
{
  g_autofree char *folder = g_build_filename (f->disk, disk, "c", NULL);
  g_autofree char *file = g_build_filename (f->disk, disk, "a", NULL);
  g_autofree char *target = g_strconcat (f->disk, "/", disk, "/", path, NULL);

  g_assert_no_errno (g_mkdir_with_parents (folder, 0755));
  g_assert_true (g_file_set_contents (file, "x", 1, NULL));
  make_link (f, target, name);
}

static void
move (Fixture *f, const char *from, const char *to)
{
  g_autofree char *a = g_build_filename (f->path, from, NULL);
  g_autofree char *b = g_build_filename (f->path, to, NULL);

  g_assert_no_errno (g_rename (a, b));
}

static void
delete (Fixture *f, const char *name)
{
  g_autofree char *path = g_build_filename (f->path, name, NULL);

  g_assert_no_errno (g_remove (path));
}

/* The names the model gives out, "a|b|c". */
static char *
names (Fixture *f)
{
  GString *all = g_string_new (NULL);

  for (guint i = 0; i < f->mirror->len; i++)
    g_string_append_printf (all, "%s%s", i > 0 ? "|" : "", banyan_file_get_name (g_ptr_array_index (f->mirror, i)));
  return g_string_free (all, FALSE);
}

static gboolean
out_of_time (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static gboolean
tick (gpointer data)
{
  return G_SOURCE_CONTINUE;
}

/* Runs the main loop until CONDITION or for 20 s. What a thread changes wakes nobody: it is looked at now and then. */
#define WAIT_FOR(condition) \
  G_STMT_START { \
    gboolean late_ = FALSE; \
    guint id_ = g_timeout_add_seconds (20, out_of_time, &late_), tick_ = g_timeout_add (10, tick, NULL); \
    while (!(condition) && !late_) \
      g_main_context_iteration (NULL, TRUE); \
    g_source_remove (tick_); \
    if (late_) \
      { \
        g_autofree char *have_ = names (f); \
        g_test_message ("gave up waiting; the list is %.2000s", have_); \
        g_assert_true (condition); \
      } \
    else \
      g_source_remove (id_); \
  } G_STMT_END

static gboolean
names_are (Fixture *f, const char *expected)
{
  g_autofree char *have = names (f);

  return strcmp (have, expected) == 0;
}

/* Lets what is still on its way arrive. */
static void
settle (guint msec)
{
  gboolean done = FALSE;

  g_timeout_add (msec, out_of_time, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

static void
load (Fixture *f)
{
  banyan_folder_load (f->folder);
  WAIT_FOR (banyan_folder_get_state (f->folder) != BANYAN_FOLDER_READING);
}

static gboolean
links_known (Fixture *f)
{
  for (guint i = 0; i < f->mirror->len; i++)
    if (banyan_file_get_kind (g_ptr_array_index (f->mirror, i)) == BANYAN_KIND_LINK)
      return FALSE;
  return TRUE;
}

static void
load_with_links (Fixture *f)
{
  load (f);
  WAIT_FOR (links_known (f));
}

static BanyanFile *
get (Fixture *f, const char *name)
{
  guint position;

  g_assert_true (banyan_folder_find (f->folder, name, &position));
  return g_ptr_array_index (f->mirror, position);
}

static void
test_read (Fixture *f, gconstpointer data)
{
  touch (f, "file10", 1);
  touch (f, "file2", 1);
  touch (f, ".hidden", 1);
  make_folder (f, "zoo");
  load (f);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_READY);
  g_assert_null (banyan_folder_get_error (f->folder));
  g_assert_true (names_are (f, "zoo|file2|file10"));
  g_assert_cmpuint (banyan_folder_get_n_hidden (f->folder), ==, 1);
  g_assert_cmpint (banyan_file_get_kind (get (f, "zoo")), ==, BANYAN_KIND_FOLDER);
  g_assert_cmpint (banyan_file_get_kind (get (f, "file2")), ==, BANYAN_KIND_FILE);
}

static void
test_empty (Fixture *f, gconstpointer data)
{
  load (f);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_READY);
  g_assert_cmpuint (f->mirror->len, ==, 0);
}

static void
test_hidden (Fixture *f, gconstpointer data)
{
  BanyanFile *file;

  touch (f, "a", 1);
  touch (f, ".b", 1);
  touch (f, "c", 1);
  load (f);
  file = get (f, "c");
  g_object_set (f->folder, "show-hidden", TRUE, NULL);
  /* At once, without the disk, and the records stay. */
  g_assert_true (names_are (f, "a|.b|c") || names_are (f, ".b|a|c"));
  g_assert_true (file == get (f, "c"));
  g_object_set (f->folder, "show-hidden", FALSE, NULL);
  g_assert_true (names_are (f, "a|c"));

  /* A file that becomes hidden leaves the list, and comes back. */
  move (f, "a", ".a");
  WAIT_FOR (names_are (f, "c"));
  move (f, ".a", "a");
  WAIT_FOR (names_are (f, "a|c"));
}

/* A name by its first letters. */
static void
test_prefix (Fixture *f, gconstpointer data)
{
  guint at = 99, alps;

  touch (f, "Alpha", 1);
  touch (f, "alps", 1);
  touch (f, "Beta one", 1);
  touch (f, "beta2", 1);
  touch (f, "\xc3\x89toile", 1); /* a capital E with an accent, in one piece */
  touch (f, "\xff\xfe", 1);
  touch (f, ".bz", 1);
  load (f);
#define ASSERT_FOUND(prefix, start, name) \
  G_STMT_START { \
    g_assert_true (banyan_folder_find_prefix (f->folder, prefix, start, &at)); \
    g_assert_cmpstr (banyan_file_get_name (g_ptr_array_index (f->mirror, at)), ==, name); \
  } G_STMT_END
  /* Which of the two comes first depends on the language. */
  g_assert_true (banyan_folder_find (f->folder, "alps", &alps));
  ASSERT_FOUND ("AL", alps, "alps");
  /* From the start again after the last one. */
  ASSERT_FOUND ("al", alps + 1, "Alpha");
  ASSERT_FOUND ("alpha", alps, "Alpha");
  g_assert_true (banyan_folder_find_prefix (f->folder, "a", 1000, &at));
  ASSERT_FOUND ("beta ", 0, "Beta one");
  ASSERT_FOUND ("\xc3\xa9t", 0, "\xc3\x89toile");
  ASSERT_FOUND ("e\xcc\x81to", 0, "\xc3\x89toile");
  g_assert_false (banyan_folder_find_prefix (f->folder, "alphabet", 0, &at));
  g_assert_false (banyan_folder_find_prefix (f->folder, ".b", 0, &at));
  g_assert_false (banyan_folder_find_prefix (f->folder, "\xc3\xa9tu", 0, &at));
}

static void
test_links (Fixture *f, gconstpointer data)
{
  touch (f, "file", 1);
  make_folder (f, "folder");
  make_link (f, "file", "to-file");
  make_link (f, "folder", "to-folder");
  make_link (f, "nowhere", "to-nothing");
  make_link (f, "to-itself", "to-itself");
  load_with_links (f);
  /* A link to a folder stands with the folders. */
  g_assert_true (names_are (f, "folder|to-folder|file|to-file|to-itself|to-nothing"));
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-file")), ==, BANYAN_KIND_LINK_FILE);
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-folder")), ==, BANYAN_KIND_LINK_FOLDER);
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-nothing")), ==, BANYAN_KIND_LINK_BROKEN);
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-itself")), ==, BANYAN_KIND_LINK_BROKEN);
}

static BanyanKind
kind_of (Fixture *f, const char *name)
{
  return banyan_file_get_kind (get (f, name));
}

/* The same of a folder without its mirror. */
static BanyanKind
kind_in (BanyanFolder *folder, const char *name)
{
  g_autoptr (BanyanFile) file = NULL;
  guint position;

  if (!banyan_folder_find (folder, name, &position))
    return BANYAN_KIND_LINK;
  file = g_list_model_get_item (G_LIST_MODEL (folder), position);
  return banyan_file_get_kind (file);
}

/* What a link is follows its target in the same folder. */
/* What changes a file in another folder tells this one nothing; NAME is made in the folder of that name on the disk. */
static void
touch_on_disk (Fixture *f, const char *name, gsize size)
{
  g_autofree char *path = g_build_filename (f->disk, name, NULL);
  g_autofree char *content = g_malloc0 (size + 1);

  g_assert_true (g_file_set_contents (path, content, (gssize) size, NULL));
}

static void
set_time (Fixture *f, const char *name, gint64 seconds)
{
  g_autofree char *path = g_build_filename (f->path, name, NULL);
  struct timespec times[2] = { { .tv_sec = seconds }, { .tv_sec = seconds } };

  g_assert_no_errno (utimensat (AT_FDCWD, path, times, 0));
}

/* A link goes by the size and the time of what it leads to: when that is written, here or elsewhere, and
 * by way of another link, the link finds its place. */
static void
test_order_of_links (Fixture *f, gconstpointer data)
{
  touch (f, "a", 30);
  touch (f, "b", 20);
  make_link (f, "c", "l1");
  make_link (f, "l1", "l2");
  touch (f, "c", 10);
  make_link_to (f, "one", "a", "z"); /* of one byte */
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, NULL);
  load_with_links (f);
  WAIT_FOR (names_are (f, "z|c|l1|l2|b|a"));

  touch (f, "c", 25);
  WAIT_FOR (names_are (f, "z|b|c|l1|l2|a"));

  /* Of what is written elsewhere it learns when it is told to look. */
  touch_on_disk (f, "one/a", 40);
  settle (300);
  g_assert_true (names_are (f, "z|b|c|l1|l2|a"));
  banyan_folder_look_again (f->folder, NULL);
  WAIT_FOR (names_are (f, "b|c|l1|l2|a|z"));
  touch_on_disk (f, "one/a", 22);
  banyan_folder_look_again (f->folder, "z");
  WAIT_FOR (names_are (f, "b|z|c|l1|l2|a"));
}

/* A folder goes by the time something was put into it. More of them than names that change at once make
 * the folder be read again: these do not. */
static void
test_order_of_folders (Fixture *f, gconstpointer data)
{
  for (int i = 0; i < 150; i++)
    {
      g_autofree char *name = g_strdup_printf ("f%d", i);

      make_folder (f, name);
      set_time (f, name, 1000 + i);
    }
  g_object_set (f->folder, "sort-by", BANYAN_SORT_MODIFIED, "sort-reversed", TRUE, NULL);
  load (f);
  g_assert_cmpstr (banyan_file_get_name (g_ptr_array_index (f->mirror, 0)), ==, "f149");

  touch (f, "f7/new", 1);
  settle (300);
  g_assert_cmpstr (banyan_file_get_name (g_ptr_array_index (f->mirror, 0)), ==, "f149");
  g_atomic_int_set (&n_readings, 0);
  g_atomic_pointer_set (&counted_path, f->path);
  banyan_folder_look_again (f->folder, "f7");
  WAIT_FOR (g_str_equal (banyan_file_get_name (g_ptr_array_index (f->mirror, 0)), "f7"));
  touch (f, "f8/new", 1);
  banyan_folder_look_again (f->folder, NULL);
  WAIT_FOR (g_str_equal (banyan_file_get_name (g_ptr_array_index (f->mirror, 0)), "f8"));
  g_assert_cmpint (g_atomic_int_get (&n_readings), ==, 0);

  /* In an order that has no use for the time nobody is asked. */
  g_atomic_pointer_set (&counted_path, NULL);
  g_object_set (f->folder, "sort-by", BANYAN_SORT_NAME, "sort-reversed", FALSE, NULL);
  WAIT_FOR (g_str_equal (banyan_file_get_name (g_ptr_array_index (f->mirror, 0)), "f0"));
  WAIT_FOR (banyan_folder_is_settled (f->folder));
  slow_times = 0;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, "f3");
  banyan_folder_look_again (f->folder, NULL);
  g_assert_true (banyan_folder_is_settled (f->folder));
  settle (300);
  g_assert_cmpint (g_atomic_int_get (&n_slow), ==, 0);
}

static void
test_link_targets (Fixture *f, gconstpointer data)
{
  g_autofree char *absolute = g_build_filename (f->path, "t", NULL);
  g_autofree char *inside = g_build_filename (f->path, "sub", "deep", NULL);

  touch (f, "t", 1);
  touch (f, "u", 1);
  make_folder (f, "sub");
  g_assert_no_errno (g_mkdir (inside, 0755));
  make_link (f, "t", "l1");
  make_link (f, "./t", "l2");
  make_link (f, absolute, "l3");
  make_link (f, "l1", "l4"); /* a link to a link */
  make_link (f, "l4", "l5");
  make_link (f, "sub/deep", "l6");
  make_link (f, "u", "other");
  load_with_links (f);
  g_assert_cmpint (kind_of (f, "l5"), ==, BANYAN_KIND_LINK_FILE);
  g_assert_cmpint (kind_of (f, "l6"), ==, BANYAN_KIND_LINK_FOLDER);

  /* A link that leads elsewhere is not looked at. */
  slow_times = 0;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, "other");
  delete (f, "t");
  WAIT_FOR (names_are (f, "l6|sub|l1|l2|l3|l4|l5|other|u"));
  for (const char *const *name = (const char *const[]) { "l1", "l2", "l3", "l4", "l5", NULL }; *name != NULL; name++)
    WAIT_FOR (kind_of (f, *name) == BANYAN_KIND_LINK_BROKEN);
  g_assert_cmpint (kind_of (f, "other"), ==, BANYAN_KIND_LINK_FILE);
  g_assert_cmpint (g_atomic_int_get (&n_slow), <=, 1);

  /* The target comes back as a folder: the links stand with the folders. */
  make_folder (f, "t");
  WAIT_FOR (names_are (f, "l1|l2|l3|l4|l5|l6|sub|t|other|u"));
  /* And goes away under another name. */
  move (f, "t", "v");
  WAIT_FOR (names_are (f, "l6|sub|v|l1|l2|l3|l4|l5|other|u"));
  move (f, "sub", "tub");
  WAIT_FOR (names_are (f, "tub|v|l1|l2|l3|l4|l5|l6|other|u"));
  g_assert_cmpint (kind_of (f, "l6"), ==, BANYAN_KIND_LINK_BROKEN);
}

static void
test_missing (Fixture *f, gconstpointer data)
{
  g_autoptr (GFile) dir = g_file_new_build_filename (f->path, "missing", NULL);

  g_clear_object (&f->folder);
  f->folder = banyan_folder_new (dir);
  load (f);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_FAILED);
  g_assert_error (banyan_folder_get_error (f->folder), G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
}

static void
test_denied (Fixture *f, gconstpointer data)
{
  if (geteuid () == 0)
    {
      g_test_skip ("root may read any folder");
      return;
    }
  touch (f, "a", 1);
  g_assert_no_errno (g_chmod (f->path, 0300));
  load (f);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_FAILED);
  g_assert_error (banyan_folder_get_error (f->folder), G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED);
}

static void
test_order (Fixture *f, gconstpointer data)
{
  BanyanFile *file;

  touch (f, "a.txt", 30);
  touch (f, "b.png", 10);
  touch (f, "c.txt", 20);
  make_folder (f, "d");
  load (f);
  file = get (f, "a.txt");
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, NULL);
  WAIT_FOR (names_are (f, "d|b.png|c.txt|a.txt"));
  g_assert_true (file == get (f, "a.txt"));
  g_object_set (f->folder, "sort-reversed", TRUE, NULL);
  WAIT_FOR (names_are (f, "d|a.txt|c.txt|b.png"));
  g_object_set (f->folder, "sort-by", BANYAN_SORT_TYPE, "sort-reversed", FALSE, NULL);
  WAIT_FOR (names_are (f, "d|b.png|a.txt|c.txt"));
  g_object_set (f->folder, "sort-by", BANYAN_SORT_NAME, "folders-first", FALSE, NULL);
  WAIT_FOR (names_are (f, "a.txt|b.png|c.txt|d"));

  /* A file that grows moves. */
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, NULL);
  WAIT_FOR (names_are (f, "d|b.png|c.txt|a.txt"));
  touch (f, "b.png", 40);
  WAIT_FOR (names_are (f, "d|c.txt|a.txt|b.png"));
}

static void
test_changes (Fixture *f, gconstpointer data)
{
  BanyanFile *file;

  touch (f, "b", 1);
  touch (f, "d", 1);
  load (f);
  touch (f, "c", 1);
  WAIT_FOR (names_are (f, "b|c|d"));
  make_folder (f, "x");
  WAIT_FOR (names_are (f, "x|b|c|d"));
  delete (f, "c");
  WAIT_FOR (names_are (f, "x|b|d"));

  /* A renamed file is the same record in another place. */
  file = get (f, "b");
  move (f, "b", "e");
  WAIT_FOR (names_are (f, "x|d|e"));
  g_assert_true (file == get (f, "e"));
  /* Also through a name in between. */
  move (f, "e", "tmp");
  move (f, "tmp", "a");
  WAIT_FOR (names_are (f, "x|a|d"));
  g_assert_true (file == get (f, "a"));

  /* The way editors save: a new file takes the place of the old one, whose record stays. */
  touch (f, "new", 5);
  move (f, "new", "a");
  settle (500);
  g_assert_true (names_are (f, "x|a|d"));
  g_assert_true (file == get (f, "a"));

  /* A name that was a file is a folder now. */
  delete (f, "d");
  make_folder (f, "d");
  WAIT_FOR (names_are (f, "d|x|a"));
}

static void
test_folder_gone (Fixture *f, gconstpointer data)
{
  touch (f, "a", 1);
  load (f);
  delete (f, "a");
  g_assert_no_errno (g_rmdir (f->path));
  WAIT_FOR (banyan_folder_get_state (f->folder) == BANYAN_FOLDER_FAILED);
  g_assert_cmpuint (f->mirror->len, ==, 0);
  g_assert_error (banyan_folder_get_error (f->folder), G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
}

/* The folder itself gets another name, and so does one that an open folder is in: told of it, the model
 * goes on under the new name with the records it had, and sees what changes there. */
static void
test_moved (Fixture *f, gconstpointer data)
{
  g_autofree char *old_path = g_build_filename (f->path, "old", NULL);
  g_autofree char *new_path = g_build_filename (f->path, "new", NULL);
  g_autofree char *old_deep = g_build_filename (old_path, "deep", NULL);
  g_autofree char *new_deep = g_build_filename (new_path, "deep", NULL);
  g_autofree char *added = g_build_filename (new_deep, "c", NULL);
  g_autofree char *stranger = g_build_filename (old_path, "stranger", NULL);
  const char *from[] = { old_path, old_deep }, *to[] = { new_path, new_deep };
  Fixture inner[2] = { { 0 }, { 0 } };
  BanyanFile *file[2];

  g_assert_no_errno (g_mkdir_with_parents (old_deep, 0755));
  for (int i = 0; i < 2; i++)
    {
      g_autoptr (GFile) dir = g_file_new_for_path (from[i]);

      inner[i].path = g_strdup (from[i]);
      inner[i].folder = banyan_folder_new (dir);
      inner[i].mirror = g_ptr_array_new_with_free_func (g_object_unref);
      g_signal_connect (inner[i].folder, "items-changed", G_CALLBACK (items_changed), &inner[i]);
      touch (&inner[i], "a", 1);
      touch (&inner[i], "b", 1);
      load (&inner[i]);
      file[i] = get (&inner[i], "a");
      inner[i].n_signals = 0;
    }
  /* Changes are looked at the soonest after a quiet while. */
  settle (400);
  g_assert_no_errno (g_rename (old_path, new_path));
  /* A little later, as the folder above tells of it: until then the folder must not call itself gone. */
  settle (200);
  for (int i = 0; i < 2; i++)
    {
      g_autoptr (GFile) dir = g_file_new_for_path (to[i]);

      banyan_folder_move (inner[i].folder, dir);
      g_assert_true (banyan_folder_get_dir (inner[i].folder) == dir);
    }
  settle (600);
  for (int i = 0; i < 2; i++)
    {
      g_assert_cmpint (banyan_folder_get_state (inner[i].folder), ==, BANYAN_FOLDER_READY);
      g_assert_true (file[i] == get (&inner[i], "a"));
      g_assert_cmpuint (inner[i].n_signals, ==, 0);
    }

  /* Another folder under the old name is no concern of it. */
  g_assert_no_errno (g_mkdir (old_path, 0755));
  g_assert_true (g_file_set_contents (stranger, "x", 1, NULL));
  g_assert_true (g_file_set_contents (added, "x", 1, NULL));
  WAIT_FOR (names_are (&inner[1], "a|b|c"));
  settle (300);
  g_assert_true (names_are (&inner[0], "deep|a|b"));
  for (int i = 0; i < 2; i++)
    {
      g_object_unref (inner[i].folder);
      g_ptr_array_unref (inner[i].mirror);
      g_free (inner[i].path);
    }
}

/* Thousands of changes while the folder is open, and one more after them. */
static void
test_flood (Fixture *f, gconstpointer data)
{
  BanyanFile *first;

  touch (f, "0", 1);
  load (f);
  first = get (f, "0");
  for (guint i = 1; i <= 5000; i++)
    {
      g_autofree char *name = g_strdup_printf ("%u", i);

      touch (f, name, 0);
    }
  for (guint i = 1; i <= 5000; i += 2)
    {
      g_autofree char *name = g_strdup_printf ("%u", i);

      delete (f, name);
    }
  WAIT_FOR (f->mirror->len == 2501);
  settle (300);
  g_assert_cmpuint (f->mirror->len, ==, 2501);
  for (guint i = 0; i < f->mirror->len; i++)
    g_assert_cmpint (atoi (banyan_file_get_name (g_ptr_array_index (f->mirror, i))), ==, (int) (2 * i));
  g_assert_true (first == g_ptr_array_index (f->mirror, 0));
  touch (f, "1", 1);
  WAIT_FOR (f->mirror->len == 2502);
}

static void
note_first (GListModel *model, guint position, guint removed, guint added, gpointer data)
{
  guint *first = data;

  if (*first == 0)
    *first = added;
}

/* What the links lead to is in the list from the start; one that does not say so in a moment stays a file until
 * it does, and then finds its place. */
static void
test_parts (Fixture *f, gconstpointer data)
{
  guint first = 0;

  touch (f, "a", 1);
  touch (f, "i", 1);
  make_folder (f, "c");
  make_link (f, "c", "to-c");
  make_link_to (f, "mute", "c", "hung");
  g_atomic_int_set (&hung, TRUE);
  g_signal_connect (f->folder, "items-changed", G_CALLBACK (note_first), &first);
  load (f);
  settle (200);
  g_assert_true (names_are (f, "c|to-c|a|hung|i") || names_are (f, "c|a|hung|i|to-c"));
  g_assert_cmpuint (first, ==, 5);
  g_assert_true (banyan_folder_awaits_links (f->folder));
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (names_are (f, "c|hung|to-c|a|i"));
  WAIT_FOR (!banyan_folder_awaits_links (f->folder));
}

/* With links that answer there is one list and no other after it. */
static void
test_links_at_once (Fixture *f, gconstpointer data)
{
  touch (f, "a", 1);
  make_folder (f, "c");
  for (int i = 0; i < 30; i++)
    {
      g_autofree char *name = g_strdup_printf ("z%02d", i);

      make_link (f, "c", name);
    }
  load (f);
  g_assert_true (links_known (f));
  g_assert_cmpstr (banyan_file_get_name (g_ptr_array_index (f->mirror, f->mirror->len - 1)), ==, "a");
  settle (300);
  g_assert_cmpuint (f->n_signals, ==, 1);
}

/* A link to a disk that does not answer: the folder is ready without it, the links after it are followed
 * once it has kept them waiting long enough, and all that time the folder can be sorted anew and tells of
 * changes. When the disk answers after all, the link is what it leads to. */
static void
test_hung_link (Fixture *f, gconstpointer data)
{
  gint64 start;

  make_folder (f, "c");
  touch (f, "a", 5);
  touch (f, "b", 1);
  for (int i = 0; i < 20; i++)
    {
      g_autofree char *name = g_strdup_printf ("l%d", i);

      make_link (f, "c", name);
    }
  make_link_to (f, "mute", "c", "hung");
  g_atomic_int_set (&hung, TRUE);
  start = g_get_monotonic_time ();
  load (f);
  g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_USEC_PER_SEC);
  touch (f, "new", 1);
  WAIT_FOR (banyan_folder_find (f->folder, "new", NULL));
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, "sort-reversed", TRUE, NULL);
  WAIT_FOR (banyan_folder_is_settled (f->folder));
  g_assert_cmpstr (banyan_file_get_name (g_ptr_array_index (f->mirror, f->mirror->len - 1)), !=, "a");
  g_assert_cmpint (g_get_monotonic_time () - start, <, 3 * G_USEC_PER_SEC);
  WAIT_FOR (kind_of (f, "l0") == BANYAN_KIND_LINK_FOLDER && kind_of (f, "l19") == BANYAN_KIND_LINK_FOLDER
            && kind_of (f, "l9") == BANYAN_KIND_LINK_FOLDER);
  g_assert_cmpint (kind_of (f, "hung"), ==, BANYAN_KIND_LINK);
  settle (500);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (kind_of (f, "hung") == BANYAN_KIND_LINK_FOLDER);
}

/* However often a folder is read or opened, a disk that hangs is asked once; and when the link leads elsewhere
 * by now, what comes from there does not count. */
static void
test_hung_once (Fixture *f, gconstpointer data)
{
  make_folder (f, "c");
  touch (f, "a", 1);
  make_link_to (f, "mute", "c", "hung");
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  load (f);
  for (int i = 0; i < 10; i++)
    {
      Fixture other = { .path = f->path };

      banyan_folder_reload (f->folder);
      WAIT_FOR (banyan_folder_is_settled (f->folder));
      other.folder = NULL;
      {
        g_autoptr (GFile) dir = g_file_new_for_path (f->path);

        other.folder = banyan_folder_new (dir);
      }
      banyan_folder_load (other.folder);
      WAIT_FOR (banyan_folder_get_state (other.folder) == BANYAN_FOLDER_READY);
      g_object_unref (other.folder);
    }
  g_assert_cmpint (g_atomic_int_get (&n_hung), ==, 1);

  /* The new question is answered before the old one. */
  delete (f, "hung");
  make_link (f, "a", "hung");
  WAIT_FOR (kind_of (f, "hung") == BANYAN_KIND_LINK_FILE);
  /* At once: before the folder is read again, and asked about anew, for having changed. */
  g_atomic_int_set (&hung, FALSE);
  settle (300);
  g_assert_cmpint (kind_of (f, "hung"), ==, BANYAN_KIND_LINK_FILE);

  /* The old one is answered while the new one hangs. */
  delete (f, "hung");
  WAIT_FOR (!banyan_folder_find (f->folder, "hung", NULL));
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  make_link_to (f, "mute", "c", "hung");
  WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
  delete (f, "hung");
  make_link_to (f, "mute too", "a", "hung");
  WAIT_FOR (g_atomic_int_get (&n_hung) == 2);
  g_atomic_int_set (&hung_let_go, 1);
  for (int i = 0; i < 50; i++)
    {
      settle (10);
      g_assert_cmpint (kind_of (f, "hung"), ==, BANYAN_KIND_LINK);
    }
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (kind_of (f, "hung") == BANYAN_KIND_LINK_FILE);
}

/* Each to a disk of its own. */
static void
make_hung_links (Fixture *f, int n)
{
  for (int i = 0; i < n; i++)
    {
      g_autofree char *disk = g_strdup_printf ("mute%d", i), *name = g_strdup_printf ("hung%d", i);

      make_link_to (f, disk, "c", name);
    }
}

static gboolean
all_folders (Fixture *f)
{
  for (guint i = 0; i < f->mirror->len; i++)
    if (!banyan_file_is_folder (g_ptr_array_index (f->mirror, i)))
      return FALSE;
  return TRUE;
}

/* Nothing changes in the folder: the links beside those that hang are followed all the same. */
static void
test_hung_left (Fixture *f, gconstpointer data)
{
  make_folder (f, "c");
  make_link (f, "c", "before");
  make_hung_links (f, 6);
  make_link (f, "c", "last");
  g_atomic_int_set (&hung, TRUE);
  load (f);
  WAIT_FOR (g_atomic_int_get (&n_hanging) == 6);
  WAIT_FOR (kind_of (f, "before") == BANYAN_KIND_LINK_FOLDER && kind_of (f, "last") == BANYAN_KIND_LINK_FOLDER);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (all_folders (f));
}

/* The answer counts though the folder has been read again and again since it was asked. */
static void
test_hung_reread (Fixture *f, gconstpointer data)
{
  make_link_to (f, "mute", "c", "hung");
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  load (f);
  for (int i = 0; i < 3; i++)
    {
      g_object_set (f->folder, "sort-reversed", i % 2 == 0, NULL);
      WAIT_FOR (banyan_folder_is_settled (f->folder));
      settle (200);
    }
  g_assert_cmpint (g_atomic_int_get (&n_hung), ==, 1);
  /* Whoever asks from now on waits for ever. */
  g_atomic_int_set (&hung_let_go, 1);
  WAIT_FOR (kind_of (f, "hung") == BANYAN_KIND_LINK_FOLDER);
}

/* Which disk a path is on: that of the last mount above it, for that lies over what was there and below. */
static void
test_mounts (Fixture *f, gconstpointer data)
{
  static const struct { const char *path, *id; } paths[] = {
    { "/fake/x/y", "902 " }, { "/fake", "902 " }, { "/fakes", "" }, { "/fake/a b/c", "903 " }, { "/fake/a", "902 " }, { "/fake/a b", "903 " },
    { "/over/in/x", "906 " }, { "/over", "906 " },
  };
  static const char *const later[] = {
    "902 1 0:2 / /fake rw - x x x\n", "903 1 0:3 / /fake/a\\040b rw - x x x\nno mount\n", "904 1 0:4 / /over rw - x x x\n905 1 0:5 / /over/in rw - x x x\n",
    "906 1 0:6 / /over rw - x x x\n",
  };
  g_autoptr (GString) text = g_string_new (NULL);
  BanyanMounts *before = banyan_mounts_read (), *mounts;

  for (guint i = 0; i < G_N_ELEMENTS (later); i++)
    g_string_append (text, later[i]);
  g_atomic_pointer_set (&fake_mounts, text->str);
  mounts = banyan_mounts_read ();
  g_assert_cmpstr (banyan_mounts_find (before, "/"), !=, "");
  for (guint i = 0; i < G_N_ELEMENTS (paths); i++)
    g_assert_true (*paths[i].id != '\0' ? g_str_has_prefix (banyan_mounts_find (mounts, paths[i].path), paths[i].id)
                                       : g_str_equal (banyan_mounts_find (mounts, paths[i].path), banyan_mounts_find (before, paths[i].path)));
  g_assert_true (banyan_mounts_have_come (mounts, before));
  g_assert_false (banyan_mounts_have_come (before, mounts));
  g_assert_false (banyan_mounts_have_come (mounts, mounts));
  banyan_mounts_unref (before);
  banyan_mounts_unref (mounts);
}

/* A link leads where the kernel says it does. */
static void
test_ways (Fixture *f, gconstpointer data)
{
  static const char *const texts[] = {
    "c", "c/", "c/.", "./c", ".//c", "c/..", "c/../a", "a", "a/", "a/.", "a/..", "a/../c", "a/x", "none", "none/..", "none/../a", ".", "..", "/", "//",
    "to-c", "to-c/", "to-c/../a", "to-a", "to-a/", "to-a/../c", "to-none", "c/in", "c/in/../a", "to-c/in/a", "c/up", "c/up/c", "round", "/proc/self/exe",
    "/proc/self/cwd", "c/closed/a", "deep0",
  };
  g_autofree char *only_kernel = NULL, *absolute = NULL;
  int ends[2], n_ours = 0, n_ways = 0;

  make_folder (f, "c");
  make_folder (f, "c/closed");
  touch (f, "a", 1);
  make_link (f, "c", "to-c");
  make_link (f, "a", "to-a");
  make_link (f, "nowhere", "to-none");
  make_link (f, "..", "c/in");
  make_link (f, "../to-c/.", "c/up");
  make_link (f, "round", "round");
  g_assert_no_errno (pipe (ends));
  only_kernel = g_strdup_printf ("/proc/self/fd/%d", ends[0]);
  make_link (f, only_kernel, "way");
  absolute = g_strconcat (f->path, "/to-c/../c", NULL);
  make_link (f, absolute, "way-top");
  for (int i = 0; i < 45; i++)
    {
      g_autofree char *name = g_strdup_printf ("deep%d", i), *next = g_strdup_printf ("deep%d", i + 1);

      make_link (f, i == 44 ? "a" : next, name);
    }
  for (guint i = 0; i < G_N_ELEMENTS (texts); i++)
    {
      g_autofree char *name = g_strdup_printf ("way%u", i);

      make_link (f, texts[i], name);
    }
  g_atomic_int_set (&n_by_name, 0);
  load_with_links (f);
  for (guint i = 0; i < f->mirror->len; i++)
    {
      BanyanFile *file = g_ptr_array_index (f->mirror, i);
      gboolean way = g_str_has_prefix (banyan_file_get_name (file), "way");
      g_autofree char *path = g_build_filename (f->path, banyan_file_get_name (file), NULL);
      struct stat status;
      BanyanKind kind;

      if (!banyan_kind_is_link (banyan_file_get_kind (file)))
        continue;
      if (syscall (SYS_newfstatat, AT_FDCWD, path, &status, 0) != 0)
        kind = BANYAN_KIND_LINK_BROKEN;
      else
        kind = S_ISDIR (status.st_mode) ? BANYAN_KIND_LINK_FOLDER : BANYAN_KIND_LINK_FILE;
      if (banyan_file_get_kind (file) != kind)
        {
          g_autofree char *text = g_file_read_link (path, NULL);

          g_test_message ("%s, which leads to %s", banyan_file_get_name (file), text);
        }
      g_assert_cmpint (banyan_file_get_kind (file), ==, kind);
      n_ours += way && kind != BANYAN_KIND_LINK_BROKEN;
      n_ways += way;
    }
  /* The kernel is asked to go the way itself only for those that cannot be gone: the broken ones, and the pipe. */
  g_assert_cmpint (g_atomic_int_get (&n_by_name), ==, n_ways - n_ours + 1);
  close (ends[0]);
  close (ends[1]);
}

/* What is on the way of a link leads elsewhere while the old disk hangs: the link is what it leads to now, and what the
 * old disk says at last is no matter. */
static void
test_way_changes (Fixture *f, gconstpointer data)
{
  g_autofree char *what = NULL, *far = NULL, *far_what = NULL, *in = NULL, *away = NULL, *mounts = NULL;

  make_folder (f, "c");
  touch (f, "a", 1);
  make_link_to (f, "mute", "c", "first");
  make_link (f, "first", "second");
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  load (f);
  WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
  settle (300);
  delete (f, "first");
  make_link (f, "a", "first");
  WAIT_FOR (kind_of (f, "second") == BANYAN_KIND_LINK_FILE);
  g_atomic_int_set (&hung, FALSE);
  settle (300);
  g_assert_cmpint (kind_of (f, "second"), ==, BANYAN_KIND_LINK_FILE);

  /* When the disk is connected anew the way begins anew, too: "in" is a link by then, and ".." is above its target. */
  make_link_to (f, "in/mute", "../../what", "third");
  what = g_build_filename (f->disk, "what", NULL);
  far = g_build_filename (f->disk, "far", "in", "mute", NULL);
  far_what = g_build_filename (f->disk, "far", "what", NULL);
  in = g_build_filename (f->disk, "in", NULL);
  g_assert_true (g_file_set_contents (what, "x", 1, NULL));
  g_assert_no_errno (g_mkdir_with_parents (far, 0755));
  g_assert_no_errno (g_mkdir_with_parents (far_what, 0755));
  g_atomic_int_set (&n_hung, 0);
  mounts = g_strdup_printf ("900 1 0:9 / %s/in/mute rw - x x x\n", f->disk);
  tell_mounts (mounts);
  g_atomic_int_set (&hung, TRUE);
  banyan_folder_reload (f->folder);
  WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
  settle (300);
  away = g_strconcat (in, " away", NULL);
  g_assert_no_errno (g_rename (in, away));
  g_assert_no_errno (symlink ("far/in", in));
  g_atomic_int_set (&hung_until, 1);
  tell_mounts (NULL);
  WAIT_FOR (kind_of (f, "third") == BANYAN_KIND_LINK_FOLDER);
}

/* No more than so many threads hang on a disk, also when the folder is read again; the links to other disks are followed
 * all the same, and those there was no room for once there is an answer. */
static void
test_hung_many (Fixture *f, gconstpointer data)
{
  Fixture other = { 0 };
  g_autofree char *mounts = NULL;
  int n;

  setup (&other, NULL);
  mounts = g_strdup_printf ("900 1 0:9 / %s rw - x x x\n901 1 0:9 / %s rw - x x x\n", f->disk, other.disk);
  tell_mounts (mounts);
  make_hung_links (f, 70);
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  load (f);
  WAIT_FOR (g_atomic_int_get (&n_hanging) >= 64);
  settle (400);
  /* Of those begun at the same time a few may pass. */
  n = g_atomic_int_get (&n_hanging);
  g_assert_cmpint (n, <=, 67);
  for (int i = 0; i < 3; i++)
    {
      banyan_folder_reload (f->folder);
      WAIT_FOR (banyan_folder_is_settled (f->folder));
      settle (200);
    }
  g_assert_cmpint (g_atomic_int_get (&n_hanging), ==, n);

  make_hung_links (&other, 6);
  make_folder (&other, "c");
  make_link (&other, "c", "last");
  load (&other);
  WAIT_FOR (kind_of (&other, "last") == BANYAN_KIND_LINK_FOLDER);
  settle (600);
  g_assert_cmpint (g_atomic_int_get (&n_hanging), >, n);
  g_assert_cmpint (g_atomic_int_get (&n_hanging), <=, n + 4);
  /* Some of them answer, and those there was no room for take the places that are free by that. */
  g_atomic_int_set (&n_hung, 1000);
  g_atomic_int_set (&hung_let_go, 10);
  WAIT_FOR (g_atomic_int_get (&n_hung) > 1000);
  settle (300);
  g_assert_cmpint (g_atomic_int_get (&n_hanging), <=, 67);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (all_folders (f) && all_folders (&other));
  WAIT_FOR (!banyan_folder_awaits_links (f->folder) && !banyan_folder_awaits_links (other.folder));
  teardown (&other, NULL);
}

/* As many as there may be hang on a disk that is connected anew, or goes: none of them takes the room of others. */
static void
test_new_disk_many (Fixture *f, gconstpointer data)
{
  g_autofree char *old = g_strdup_printf ("900 1 0:9 / %s rw - x x x\n", f->disk);
  g_autofree char *new = g_strdup_printf ("901 1 0:9 / %s rw - x x x\n", f->disk);

  make_hung_links (f, 70);
  for (int goes = 0; goes < 2; goes++)
    {
      g_autoptr (GFile) dir = g_file_new_for_path (f->path);
      int n;

      g_clear_object (&f->folder);
      f->folder = banyan_folder_new (dir);
      tell_mounts (old);
      g_atomic_int_set (&n_hung, 0);
      g_atomic_int_set (&hung_until, G_MAXINT);
      g_atomic_int_set (&hung, TRUE);
      banyan_folder_load (f->folder);
      WAIT_FOR (g_atomic_int_get (&n_hanging) >= 64);
      settle (300);
      n = g_atomic_int_get (&n_hung);
      g_atomic_int_set (&hung_until, n);
      tell_mounts (goes ? NULL : new);
      for (int i = 0; i < 70; i++)
        {
          g_autofree char *name = g_strdup_printf ("hung%d", i);

          WAIT_FOR (kind_in (f->folder, name) == BANYAN_KIND_LINK_FOLDER);
        }
      g_assert_cmpint (g_atomic_int_get (&n_hanging), ==, n);
      g_atomic_int_set (&hung, FALSE);
      WAIT_FOR (g_atomic_int_get (&n_hanging) == 0);
    }
}

/* The folder is opened by way of a link: it is the disk behind that which hangs and is connected anew. */
static void
test_through_link (Fixture *f, gconstpointer data)
{
  g_autofree char *old = g_strdup_printf ("900 1 0:9 / %s rw - x x x\n", f->path);
  g_autofree char *new = g_strdup_printf ("901 1 0:9 / %s rw - x x x\n", f->path);
  g_autofree char *door = g_build_filename (f->disk, "door", NULL);
  g_autoptr (GFile) dir = g_file_new_for_path (door);
  g_autoptr (BanyanFolder) folder = banyan_folder_new (dir);

  make_folder (f, "c");
  make_link (f, "./c", "mute");
  g_assert_no_errno (symlink (f->path, door));
  tell_mounts (old);
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung_what, HUNG_LINKS);
  g_atomic_int_set (&hung, TRUE);
  banyan_folder_load (folder);
  WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
  settle (300);
  g_assert_cmpint (kind_in (folder, "mute"), ==, BANYAN_KIND_LINK);
  g_atomic_int_set (&hung_until, 1);
  tell_mounts (new);
  WAIT_FOR (kind_in (folder, "mute") == BANYAN_KIND_LINK_FOLDER);
}

/* What leads nowhere may lead to a disk that comes, also when the folder is just being read. */
static void
test_disk_comes (Fixture *f, gconstpointer data)
{
  g_autofree char *mounts = g_strdup_printf ("900 1 0:9 / %s rw - x x x\n", f->disk);
  g_autofree char *target = g_build_filename (f->disk, "there", NULL);

  tell_mounts (NULL);
  make_link (f, target, "a");
  load_with_links (f);
  g_assert_cmpint (kind_of (f, "a"), ==, BANYAN_KIND_LINK_BROKEN);
  g_assert_no_errno (g_mkdir (target, 0755));
  settle (200);
  g_assert_cmpint (kind_of (f, "a"), ==, BANYAN_KIND_LINK_BROKEN);
  tell_mounts (mounts);
  WAIT_FOR (kind_of (f, "a") == BANYAN_KIND_LINK_FOLDER);

  /* It has been found to lead nowhere, and only the main loop does not know yet: when its icon was wanted, and when
   * the folder has just been read. */
  for (int read = 0; read < 2; read++)
    {
      WAIT_FOR (!banyan_folder_awaits_links (f->folder) && banyan_folder_is_settled (f->folder));
      settle (300);
      g_assert_no_errno (g_rmdir (target));
      tell_mounts (NULL);
      if (read)
        g_object_set (f->folder, "sort-reversed", TRUE, NULL);
      else
        {
          banyan_folder_want_details (f->folder, get (f, "a"));
          WAIT_FOR (banyan_folder_awaits_links (f->folder));
        }
      g_usleep (300 * 1000);
      g_assert_no_errno (g_mkdir (target, 0755));
      tell_mounts (mounts);
      WAIT_FOR (banyan_folder_is_settled (f->folder) && !banyan_folder_awaits_links (f->folder));
      g_assert_cmpint (kind_of (f, "a"), ==, BANYAN_KIND_LINK_FOLDER);
      g_assert_true (banyan_file_has_details (get (f, "a")) || read);
      if (!read)
        banyan_folder_drop_details (f->folder, get (f, "a"));
    }
}

static void
nothing (gpointer data)
{
}

static BanyanWalk *
walk_to (Fixture *f, const char *name)
{
  g_autoptr (GFile) dir = g_file_new_for_path (f->path);
  BanyanWalk *walk = banyan_walk_new (dir, nothing, NULL);

  banyan_walk_add (walk, name, FALSE);
  banyan_walk_start (walk);
  return walk;
}

/* A disk that takes its time, though it does not hang, holds up nobody else: there is another thread at once. */
static void
test_slow_beside (Fixture *f, gconstpointer data)
{
  BanyanWalk *slow, *good, *many[10];

  make_folder (f, "c");
  make_link (f, "c", "good");
  make_link_to (f, "mute", "c", "slow");
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  slow = walk_to (f, "slow");
  while (g_atomic_int_get (&n_hung) == 0)
    g_usleep (1000);
  /* Nobody looks yet whether it hangs: that is done by the main loop. */
  good = walk_to (f, "good");
  banyan_walk_wait (good, 5 * G_USEC_PER_SEC);
  g_assert_nonnull (banyan_walk_take (good));
  g_atomic_int_set (&hung, FALSE);
  banyan_walk_wait (slow, 5 * G_USEC_PER_SEC);
  g_assert_nonnull (banyan_walk_take (slow));
  banyan_walk_drop (slow);
  banyan_walk_drop (good);

  /* But not one for each. */
  make_hung_links (f, 10);
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  for (int i = 0; i < 10; i++)
    {
      g_autofree char *name = g_strdup_printf ("hung%d", i);

      many[i] = walk_to (f, name);
    }
  g_usleep (300 * 1000);
  g_assert_cmpint (g_atomic_int_get (&n_hung), ==, 4);
  g_atomic_int_set (&hung, FALSE);
  for (int i = 0; i < 10; i++)
    {
      banyan_walk_wait (many[i], 5 * G_USEC_PER_SEC);
      g_assert_true (banyan_walk_take (many[i]) != NULL);
      banyan_walk_drop (many[i]);
    }
}

/* A file of another machine, with a path on this one: what is asked of it is answered over there. */
#define REMOTE_TYPE_FILE (remote_file_get_type ())
G_DECLARE_FINAL_TYPE (RemoteFile, remote_file, REMOTE, FILE, GObject)

struct _RemoteFile
{
  GObject parent_instance;
  char *path;
};

static void remote_file_init_iface (GFileIface *iface);
G_DEFINE_FINAL_TYPE_WITH_CODE (RemoteFile, remote_file, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (G_TYPE_FILE, remote_file_init_iface))

static GFile *
remote_file_new (const char *path)
{
  RemoteFile *self = g_object_new (REMOTE_TYPE_FILE, NULL);

  self->path = g_strdup (path);
  return G_FILE (self);
}

static void
remote_file_finalize (GObject *object)
{
  g_free (REMOTE_FILE (object)->path);
  G_OBJECT_CLASS (remote_file_parent_class)->finalize (object);
}

static void
remote_file_init (RemoteFile *self)
{
}

static void
remote_file_class_init (RemoteFileClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = remote_file_finalize;
}

static GFile *
remote_child (GFile *file, const char *name)
{
  g_autofree char *path = g_build_filename (REMOTE_FILE (file)->path, name, NULL);

  return remote_file_new (path);
}

static gboolean
remote_is_native (GFile *file)
{
  return FALSE;
}

static char *
remote_get_path (GFile *file)
{
  return g_strdup (REMOTE_FILE (file)->path);
}

static char *
remote_get_uri (GFile *file)
{
  return g_strconcat ("far://machine", REMOTE_FILE (file)->path, NULL);
}

static GFileInfo *
remote_query_info (GFile *file, const char *attributes, GFileQueryInfoFlags flags, GCancellable *cancellable, GError **error)
{
  gboolean link = (flags & G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS) != 0;
  GFileInfo *info = g_file_info_new ();

  g_file_info_set_file_type (info, link ? G_FILE_TYPE_SYMBOLIC_LINK : G_FILE_TYPE_DIRECTORY);
  if (link)
    g_file_info_set_symlink_target (info, "/etc/passwd");
  return info;
}

static void
remote_file_init_iface (GFileIface *iface)
{
  iface->resolve_relative_path = remote_child;
  iface->is_native = remote_is_native;
  iface->get_path = remote_get_path;
  iface->get_uri = remote_get_uri;
  iface->query_info = remote_query_info;
}

/* There "/etc/passwd" is a folder, whatever it is here. */
static void
test_far_away (Fixture *f, gconstpointer data)
{
  g_autoptr (GFile) dir = remote_file_new (f->path);
  BanyanWalk *walk = banyan_walk_new (dir, nothing, NULL);
  const BanyanLink *link;

  banyan_walk_add (walk, "link", FALSE);
  banyan_walk_start (walk);
  banyan_walk_wait (walk, 5 * G_USEC_PER_SEC);
  link = banyan_walk_take (walk);
  g_assert_nonnull (link);
  g_assert_cmpint (link->facts.kind, ==, BANYAN_KIND_LINK_FOLDER);
  banyan_walk_drop (walk);
}

/* A disk that hangs holds one thread, however many links of however many folders lead there, and nothing goes on while
 * they wait; when it answers all of them are known, without anything having to happen in the folders. */
static void
test_hung_disk (Fixture *f, gconstpointer data)
{
  Fixture other = { 0 };
  g_autofree char *disk = NULL;

  make_link_to (f, "mute", "c", "hung");
  make_link_to (f, "mute", ".//c", "hung as well");
  make_link_to (f, "mute", "c/../c", "hung too");
  disk = g_build_filename (f->disk, "mute", "c", NULL);
  setup (&other, NULL);
  make_link (&other, disk, "hung elsewhere");
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  load (f);
  load (&other);
  settle (1500);
  g_assert_cmpint (g_atomic_int_get (&n_hung), ==, 1);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (all_folders (f) && all_folders (&other));
  WAIT_FOR (!banyan_folder_awaits_links (f->folder) && !banyan_folder_awaits_links (other.folder));

  /* The folder that has asked is closed by the time of the answer. */
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  banyan_folder_reload (f->folder);
  WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
  settle (200);
  make_link (&other, disk, "hung elsewhere too");
  WAIT_FOR (banyan_folder_find (other.folder, "hung elsewhere too", NULL));
  settle (500);
  g_clear_object (&f->folder);
  settle (100);
  g_assert_cmpint (g_atomic_int_get (&n_hung), ==, 1);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (kind_of (&other, "hung elsewhere too") == BANYAN_KIND_LINK_FOLDER);
  teardown (&other, NULL);
}

/* The disk is taken away though it hangs, and connected again: the old question may hang for ever, the new disk is
 * asked at once, also when the folder is just being read. Other disks that come and go ask nothing. */
static void
test_new_disk (Fixture *f, gconstpointer data)
{
  g_autofree char *old = g_strdup_printf ("900 1 0:9 / %s rw - nfs x x\n", f->disk);
  g_autofree char *others = g_strconcat (old, "910 1 8:1 / /stick rw - vfat x x\n", NULL);
  /* The kernel gives a number again once it is free. */
  g_autofree char *new = g_strdup_printf ("910 1 0:9 / %s rw - nfs x x\n", f->disk);

  make_link_to (f, "mute", "c", "hung");
  make_link_to (f, "mute", "a", "hung too");
  for (int early = 0; early < 2; early++)
    {
      g_autoptr (GFile) dir = g_file_new_for_path (f->path);
      g_autoptr (BanyanFolder) folder = banyan_folder_new (dir);

      tell_mounts (old);
      g_atomic_int_set (&n_hung, 0);
      g_atomic_int_set (&hung_let_go, 0);
      g_atomic_int_set (&hung, TRUE);
      banyan_folder_load (folder);
      WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
      if (!early)
        {
          settle (300);
          tell_mounts (others);
          settle (300);
          tell_mounts (old);
          tell_mounts (others);
          settle (300);
          g_assert_cmpint (g_atomic_int_get (&n_hung), ==, 1);
        }
      /* The new one answers, the old one never does. */
      g_atomic_int_set (&hung_until, 1);
      tell_mounts (new);
      WAIT_FOR (kind_in (folder, "hung") == BANYAN_KIND_LINK_FOLDER && kind_in (folder, "hung too") == BANYAN_KIND_LINK_FILE);
      WAIT_FOR (!banyan_folder_awaits_links (folder));
      g_atomic_int_set (&hung_until, G_MAXINT);
      g_atomic_int_set (&hung, FALSE);
      WAIT_FOR (g_atomic_int_get (&n_hanging) == 0);
    }
  tell_mounts (NULL);
}

/* The list is sorted by something else by the time of the answer: the link goes where it belongs at once. */
static void
test_hung_sorted (Fixture *f, gconstpointer data)
{
  static const BanyanSortBy orders[] = { BANYAN_SORT_SIZE, BANYAN_SORT_TYPE, BANYAN_SORT_NAME };

  g_autofree char *target = NULL;

  touch (f, "a.txt", 10);
  touch (f, "b.png", 9000);
  touch (f, "c.txt", 100);
  touch (f, "d.png", 5000);
  target = g_build_filename (f->disk, "mute.png", NULL);
  g_autofree char *text = g_strnfill (5000, 'x');
  g_assert_true (g_file_set_contents (target, text, 5000, NULL));
  make_link (f, target, "hung.png");
  for (guint i = 0; i < G_N_ELEMENTS (orders); i++)
    {
      g_autoptr (GFile) dir = g_file_new_for_path (f->path);
      g_autoptr (BanyanFolder) late = banyan_folder_new (dir);
      guint now, then;

      g_object_set (late, "sort-by", orders[(i + 2) % 3], NULL);
      g_atomic_int_set (&hung, TRUE);
      banyan_folder_load (late);
      WAIT_FOR (banyan_folder_is_settled (late) && banyan_folder_get_state (late) == BANYAN_FOLDER_READY);
      g_object_set (late, "sort-by", orders[i], NULL);
      WAIT_FOR (banyan_folder_is_settled (late));
      g_atomic_int_set (&hung, FALSE);
      WAIT_FOR (kind_in (late, "hung.png") == BANYAN_KIND_LINK_FILE);
      g_assert_true (banyan_folder_find (late, "hung.png", &now));
      banyan_folder_reload (late);
      WAIT_FOR (banyan_folder_is_settled (late) && !banyan_folder_awaits_links (late));
      g_assert_true (banyan_folder_find (late, "hung.png", &then));
      g_assert_cmpuint (now, ==, then);
      /* After the files of its kind and size, not at either end for want of them. */
      g_assert_cmpuint (now, ==, orders[i] == BANYAN_SORT_SIZE ? 3 : orders[i] == BANYAN_SORT_TYPE ? 2 : 4);
    }
}

/* The disk hangs later, when it is known already what the link is: the files beside it get their icons, the
 * link gets its own when the disk answers, and under another name it is still what it was. */
static void
test_hung_icon (Fixture *f, gconstpointer data)
{
  BanyanFile *link, *file;
  g_autoptr (GFile) dir = g_file_new_for_path (f->path);
  g_autoptr (BanyanFolder) again = NULL;
  g_autoptr (BanyanFile) same = NULL;
  guint position;

  make_folder (f, "c");
  touch (f, "a", 1);
  make_link_to (f, "mute", "", "hung");
  load_with_links (f);
  link = get (f, "hung");
  file = get (f, "a");
  g_atomic_int_set (&hung, TRUE);
  banyan_folder_want_details (f->folder, link);
  settle (100);
  banyan_folder_want_details (f->folder, file);
  WAIT_FOR (banyan_file_has_details (file));
  g_assert_false (banyan_file_has_details (link));

  move (f, "hung", "hung too");
  WAIT_FOR (banyan_folder_find (f->folder, "hung too", NULL));
  g_assert_true (get (f, "hung too") == link);
  g_assert_cmpint (kind_of (f, "hung too"), ==, BANYAN_KIND_LINK_FOLDER);
  banyan_folder_reload (f->folder);
  WAIT_FOR (banyan_folder_is_settled (f->folder));
  g_assert_cmpint (kind_of (f, "hung too"), ==, BANYAN_KIND_LINK_FOLDER);
  /* The same when the folder is being read by then. */
  slow_msec = 400;
  slow_times = 1;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, g_strrstr (f->path, "/") + 1);
  g_object_set (f->folder, "sort-by", BANYAN_SORT_TYPE, NULL);
  for (int i = 0; i < 1000 && g_atomic_int_get (&n_slow) == 0; i++)
    settle (5);
  move (f, "hung too", "hung again");
  WAIT_FOR (banyan_folder_find (f->folder, "hung again", NULL));
  g_assert_cmpint (kind_of (f, "hung again"), ==, BANYAN_KIND_LINK_FOLDER);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (banyan_file_has_details (get (f, "hung again")));

  /* Two rows of two windows wait at the same place: both get theirs. */
  again = banyan_folder_new (dir);
  banyan_folder_load (again);
  WAIT_FOR (kind_in (again, "hung again") == BANYAN_KIND_LINK_FOLDER && !banyan_folder_awaits_links (again));
  g_assert_true (banyan_folder_find (again, "hung again", &position));
  same = g_list_model_get_item (G_LIST_MODEL (again), position);
  banyan_folder_drop_details (f->folder, get (f, "hung again"));
  g_atomic_int_set (&hung_what, HUNG_STAT);
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung, TRUE);
  banyan_folder_want_details (f->folder, get (f, "hung again"));
  WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
  settle (200);
  banyan_folder_want_details (again, same);
  settle (300);
  g_assert_cmpint (g_atomic_int_get (&n_hung), ==, 1);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (banyan_file_has_details (get (f, "hung again")) && banyan_file_has_details (same));
  banyan_folder_drop_details (again, same);
  banyan_folder_drop_details (f->folder, file);
  banyan_folder_drop_details (f->folder, get (f, "hung again"));
}

static char *
icon_in (BanyanFolder *folder, const char *name)
{
  g_autoptr (BanyanFile) file = NULL;
  g_autoptr (GIcon) icon = NULL;
  guint position;

  g_assert_true (banyan_folder_find (folder, name, &position));
  file = g_list_model_get_item (G_LIST_MODEL (folder), position);
  icon = banyan_file_dup_icon (file);
  return g_icon_to_string (icon);
}

/* Links that wait at one place are still links of their own: each has the icon of its name, one that comes there makes
 * the steps before that itself, and where only the kernel can go the way it is asked for each. */
static void
test_hung_names (Fixture *f, gconstpointer data)
{
  static const char *const both[] = { "one.png", "one.txt" };
  g_autofree char *target = g_build_filename (f->disk, "mute", NULL), *by_kernel = NULL, *end = NULL, *no_way = NULL;
  g_auto (GStrv) icons = g_new0 (char *, 3);
  int ends[2];

  g_assert_true (g_file_set_contents (target, "x", 1, NULL));
  for (int i = 0; i < 2; i++)
    make_link (f, target, both[i]);
  load_with_links (f);
  for (int late = 0; late < 2; late++)
    {
      g_atomic_int_set (&n_hung, 0);
      g_atomic_int_set (&hung_what, HUNG_STAT);
      g_atomic_int_set (&hung, late);
      banyan_folder_want_details (f->folder, get (f, both[0]));
      WAIT_FOR (!late || g_atomic_int_get (&n_hung) == 1);
      settle (200);
      banyan_folder_want_details (f->folder, get (f, both[1]));
      settle (200);
      g_assert_cmpint (g_atomic_int_get (&n_hung), ==, late);
      if (late)
        {
          g_atomic_int_set (&n_by_name, 0);
          make_link (f, target, "way");
          WAIT_FOR (banyan_folder_find (f->folder, "way", NULL));
          settle (300);
        }
      g_atomic_int_set (&hung, FALSE);
      for (int i = 0; i < 2; i++)
        {
          g_autofree char *icon = NULL;

          WAIT_FOR (banyan_file_has_details (get (f, both[i])));
          icon = icon_in (f->folder, both[i]);
          if (late)
            g_assert_cmpstr (icon, ==, icons[i]);
          else
            icons[i] = g_steal_pointer (&icon);
          banyan_folder_drop_details (f->folder, get (f, both[i]));
        }
    }
  g_assert_cmpstr (icons[0], !=, icons[1]);
  WAIT_FOR (kind_of (f, "way") == BANYAN_KIND_LINK_FILE);
  g_assert_cmpint (g_atomic_int_get (&n_by_name), ==, 0);

  g_assert_no_errno (pipe (ends));
  by_kernel = g_strdup_printf ("/proc/self/fd/%d", ends[0]);
  end = g_file_read_link (by_kernel, NULL);
  no_way = g_strconcat ("/proc/self/fd/", end, NULL);
  g_atomic_int_set (&n_hung, 0);
  g_atomic_int_set (&hung_what, HUNG_FOLLOW);
  g_atomic_int_set (&hung, TRUE);
  make_link (f, by_kernel, "mute way");
  WAIT_FOR (g_atomic_int_get (&n_hung) == 1);
  settle (200);
  make_link (f, no_way, "mute no way");
  WAIT_FOR (g_atomic_int_get (&n_hung) == 2);
  g_atomic_int_set (&hung, FALSE);
  WAIT_FOR (kind_of (f, "mute way") == BANYAN_KIND_LINK_FILE && kind_of (f, "mute no way") == BANYAN_KIND_LINK_BROKEN);
  close (ends[0]);
  close (ends[1]);
}

/* A folder that is read again, or sorted anew, keeps what is known of its links: they do not go to the files and back. */
static void
test_links_stay (Fixture *f, gconstpointer data)
{
  make_folder (f, "c");
  touch (f, "a", 1);
  make_link (f, "c", "to-c");
  load_with_links (f);
  g_assert_true (names_are (f, "c|to-c|a"));
  f->n_signals = 0;
  banyan_folder_reload (f->folder);
  WAIT_FOR (banyan_folder_is_settled (f->folder));
  settle (200);
  g_assert_cmpuint (f->n_signals, ==, 0);
  g_object_set (f->folder, "sort-reversed", TRUE, NULL);
  WAIT_FOR (names_are (f, "to-c|c|a"));
  settle (200);
  g_assert_cmpuint (f->n_signals, ==, 1);
  /* A link that is written anew leads elsewhere. */
  delete (f, "to-c");
  make_link (f, "a", "to-c");
  WAIT_FOR (names_are (f, "c|to-c|a"));
  g_assert_cmpint (kind_of (f, "to-c"), ==, BANYAN_KIND_LINK_FILE);
}

/* The disk of a folder does not answer: the main thread waits for none of it, not for the folder, nor for
 * another one that is closed or opened meanwhile. */
static void
test_asleep (Fixture *f, gconstpointer data)
{
  Fixture other[2] = { { 0 }, { 0 } };
  gint64 start, longest = 0;

  setup (&other[0], NULL);
  setup (&other[1], NULL);
  load (&other[0]);
  touch (f, "a", 1);
  g_atomic_int_set (&n_watched_asleep, 0);
  g_atomic_pointer_set (&asleep_name, g_strrstr (f->path, "/") + 1);
  start = g_get_monotonic_time ();
  banyan_folder_load (f->folder);
  longest = MAX (longest, g_get_monotonic_time () - start);
  settle (100);
  start = g_get_monotonic_time ();
  g_clear_object (&other[0].folder);
  banyan_folder_load (other[1].folder);
  longest = MAX (longest, g_get_monotonic_time () - start);
  g_assert_cmpint (longest, <, 300 * 1000);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_READING);
  g_assert_false (banyan_folder_is_settled (f->folder));
  WAIT_FOR (banyan_folder_get_state (other[1].folder) == BANYAN_FOLDER_READY);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_READING);
  WAIT_FOR (names_are (f, "a"));
  g_assert_cmpint (g_atomic_int_get (&n_watched_asleep), ==, 0);
  touch (f, "b", 1);
  WAIT_FOR (names_are (f, "a|b"));
  teardown (&other[0], NULL);
  teardown (&other[1], NULL);
}

/* Closed while it is being read, and while icons are: nothing arrives afterwards. */
static void
test_abandoned (Fixture *f, gconstpointer data)
{
  for (guint i = 0; i < 3000; i++)
    {
      g_autofree char *name = g_strdup_printf ("%u", i);

      touch (f, name, 0);
    }
  banyan_folder_load (f->folder);
  f->n_signals = 0;
  g_clear_object (&f->folder);
  settle (300);
  g_assert_cmpuint (f->n_signals, ==, 0);
}

/* A reading given up for a new order still waits for the disk; meanwhile a file it knows gets another
 * name. Under AddressSanitizer this fails if the reading looks at the old one. */
static void
test_renamed_under_reading (Fixture *f, gconstpointer data)
{
  touch (f, "a", 1);
  touch (f, "b", 1);
  touch (f, "c", 1);
  load (f);
  slow_msec = 800;
  slow_times = 1;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, "b");
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, NULL);
  /* Nothing wakes the main loop when the thread gets there. */
  for (int i = 0; i < 1000 && g_atomic_int_get (&n_slow) == 0; i++)
    settle (5);
  g_assert_cmpint (g_atomic_int_get (&n_slow), >, 0);
  g_object_set (f->folder, "sort-by", BANYAN_SORT_NAME, NULL);
  /* The second reading ends while the first is still out, and still finds the old name. */
  settle (150);
  move (f, "b", "x");
  WAIT_FOR (names_are (f, "a|c|x"));
  settle (900);
  g_assert_true (names_are (f, "a|c|x"));
}

/* A file that gets another name while the folder is being read is the record it was. */
static void
test_renamed_while_reading (Fixture *f, gconstpointer data)
{
  BanyanFile *file;

  touch (f, "a", 1);
  touch (f, "b", 1);
  touch (f, "slow", 1);
  load (f);
  file = get (f, "a");
  slow_msec = 600;
  slow_times = 1;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, g_strrstr (f->path, "/") + 1);
  /* The reading waits before its first name, and the file is another by then. */
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, NULL);
  for (int i = 0; i < 1000 && g_atomic_int_get (&n_slow) == 0; i++)
    settle (5);
  move (f, "a", "z");
  WAIT_FOR (names_are (f, "b|slow|z"));
  g_assert_true (file == get (f, "z"));
  settle (300);
  g_assert_true (names_are (f, "b|slow|z"));
  g_assert_true (file == get (f, "z"));
}

/* As get(), held: the place of a record that went may be that of a new one. */
static BanyanFile *
hold (Fixture *f, const char *name)
{
  return g_object_ref (get (f, name));
}

/* A file is the record it was, whatever the model is doing when it gets another name: the order is another at the same time. */
static void
test_renamed_with_order (Fixture *f, gconstpointer data)
{
  g_autoptr (BanyanFile) file = NULL;

  touch (f, "a", 3);
  touch (f, "b", 2);
  load (f);
  settle (1500);
  file = hold (f, "a");
  /* Heard of, and not looked at yet. */
  move (f, "a", "z");
  settle (30);
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, NULL);
  WAIT_FOR (names_are (f, "b|z"));
  g_assert_true (file == get (f, "z"));
  /* And while the disk is asked about it. */
  settle (1500);
  slow_msec = 600;
  slow_times = 1;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, "y");
  move (f, "z", "y");
  WAIT_FOR (g_atomic_int_get (&n_slow) > 0);
  g_object_set (f->folder, "sort-by", BANYAN_SORT_NAME, NULL);
  WAIT_FOR (names_are (f, "b|y"));
  g_assert_true (file == get (f, "y"));
}

/* More names at once than are looked at one by one. */
static void
test_renamed_many (Fixture *f, gconstpointer data)
{
  BanyanFile *file[120];

  for (int i = 0; i < 120; i++)
    {
      g_autofree char *name = g_strdup_printf ("a%d", i);

      touch (f, name, 1);
    }
  load (f);
  settle (1500);
  for (int i = 0; i < 120; i++)
    {
      g_autofree char *name = g_strdup_printf ("a%d", i);

      file[i] = hold (f, name);
    }
  for (int i = 0; i < 120; i++)
    {
      g_autofree char *from = g_strdup_printf ("a%d", i), *to = g_strdup_printf ("b%d", i);

      move (f, from, to);
    }
  WAIT_FOR (g_str_equal (banyan_file_get_name (g_ptr_array_index (f->mirror, 0)), "b0") && f->mirror->len == 120);
  WAIT_FOR (banyan_folder_is_settled (f->folder));
  for (int i = 0; i < 120; i++)
    {
      g_autofree char *name = g_strdup_printf ("b%d", i);

      g_assert_true (file[i] == get (f, name));
      g_object_unref (file[i]);
    }
}

/* FIRST becomes SECOND, and while the disk is asked about one of the two, LAST. */
static void
rename_twice (Fixture *f, const char *first, const char *second, const char *last)
{
  g_autoptr (BanyanFile) file = NULL;

  touch (f, first, 1);
  WAIT_FOR (banyan_folder_find (f->folder, first, NULL));
  settle (1500);
  file = hold (f, first);
  slow_msec = 400;
  slow_times = 1;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, first);
  move (f, first, second);
  WAIT_FOR (g_atomic_int_get (&n_slow) > 0);
  move (f, second, last);
  WAIT_FOR (banyan_folder_find (f->folder, last, NULL));
  g_assert_true (file == get (f, last));
}

/* The disk is asked about FILE and BESIDE, for another reason, and FILE becomes LAST meanwhile. */
static void
rename_while_asked (Fixture *f, const char *name, const char *beside, const char *last)
{
  g_autoptr (BanyanFile) file = NULL;

  touch (f, name, 1);
  touch (f, beside, 1);
  WAIT_FOR (banyan_folder_find (f->folder, name, NULL) && banyan_folder_find (f->folder, beside, NULL));
  settle (1500);
  file = hold (f, name);
  slow_msec = 400;
  slow_times = 1;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, beside);
  set_time (f, name, 1000);
  set_time (f, beside, 1000);
  WAIT_FOR (g_atomic_int_get (&n_slow) > 0);
  move (f, name, last);
  WAIT_FOR (banyan_folder_find (f->folder, last, NULL));
  g_assert_true (file == get (f, last));
}

/* A file gets one more name while the disk is asked about the first: when the answers come neither of the two is there. In which
 * order it is asked is up to the names: it is tried both ways. */
static void
test_renamed_twice (Fixture *f, gconstpointer data)
{
  load (f);
  rename_twice (f, "a", "b", "c");
  rename_twice (f, "e", "d", "f");
  rename_while_asked (f, "g", "h", "i");
  rename_while_asked (f, "k", "j", "l");
  WAIT_FOR (names_are (f, "c|f|h|i|j|l"));
}

/* Two files change their names with each other, and three among themselves: each record stays with its file, by a few names and
 * by many. */
static void
test_exchanged (Fixture *f, gconstpointer data)
{
  g_autoptr (BanyanFile) a = NULL;
  g_autoptr (BanyanFile) b = NULL;
  g_autoptr (BanyanFile) c = NULL;

  touch (f, "a", 1);
  touch (f, "b", 2);
  touch (f, "c", 3);
  load (f);
  settle (1500);
  a = hold (f, "a");
  b = hold (f, "b");
  c = hold (f, "c");
  move (f, "a", "t");
  move (f, "b", "a");
  move (f, "t", "b");
  WAIT_FOR (get (f, "b") == a);
  g_assert_true (get (f, "a") == b);
  g_assert_true (names_are (f, "a|b|c"));

  settle (1500);
  move (f, "a", "t");
  move (f, "c", "a");
  move (f, "b", "c");
  move (f, "t", "b");
  WAIT_FOR (get (f, "b") == b);
  g_assert_true (get (f, "c") == a && get (f, "a") == c);

  /* One of the two is no more: what has its name is the other. */
  settle (1500);
  move (f, "a", "t");
  move (f, "b", "a");
  move (f, "t", "b");
  delete (f, "b");
  WAIT_FOR (names_are (f, "a|c"));
  g_assert_true (get (f, "a") == b);

  /* The folder is read for it. */
  settle (1500);
  move (f, "a", "t");
  move (f, "c", "a");
  move (f, "t", "c");
  settle (20);
  g_object_set (f->folder, "sort-reversed", TRUE, NULL);
  WAIT_FOR (names_are (f, "c|a"));
  g_assert_true (get (f, "c") == b && get (f, "a") == a);
}

/* A file made under the name another one left is a new one, and that one goes on as it was. */
static void
test_name_taken (Fixture *f, gconstpointer data)
{
  g_autoptr (BanyanFile) file = NULL;

  touch (f, "a", 1);
  load (f);
  settle (1500);
  file = hold (f, "a");
  move (f, "a", "b");
  touch (f, "a", 2);
  move (f, "a", "c");
  WAIT_FOR (names_are (f, "b|c"));
  g_assert_true (file == get (f, "b"));
}

/* A second after the last change the model compares the folder with what it was, and sees that it is another before anything is
 * heard of the rename. */
static void
test_late_news (Fixture *f, gconstpointer data)
{
  g_autoptr (BanyanFile) file = NULL;

  touch (f, "a", 1);
  touch (f, "m", 1);
  load (f);
  file = hold (f, "a");
  settle (300);
  g_atomic_int_set (&n_held, 0);
  set_time (f, "m", 1000);
  settle (200);
  g_atomic_pointer_set (&held_path, f->path);
  WAIT_FOR (g_atomic_int_get (&n_held) > 0);
  g_atomic_int_set (&late_msec, 30);
  move (f, "a", "z");
  g_atomic_pointer_set (&held_path, NULL);
  WAIT_FOR (names_are (f, "m|z"));
  g_assert_true (file == get (f, "z"));
}

/* One file that cannot be looked at is listed, and hides none of the others. */
static void
test_unreadable (Fixture *f, gconstpointer data)
{
  touch (f, "a", 3);
  touch (f, "bad", 2);
  touch (f, "c", 1);
  g_atomic_pointer_set (&bad_name, "bad");
  g_object_set (f->folder, "sort-by", BANYAN_SORT_SIZE, NULL);
  load (f);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_READY);
  g_assert_true (names_are (f, "bad|c|a"));

  /* The same for a file that comes later. */
  g_object_set (f->folder, "sort-by", BANYAN_SORT_NAME, NULL);
  WAIT_FOR (names_are (f, "a|bad|c"));
  g_atomic_pointer_set (&bad_name, "bad2");
  touch (f, "bad2", 1);
  WAIT_FOR (names_are (f, "a|bad|bad2|c"));
}

/* Many files that move at once are one change of the list: GTK goes through all that is selected at
 * every one. */
static void
test_one_signal (Fixture *f, gconstpointer data)
{
  char name[8];

  for (int i = 0; i < 100; i++)
    {
      g_snprintf (name, sizeof name, "%d", i);
      touch (f, name, 1);
      set_time (f, name, 1000 + i);
    }
  g_object_set (f->folder, "sort-by", BANYAN_SORT_MODIFIED, NULL);
  load (f);
  settle (300);
  f->n_signals = 0;
  for (int i = 0; i < 50; i++)
    {
      g_snprintf (name, sizeof name, "%d", i);
      set_time (f, name, 2000 + i);
    }
  WAIT_FOR (strcmp (banyan_file_get_name (g_ptr_array_index (f->mirror, 99)), "49") == 0);
  settle (300);
  g_assert_cmpstr (banyan_file_get_name (g_ptr_array_index (f->mirror, 0)), ==, "50");
  /* The changes may fall into a few batches, not into one for each file. */
  g_assert_cmpuint (f->n_signals, <=, 5);
}

/* While changes keep coming the folder is read less and less often, also when a reading takes long. */
static void
test_backoff (Fixture *f, gconstpointer data)
{
  gint64 end;
  char name[8];

  touch (f, "slow", 1);
  for (int i = 0; i < 150; i++)
    {
      g_snprintf (name, sizeof name, "%d", i);
      touch (f, name, 1);
    }
  g_object_set (f->folder, "sort-by", BANYAN_SORT_MODIFIED, NULL);
  load (f);
  slow_msec = 400;
  slow_times = 1000;
  g_atomic_int_set (&n_slow, 0);
  g_atomic_pointer_set (&slow_name, "slow");
  end = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
  for (int round = 0; g_get_monotonic_time () < end; round++)
    {
      for (int i = 0; i < 150; i++)
        {
          g_snprintf (name, sizeof name, "%d", i);
          set_time (f, name, 1000 + round * 7 + i);
        }
      settle (50);
    }
  g_test_message ("%d readings in 5 s", g_atomic_int_get (&n_slow));
  g_assert_cmpint (g_atomic_int_get (&n_slow), >, 1);
  g_assert_cmpint (g_atomic_int_get (&n_slow), <=, 6);
}

/* The kernel dropped a change of this folder among others that arrived. */
static void
test_lost (Fixture *f, gconstpointer data)
{
  touch (f, "a", 1);
  touch (f, "lost-old", 1);
  load (f);
  g_atomic_int_set (&n_lost, 0);
  g_atomic_pointer_set (&lost_prefix, "lost");
  touch (f, "lost-new", 1);
  delete (f, "lost-old");
  touch (f, "z", 1);
  WAIT_FOR (names_are (f, "a|lost-new|z"));
  g_assert_cmpint (g_atomic_int_get (&n_lost), >, 0);
}

/* The folder itself was deleted and nobody heard of it: with the next change elsewhere it is found gone. */
static void
test_lost_folder (Fixture *f, gconstpointer data)
{
  Fixture other = { 0 };

  setup (&other, NULL);
  load (f);
  load (&other);
  g_atomic_int_set (&lost_all, TRUE);
  g_assert_no_errno (g_rmdir (f->path));
  settle (400);
  g_atomic_int_set (&lost_all, FALSE);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_READY);
  touch (&other, "a", 1);
  WAIT_FOR (banyan_folder_get_state (f->folder) == BANYAN_FOLDER_FAILED);
  g_assert_error (banyan_folder_get_error (f->folder), G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
  teardown (&other, NULL);
}

static void
note_renamed (BanyanFolder *folder, const char *from, const char *to, gpointer data)
{
  g_string_append_printf (data, "%s>%s ", from, to);
}

static void
note_state (BanyanFolder *folder, gpointer data)
{
  *(BanyanFolderState *) data = banyan_folder_get_state (folder);
}

static void
note_state_when_changed (BanyanFolder *folder, guint position, guint removed, guint added, gpointer data)
{
  note_state (folder, data);
}

/* A folder that is watched and not read tells who got another name, and stays unread. One that is read
 * says when it is done, with the state it has then: a list that is empty because the folder is gone is
 * never told of as that of a folder that is fine. */
static void
test_told (Fixture *f, gconstpointer data)
{
  g_autoptr (GString) renamed = g_string_new (NULL);
  g_autofree char *moved = NULL;
  BanyanFolderState state = BANYAN_FOLDER_READING;

  touch (f, "a", 1);
  g_signal_connect (f->folder, "renamed", G_CALLBACK (note_renamed), renamed);
  banyan_folder_watch (f->folder);
  settle (200);
  move (f, "a", "b");
  WAIT_FOR (renamed->len > 0);
  g_assert_cmpstr (renamed->str, ==, "a>b ");
  settle (300);
  g_assert_cmpint (banyan_folder_get_state (f->folder), ==, BANYAN_FOLDER_READING);
  g_assert_cmpuint (f->n_signals, ==, 0);

  load (f);
  g_assert_true (names_are (f, "b"));
  g_signal_connect (f->folder, "updated", G_CALLBACK (note_state), &state);
  /* The name is another, the place and the record are the same. */
  move (f, "b", "c");
  WAIT_FOR (state == BANYAN_FOLDER_READY);
  g_assert_true (names_are (f, "c"));
  g_assert_true (banyan_folder_is_settled (f->folder));

  /* The list is emptied and told of once more, now by a folder that failed. */
  g_signal_connect (f->folder, "items-changed", G_CALLBACK (note_state_when_changed), &state);
  moved = g_strconcat (f->path, ".moved", NULL);
  g_assert_no_errno (g_rename (f->path, moved));
  WAIT_FOR (f->mirror->len == 0);
  g_assert_cmpint (state, ==, BANYAN_FOLDER_FAILED);
  g_assert_no_errno (g_rename (moved, f->path));
}

/* A folder that is only watched is watched under its new name too. */
static void
test_watch_moved (Fixture *f, gconstpointer data)
{
  g_autoptr (GString) renamed = g_string_new (NULL);
  g_autofree char *old = f->path;
  g_autoptr (GFile) dir = NULL;

  touch (f, "a", 1);
  g_signal_connect (f->folder, "renamed", G_CALLBACK (note_renamed), renamed);
  banyan_folder_watch (f->folder);
  settle (200);
  f->path = g_strconcat (old, ".moved", NULL);
  g_assert_no_errno (g_rename (old, f->path));
  dir = g_file_new_for_path (f->path);
  banyan_folder_move (f->folder, dir);
  settle (200);
  move (f, "a", "b");
  WAIT_FOR (renamed->len > 0);
  g_assert_cmpstr (renamed->str, ==, "a>b ");
}

/* Changes of another open folder took all the room: of this one nothing was heard at all. That one only
 * says that a file is being written, which changes neither folder. */
static void
test_lost_to_another (Fixture *f, gconstpointer data)
{
  Fixture other = { 0 };
  g_autofree char *path = NULL;
  int fd;

  setup (&other, NULL);
  touch (&other, "log", 1);
  touch (f, "a", 1);
  load (f);
  load (&other);
  g_atomic_int_set (&n_lost, 0);
  g_atomic_pointer_set (&lost_prefix, "lost");
  touch (f, "lost-new", 1);
  path = g_build_filename (other.path, "log", NULL);
  fd = g_open (path, O_WRONLY | O_CLOEXEC, 0);
  g_assert_cmpint (fd, >=, 0);
  g_assert_cmpint (write (fd, "x", 1), ==, 1);
  WAIT_FOR (names_are (f, "a|lost-new"));
  g_assert_cmpint (g_atomic_int_get (&n_lost), >, 0);
  g_close (fd, NULL);
  teardown (&other, NULL);
}

/* A file written to for a while, with the folder as it was: the folder is not read for that. */
static void
test_nothing_lost (Fixture *f, gconstpointer data)
{
  g_autofree char *path = g_build_filename (f->path, "log", NULL);
  int fd;

  touch (f, "log", 1);
  load (f);
  f->n_signals = 0;
  g_atomic_int_set (&n_readings, 0);
  g_atomic_pointer_set (&counted_path, f->path);
  fd = g_open (path, O_WRONLY | O_CLOEXEC, 0);
  g_assert_cmpint (fd, >=, 0);
  for (int i = 0; i < 10; i++)
    {
      g_assert_cmpint (write (fd, "x", 1), ==, 1);
      settle (50);
    }
  g_close (fd, NULL);
  settle (2500);
  g_assert_cmpint (g_atomic_int_get (&n_readings), ==, 0);
  g_assert_cmpuint (f->n_signals, ==, 0);

  /* A new file is looked at at once; the folder is read once more when all is quiet, and tells nothing new. */
  touch (f, "new", 1);
  WAIT_FOR (names_are (f, "log|new"));
  settle (3500);
  g_assert_cmpint (g_atomic_int_get (&n_readings), ==, 1);
  g_assert_cmpuint (f->n_signals, ==, 1);
}

/* A time no clock shows: more microseconds than a 64-bit number holds. */
static void
test_absurd_time (Fixture *f, gconstpointer data)
{
  touch (f, "a", 1);
  touch (f, "b", 1);
  set_time (f, "a", 20000000000000);
  g_object_set (f->folder, "sort-by", BANYAN_SORT_MODIFIED, NULL);
  load (f);
  g_assert_cmpuint (f->mirror->len, ==, 2);
#if GLIB_SIZEOF_VOID_P == 8
  {
    g_autofree char *path = g_build_filename (f->path, "a", NULL);
    GStatBuf info;

    /* Where the file system can hold it, it is the newest. */
    if (g_stat (path, &info) == 0 && info.st_mtime == 20000000000000)
      g_assert_true (names_are (f, "b|a"));
  }
#endif
}

static void
count_changed (BanyanFile *file, gpointer data)
{
  ++*(guint *) data;
}

static void
test_icons (Fixture *f, gconstpointer data)
{
  BanyanFile *file;
  guint n_changed = 0;
  g_autoptr (GIcon) guess = NULL;
  g_autoptr (GIcon) icon = NULL;
  g_autofree char *guess_name = NULL;
  g_autofree char *name = NULL;
  g_autofree char *path = g_build_filename (f->path, "script", NULL);

  /* The name says nothing about it, its first line does. */
  g_assert_true (g_file_set_contents (path, "#!/bin/sh\nexit 0\n", -1, NULL));
  load (f);
  file = get (f, "script");
  g_signal_connect (file, "changed", G_CALLBACK (count_changed), &n_changed);
  guess = banyan_file_dup_icon (file);
  g_assert_false (banyan_file_has_details (file));
  banyan_folder_want_details (f->folder, file);
  WAIT_FOR (n_changed > 0);
  g_assert_true (banyan_file_has_details (file));
  icon = banyan_file_dup_icon (file);
  guess_name = g_icon_to_string (guess);
  name = g_icon_to_string (icon);
  g_assert_cmpstr (name, !=, guess_name);
  /* Kept only while a row shows the file. */
  banyan_folder_drop_details (f->folder, file);
  g_assert_false (banyan_file_has_details (file));
}

/* What a row shows beside the icon, in an order that has no use for it: a link shows what it leads to. When one that
 * nobody hears of changes, whoever shows it asks again. */
static void
test_details (Fixture *f, gconstpointer data)
{
  static const char *const all[] = { "a.png", "sub", "in", "out", "broken" };
  const BanyanDetails *details;

  touch (f, "a.png", 300);
  set_time (f, "a.png", 1000);
  make_folder (f, "sub");
  make_link (f, "a.png", "in");
  make_link_to (f, "one", "a", "out");
  make_link (f, "nowhere", "broken");
  load_with_links (f);
  banyan_folder_set_show_times (f->folder, TRUE);
  for (guint i = 0; i < G_N_ELEMENTS (all); i++)
    banyan_folder_want_details (f->folder, get (f, all[i]));
  /* The one that leads nowhere has them of its own. */
  for (guint i = 0; i < G_N_ELEMENTS (all); i++)
    WAIT_FOR (banyan_file_has_details (get (f, all[i])));
  details = banyan_file_get_details (get (f, "a.png"));
  g_assert_cmpint (details->size, ==, 300);
  g_assert_cmpint (details->modified, ==, 1000 * G_USEC_PER_SEC);
  g_assert_cmpstr (details->type, ==, "PNG image");
  g_assert_cmpint (banyan_file_get_details (get (f, "in"))->size, ==, 300);
  g_assert_cmpint (banyan_file_get_details (get (f, "out"))->size, ==, 1);
  g_assert_cmpstr (banyan_file_get_details (get (f, "sub"))->type, ==, "Folder");

  touch (f, "a.png", 700);
  WAIT_FOR (banyan_file_get_details (get (f, "a.png"))->size == 700 && banyan_file_get_details (get (f, "in"))->size == 700);
  touch_on_disk (f, "one/a", 50);
  settle (300);
  g_assert_cmpint (banyan_file_get_details (get (f, "out"))->size, ==, 1);
  banyan_folder_look_again (f->folder, NULL);
  WAIT_FOR (banyan_file_get_details (get (f, "out"))->size == 50);
  set_time (f, "sub", 2000);
  WAIT_FOR (banyan_file_get_details (get (f, "sub"))->modified == 2000 * G_USEC_PER_SEC);
  touch (f, "sub/new", 1);
  banyan_folder_look_again (f->folder, "sub");
  WAIT_FOR (banyan_file_get_details (get (f, "sub"))->modified > 2000 * G_USEC_PER_SEC);
  for (guint i = 0; i < G_N_ELEMENTS (all); i++)
    banyan_folder_drop_details (f->folder, get (f, all[i]));
  g_assert_null (banyan_file_get_details (get (f, "a.png")));
}

#define ADD(name_, func_) g_test_add ("/folder/" name_, Fixture, NULL, setup, func_, teardown)

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C.UTF-8");
  g_test_init (&argc, &argv, NULL);
  ADD ("read", test_read);
  ADD ("empty", test_empty);
  ADD ("hidden", test_hidden);
  ADD ("prefix", test_prefix);
  ADD ("links", test_links);
  ADD ("link-targets", test_link_targets);
  ADD ("missing", test_missing);
  ADD ("denied", test_denied);
  ADD ("order", test_order);
  ADD ("order-of-links", test_order_of_links);
  ADD ("order-of-folders", test_order_of_folders);
  ADD ("changes", test_changes);
  ADD ("folder-gone", test_folder_gone);
  ADD ("moved", test_moved);
  ADD ("flood", test_flood);
  ADD ("parts", test_parts);
  ADD ("links-at-once", test_links_at_once);
  ADD ("hung-link", test_hung_link);
  ADD ("hung-once", test_hung_once);
  ADD ("hung-reread", test_hung_reread);
  ADD ("hung-left", test_hung_left);
  ADD ("hung-many", test_hung_many);
  ADD ("hung-disk", test_hung_disk);
  ADD ("new-disk", test_new_disk);
  ADD ("new-disk-many", test_new_disk_many);
  ADD ("through-link", test_through_link);
  ADD ("disk-comes", test_disk_comes);
  ADD ("slow-beside", test_slow_beside);
  ADD ("far-away", test_far_away);
  ADD ("mounts", test_mounts);
  ADD ("ways", test_ways);
  ADD ("way-changes", test_way_changes);
  ADD ("hung-sorted", test_hung_sorted);
  ADD ("hung-icon", test_hung_icon);
  ADD ("hung-names", test_hung_names);
  ADD ("links-stay", test_links_stay);
  ADD ("asleep", test_asleep);
  ADD ("abandoned", test_abandoned);
  ADD ("icons", test_icons);
  ADD ("details", test_details);
  ADD ("renamed-under-reading", test_renamed_under_reading);
  ADD ("renamed-while-reading", test_renamed_while_reading);
  ADD ("renamed-with-order", test_renamed_with_order);
  ADD ("renamed-many", test_renamed_many);
  ADD ("renamed-twice", test_renamed_twice);
  ADD ("exchanged", test_exchanged);
  ADD ("name-taken", test_name_taken);
  ADD ("late-news", test_late_news);
  ADD ("unreadable", test_unreadable);
  ADD ("one-signal", test_one_signal);
  ADD ("backoff", test_backoff);
  ADD ("absurd-time", test_absurd_time);
  ADD ("lost", test_lost);
  ADD ("lost-to-another", test_lost_to_another);
  ADD ("nothing-lost", test_nothing_lost);
  ADD ("lost-folder", test_lost_folder);
  ADD ("told", test_told);
  ADD ("watch-moved", test_watch_moved);
  return g_test_run ();
}
