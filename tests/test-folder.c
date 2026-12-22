/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The model of a folder against folders of its own on the disk. A mirror of the list is kept from the
 * items-changed signals alone, as GTK keeps its own, and is compared with the model after every signal:
 * a wrong range is caught where it is sent.
 */
#include <errno.h>
#include <locale.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib/gstdio.h>

#include "banyan-folder.h"

typedef struct
{
  char *path;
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
  g_clear_object (&f->folder);
  g_ptr_array_unref (f->mirror);
  remove_tree (f->path);
  g_free (f->path);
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

/* Runs the main loop until CONDITION or for 20 s. */
#define WAIT_FOR(condition) \
  G_STMT_START { \
    gboolean late_ = FALSE; \
    guint id_ = g_timeout_add_seconds (20, out_of_time, &late_); \
    while (!(condition) && !late_) \
      g_main_context_iteration (NULL, TRUE); \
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

static void
test_links (Fixture *f, gconstpointer data)
{
  touch (f, "file", 1);
  make_folder (f, "folder");
  make_link (f, "file", "to-file");
  make_link (f, "folder", "to-folder");
  make_link (f, "nowhere", "to-nothing");
  make_link (f, "to-itself", "to-itself");
  load (f);
  /* A link to a folder stands with the folders. */
  g_assert_true (names_are (f, "folder|to-folder|file|to-file|to-itself|to-nothing"));
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-file")), ==, BANYAN_KIND_LINK_FILE);
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-folder")), ==, BANYAN_KIND_LINK_FOLDER);
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-nothing")), ==, BANYAN_KIND_LINK_BROKEN);
  g_assert_cmpint (banyan_file_get_kind (get (f, "to-itself")), ==, BANYAN_KIND_LINK_BROKEN);
}

static void
test_missing (Fixture *f, gconstpointer data)
{
  g_autoptr (GFile) dir = g_file_new_build_filename (f->path, "missing", NULL);

  g_set_object (&f->folder, NULL);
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

/* The names are listed before the first link is followed, which may take for ever; the list then ends
 * whole and in order. */
static void
test_parts (Fixture *f, gconstpointer data)
{
  guint first = 0;

  touch (f, "a", 1);
  touch (f, "b", 1);
  make_folder (f, "c");
  make_link (f, "c", "to-c");
  g_signal_connect (f->folder, "items-changed", G_CALLBACK (note_first), &first);
  load (f);
  g_assert_cmpuint (first, ==, 4);
  g_assert_cmpuint (f->n_signals, ==, 2);
  g_assert_true (names_are (f, "c|to-c|a|b"));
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

#define ADD(name_, func_) g_test_add ("/folder/" name_, Fixture, NULL, setup, func_, teardown)

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C.UTF-8");
  g_test_init (&argc, &argv, NULL);
  ADD ("read", test_read);
  ADD ("empty", test_empty);
  ADD ("hidden", test_hidden);
  ADD ("links", test_links);
  ADD ("missing", test_missing);
  ADD ("denied", test_denied);
  ADD ("order", test_order);
  ADD ("changes", test_changes);
  ADD ("folder-gone", test_folder_gone);
  ADD ("flood", test_flood);
  ADD ("parts", test_parts);
  ADD ("abandoned", test_abandoned);
  ADD ("icons", test_icons);
  return g_test_run ();
}
