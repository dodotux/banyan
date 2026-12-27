/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * banyan-preview [FILE]: the window that shows one file. The session bus starts it when somebody asks for that
 * (docs/interface.md, org.dodotux.Preview1).
 */
#include <locale.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "banyan-preview-application.h"

int
main (int argc, char **argv)
{
  g_autoptr (BanyanPreviewApplication) app = NULL;

#ifdef __GLIBC__
  /* As in Banyan (banyan-main.c): one heap for all threads, and what a picture took goes back to the system. */
  mallopt (M_ARENA_MAX, 1);
  mallopt (M_MMAP_THRESHOLD, 128 * 1024);
#endif
  setlocale (LC_ALL, "");
  if (!gtk_init_check ())
    {
      g_printerr ("banyan-preview: cannot open a display\n");
      return 2;
    }
  app = banyan_preview_application_new ();
  return g_application_run (G_APPLICATION (app), argc, argv);
}
