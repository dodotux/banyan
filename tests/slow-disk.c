/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A disk that takes its time, for tests/slow.sh: loaded before libc (LD_PRELOAD), it holds the reading of a
 * folder whose name ends with "slowdir" for 2 s, and a question about a file whose name ends with
 * "slowstat" for 1 s. Never in the main thread: that one has to go on.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static void
hold (const char *path, const char *end, useconds_t time)
{
  size_t length = path != NULL ? strlen (path) : 0, its = strlen (end);

  if (length >= its && strcmp (path + length - its, end) == 0 && syscall (SYS_gettid) != getpid ())
    usleep (time);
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
  return (int) syscall (SYS_statx, fd, path, flags, mask, result);
}
