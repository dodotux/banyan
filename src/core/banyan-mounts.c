/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * On which disk a path is, as the kernel's own table has it: to look there asks none of the disks. A disk that is
 * connected again has another line there than the one that went away at the same place.
 */
#include "banyan-mounts.h"

#include <string.h>
#include <sys/sysmacros.h>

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
  /* What is mounted later lies over all that was there, and over what is mounted below that. */
  for (guint i = self->list->len; i > 0; i--)
    {
      const Mount *mount = &g_array_index (self->list, Mount, i - 1);

      if (strncmp (path, mount->top, mount->length) == 0
          && (path[mount->length] == '/' || path[mount->length] == '\0' || mount->length == 1))
        return mount->line;
    }
  return "";
}

/* Whether the disk of that number (st_dev) is on another computer. GIO has filesystem::remote for that, but says so only
 * the first time it is asked about a disk. */
gboolean
banyan_mounts_is_remote (const BanyanMounts *self, dev_t device)
{
  static const char *const remote[] = {
    "nfs", "nfs4", "cifs", "smb3", "smbfs", "ncpfs", "afs", "ceph", "9p", "davfs", "fuse.sshfs", "fuse.gvfsd-fuse", "fuse.rclone",
    "fuse.glusterfs", "fuse.s3fs", "fuse.curlftpfs", "fuse.davfs2", "fuse.gcsfuse", "fuse.goofys", "fuse.juicefs",
    "fuse.google-drive-ocamlfuse", "fuse.onedriver", "fuse.ceph-fuse", "fuse.kio-fuse", "lustre", "beegfs", NULL,
  };
  g_autofree char *number = g_strdup_printf ("%u:%u", major (device), minor (device));

  for (guint i = self->list->len; i > 0; i--)
    {
      const char *line = g_array_index (self->list, Mount, i - 1).line;
      g_auto (GStrv) words = g_strsplit (line, " ", 4);
      /* After any number of fields and a dash the kind of the file system. */
      const char *dash = strstr (line, " - ");

      if (dash == NULL || g_strcmp0 (words[2], number) != 0)
        continue;
      g_strfreev (g_steal_pointer (&words));
      words = g_strsplit (dash + 3, " ", 2);
      return g_strv_contains (remote, words[0]);
    }
  return FALSE;
}

/* There is something that was not there BEFORE. */
gboolean
banyan_mounts_have_come (const BanyanMounts *self, const BanyanMounts *before)
{
  g_autoptr (GHashTable) lines = g_hash_table_new (g_str_hash, g_str_equal);

  for (guint i = 0; i < before->list->len; i++)
    g_hash_table_add (lines, g_array_index (before->list, Mount, i).line);
  for (guint i = 0; i < self->list->len; i++)
    if (!g_hash_table_contains (lines, g_array_index (self->list, Mount, i).line))
      return TRUE;
  return FALSE;
}
