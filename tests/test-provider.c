/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The document that is asked for its pages (docs/interface.md, "Preview plugins"), against a plugin that goes wrong in every way that is
 * known (bad-provider.c) and a bwrap that notes what it is asked for (fake-bwrap/bwrap): a page is taken as it is, and nothing that is
 * none; whoever asked is told in time; one that fell is started again for the next question, three times; none is left when
 * the document is closed; what it was not asked for is its end; and it is held to a limit where there is a systemd (fake-holder/systemd-run). ANSWER_SEC is 1
 * here. With "--real", and where a real bwrap may run, that it can do nothing beside.
 */
#include "banyan-provider.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <glib/gstdio.h>

static char *top, *log_path, *holder_log, *socket_path;

typedef struct
{
  gboolean done;
  GError *error;
  BanyanPage *page;
} Got;

static void
got_clear (Got *got)
{
  g_clear_error (&got->error);
  g_clear_pointer (&got->page, banyan_page_free);
  got->done = FALSE;
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (Got, got_clear)

static void
open_came (GObject *source, GAsyncResult *result, gpointer data)
{
  Got *got = data;

  got->done = TRUE;
  g_assert_true (banyan_provider_open_finish (BANYAN_PROVIDER (source), result, &got->error) == (got->error == NULL));
}

static void
sizes_came (GObject *source, GAsyncResult *result, gpointer data)
{
  Got *got = data;

  got->done = TRUE;
  g_assert_true (banyan_provider_ask_sizes_finish (BANYAN_PROVIDER (source), result, &got->error) == (got->error == NULL));
}

static void
page_came (GObject *source, GAsyncResult *result, gpointer data)
{
  Got *got = data;

  got->done = TRUE;
  got->page = banyan_provider_render_finish (BANYAN_PROVIDER (source), result, &got->error);
  g_assert_true ((got->page != NULL) == (got->error == NULL));
}

/* Within five seconds. */
static void
wait_for (Got *got)
{
  gint64 end = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;

  while (!got->done && g_get_monotonic_time () < end)
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (1000);
  g_assert_true (got->done);
}

static void
run (guint ms)
{
  gint64 end = g_get_monotonic_time () + (gint64) ms * 1000;

  while (g_get_monotonic_time () < end)
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (1000);
}

/* A document that has the plugin do what DOES says. */
static BanyanProvider *
document (const char *does)
{
  g_autofree char *path = g_build_filename (top, "file $$ ${HOME}.bad", NULL);
  g_autoptr (GFile) file = g_file_new_for_path (path);

  g_unlink (log_path);
  g_assert_true (g_file_set_contents (path, does, -1, NULL));
  return banyan_provider_new (file, "application/x-bad");
}

static BanyanProvider *
opened (const char *does)
{
  BanyanProvider *provider = document (does);
  g_auto (Got) got = { 0 };

  banyan_provider_open (provider, NULL, open_came, &got);
  wait_for (&got);
  g_assert_no_error (got.error);
  return provider;
}

static guint
count_lines (const char *begin)
{
  g_autofree char *text = NULL;
  g_auto (GStrv) lines = NULL;
  guint n = 0;

  if (!g_file_get_contents (log_path, &text, NULL, NULL))
    return 0;
  lines = g_strsplit (text, "\n", -1);
  for (char **line = lines; *line != NULL; line++)
    n += g_str_has_prefix (*line, begin);
  return n;
}

/* None of those that were begun is there any more, nor what they have begun. */
static void
assert_all_gone (void)
{
  g_autofree char *text = NULL;
  g_auto (GStrv) lines = NULL;

  g_assert_true (g_file_get_contents (log_path, &text, NULL, NULL));
  lines = g_strsplit (text, "\n", -1);
  for (char **line = lines; *line != NULL; line++)
    if (g_str_has_prefix (*line, "start ") || g_str_has_prefix (*line, "child "))
      {
        pid_t pid = atoi (*line + strlen ("start "));

        for (int i = 0; kill (pid, 0) == 0; i++)
          {
            g_autofree char *path = g_strdup_printf ("/proc/%d/stat", pid), *stat = NULL;

            /* A dead child of a dead parent waits for an init, which a container may not have. */
            if (g_file_get_contents (path, &stat, NULL, NULL) && strstr (stat, ") Z ") != NULL)
              break;
            g_assert_cmpint (i, <, 200);
            run (10);
          }
      }
}

/* It is closed, and nobody else has it but what is still on its way back. */
static void
let_go (BanyanProvider *provider)
{
  gpointer still = provider;

  g_object_add_weak_pointer (G_OBJECT (provider), &still);
  g_object_unref (provider);
  for (int i = 0; still != NULL; i++)
    {
      g_assert_cmpint (i, <, 100);
      run (10);
    }
}

static void
shut (BanyanProvider *provider)
{
  banyan_provider_close (provider);
  let_go (provider);
  assert_all_gone ();
}

static void
render (BanyanProvider *provider, guint page, Got *got)
{
  got_clear (got);
  banyan_provider_render (provider, page, 40, 30, NULL, page_came, got);
  wait_for (got);
}

static void
assert_page (Got *got, guint number)
{
  g_assert_no_error (got->error);
  g_assert_cmpint (got->page->width, ==, 40);
  g_assert_cmpint (got->page->height, ==, 30);
  g_assert_cmpuint (got->page->stride, ==, 160);
  g_assert_cmpuint (g_bytes_get_size (got->page->pixels), ==, 4800);
  g_assert_cmphex (((const guint32 *) g_bytes_get_data (got->page->pixels, NULL))[1199], ==, 0xff001234 | number << 16);
}

static void
test_good (void)
{
  g_autoptr (BanyanProvider) provider = opened ("good");
  g_auto (Got) got = { 0 };
  double width, height;

  g_assert_cmpuint (banyan_provider_get_n_pages (provider), ==, 3);
  g_assert_false (banyan_provider_is_locked (provider));
  g_assert_false (banyan_provider_get_size (provider, 1, &width, &height));
  banyan_provider_ask_sizes (provider, 1, NULL, sizes_came, &got);
  wait_for (&got);
  g_assert_no_error (got.error);
  g_assert_true (banyan_provider_get_size (provider, 1, &width, &height));
  g_assert_cmpfloat (width, ==, 201);
  g_assert_cmpfloat (height, ==, 300);
  render (provider, 0, &got);
  assert_page (&got, 0);
  render (provider, 2, &got);
  assert_page (&got, 2);
  /* One plugin for all of it. A page stays when that is gone. */
  g_assert_cmpuint (count_lines ("start "), ==, 1);
  shut (g_steal_pointer (&provider));
  assert_page (&got, 2);
}

/* Of a long document the sizes come in parts, those around the page that was asked for. */
static void
test_long (void)
{
  g_autoptr (BanyanProvider) provider = opened ("long");
  g_auto (Got) got = { 0 };
  double width, height;

  banyan_provider_ask_sizes (provider, 599, NULL, sizes_came, &got);
  wait_for (&got);
  g_assert_no_error (got.error);
  g_assert_true (banyan_provider_get_size (provider, 512, &width, &height));
  g_assert_cmpfloat (width, ==, 712);
  g_assert_true (banyan_provider_get_size (provider, 599, &width, &height));
  g_assert_false (banyan_provider_get_size (provider, 511, &width, &height));
  shut (g_steal_pointer (&provider));
}

static void
test_none (void)
{
  g_autoptr (GFile) file = g_file_new_for_path (top), far = g_file_new_for_uri ("sftp://example.org/a.bad");
  g_autofree char *path = g_strdup (g_getenv ("PATH"));
  g_autoptr (BanyanProvider) other = banyan_provider_new (file, "application/x-other"), away = banyan_provider_new (far, "application/x-bad"), bare = NULL;
  g_auto (Got) got = { 0 };

  banyan_provider_open (other, NULL, open_came, &got);
  wait_for (&got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_NONE);
  got_clear (&got);
  banyan_provider_open (away, NULL, open_came, &got);
  wait_for (&got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_NONE);

  /* Without a sandbox nobody looks into it. */
  bare = document ("good");
  g_setenv ("PATH", top, TRUE);
  got_clear (&got);
  banyan_provider_open (bare, NULL, open_came, &got);
  wait_for (&got);
  g_setenv ("PATH", path, TRUE);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_NONE);
  g_assert_cmpuint (count_lines ("start "), ==, 0);
}

static void
test_locked (void)
{
  g_autoptr (BanyanProvider) provider = opened ("locked");

  g_assert_true (banyan_provider_is_locked (provider));
  g_assert_cmpuint (banyan_provider_get_n_pages (provider), ==, 0);
  shut (g_steal_pointer (&provider));
}

/* It does not get as far as to have the document open: three times it is tried, and no more. */
static void
test_no_opening (gconstpointer does)
{
  g_autoptr (BanyanProvider) provider = document (does);
  g_auto (Got) got = { 0 };

  for (int i = 0; i < 3; i++)
    {
      got_clear (&got);
      banyan_provider_open (provider, NULL, open_came, &got);
      wait_for (&got);
      g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
      assert_all_gone ();
    }
  got_clear (&got);
  banyan_provider_open (provider, NULL, open_came, &got);
  wait_for (&got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_GONE);
  g_assert_cmpuint (count_lines ("start "), ==, 3);
  shut (g_steal_pointer (&provider));
}

/* It says no, and is as good as before. */
static void
test_refused (void)
{
  g_autoptr (BanyanProvider) provider = document ("refuse-open");
  g_auto (Got) got = { 0 };

  banyan_provider_open (provider, NULL, open_came, &got);
  wait_for (&got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_REFUSED);
  g_assert_nonnull (strstr (got.error->message, "not today"));
  shut (g_steal_pointer (&provider));

  provider = opened ("refuse-page");
  render (provider, 1, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_REFUSED);
  render (provider, 2, &got);
  assert_page (&got, 2);
  g_assert_cmpuint (count_lines ("start "), ==, 1);
  shut (g_steal_pointer (&provider));
}

/* One page is bad, and the others are there. */
static void
test_bad_page (gconstpointer does)
{
  g_autoptr (BanyanProvider) provider = opened (does);
  g_auto (Got) got = { 0 };

  render (provider, 0, &got);
  assert_page (&got, 0);
  render (provider, 1, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  render (provider, 2, &got);
  assert_page (&got, 2);
  g_assert_cmpuint (count_lines ("start "), ==, 2);
  render (provider, 1, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  render (provider, 1, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  render (provider, 2, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_GONE);
  g_assert_cmpuint (count_lines ("start "), ==, 3);
  shut (g_steal_pointer (&provider));
}

/* What it hands over is no page. */
static void
test_no_page (gconstpointer does)
{
  g_autoptr (BanyanProvider) provider = opened (does);
  g_auto (Got) got = { 0 };

  render (provider, 0, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  shut (g_steal_pointer (&provider));
}

static void
test_no_sizes (gconstpointer does)
{
  g_autoptr (BanyanProvider) provider = opened (does);
  g_auto (Got) got = { 0 };

  banyan_provider_ask_sizes (provider, 0, NULL, sizes_came, &got);
  wait_for (&got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  shut (g_steal_pointer (&provider));
}

/* A page as thin as a thread would make a document of any length. */
static void
test_thread (void)
{
  g_autoptr (BanyanProvider) provider = opened ("thread");
  g_auto (Got) got = { 0 };
  double width, height;

  banyan_provider_ask_sizes (provider, 0, NULL, sizes_came, &got);
  wait_for (&got);
  g_assert_no_error (got.error);
  g_assert_true (banyan_provider_get_size (provider, 1, &width, &height));
  g_assert_cmpfloat (height / width, <=, 100.1);
  shut (g_steal_pointer (&provider));
}

/* Started again it has another number of pages. */
static void
test_changes (void)
{
  g_autoptr (BanyanProvider) provider = opened ("changes");
  g_auto (Got) got = { 0 };

  render (provider, 1, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  render (provider, 0, &got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  g_assert_nonnull (strstr (got.error->message, "another document"));
  shut (g_steal_pointer (&provider));
}

/* The user has gone on: whoever asked hears of it at once, and nothing of the plugin is left. */
static void
test_closed (gconstpointer does)
{
  BanyanProvider *provider = document (does);
  g_auto (Got) open = { 0 }, page = { 0 };
  gint64 begun;

  banyan_provider_open (provider, NULL, open_came, &open);
  run (300);
  if (open.done && banyan_provider_get_n_pages (provider) > 1)
    {
      banyan_provider_render (provider, 1, 40, 30, NULL, page_came, &page);
      run (100);
      g_assert_false (page.done);
    }
  else
    page.done = TRUE;
  begun = g_get_monotonic_time ();
  banyan_provider_close (provider);
  wait_for (&open);
  wait_for (&page);
  g_assert_cmpint (g_get_monotonic_time () - begun, <, 200 * 1000);
  if (page.error != NULL)
    g_assert_error (page.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
  else
    g_assert_error (open.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
  let_go (provider);
  assert_all_gone ();
}

/* What it has begun itself goes with it. */
static void
test_child (void)
{
  BanyanProvider *provider = opened ("child");

  g_assert_cmpuint (count_lines ("child "), ==, 1);
  shut (provider);
}

/* In the very moment it was begun: a sandbox does not stand yet. */
static void
test_closed_at_once (void)
{
  for (guint i = 0; i < 40; i++)
    {
      BanyanProvider *provider = document ("child");
      g_auto (Got) got = { 0 };

      banyan_provider_open (provider, NULL, open_came, &got);
      run (i);
      banyan_provider_close (provider);
      wait_for (&got);
      let_go (provider);
      if (g_file_test (log_path, G_FILE_TEST_EXISTS))
        assert_all_gone ();
    }
}

/* What nobody wants any more is not asked, and the others in their order. */
static void
test_order (void)
{
  g_autoptr (BanyanProvider) provider = opened ("slow");
  g_autoptr (GCancellable) gone = g_cancellable_new ();
  g_auto (Got) first = { 0 }, second = { 0 }, third = { 0 };
  g_autofree char *text = NULL;

  banyan_provider_render (provider, 0, 40, 30, NULL, page_came, &first);
  banyan_provider_render (provider, 1, 40, 30, gone, page_came, &second);
  banyan_provider_render (provider, 2, 40, 30, NULL, page_came, &third);
  g_assert_false (first.done);
  run (50);
  g_cancellable_cancel (gone);
  wait_for (&third);
  g_assert_true (first.done && second.done);
  assert_page (&first, 0);
  assert_page (&third, 2);
  g_assert_error (second.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
  g_assert_cmpuint (count_lines ("page 1"), ==, 0);
  shut (g_steal_pointer (&provider));
}

/* It fell while nobody asked. */
static void
test_fell_alone (void)
{
  g_autoptr (BanyanProvider) provider = opened ("good");
  g_autofree char *text = NULL;
  g_auto (Got) got = { 0 };

  g_assert_true (g_file_get_contents (log_path, &text, NULL, NULL));
  g_assert_cmpint (kill (atoi (text + strlen ("start ")), SIGKILL), ==, 0);
  run (200);
  render (provider, 2, &got);
  assert_page (&got, 2);
  g_assert_cmpuint (count_lines ("start "), ==, 2);
  shut (g_steal_pointer (&provider));
}

/* More than any page may take, whoever asks for it. */
static void
test_large (void)
{
  BanyanProvider *provider = opened ("good");
  g_auto (Got) got = { 0 };

  banyan_provider_render (provider, 0, 4100, 4100, NULL, page_came, &got);
  wait_for (&got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  shut (provider);
}

/* It says more than it was asked for, when nobody asks it anything. */
static void
test_loud (gconstpointer does)
{
  BanyanProvider *provider = opened (does);
  g_auto (Got) got = { 0 };

  render (provider, 0, &got);
  assert_page (&got, 0);
  g_assert_cmpuint (count_lines ("start "), ==, 1);
  for (int i = 0; i < 100; i++)
    run (10);
  assert_all_gone ();
  /* That was its first fall, and the next question has a new one. */
  render (provider, 2, &got);
  assert_page (&got, 2);
  g_assert_cmpuint (count_lines ("start "), ==, 2);
  shut (provider);
}

/* A page that nobody waits for is no fall, however often. */
static void
test_pass (void)
{
  BanyanProvider *provider = opened ("silent-page");
  g_auto (Got) got = { 0 };

  banyan_provider_pass (provider);
  for (int i = 0; i < 4; i++)
    {
      got_clear (&got);
      banyan_provider_render (provider, 1, 40, 30, NULL, page_came, &got);
      run (200);
      g_assert_false (got.done);
      banyan_provider_pass (provider);
      wait_for (&got);
      g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_PASSED);
    }
  render (provider, 2, &got);
  assert_page (&got, 2);
  g_assert_cmpuint (count_lines ("start "), ==, 5);
  shut (provider);
}

static void
test_held (void)
{
  g_autofree char *text = NULL;
  BanyanProvider *provider;
  g_auto (Got) got = { 0 };

  g_assert_true (g_file_set_contents (socket_path, "", 0, NULL));
  provider = opened ("child");
  g_unlink (socket_path);
  render (provider, 0, &got);
  assert_page (&got, 0);
  shut (provider);
  g_assert_true (g_file_get_contents (holder_log, &text, NULL, NULL));
  g_assert_cmpstr (text, ==, "held --user --scope --quiet --collect --expand-environment=no --description=A document in the preview of Banyan -p MemoryMax=1G -p MemorySwapMax=0 -p TasksMax=256\nbecame\n");
  g_unlink (holder_log);
  /* It is closed while room is made for it: that is done first, or the room would stay. */
  g_assert_true (g_file_set_contents (socket_path, "", 0, NULL));
  provider = document ("silent");
  got_clear (&got);
  banyan_provider_open (provider, NULL, open_came, &got);
  while (!g_file_test (holder_log, G_FILE_TEST_EXISTS))
    run (1);
  banyan_provider_close (provider);
  run (500);
  g_unlink (socket_path);
  let_go (provider);
  g_clear_pointer (&text, g_free);
  g_assert_true (g_file_get_contents (holder_log, &text, NULL, NULL));
  g_assert_true (g_str_has_suffix (text, "became\n"));
  /* And then it goes, whether it has begun by then or not. */
  if (g_file_test (log_path, G_FILE_TEST_EXISTS))
    assert_all_gone ();
  /* Without one it goes on as it is. */
  g_unlink (holder_log);
  provider = opened ("good");
  shut (provider);
  g_assert_false (g_file_test (holder_log, G_FILE_TEST_EXISTS));
}

/* It takes 1500 MiB that are of no process. */
static void
test_hoard (void)
{
  g_autoptr (BanyanProvider) provider = NULL;
  g_auto (Got) got = { 0 };

  if (!g_file_test (socket_path, G_FILE_TEST_EXISTS))
    {
      g_test_skip ("no systemd of the user is here");
      return;
    }
  provider = document ("hoard");
  banyan_provider_open (provider, NULL, open_came, &got);
  wait_for (&got);
  g_assert_error (got.error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL);
  banyan_provider_close (provider);
}

/* In a real sandbox: see break_out() of bad-provider.c for what each bit of the number means. */
static void
test_break_out (void)
{
  g_autoptr (BanyanProvider) provider = opened ("break-out");

  g_assert_cmphex (banyan_provider_get_n_pages (provider) - 1, ==, 0);
  banyan_provider_close (provider);
}

int
main (int argc, char **argv)
{
  g_autofree char *previewers = NULL, *entry = NULL, *text = NULL, *path = NULL, *share = NULL, *box_log = NULL, *bad = NULL, *dodo = NULL;
  gboolean real = argc > 1 && strcmp (argv[1], "--real") == 0;
  static const char *const no_opening[] = { "exit", "silent", "noise", "crash-open", "silent-open", "no-pages", "many-pages", "locked-pages" };
  static const char *const bad_page[] = { "crash-page", "silent-page" };
  static const char *const no_page[] = { "unsealed", "may-shrink", "may-write", "short", "pipe", "file", "wide", "high", "empty", "short-rows", "odd-rows", "wild-rows", "long-rows", "more-memory", "no-page", "less-page" };
  static const char *const no_sizes[] = { "nan", "no-width", "endless", "few-sizes", "more-sizes" };
  static const char *const loud[] = { "loud", "twice" };
  static const char *const closed[] = { "silent", "silent-open", "silent-page" };
  int status;

  if (g_getenv ("BAD_PROVIDER") == NULL || g_getenv ("TESTS_DIR") == NULL)
    {
      g_printerr ("test-provider: BAD_PROVIDER is to be the plugin, and TESTS_DIR the folder of the tests\n");
      return 2;
    }
  top = g_dir_make_tmp ("banyan-provider.XXXXXX", NULL);
  log_path = g_build_filename (top, "log", NULL);
  box_log = g_build_filename (top, "box", NULL);
  share = g_build_filename (top, "share", NULL);
  previewers = g_build_filename (share, "dodo", "previewers", NULL);
  g_mkdir_with_parents (previewers, 0700);
  entry = g_build_filename (previewers, "bad.previewer", NULL);
  text = g_strdup_printf ("[Previewer Entry]\nExec=%s %%i\nMimeType=application/x-bad;\n", g_getenv ("BAD_PROVIDER"));
  g_assert_true (g_file_set_contents (entry, text, -1, NULL));
  g_setenv ("XDG_DATA_HOME", share, TRUE);
  g_setenv ("XDG_DATA_DIRS", share, TRUE);
  holder_log = g_build_filename (top, "held", NULL);
  if (!real)
    {
      g_autofree char *systemd = g_build_filename (top, "run", "systemd", NULL), *run_dir = g_path_get_dirname (systemd);

      g_mkdir_with_parents (systemd, 0700);
      g_setenv ("XDG_RUNTIME_DIR", run_dir, TRUE);
      g_setenv ("HOLDER_LOG", holder_log, TRUE);
      g_setenv ("DBUS_SESSION_BUS_ADDRESS", "unix:path=/none", TRUE);
      path = g_strdup_printf ("%s/fake-bwrap:%s/fake-holder:%s", g_getenv ("TESTS_DIR"), g_getenv ("TESTS_DIR"), g_getenv ("PATH"));
      g_setenv ("PATH", path, TRUE);
      g_setenv ("BWRAP_LOG", box_log, TRUE);
      g_setenv ("PLUGIN_LOG", log_path, TRUE);
    }
  else
    {
      const char *try[] = { "bwrap", "--ro-bind", "/usr", "/usr", "--symlink", "usr/lib", "/lib", "--symlink", "usr/lib64", "/lib64", "--unshare-all", "/usr/bin/true", NULL };
      int can = -1;

      if (!g_spawn_sync (NULL, (char **) try, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, &can, NULL) || can != 0)
        {
          g_print ("1..0 # SKIP no sandbox can be made here: NOT tested\n");
          return 0;
        }
      argv[1] = argv[0];
      argc--;
      argv++;
    }
  socket_path = g_build_filename (g_get_user_runtime_dir (), "systemd", "private", NULL);
  g_test_init (&argc, &argv, NULL);
  if (real)
    {
      g_test_add_func ("/provider/break-out", test_break_out);
      g_test_add_func ("/provider/hoard", test_hoard);
    }
  else
    {
      g_test_add_func ("/provider/good", test_good);
      g_test_add_func ("/provider/held", test_held);
      g_test_add_func ("/provider/long", test_long);
      g_test_add_func ("/provider/none", test_none);
      g_test_add_func ("/provider/locked", test_locked);
      g_test_add_func ("/provider/refused", test_refused);
      g_test_add_func ("/provider/thread", test_thread);
      g_test_add_func ("/provider/changes", test_changes);
      g_test_add_func ("/provider/order", test_order);
      g_test_add_func ("/provider/fell-alone", test_fell_alone);
      g_test_add_func ("/provider/child", test_child);
      g_test_add_func ("/provider/closed-at-once", test_closed_at_once);
#define ADD(name, words, func) \
  for (guint i = 0; i < G_N_ELEMENTS (words); i++) \
    { \
      g_autofree char *its = g_strdup_printf ("/provider/" name "/%s", words[i]); \
\
      g_test_add_data_func (its, words[i], func); \
    }
      ADD ("no-opening", no_opening, test_no_opening);
      ADD ("bad-page", bad_page, test_bad_page);
      ADD ("no-page", no_page, test_no_page);
      ADD ("no-sizes", no_sizes, test_no_sizes);
      ADD ("closed", closed, test_closed);
      ADD ("loud", loud, test_loud);
      g_test_add_func ("/provider/large", test_large);
      g_test_add_func ("/provider/pass", test_pass);
    }
  status = g_test_run ();
  bad = g_build_filename (top, "file $$ ${HOME}.bad", NULL);
  dodo = g_build_filename (share, "dodo", NULL);
  g_unlink (bad);
  g_unlink (log_path);
  g_unlink (box_log);
  g_unlink (holder_log);
  if (!real)
    {
      g_autofree char *systemd = g_path_get_dirname (socket_path), *run_dir = g_path_get_dirname (systemd);

      g_rmdir (systemd);
      g_rmdir (run_dir);
    }
  g_unlink (entry);
  g_rmdir (previewers);
  g_rmdir (dodo);
  g_rmdir (share);
  g_rmdir (top);
  return status;
}
