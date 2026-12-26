/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Takes away a folder that another program was given to write to, with all that is in it. The program may have been killed
 * a moment ago and still write; and it may have meant harm. So nothing but what is in the folder is touched: no link is
 * followed, not even one that has come in the place of a folder just now. Folders in folders are not gone down into, for
 * there may be more of them than there are descriptors: what is in one is moved up, and it is empty then.
 *
 * Once the folder itself is gone nobody can write to it any more: that is the end, however long the program lives on.
 */
#define _GNU_SOURCE
#include "banyan-scrap.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib/gstdio.h>

/* What is still there after so long stays. */
#define MOST_USEC (1000 * 1000)

/* The folder NAME in DIR (AT_FDCWD: a path); NULL: it is none, or a link. */
static DIR *
dir_open (int dir, const char *name)
{
  g_autofree char *itself = NULL;
  int fd = openat (dir, name, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC), readable;
  DIR *opened;

  if (fd < 0)
    return NULL;
  /* It may be shut to its owner. By this name it is that very folder, whatever has become of the other one. */
  itself = g_strdup_printf ("/proc/self/fd/%d", fd);
  chmod (itself, 0700);
  readable = openat (fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  close (fd);
  opened = readable >= 0 ? fdopendir (readable) : NULL;
  if (opened == NULL && readable >= 0)
    close (readable);
  return opened;
}

static gboolean
is_itself (const char *name)
{
  return name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

/* Whether anything was done. */
static gboolean
empty_once (DIR *top)
{
  static guint moved;
  gboolean done = FALSE;
  struct dirent *entry;

  rewinddir (top);
  while ((entry = readdir (top)) != NULL)
    {
      DIR *below;

      if (is_itself (entry->d_name))
        continue;
      if (unlinkat (dirfd (top), entry->d_name, 0) == 0)
        {
          done = TRUE;
          continue;
        }
      below = dir_open (dirfd (top), entry->d_name);
      if (below == NULL)
        continue;
      for (struct dirent *its = readdir (below); its != NULL; its = readdir (below))
        {
          char name[32];

          if (is_itself (its->d_name))
            continue;
          g_snprintf (name, sizeof name, ".moved-%u", (guint) g_atomic_int_add (&moved, 1));
          if (unlinkat (dirfd (below), its->d_name, 0) == 0 || renameat (dirfd (below), its->d_name, dirfd (top), name) == 0)
            done = TRUE;
        }
      closedir (below);
      done = unlinkat (dirfd (top), entry->d_name, AT_REMOVEDIR) == 0 || done;
    }
  return done;
}

/* The folder at PATH, a path in which nobody else can change a thing. In any thread; it blocks. */
void
banyan_scrap_dir (const char *path)
{
  gint64 end = g_get_monotonic_time () + MOST_USEC;
  DIR *top = NULL;

  /* Most often there is nothing in it. */
  while (g_rmdir (path) != 0 && errno == ENOTEMPTY && g_get_monotonic_time () < end)
    {
      if (top == NULL)
        top = dir_open (AT_FDCWD, path);
      if (top == NULL || !empty_once (top))
        g_usleep (1000);
    }
  if (top != NULL)
    closedir (top);
}
