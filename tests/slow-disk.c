/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A disk that takes its time, for tests/slow.sh: loaded before libc (LD_PRELOAD), it holds the reading of a
 * folder whose name ends with "slowdir" for 2 s, a question about a file whose name ends with "slowstat"
 * for 1 s, and one about what a link whose name ends with "hunglink" leads to for 60 s. Never in the main
 * thread: that one has to go on, and that it asked at all is said on stderr.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static void
hold (const char *path, const char *end, useconds_t time)
{
  size_t length = path != NULL ? strlen (path) : 0, its = strlen (end);

  if (length < its || strcmp (path + length - its, end) != 0)
    return;
  if (syscall (SYS_gettid) == getpid ())
    fprintf (stderr, "the main thread asks the disk: %s\n", path);
  else
    usleep (time);
}

/* GLib begins to watch under a lock the main thread needs too: by then the disk must have answered. */
int
inotify_add_watch (int fd, const char *path, uint32_t mask)
{
  if (syscall (SYS_gettid) == getpid ())
    fprintf (stderr, "the main thread asks the disk: watch %s\n", path);
  return (int) syscall (SYS_inotify_add_watch, fd, path, mask);
}

DIR *
opendir (const char *path)
{
  DIR *(*real) (const char *) = (DIR * (*) (const char *) ) dlsym (RTLD_NEXT, "opendir");

  hold (path, "slowdir", 2000000);
  return real (path);
}

int
statx (int fd, const char *restrict path, int flags, unsigned int mask, struct statx *restrict result)
{
  hold (path, "slowstat", 1000000);
  if ((flags & AT_SYMLINK_NOFOLLOW) == 0)
    hold (path, "hunglink", 60000000);
  return (int) syscall (SYS_statx, fd, path, flags, mask, result);
}
