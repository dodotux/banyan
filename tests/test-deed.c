/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
/*
 * What is done to the files of the user (banyan-deed.c), against docs/interface.md ("What it writes"): on real files with
 * something in them, in a home of its own, and after every step all of the folder is compared, names and content, not only
 * the file that was meant. The trash is that of GIO.
 *
 * Disks there are none of here are made by this program's own renameat2() and lstat(), which the module then calls in place of
 * libc's: one where another program is quicker by a moment, one that cannot rename without replacing, one that takes small
 * and large letters for the same. And /dev/shm is another disk than the home; GIO puts nothing into a trash there, so that is
 * done here in its place, as the specification has it.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <glib/gstdio.h>

#include "banyan-deed.h"

static char *home, *work;

/* What the disk is like. */
static const char *quicker; /* another program makes this file just before one is to be renamed to it */
static gboolean simple;     /* it cannot rename without replacing */
static gboolean caseless;
static int n_replacing; /* times a file might have taken the place of another */

static char *
real_name (const char *path)
{
  g_autofree char *folder = g_path_get_dirname (path), *base = g_path_get_basename (path);
  g_autoptr (GDir) dir = caseless ? g_dir_open (folder, 0, NULL) : NULL;
  const char *name;

  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    if (g_ascii_strcasecmp (name, base) == 0)
      return g_build_filename (folder, name, NULL);
  return g_strdup (path);
}

int
lstat (const char *restrict path, struct stat *restrict info)
{
  g_autofree char *real = real_name (path);

  return fstatat (AT_FDCWD, real, info, AT_SYMLINK_NOFOLLOW);
}

int
renameat2 (int from_dir, const char *from, int to_dir, const char *to, unsigned int flags)
{
  if (quicker != NULL)
    {
      g_assert_true (g_file_set_contents (quicker, "quicker", -1, NULL));
      quicker = NULL;
      n_replacing = 0; /* GLib writes so */
    }
  if (simple && flags != 0)
    {
      errno = EINVAL;
      return -1;
    }
  if (caseless && flags != 0)
    {
      struct stat info;

      if (lstat (to, &info) == 0)
        {
          errno = EEXIST;
          return -1;
        }
    }
  if (flags == 0)
    n_replacing++;
  return (int) syscall (SYS_renameat2, from_dir, from, to_dir, to, flags);
}

int
rename (const char *from, const char *to)
{
  n_replacing++;
  return (int) syscall (SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, 0);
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
put (const char *folder, const char *name, const char *text)
{
  g_autofree char *path = g_build_filename (folder, name, NULL);

  g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static int
by_name (gconstpointer a, gconstpointer b)
{
  return strcmp (*(const char *const *) a, *(const char *const *) b);
}

/* All there is in FOLDER: "a=text b/ b/c=text l>target". */
static void
list (const char *folder, const char *prefix, GPtrArray *all)
{
  g_autoptr (GDir) dir = g_dir_open (folder, 0, NULL);
  const char *name;

  while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    {
      g_autofree char *path = g_build_filename (folder, name, NULL), *shown = g_strconcat (prefix, name, NULL);
      g_autofree char *link = g_file_read_link (path, NULL);
      g_autofree char *text = NULL;

      if (link != NULL)
        g_ptr_array_add (all, g_strconcat (shown, ">", link, NULL));
      else if (g_file_test (path, G_FILE_TEST_IS_DIR))
        {
          g_autofree char *inner = g_strconcat (shown, "/", NULL);

          g_ptr_array_add (all, g_strdup (inner));
          list (path, inner, all);
        }
      else
        {
          g_file_get_contents (path, &text, NULL, NULL);
          g_ptr_array_add (all, g_strconcat (shown, "=", text, NULL));
        }
    }
}

static char *
holds (const char *folder)
{
  g_autoptr (GPtrArray) all = g_ptr_array_new_with_free_func (g_free);

  list (folder, "", all);
  g_ptr_array_sort (all, by_name);
  g_ptr_array_add (all, NULL);
  return g_strjoinv (" ", (char **) all->pdata);
}

#define HOLDS(folder, expected) \
  G_STMT_START { \
    g_autofree char *have_ = holds (folder); \
    g_assert_cmpstr (have_, ==, expected); \
  } G_STMT_END

static char *
trash_path (const char *part)
{
  return g_build_filename (home, ".local/share/Trash", part, NULL);
}

static guint
n_in_trash (const char *part)
{
  g_autofree char *path = trash_path (part);
  g_autoptr (GDir) dir = g_dir_open (path, 0, NULL);
  guint n = 0;

  while (dir != NULL && g_dir_read_name (dir) != NULL)
    n++;
  return n;
}

static void
ready (GObject *source, GAsyncResult *result, gpointer data)
{
  *(BanyanDeed **) data = banyan_deed_finish (result);
}

static BanyanDeed *
wait_for (BanyanDeed **deed)
{
  while (*deed == NULL)
    g_main_context_iteration (NULL, TRUE);
  return *deed;
}

static GFile *
file_at (const char *folder, const char *name)
{
  g_autofree char *path = g_build_filename (folder, name, NULL);

  return g_file_new_for_path (path);
}

static BanyanDeed *
rename_to (const char *name, const char *to)
{
  g_autoptr (GFile) file = file_at (work, name);
  BanyanDeed *deed = NULL;

  banyan_deed_rename (file, to, ready, &deed);
  return wait_for (&deed);
}

/* NAMES: "a|b". */
static BanyanDeed *
trash_in (const char *folder, const char *names)
{
  g_auto (GStrv) split = g_strsplit (names, "|", -1);
  g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);
  BanyanDeed *deed = NULL;

  for (guint i = 0; split[i] != NULL; i++)
    g_ptr_array_add (files, file_at (folder, split[i]));
  banyan_deed_trash (files, ready, &deed);
  return wait_for (&deed);
}

static BanyanDeed *
undo (BanyanDeed *deed)
{
  BanyanDeed *undone = NULL;

  g_assert_true (banyan_deed_can_undo (deed));
  banyan_deed_undo (deed, ready, &undone);
  return wait_for (&undone);
}

/* So many were done and so many were not, and the first of those for this reason; NULL: none. */
static void
assert_deed (BanyanDeed *deed, guint n_done, guint n_failed, const char *error)
{
  const GError *why = banyan_deed_get_error (deed, NULL);

  g_assert_cmpuint (banyan_deed_get_n_done (deed), ==, n_done);
  g_assert_cmpuint (banyan_deed_get_n_failed (deed), ==, n_failed);
  g_assert_cmpstr (why != NULL ? why->message : NULL, ==, error);
}

static void
setup (gpointer *fixture, gconstpointer data)
{
  g_autofree char *trash = trash_path (NULL);

  remove_tree (trash);
  work = g_build_filename (home, "work", NULL);
  g_assert_no_errno (g_mkdir (work, 0755));
  put (work, "a", "1");
  put (work, "b", "2");
  n_replacing = 0;
}

static void
teardown (gpointer *fixture, gconstpointer data)
{
  quicker = NULL;
  simple = caseless = FALSE;
  remove_tree (work);
  g_clear_pointer (&work, g_free);
}

/* Another name */

static void
test_rename (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = rename_to ("a", "Île aux Cerfs.txt");
  g_autoptr (BanyanDeed) undone = NULL;
  g_autofree char *is = g_file_get_basename (banyan_deed_get_is (deed, 0));

  assert_deed (deed, 1, 0, NULL);
  g_assert_cmpint (banyan_deed_get_kind (deed), ==, BANYAN_DEED_RENAME);
  g_assert_cmpstr (is, ==, "Île aux Cerfs.txt");
  HOLDS (work, "b=2 Île aux Cerfs.txt=1");
  undone = undo (deed);
  assert_deed (undone, 1, 0, NULL);
  HOLDS (work, "a=1 b=2");
}

/* A folder goes with all that is in it, and of a link the link itself. */
static void
test_rename_kinds (gpointer *fixture, gconstpointer data)
{
  g_autofree char *folder = g_build_filename (work, "d", NULL), *link = g_build_filename (work, "l", NULL);
  g_autoptr (BanyanDeed) first = NULL;
  g_autoptr (BanyanDeed) second = NULL;
  g_autoptr (BanyanDeed) third = NULL;

  g_assert_no_errno (g_mkdir (folder, 0755));
  put (folder, "x", "3");
  g_assert_no_errno (symlink ("a", link));
  first = rename_to ("d", "e");
  assert_deed (first, 1, 0, NULL);
  second = rename_to ("l", "m");
  assert_deed (second, 1, 0, NULL);
  HOLDS (work, "a=1 b=2 e/ e/x=3 m>a");
  third = undo (second);
  assert_deed (third, 1, 0, NULL);
  HOLDS (work, "a=1 b=2 e/ e/x=3 l>a");
}

static void
test_taken (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = rename_to ("a", "b");

  assert_deed (deed, 0, 1, "“b” is there already");
  g_assert_false (banyan_deed_can_undo (deed));
  HOLDS (work, "a=1 b=2");
}

/* A link that leads nowhere is a file of that name too. */
static void
test_taken_by_link (gpointer *fixture, gconstpointer data)
{
  g_autofree char *link = g_build_filename (work, "l", NULL);
  g_autoptr (BanyanDeed) deed = NULL;
  g_autoptr (BanyanDeed) again = NULL;

  g_assert_no_errno (symlink ("nowhere", link));
  deed = rename_to ("a", "l");
  assert_deed (deed, 0, 1, "“l” is there already");
  simple = TRUE;
  again = rename_to ("a", "l");
  assert_deed (again, 0, 1, "“l” is there already");
  HOLDS (work, "a=1 b=2 l>nowhere");
}

/* It was not there when the user asked. */
static void
test_taken_at_last (gpointer *fixture, gconstpointer data)
{
  g_autofree char *other = g_build_filename (work, "c", NULL);
  g_autoptr (BanyanDeed) deed = NULL;

  quicker = other;
  deed = rename_to ("a", "c");
  assert_deed (deed, 0, 1, "“c” is there already");
  HOLDS (work, "a=1 b=2 c=quicker");
  g_assert_cmpint (n_replacing, ==, 0);
}

static void
test_simple_disk (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) refused = NULL;
  g_autoptr (BanyanDeed) deed = NULL;

  simple = TRUE;
  refused = rename_to ("a", "b");
  assert_deed (refused, 0, 1, "“b” is there already");
  HOLDS (work, "a=1 b=2");
  deed = rename_to ("a", "c");
  assert_deed (deed, 1, 0, NULL);
  HOLDS (work, "b=2 c=1");
}

static void
test_other_case (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = NULL;
  g_autoptr (BanyanDeed) refused = NULL;
  g_autoptr (BanyanDeed) undone = NULL;

  caseless = TRUE;
  deed = rename_to ("a", "A");
  assert_deed (deed, 1, 0, NULL);
  HOLDS (work, "A=1 b=2");
  refused = rename_to ("A", "B");
  assert_deed (refused, 0, 1, "“B” is there already");
  HOLDS (work, "A=1 b=2");
  undone = undo (deed);
  assert_deed (undone, 1, 0, NULL);
  HOLDS (work, "a=1 b=2");
}

/* Two names of one file on a disk that tells them apart: to rename one to the other would lose one of them. */
static void
test_second_name (gpointer *fixture, gconstpointer data)
{
  g_autofree char *one = g_build_filename (work, "a", NULL), *two = g_build_filename (work, "A", NULL);
  g_autoptr (BanyanDeed) deed = NULL;

  g_assert_no_errno (link (one, two));
  deed = rename_to ("a", "A");
  assert_deed (deed, 0, 1, "“A” is there already");
  HOLDS (work, "A=1 a=1 b=2");
  g_assert_cmpint (n_replacing, ==, 0);
}

static void
test_names (gpointer *fixture, gconstpointer data)
{
  static const char *const bad[] = { "", ".", "..", "x/y", "../x", "/x" };
  g_autofree char *long_name = g_strnfill (255, 'x'), *too_long = g_strnfill (256, 'x');
  g_autoptr (BanyanDeed) deed = NULL;

  for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
      g_autoptr (BanyanDeed) refused = rename_to ("a", bad[i]);

      g_assert_nonnull (banyan_deed_refuse_name (bad[i]));
      assert_deed (refused, 0, 1, banyan_deed_refuse_name (bad[i]));
    }
  g_assert_cmpstr (banyan_deed_refuse_name (too_long), ==, "This name is too long");
  HOLDS (work, "a=1 b=2");
  HOLDS (home, "work/ work/a=1 work/b=2");
  g_assert_null (banyan_deed_refuse_name (" "));
  g_assert_null (banyan_deed_refuse_name (".x"));
  g_assert_null (banyan_deed_refuse_name ("a\\b:c*?"));
  g_assert_null (banyan_deed_refuse_name (long_name));
  deed = rename_to ("a", long_name);
  assert_deed (deed, 1, 0, NULL);
}

static void
test_rename_gone (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = rename_to ("nothing", "c");

  assert_deed (deed, 0, 1, "No such file or directory");
  HOLDS (work, "a=1 b=2");
}

/* The name is that of another file by now: it stays. */
static void
test_undo_other (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = rename_to ("a", "c");
  g_autofree char *c = g_build_filename (work, "c", NULL), *d = g_build_filename (work, "d", NULL);
  g_autoptr (BanyanDeed) undone = NULL;

  g_assert_no_errno (g_rename (c, d));
  put (work, "c", "other");
  undone = undo (deed);
  assert_deed (undone, 0, 1, "it is no longer there");
  HOLDS (work, "b=2 c=other d=1");
}

/* And there is another file where it was. */
static void
test_undo_taken (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = rename_to ("a", "c");
  g_autoptr (BanyanDeed) undone = NULL;

  put (work, "a", "new");
  undone = undo (deed);
  assert_deed (undone, 0, 1, "“a” is there already");
  HOLDS (work, "a=new b=2 c=1");
}

/* The trash */

static void
test_trash (gpointer *fixture, gconstpointer data)
{
  g_autofree char *folder = g_build_filename (work, "d", NULL), *link = g_build_filename (work, "l", NULL);
  g_autoptr (BanyanDeed) deed = NULL;
  g_autoptr (BanyanDeed) undone = NULL;

  g_assert_no_errno (g_mkdir (folder, 0755));
  put (folder, "x", "3");
  /* Of a link the link goes, never what it leads to. */
  g_assert_no_errno (symlink ("b", link));
  deed = trash_in (work, "a|d|l");
  assert_deed (deed, 3, 0, NULL);
  g_assert_cmpint (banyan_deed_get_kind (deed), ==, BANYAN_DEED_TRASH);
  g_assert_null (banyan_deed_get_is (deed, 0));
  HOLDS (work, "b=2");
  g_assert_cmpuint (n_in_trash ("files"), ==, 3);
  undone = undo (deed);
  assert_deed (undone, 3, 0, NULL);
  HOLDS (work, "a=1 b=2 d/ d/x=3 l>b");
  g_assert_cmpuint (n_in_trash ("files"), ==, 0);
  g_assert_cmpuint (n_in_trash ("info"), ==, 0);
}

/* One that cannot go does not hold up the others, and is not deleted. */
static void
test_trash_some (gpointer *fixture, gconstpointer data)
{
  g_autofree char *locked = g_build_filename (work, "locked", NULL);
  g_autoptr (BanyanDeed) deed = NULL;
  g_autoptr (BanyanDeed) undone = NULL;
  GFile *failed = NULL;
  g_autofree char *name = NULL;

  g_assert_no_errno (g_mkdir (locked, 0755));
  put (locked, "x", "3");
  g_assert_no_errno (g_chmod (locked, 0555));
  if (access (locked, W_OK) == 0)
    {
      g_test_skip ("nothing is closed to root");
      return;
    }
  deed = trash_in (work, "a|locked/x|b");
  assert_deed (deed, 2, 1, "you are not allowed to");
  banyan_deed_get_error (deed, &failed);
  name = g_file_get_basename (failed);
  g_assert_cmpstr (name, ==, "x");
  HOLDS (work, "locked/ locked/x=3");
  undone = undo (deed);
  assert_deed (undone, 2, 0, NULL);
  HOLDS (work, "a=1 b=2 locked/ locked/x=3");
}

/* What is gone already is no error. */
static void
test_trash_gone (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = trash_in (work, "nothing|a");

  assert_deed (deed, 1, 0, NULL);
  HOLDS (work, "b=2");
}

/* There is no trash for the disk: it stays where it is, and the others go all the same. */
static void
test_no_trash (gpointer *fixture, gconstpointer data)
{
  g_autofree char *folder = g_strdup ("/dev/shm/banyan-deed.XXXXXX");
  g_autofree char *names = NULL;
  g_autoptr (BanyanDeed) deed = NULL;
  g_autoptr (BanyanDeed) some = NULL;

  g_assert_nonnull (g_mkdtemp (folder));
  put (folder, "a", "1");
  deed = trash_in (folder, "a");
  assert_deed (deed, 0, 1, "there is no trash for the disk it is on");
  HOLDS (folder, "a=1");
  names = g_strdup_printf ("%s/a|%s/a|%s/b", work, folder, work);
  some = trash_in ("/", names);
  assert_deed (some, 2, 1, "there is no trash for the disk it is on");
  HOLDS (folder, "a=1");
  HOLDS (work, "");
  remove_tree (folder);
}

static void
test_home (gpointer *fixture, gconstpointer data)
{
  g_autofree char *above = g_path_get_dirname (home), *base = g_path_get_basename (home);
  g_autofree char *link = g_build_filename (work, "way-home", NULL);
  g_autoptr (BanyanDeed) deed = NULL;
  g_autoptr (BanyanDeed) data_dir = NULL;
  g_autoptr (BanyanDeed) by_link = NULL;

  put (home, "keep", "me");
  deed = trash_in (above, base);
  assert_deed (deed, 0, 1, "your home folder is in it");
  data_dir = trash_in (home, ".local");
  assert_deed (data_dir, 0, 1, "your home folder is in it");
  HOLDS (home, ".local/ .local/share/ keep=me work/ work/a=1 work/b=2");
  /* A link to it is a file as any other. */
  g_assert_no_errno (symlink (home, link));
  by_link = trash_in (work, "way-home");
  assert_deed (by_link, 1, 0, NULL);
  HOLDS (work, "a=1 b=2");
  {
    g_autofree char *keep = g_build_filename (home, "keep", NULL);

    g_unlink (keep);
  }
}

/* A new file is where it was: that one stays, and the old one in the trash. */
static void
test_back_taken (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = trash_in (work, "a|b");
  g_autoptr (BanyanDeed) undone = NULL;

  put (work, "a", "new");
  undone = undo (deed);
  assert_deed (undone, 1, 1, "“a” is there already");
  HOLDS (work, "a=new b=2");
  g_assert_cmpuint (n_in_trash ("files"), ==, 1);
  g_assert_cmpuint (n_in_trash ("info"), ==, 1);
}

static void
test_back_emptied (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = trash_in (work, "a");
  g_autoptr (BanyanDeed) undone = NULL;
  g_autofree char *trash = trash_path (NULL);

  remove_tree (trash);
  undone = undo (deed);
  assert_deed (undone, 0, 1, "it is no longer in the trash");
  HOLDS (work, "b=2");
}

static void
test_back_folder_gone (gpointer *fixture, gconstpointer data)
{
  g_autofree char *folder = g_build_filename (work, "d", NULL);
  g_autoptr (BanyanDeed) deed = NULL;
  g_autoptr (BanyanDeed) undone = NULL;

  g_assert_no_errno (g_mkdir (folder, 0755));
  put (folder, "x", "3");
  deed = trash_in (folder, "x");
  g_assert_no_errno (g_rmdir (folder));
  undone = undo (deed);
  assert_deed (undone, 0, 1, "No such file or directory");
  g_assert_cmpuint (n_in_trash ("files"), ==, 1);
  g_assert_cmpuint (n_in_trash ("info"), ==, 1);
}

/* Files of one name are in the trash, from here and from elsewhere: each goes back where it was. */
static void
test_back_of_many (gpointer *fixture, gconstpointer data)
{
  g_autofree char *folder = g_build_filename (work, "d", NULL);
  g_autoptr (BanyanDeed) first = NULL;
  g_autoptr (BanyanDeed) second = NULL;
  g_autoptr (BanyanDeed) third = NULL;
  g_autoptr (BanyanDeed) undone = NULL;

  g_assert_no_errno (g_mkdir (folder, 0755));
  put (folder, "a", "in d");
  first = trash_in (work, "a");
  put (work, "a", "second");
  second = trash_in (work, "a");
  third = trash_in (folder, "a");
  undone = undo (first);
  assert_deed (undone, 1, 0, NULL);
  HOLDS (work, "a=1 b=2 d/");
  g_assert_cmpuint (n_in_trash ("files"), ==, 2);
}

/* A file in the trash has the number, but it was somewhere else: as when the trash was emptied and the number given anew. */
static void
test_back_stranger (gpointer *fixture, gconstpointer data)
{
  g_autoptr (BanyanDeed) deed = trash_in (work, "a");
  g_autoptr (BanyanDeed) undone = NULL;
  g_autofree char *note = trash_path ("info/a.trashinfo");

  g_assert_true (g_file_set_contents (note, "[Trash Info]\nPath=/somewhere/else/a\nDeletionDate=2027-01-02T20:00:00\n", -1, NULL));
  undone = undo (deed);
  assert_deed (undone, 0, 1, "it is no longer in the trash");
  HOLDS (work, "b=2");
  g_assert_cmpuint (n_in_trash ("files"), ==, 1);
}

/* On another disk */

static char *other_disk;

/* As GIO does it on a disk it has a trash for: the place is written from the top of the disk on. */
static gboolean
trash_there (GFile *file, GCancellable *cancellable, GError **error)
{
  g_autofree char *trash = g_strdup_printf ("/dev/shm/.Trash-%u", (guint) getuid ()), *name = g_file_get_basename (file);
  g_autofree char *files = g_build_filename (trash, "files", NULL), *info = g_build_filename (trash, "info", NULL);
  g_autofree char *to = g_build_filename (files, name, NULL), *note = g_strdup_printf ("%s/%s.trashinfo", info, name);
  g_autofree char *folder = g_path_get_basename (other_disk);
  g_autofree char *text = g_strdup_printf ("[Trash Info]\nPath=%s/%s\nDeletionDate=2027-01-02T20:00:00\n", folder, name);

  g_assert_no_errno (g_mkdir_with_parents (files, 0700));
  g_assert_no_errno (g_mkdir_with_parents (info, 0700));
  g_assert_true (g_file_set_contents (note, text, -1, NULL));
  g_assert_no_errno (rename (g_file_peek_path (file), to));
  return TRUE;
}

/* Gone to by its own way, and by a link that is on the disk of the home. */
static void
test_other_disk (gpointer *fixture, gconstpointer data)
{
  g_autoptr (GFile) any = g_file_new_for_path ("/");
  GFileIface *iface = G_FILE_GET_IFACE (any);
  gboolean (*own) (GFile *, GCancellable *, GError **) = iface->trash;
  g_autofree char *link = g_build_filename (work, "link", NULL);
  g_autofree char *trash = g_strdup_printf ("/dev/shm/.Trash-%u", (guint) getuid ());
  struct stat a, b;

  if (g_stat ("/dev/shm", &a) != 0 || g_stat (home, &b) != 0 || a.st_dev == b.st_dev || g_file_test (trash, G_FILE_TEST_EXISTS))
    {
      g_test_skip ("/dev/shm is no disk of its own, or has a trash");
      return;
    }
  other_disk = g_strdup ("/dev/shm/banyan-deed.XXXXXX");
  g_assert_nonnull (g_mkdtemp (other_disk));
  put (other_disk, "a", "1");
  g_assert_no_errno (symlink (other_disk, link));
  iface->trash = trash_there;
  for (int i = 0; i < 2; i++)
    {
      g_autoptr (BanyanDeed) deed = trash_in (i == 0 ? other_disk : link, "a");
      g_autoptr (BanyanDeed) undone = NULL;

      assert_deed (deed, 1, 0, NULL);
      HOLDS (other_disk, "");
      undone = undo (deed);
      assert_deed (undone, 1, 0, NULL);
      HOLDS (other_disk, "a=1");
    }
  iface->trash = own;
  remove_tree (trash);
  remove_tree (other_disk);
  g_clear_pointer (&other_disk, g_free);
}

#define ADD(name_, func_) g_test_add ("/deed/" name_, gpointer, NULL, setup, func_, teardown)

int
main (int argc, char **argv)
{
  g_autofree char *data = NULL, *above = NULL;
  int status;

  above = g_dir_make_tmp ("banyan-deed.XXXXXX", NULL);
  home = g_build_filename (above, "home", NULL);
  data = g_build_filename (home, ".local/share", NULL);
  if (g_mkdir (home, 0700) != 0)
    return 2;
  g_setenv ("HOME", home, TRUE);
  g_setenv ("XDG_DATA_HOME", data, TRUE);
  g_test_init (&argc, &argv, NULL);
  ADD ("rename", test_rename);
  ADD ("rename-kinds", test_rename_kinds);
  ADD ("taken", test_taken);
  ADD ("taken-by-link", test_taken_by_link);
  ADD ("taken-at-last", test_taken_at_last);
  ADD ("simple-disk", test_simple_disk);
  ADD ("other-case", test_other_case);
  ADD ("second-name", test_second_name);
  ADD ("names", test_names);
  ADD ("rename-gone", test_rename_gone);
  ADD ("undo-other", test_undo_other);
  ADD ("undo-taken", test_undo_taken);
  ADD ("trash", test_trash);
  ADD ("trash-some", test_trash_some);
  ADD ("trash-gone", test_trash_gone);
  ADD ("no-trash", test_no_trash);
  ADD ("home", test_home);
  ADD ("back-taken", test_back_taken);
  ADD ("back-emptied", test_back_emptied);
  ADD ("back-folder-gone", test_back_folder_gone);
  ADD ("back-of-many", test_back_of_many);
  ADD ("back-stranger", test_back_stranger);
  ADD ("other-disk", test_other_disk);
  status = g_test_run ();
  remove_tree (above);
  g_free (home);
  return status;
}
