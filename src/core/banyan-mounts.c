/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * On which disk a path is, as the kernel's own table has it: to look there asks none of the disks. A disk that is
 * connected again has another line there than the one that went away at the same place.
 */
#include "banyan-mounts.h"

#include <string.h>

typedef struct
{
  char *line;
  char *top;
  gsize length;
} Mount;

/* It does not change once it is read: any thread may look into it. */
struct _BanyanMounts
{
  gatomicrefcount ref_count;
  GArray *list; /* Mount, in the order they were mounted */
};

static void
mount_clear (gpointer data)
{
  g_free (((Mount *) data)->line);
  g_free (((Mount *) data)->top);
}

BanyanMounts *
banyan_mounts_ref (BanyanMounts *self)
{
  g_atomic_ref_count_inc (&self->ref_count);
  return self;
}

void
banyan_mounts_unref (BanyanMounts *self)
{
  if (!g_atomic_ref_count_dec (&self->ref_count))
    return;
  g_array_unref (self->list);
  g_free (self);
}

/* The table as it is now; without one nothing is known of any path. */
BanyanMounts *
banyan_mounts_read (void)
{
  BanyanMounts *self = g_new0 (BanyanMounts, 1);
  g_autofree char *text = NULL;
  g_auto (GStrv) lines = NULL;

  g_atomic_ref_count_init (&self->ref_count);
  self->list = g_array_new (FALSE, FALSE, sizeof (Mount));
  g_array_set_clear_func (self->list, mount_clear);
  if (!g_file_get_contents ("/proc/self/mountinfo", &text, NULL, NULL))
    return self;
  lines = g_strsplit (text, "\n", -1);
  /* "ID PARENT DEVICE ROOT TOP …"; a space in a name is written as \040. */
  for (char **line = lines; *line != NULL; line++)
    {
      g_auto (GStrv) words = g_strsplit (*line, " ", 6);
      Mount mount;

      if (g_strv_length (words) < 5)
        continue;
      mount.line = g_strdup (*line);
      mount.top = g_strcompress (words[4]);
      mount.length = strlen (mount.top);
      g_array_append_val (self->list, mount);
    }
  return self;
}

/* The line of what is mounted where PATH is, a path without links; "": not known. */
const char *
banyan_mounts_find (const BanyanMounts *self, const char *path)
{
  gsize longest = 0;
  const char *line = "";

  for (guint i = 0; i < self->list->len; i++)
    {
      const Mount *mount = &g_array_index (self->list, Mount, i);

      /* Of two at the same place the later one lies over the other. */
      if (mount->length >= longest && strncmp (path, mount->top, mount->length) == 0
          && (path[mount->length] == '/' || path[mount->length] == '\0' || mount->length == 1))
        {
          longest = mount->length;
          line = mount->line;
        }
    }
  return line;
}
