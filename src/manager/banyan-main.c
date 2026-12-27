/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * banyan [PATH|URI]...: the command line of docs/interface.md. The options are read here, before
 * GApplication sees them, so that a wrong call and a missing display both exit with 2 (GApplication
 * would exit with 1 on the first, and GTK with 1 on the second).
 */
#include <locale.h>
#include <stdio.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <gtk/gtk.h>

#include "banyan-application.h"

int
main (int argc, char **argv)
{
  gboolean version = FALSE;
  const GOptionEntry entries[] = {
    { "version", 0, 0, G_OPTION_ARG_NONE, &version, "Print the version and exit", NULL },
    G_OPTION_ENTRY_NULL
  };
  g_autoptr (GOptionContext) context = NULL;
  g_autoptr (GError) error = NULL;
  g_autoptr (BanyanApplication) app = NULL;

#ifdef __GLIBC__
  /* One heap for every thread. A folder is read in one thread and let go in another; with a heap for
   * each, a process that came back to a large folder again and again grew by megabytes every time. */
  mallopt (M_ARENA_MAX, 1);
  /* Blocks from this size on go back to the system when they are freed. That is where malloc begins, but by itself it takes the
   * size of the first large one that is freed for the limit, and keeps the room of all that are smaller: 60 MiB after a few
   * pictures of the gallery. */
  mallopt (M_MMAP_THRESHOLD, 128 * 1024);
#endif
  setlocale (LC_ALL, "");
  context = g_option_context_new ("[PATH|URI…]");
  g_option_context_set_summary (context, "Browse folders in columns (docs/interface.md).");
  g_option_context_add_main_entries (context, entries, NULL);
  if (!g_option_context_parse (context, &argc, &argv, &error))
    {
      g_printerr ("banyan: %s\nTry 'banyan --help'.\n", error->message);
      return 2;
    }
  if (version)
    {
      printf ("banyan %s\n", BANYAN_VERSION);
      return 0;
    }
  if (!gtk_init_check ())
    {
      g_printerr ("banyan: cannot open a display\n");
      return 2;
    }
  app = banyan_application_new ();
  return g_application_run (G_APPLICATION (app), argc, argv);
}
