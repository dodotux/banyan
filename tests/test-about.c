/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the preview pane is told of what is selected (docs/interface.md, "The preview pane"), against folders of this
 * test's own. A disk that does not answer is made by its own statx(), which GLib calls in place of libc's.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <locale.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utime.h>

#include <glib/gstdio.h>

#include "banyan-about.h"

static char *dir;
static gboolean hung; /* files whose names begin with "mute" do not answer */
static int n_hanging;

int
statx (int fd, const char *restrict path, int flags, unsigned int mask, struct statx *restrict result)
{
  const char *slash = strrchr (path, '/');

  if (slash != NULL && g_str_has_prefix (slash + 1, "mute"))
    {
      g_atomic_int_inc (&n_hanging);
      while (g_atomic_int_get (&hung))
        g_usleep (2000);
      g_atomic_int_add (&n_hanging, -1);
    }
  return (int) syscall (SYS_statx, fd, path, flags, mask, result);
}

typedef struct
{
  int n;
  guint n_files, n_folders, n_inside;
  guint64 bytes;
  gboolean more_inside, is_folder, is_broken;
  char text[400];
  char error[200], target[200], type[200], pictures[200];
  gint64 size, modified;
} Told;

static Told told;

static void
note (const BanyanAbout *about, gpointer data)
{
  int n = told.n + 1;

  memset (&told, 0, sizeof told);
  told.n = n;
  told.n_files = about->n_files;
  told.n_folders = about->n_folders;
  told.n_inside = about->n_inside;
  told.bytes = about->bytes;
  told.more_inside = about->more_inside;
  told.is_folder = about->is_folder;
  told.is_broken = about->is_broken;
  told.size = about->details.size;
  told.modified = about->details.modified;
  g_strlcpy (told.error, about->error != NULL ? about->error->message : "", sizeof told.error);
  g_strlcpy (told.target, about->target != NULL ? about->target : "", sizeof told.target);
  g_strlcpy (told.type, about->details.type != NULL ? about->details.type : "", sizeof told.type);
  g_strlcpy (told.text, about->text != NULL ? about->text : "(none)", sizeof told.text);
  g_assert_cmpuint (about->pictures->len, ==, about->stamps->len);
  for (guint i = 0; i < about->pictures->len; i++)
    {
      g_autofree char *name = g_file_get_basename (about->pictures->pdata[i]);

      g_strlcat (told.pictures, name, sizeof told.pictures);
      g_strlcat (told.pictures, " ", sizeof told.pictures);
      g_assert_cmpint (g_array_index (about->stamps, BanyanStamp, i).modified, >, 0);
      g_assert_cmpint (g_array_index (about->stamps, BanyanStamp, i).bytes, >, 0);
    }
}

static void
file_new (const char *name, gsize size)
{
  g_autofree char *path = g_build_filename (dir, name, NULL), *text = g_strnfill (size, 'x');
  struct utimbuf times = { 1766734567, 1766734567 };

  g_assert_true (g_file_set_contents (path, text, (gssize) size, NULL));
  g_assert_cmpint (utime (path, &times), ==, 0);
}

static void
ask (BanyanAsker *asker, const char *const *names, gboolean show_hidden)
{
  g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);

  for (; *names != NULL; names++)
    g_ptr_array_add (files, g_file_new_build_filename (dir, *names, NULL));
  banyan_asker_ask (asker, files, show_hidden);
}

static void
until_told (int n)
{
  gint64 end = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

  while (told.n < n)
    {
      g_assert_cmpint (g_get_monotonic_time (), <, end);
      g_main_context_iteration (NULL, FALSE);
    }
}

static void
wait_a_moment (void)
{
  for (int turn = 0; turn < 50; turn++)
    {
      g_usleep (2000);
      while (g_main_context_iteration (NULL, FALSE))
        ;
    }
}

#define ABOUT(show_hidden, ...) \
  G_STMT_START \
  { \
    BanyanAsker *asker = banyan_asker_new (note, NULL); \
    told.n = 0; \
    ask (asker, (const char *const[]) { __VA_ARGS__, NULL }, show_hidden); \
    until_told (1); \
    banyan_asker_free (asker); \
  } \
  G_STMT_END

static void
test_file (void)
{
  file_new ("photo.jpg", 1234);
  ABOUT (FALSE, "photo.jpg");
  g_assert_cmpstr (told.error, ==, "");
  g_assert_cmpstr (told.type, ==, "JPEG image");
  g_assert_cmpint (told.size, ==, 1234);
  g_assert_cmpint (told.modified, ==, G_GINT64_CONSTANT (1766734567) * G_USEC_PER_SEC);
  g_assert_cmpstr (told.target, ==, "");
  g_assert_cmpstr (told.pictures, ==, "photo.jpg ");
  g_assert_false (told.is_folder || told.is_broken);
  file_new ("words.txt", 10);
  ABOUT (FALSE, "words.txt");
  g_assert_cmpstr (told.pictures, ==, "");
  file_new ("nothing.jpg", 0);
  ABOUT (FALSE, "nothing.jpg");
  g_assert_cmpstr (told.pictures, ==, "");
}

static void
text_new (const char *name, const char *text, gssize length)
{
  g_autofree char *path = g_build_filename (dir, name, NULL);

  g_assert_true (g_file_set_contents (path, text, length, NULL));
  ABOUT (FALSE, name);
}

static void
test_text (void)
{
  g_autoptr (GString) text = g_string_new (NULL);

  text_new ("list.txt", "[x] tickets\n[ ] snorkel\n", -1);
  g_assert_cmpstr (told.text, ==, "[x] tickets\n[ ] snorkel\n");
  g_assert_cmpstr (told.pictures, ==, "");
  text_new ("run.sh", "#!/bin/sh\necho", -1);
  g_assert_cmpstr (told.text, ==, "#!/bin/sh\necho");
  /* The mark at the beginning, the ends of lines of other systems, colours of a terminal. */
  text_new ("other.txt", "\xef\xbb\xbf" "one\r\ntwo\a\t\x1b[1m3\r\n", -1);
  g_assert_cmpstr (told.text, ==, "one\ntwo\t[1m3\n");
  text_new ("latin.txt", "caf\xe9 au lait\n", -1);
  g_assert_cmpstr (told.text, ==, "(none)");
  text_new ("cut.txt", "good as far as it goes \xd0", -1);
  g_assert_cmpstr (told.text, ==, "(none)");
  text_new ("binary.txt", "text\0and more", 13);
  g_assert_cmpstr (told.text, ==, "(none)");
  text_new ("empty.txt", " \n\n  \n", -1);
  g_assert_cmpstr (told.text, ==, "(none)");
  /* A letter of two bytes lies across the end of what is read: at 4095. */
  for (guint i = 0; i < 4095; i++)
    g_string_append_c (text, i % 100 == 99 ? '\n' : 'x');
  g_string_append (text, "\xd0\xb6 and on\n");
  text_new ("long.txt", text->str, -1);
  g_assert_true (g_str_has_prefix (told.text, "xxx"));
  /* So does one that is no letter. */
  text->str[4095] = '\xff';
  text->str[4090] = '\xff';
  text_new ("long.txt", text->str, -1);
  g_assert_cmpstr (told.text, ==, "(none)");
}

/* No more lines than there is room for, and none without end. */
static void
test_long_text (void)
{
  g_autofree char *line = g_strnfill (1000, 'y'), *lines = g_strnfill (100, '\n');

  text_new ("wide.txt", line, -1);
  g_assert_cmpuint (strlen (told.text), ==, 160);
  lines[99] = 'z';
  text_new ("high.txt", lines, -1);
  g_assert_cmpstr (told.text, ==, "(none)");
  memset (lines, 'a', 99);
  for (guint i = 1; i < 99; i += 2)
    lines[i] = '\n';
  text_new ("high.txt", lines, -1);
  g_assert_cmpuint (strlen (told.text), ==, 32);
}

static void
test_folder (void)
{
  static const char *const names[] = { "isles/b10.jpg", "isles/b9.jpg", "isles/a.png", "isles/z.txt", "isles/film.mp4", "isles/way.pdf",
                                       "isles/.hidden.jpg" };
  g_autofree char *isles = g_build_filename (dir, "isles", NULL), *deep = g_build_filename (isles, "deep.jpg", NULL);

  g_assert_cmpint (g_mkdir (isles, 0700), ==, 0);
  ABOUT (FALSE, "isles");
  g_assert_true (told.is_folder);
  g_assert_cmpuint (told.n_inside, ==, 0);
  for (guint i = 0; i < G_N_ELEMENTS (names); i++)
    file_new (names[i], 5);
  /* That is no picture. */
  g_assert_cmpint (g_mkdir (deep, 0700), ==, 0);
  ABOUT (FALSE, "isles");
  g_assert_cmpuint (told.n_inside, ==, 7);
  g_assert_false (told.more_inside);
  g_assert_cmpstr (told.pictures, ==, "a.png b9.jpg b10.jpg film.mp4 ");
  ABOUT (TRUE, "isles");
  g_assert_cmpuint (told.n_inside, ==, 8);
}

/* MOST_INSIDE is 50 here. */
static void
test_large_folder (void)
{
  g_autofree char *many = g_build_filename (dir, "many", NULL);

  g_assert_cmpint (g_mkdir (many, 0700), ==, 0);
  for (guint i = 0; i < 51; i++)
    {
      g_autofree char *name = g_strdup_printf ("many/%u", i);

      if (i == 50)
        {
          ABOUT (FALSE, "many");
          g_assert_cmpuint (told.n_inside, ==, 50);
          g_assert_false (told.more_inside);
        }
      file_new (name, 1);
    }
  ABOUT (FALSE, "many");
  g_assert_cmpuint (told.n_inside, ==, 50);
  g_assert_true (told.more_inside);
}

static void
test_link (void)
{
  g_autofree char *link = g_build_filename (dir, "best.jpg", NULL), *broken = g_build_filename (dir, "broken", NULL);

  file_new ("photo.jpg", 1234);
  g_assert_cmpint (symlink ("photo.jpg", link), ==, 0);
  g_assert_cmpint (symlink ("/no/where", broken), ==, 0);
  ABOUT (FALSE, "best.jpg");
  g_assert_cmpstr (told.target, ==, "photo.jpg");
  g_assert_cmpstr (told.type, ==, "JPEG image");
  g_assert_cmpint (told.size, ==, 1234);
  g_assert_cmpstr (told.pictures, ==, "best.jpg ");
  ABOUT (FALSE, "broken");
  g_assert_cmpstr (told.target, ==, "/no/where");
  g_assert_true (told.is_broken);
  g_assert_cmpstr (told.pictures, ==, "");
}

static void
test_several (void)
{
  g_autofree char *folder = g_build_filename (dir, "folder", NULL);

  file_new ("1.jpg", 1000);
  file_new ("2.txt", 200);
  file_new ("3.jpg", 30);
  g_assert_cmpint (g_mkdir (folder, 0700), ==, 0);
  ABOUT (FALSE, "1.jpg", "2.txt", "folder", "gone", "3.jpg");
  g_assert_cmpuint (told.n_files, ==, 5);
  g_assert_cmpuint (told.n_folders, ==, 1);
  g_assert_cmpuint (told.bytes, ==, 1230);
  g_assert_cmpstr (told.pictures, ==, "1.jpg 3.jpg ");
}

static void
test_refused (void)
{
  g_autofree char *shut = g_build_filename (dir, "shut", NULL);

  ABOUT (FALSE, "none");
  g_assert_cmpstr (told.error, !=, "");
  if (geteuid () == 0)
    return;
  g_assert_cmpint (g_mkdir (shut, 0000), ==, 0);
  ABOUT (FALSE, "shut");
  /* What it is is known, what is in it is not. */
  g_assert_true (told.is_folder);
  g_assert_cmpstr (told.error, !=, "");
}

static void
test_last_alone (void)
{
  BanyanAsker *asker = banyan_asker_new (note, NULL);

  file_new ("1.jpg", 1000);
  file_new ("3.jpg", 30);
  told.n = 0;
  for (int i = 0; i < 30; i++)
    ask (asker, (const char *const[]) { i % 2 == 0 ? "3.jpg" : "1.jpg", NULL }, FALSE);
  until_told (1);
  wait_a_moment ();
  g_assert_cmpint (told.n, ==, 1);
  g_assert_cmpint (told.size, ==, 1000);
  ask (asker, (const char *const[]) { "3.jpg", NULL }, FALSE);
  banyan_asker_stop (asker);
  wait_a_moment ();
  g_assert_cmpint (told.n, ==, 1);
  banyan_asker_free (asker);
}

/* Asks for what does not answer, until N questions hang there: one given up before it has come to the disk would not. */
static void
ask_and_hang (BanyanAsker *asker, int n)
{
  ask (asker, (const char *const[]) { "mute", NULL }, FALSE);
  for (int turn = 0; g_atomic_int_get (&n_hanging) < n; turn++)
    {
      g_assert_cmpint (turn, <, 5000);
      g_usleep (2000);
    }
}

static void
test_hung (void)
{
  BanyanAsker *asker = banyan_asker_new (note, NULL);

  file_new ("1.jpg", 1000);
  told.n = 0;
  g_atomic_int_set (&hung, TRUE);
  ask_and_hang (asker, 1);
  /* One that hangs does not hold the next. */
  ask (asker, (const char *const[]) { "1.jpg", NULL }, FALSE);
  until_told (1);
  g_assert_cmpint (told.size, ==, 1000);
  for (int n = 2; n <= 4; n++)
    ask_and_hang (asker, n);
  ask (asker, (const char *const[]) { "mute", NULL }, FALSE);
  wait_a_moment ();
  g_assert_cmpint (g_atomic_int_get (&n_hanging), ==, 4);
  ask (asker, (const char *const[]) { "1.jpg", NULL }, FALSE);
  wait_a_moment ();
  g_assert_cmpint (told.n, ==, 1);
  g_atomic_int_set (&hung, FALSE);
  until_told (2);
  g_assert_cmpint (told.size, ==, 1000);
  g_assert_cmpstr (told.error, ==, "");
  /* Whoever asks may go while the disk is silent. */
  g_atomic_int_set (&hung, TRUE);
  ask (asker, (const char *const[]) { "mute", NULL }, FALSE);
  wait_a_moment ();
  banyan_asker_free (asker);
  g_atomic_int_set (&hung, FALSE);
  wait_a_moment ();
  g_assert_cmpint (told.n, ==, 2);
}

static void
run (gconstpointer data)
{
  void (*test) (void) = data;
  g_autofree char *clean = NULL;

  dir = g_dir_make_tmp ("banyan-about.XXXXXX", NULL);
  test ();
  clean = g_strdup_printf ("chmod -R u+rwx '%s' && rm -rf '%s'", dir, dir);
  g_assert_cmpint (system (clean), ==, 0);
  g_clear_pointer (&dir, g_free);
}

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C.UTF-8");
  g_test_init (&argc, &argv, NULL);
#define ADD(name, func) g_test_add_data_func ("/about/" name, (gconstpointer) func, run)
  ADD ("file", test_file);
  ADD ("text", test_text);
  ADD ("long-text", test_long_text);
  ADD ("folder", test_folder);
  ADD ("large-folder", test_large_folder);
  ADD ("link", test_link);
  ADD ("several", test_several);
  ADD ("refused", test_refused);
  ADD ("last-alone", test_last_alone);
  ADD ("hung", test_hung);
  return g_test_run ();
}
