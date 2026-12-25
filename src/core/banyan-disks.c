/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The disks of this machine and what is connected over the net, as GIO tells of them, with the disk the
 * system is on before them. A disk is known by what does not change when it is plugged in elsewhere or
 * gets another name. How full each is, is asked of the disk itself, in its own time.
 *
 * Signals: "named", with the top folder of a disk: banyan_disks_get_name() calls it something else than before;
 * "changed", what banyan_disks_get() gives is another list; "gone", with the name of a disk and
 * the folder that was its top: it is not there any more; "came", with the top folder of one that is.
 */
#include "banyan-disks.h"

struct _BanyanDisks
{
  GObject parent_instance;

  GVolumeMonitor *monitor; /* NULL until banyan_disks_start() */
  GPtrArray *list;         /* BanyanDisk */
  GHashTable *names;       /* GFile, the top folder of a disk that is or was there -> what that is called */
  GHashTable *asked;       /* addresses of the top folders of disks that have not said yet how full they are */
};

enum
{
  NAMED,
  CHANGED,
  GONE,
  CAME,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanDisks, banyan_disks, G_TYPE_OBJECT)

static void
disk_free (gpointer data)
{
  BanyanDisk *disk = data;

  g_free (disk->id);
  g_free (disk->name);
  g_free (disk->device);
  g_clear_object (&disk->icon);
  g_clear_object (&disk->root);
  g_clear_object (&disk->location);
  g_clear_object (&disk->volume);
  g_free (disk);
}

/* ID: NULL, it gets one later. */
static BanyanDisk *
disk_new (char *id, char *name, GIcon *icon, GMount *mount, GVolume *volume)
{
  BanyanDisk *disk = g_new0 (BanyanDisk, 1);

  disk->id = id;
  disk->name = name;
  disk->icon = icon;
  disk->used = -1;
  if (mount != NULL)
    {
      disk->root = g_mount_get_root (mount);
      disk->location = g_mount_get_default_location (mount);
    }
  else if (volume != NULL)
    disk->volume = g_object_ref (volume);
  return disk;
}

/* What the disk may be called by, the best first. */
static char **
volume_ids (GVolume *volume)
{
  static const char *const kinds[][2] = { { G_VOLUME_IDENTIFIER_KIND_UUID, "uuid" },
                                          { G_VOLUME_IDENTIFIER_KIND_LABEL, "label" },
                                          { G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE, "device" } };
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
  g_autofree char *uuid = g_volume_get_uuid (volume);
  g_autofree char *name = g_volume_get_name (volume);
  g_autofree char *by_name = g_strdup_printf ("name:%s", name);

  if (uuid != NULL && *uuid != '\0')
    {
      g_autofree char *id = g_strdup_printf ("uuid:%s", uuid);

      g_strv_builder_add (builder, id);
    }
  for (guint i = 0; i < G_N_ELEMENTS (kinds); i++)
    {
      g_autofree char *value = g_volume_get_identifier (volume, kinds[i][0]);
      g_autofree char *id = g_strdup_printf ("%s:%s", kinds[i][1], value);

      if (value != NULL && *value != '\0')
        g_strv_builder_add (builder, id);
    }
  g_strv_builder_add (builder, by_name);
  return g_strv_builder_end (builder);
}

/* A disk that can be taken out looks so; all the others look alike, whatever is in them. */
static GIcon *
volume_icon (GVolume *volume)
{
  g_autoptr (GDrive) drive = g_volume_get_drive (volume);

  if (drive != NULL && g_drive_is_removable (drive))
    return g_themed_icon_new_with_default_fallbacks ("drive-removable-media-symbolic");
  return g_themed_icon_new_with_default_fallbacks ("drive-harddisk-symbolic");
}

static char *
volume_sort_key (GVolume *volume)
{
  g_autoptr (GDrive) drive = g_volume_get_drive (volume);
  const char *of_drive = drive != NULL ? g_drive_get_sort_key (drive) : NULL;
  const char *its_own = g_volume_get_sort_key (volume);
  g_autofree char *device = g_volume_get_identifier (volume, G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE);

  /* The key of a volume may be the time it was found, another one at every start: its device goes first. */
  return g_strdup_printf ("%s\n%s\n%s", of_drive != NULL ? of_drive : "~", device != NULL ? device : "~",
                          its_own != NULL ? its_own : "");
}

static int
compare_volumes (gconstpointer a, gconstpointer b)
{
  g_autofree char *one = volume_sort_key ((GVolume *) a);
  g_autofree char *other = volume_sort_key ((GVolume *) b);

  return g_strcmp0 (one, other);
}

static BanyanDisk *
system_disk (void)
{
  BanyanDisk *disk = disk_new (g_strdup ("system"), g_strdup ("System"),
                               g_themed_icon_new_with_default_fallbacks ("drive-harddisk-symbolic"), NULL, NULL);

  disk->root = g_file_new_for_path ("/");
  disk->location = g_object_ref (disk->root);
  return disk;
}

static BanyanDisk *
find (GPtrArray *list, const char *id)
{
  for (guint i = 0; i < list->len; i++)
    if (g_strcmp0 (((BanyanDisk *) list->pdata[i])->id, id) == 0)
      return list->pdata[i];
  return NULL;
}

static gboolean
same_root (const BanyanDisk *a, const BanyanDisk *b)
{
  return a->root == b->root || (a->root != NULL && b->root != NULL && g_file_equal (a->root, b->root));
}

/* The disk of the system is there already, and one with the same top folder is the same one. */
static gboolean
is_listed (GPtrArray *list, const BanyanDisk *disk)
{
  for (guint i = 0; i < list->len && disk->root != NULL; i++)
    if (same_root (list->pdata[i], disk))
      return TRUE;
  return FALSE;
}

/* What DISK, a volume called by one of IDS, was called BEFORE (NULL: there was nothing); NULL: it is new. */
static const char *
id_before (GPtrArray *before, const BanyanDisk *disk, const char *const *ids)
{
  for (guint i = 0; before != NULL && i < before->len; i++)
    {
      const BanyanDisk *old = before->pdata[i];

      if (((old->device != NULL && g_strcmp0 (old->device, disk->device) == 0) || (old->root != NULL && same_root (old, disk)))
          && g_strv_contains (ids, old->id))
        return old->id;
    }
  return NULL;
}

/* The volumes of the monitor go to LIST. A copy of a disk has the number of the first one: each goes by the
 * first name that is not taken, and one that is known keeps the name it has. */
static void
add_volumes (GPtrArray *list, GVolumeMonitor *monitor, GPtrArray *before)
{
  GList *volumes = g_list_sort (g_volume_monitor_get_volumes (monitor), compare_volumes);
  g_autoptr (GPtrArray) names = g_ptr_array_new_with_free_func ((GDestroyNotify) g_strfreev); /* of those added */
  guint first = list->len;

  for (GList *l = volumes; l != NULL; l = l->next)
    {
      g_autoptr (GMount) mount = g_volume_get_mount (l->data);
      BanyanDisk *disk;

      if (mount == NULL && !g_volume_can_mount (l->data))
        continue;
      disk = disk_new (NULL, g_volume_get_name (l->data), volume_icon (l->data), mount, l->data);
      disk->device = g_volume_get_identifier (l->data, G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE);
      if (is_listed (list, disk))
        {
          disk_free (disk);
          continue;
        }
      g_ptr_array_add (list, disk);
      g_ptr_array_add (names, volume_ids (l->data));
    }
  g_list_free_full (volumes, g_object_unref);

  for (guint i = first; i < list->len; i++)
    {
      BanyanDisk *disk = list->pdata[i];
      const char *id = id_before (before, disk, names->pdata[i - first]);

      if (id != NULL && find (list, id) == NULL)
        disk->id = g_strdup (id);
    }
  for (guint i = first; i < list->len; i++)
    {
      BanyanDisk *disk = list->pdata[i];

      for (char **id = names->pdata[i - first]; disk->id == NULL && *id != NULL; id++)
        if (find (list, *id) == NULL)
          disk->id = g_strdup (*id);
    }
  /* Nothing tells them apart. */
  for (guint i = list->len; i > first; i--)
    if (((BanyanDisk *) list->pdata[i - 1])->id == NULL)
      g_ptr_array_remove_index (list, i - 1);
}

static GPtrArray *
disks_look (BanyanDisks *self)
{
  GPtrArray *list = g_ptr_array_new_with_free_func (disk_free);
  GList *mounts;

  g_ptr_array_add (list, system_disk ());
  if (self->monitor == NULL)
    return list;
  add_volumes (list, self->monitor, self->list);
  mounts = g_volume_monitor_get_mounts (self->monitor);
  for (GList *l = mounts; l != NULL; l = l->next)
    {
      g_autoptr (GVolume) volume = g_mount_get_volume (l->data);
      g_autoptr (GFile) root = g_mount_get_root (l->data);
      g_autofree char *uri = g_file_get_uri (root);
      BanyanDisk *disk;

      if (volume != NULL || g_mount_is_shadowed (l->data))
        continue;
      disk = disk_new (g_strconcat ("mount:", uri, NULL), g_mount_get_name (l->data),
                       g_themed_icon_new_with_default_fallbacks (
                           g_file_is_native (root) ? "drive-harddisk-symbolic" : "folder-remote-symbolic"),
                       l->data, NULL);
      if (is_listed (list, disk))
        disk_free (disk);
      else
        g_ptr_array_add (list, disk);
    }
  g_list_free_full (mounts, g_object_unref);
  return list;
}

typedef struct
{
  BanyanDisks *disks;
  char *id;
} Question;

static void
used_known (GObject *source, GAsyncResult *result, gpointer data)
{
  Question *question = data;
  g_autoptr (BanyanDisks) self = question->disks;
  g_autofree char *id = question->id;
  g_autofree char *uri = g_file_get_uri (G_FILE (source));
  g_autoptr (GFileInfo) info = g_file_query_filesystem_info_finish (G_FILE (source), result, NULL);
  BanyanDisk *disk = find (self->list, id);
  guint64 size, free;
  double used = -1;

  g_free (question);
  g_hash_table_remove (self->asked, uri);
  if (info == NULL || disk == NULL || disk->root == NULL || !g_file_equal (disk->root, G_FILE (source)))
    return;
  size = g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_FILESYSTEM_SIZE);
  free = g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE);
  if (size > 0 && free <= size)
    used = (double) (size - free) / (double) size;
  /* A hundredth is less than a pixel of what shows it. */
  if (ABS (used - disk->used) < 0.01)
    return;
  disk->used = used;
  g_signal_emit (self, signals[CHANGED], 0);
}

/* Asks again how full the disks are. */
void
banyan_disks_refresh (BanyanDisks *self)
{
  g_return_if_fail (BANYAN_IS_DISKS (self));

  for (guint i = 0; i < self->list->len; i++)
    {
      BanyanDisk *disk = self->list->pdata[i];
      Question *question;

      /* One that has not answered yet is not asked again: each question holds a thread until then, and to
       * give it up would not free that. */
      if (disk->root == NULL || !g_hash_table_add (self->asked, g_file_get_uri (disk->root)))
        continue;
      question = g_new (Question, 1);
      question->disks = g_object_ref (self);
      question->id = g_strdup (disk->id);
      g_file_query_filesystem_info_async (disk->root, G_FILE_ATTRIBUTE_FILESYSTEM_SIZE "," G_FILE_ATTRIBUTE_FILESYSTEM_FREE,
                                          G_PRIORITY_LOW, NULL, used_known, question);
    }
}

static void
disks_name (BanyanDisks *self)
{
  for (guint i = 0; i < self->list->len; i++)
    {
      BanyanDisk *disk = self->list->pdata[i];

      if (disk->root == NULL || g_strcmp0 (g_hash_table_lookup (self->names, disk->root), disk->name) == 0)
        continue;
      g_hash_table_insert (self->names, g_object_ref (disk->root), g_strdup (disk->name));
      g_signal_emit (self, signals[NAMED], 0, disk->root);
    }
}

static void
disks_changed (BanyanDisks *self)
{
  g_autoptr (GPtrArray) before = self->list;

  self->list = disks_look (self);
  for (guint i = 0; i < self->list->len; i++)
    {
      BanyanDisk *disk = self->list->pdata[i], *old = find (before, disk->id);

      if (old != NULL && same_root (old, disk))
        disk->used = old->used;
    }
  disks_name (self);
  g_signal_emit (self, signals[CHANGED], 0);
  for (guint i = 0; i < before->len; i++)
    {
      BanyanDisk *old = before->pdata[i], *disk = find (self->list, old->id);

      if (old->root != NULL && (disk == NULL || !same_root (old, disk)))
        g_signal_emit (self, signals[GONE], 0, old->name, old->root);
    }
  for (guint i = 0; i < self->list->len; i++)
    {
      BanyanDisk *disk = self->list->pdata[i], *old = find (before, disk->id);

      if (disk->root != NULL && (old == NULL || !same_root (old, disk)))
        g_signal_emit (self, signals[CAME], 0, disk->root);
    }
  banyan_disks_refresh (self);
}

/* From now on the disks are known, not the one of the system alone. MONITOR is GIO's (NULL), or that of a
 * test. GIO's asks other programs the first time, and the main thread waits for them: not before the
 * window is there, unless something has to be known of them. */
void
banyan_disks_start (BanyanDisks *self, GVolumeMonitor *monitor)
{
  static const char *const names[] = { "volume-added", "volume-removed", "volume-changed",
                                       "mount-added", "mount-removed", "mount-changed" };

  g_return_if_fail (BANYAN_IS_DISKS (self));

  if (self->monitor != NULL)
    return;
  self->monitor = monitor != NULL ? g_object_ref (monitor) : g_volume_monitor_get ();
  for (guint i = 0; i < G_N_ELEMENTS (names); i++)
    g_signal_connect_object (self->monitor, names[i], G_CALLBACK (disks_changed), self, G_CONNECT_SWAPPED);
  disks_changed (self);
}

gboolean
banyan_disks_started (BanyanDisks *self)
{
  return self->monitor != NULL;
}

/* The list, which belongs to SELF and is good until the next "changed": BanyanDisk. */
GPtrArray *
banyan_disks_get (BanyanDisks *self)
{
  g_return_val_if_fail (BANYAN_IS_DISKS (self), NULL);

  return self->list;
}

/* NULL: there is no such disk now. */
const BanyanDisk *
banyan_disks_find (BanyanDisks *self, const char *id)
{
  g_return_val_if_fail (BANYAN_IS_DISKS (self), NULL);

  return find (self->list, id);
}

/* What the disk is called whose top folder is ROOT, or was: one that is gone keeps its name, for what still
 * shows it. NULL: there has been none. */
const char *
banyan_disks_get_name (BanyanDisks *self, GFile *root)
{
  g_return_val_if_fail (BANYAN_IS_DISKS (self), NULL);

  return g_hash_table_lookup (self->names, root);
}

static void
banyan_disks_dispose (GObject *object)
{
  g_clear_object (&BANYAN_DISKS (object)->monitor);
  G_OBJECT_CLASS (banyan_disks_parent_class)->dispose (object);
}

static void
banyan_disks_finalize (GObject *object)
{
  g_ptr_array_unref (BANYAN_DISKS (object)->list);
  g_hash_table_unref (BANYAN_DISKS (object)->names);
  g_hash_table_unref (BANYAN_DISKS (object)->asked);
  G_OBJECT_CLASS (banyan_disks_parent_class)->finalize (object);
}

static void
banyan_disks_class_init (BanyanDisksClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_disks_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_disks_finalize;
  signals[NAMED] = g_signal_new ("named", BANYAN_TYPE_DISKS, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                 G_TYPE_NONE, 1, G_TYPE_FILE);
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_DISKS, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[GONE] = g_signal_new ("gone", BANYAN_TYPE_DISKS, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_FILE);
  signals[CAME] = g_signal_new ("came", BANYAN_TYPE_DISKS, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                G_TYPE_NONE, 1, G_TYPE_FILE);
}

static void
banyan_disks_init (BanyanDisks *self)
{
  self->asked = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  self->names = g_hash_table_new_full (g_file_hash, (GEqualFunc) g_file_equal, g_object_unref, g_free);
  self->list = disks_look (self);
  disks_name (self);
}

BanyanDisks *
banyan_disks_new (void)
{
  return g_object_new (BANYAN_TYPE_DISKS, NULL);
}
