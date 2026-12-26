/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What malloc has given out and was not given back, for tests/budget.sh: loaded before libc (LD_PRELOAD), it
 * adds a line with that number of KiB to the file named by BANYAN_IN_USE at each SIGUSR1. The memory of a
 * process says less: malloc keeps what is freed between two pieces that are not, and that settles only
 * after dozens of large folders. The signal is to come while nothing happens, as mallinfo2() takes the lock
 * of the heap.
 */
#include <fcntl.h>
#include <malloc.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static const char *path;

static void
tell (int number)
{
  struct mallinfo2 info = mallinfo2 ();
  char line[32];
  int length = snprintf (line, sizeof line, "%zu\n", (info.uordblks + info.hblkhd) / 1024);
  int fd = open (path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);

  if (fd < 0)
    return;
  if (write (fd, line, (size_t) length) != length)
    abort ();
  close (fd);
}

__attribute__ ((constructor)) static void
begin (void)
{
  path = getenv ("BANYAN_IN_USE");
  if (path != NULL)
    signal (SIGUSR1, tell);
}
