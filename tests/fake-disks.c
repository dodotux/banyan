/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Disks that are not there, for the tests. fake_disks_set() says which there are, a line each:
 *
 *     KEY NAME UUID connected|apart|late|refused|denied|silent FOLDER
 *
 * KEY gives the order of the system, UUID may be "-"; "apart" is connected when it is asked for, "late" too, but the
 * monitor tells of it a moment after that; "refused" says no, "denied" as udisks does when the password was not
 * given, and "silent" nothing at all. A line "net NAME - connected ADDRESS" is a place on the net, which has no disk; with
 * "shadowed" another mount stands for it.
 *
 * As a library loaded before GIO (LD_PRELOAD) it stands in for the monitor of the system, and reads those
 * lines from the file $FAKE_DISKS whenever that is another one.
 */
#include "fake-disks.h"

typedef struct
{
  GVolumeMonitor parent_instance;
  GPtrArray *volumes;
  GPtrArray *mounts;
  char *text;
} FakeMonitor;
typedef GVolumeMonitorClass FakeMonitorClass;

typedef struct
{
  GObject parent_instance;
  FakeMonitor *monitor; /* outlives it */
  char *key, *name, *uuid, *how;
  GFile *root;
  GObject *mount; /* FakeMount; NULL: apart */
} FakeVolume;
typedef GObjectClass FakeVolumeClass;

typedef struct
{
  GObject parent_instance;
  char *name;
  GFile *root;
  GVolume *volume; /* borrowed; NULL: none */
} FakeMount;
typedef GObjectClass FakeMountClass;

static void fake_volume_iface (GVolumeIface *iface);
static void fake_mount_iface (GMountIface *iface);
static GType fake_monitor_get_type (void);
static GType fake_volume_get_type (void);
static GType fake_mount_get_type (void);

G_DEFINE_TYPE (FakeMonitor, fake_monitor, G_TYPE_VOLUME_MONITOR)
G_DEFINE_TYPE_WITH_CODE (FakeVolume, fake_volume, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (G_TYPE_VOLUME, fake_volume_iface))
G_DEFINE_TYPE_WITH_CODE (FakeMount, fake_mount, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (G_TYPE_MOUNT, fake_mount_iface))

/* The mount */

static char *mount_name (GMount *m) { return g_strdup (((FakeMount *) m)->name); }
static GFile *mount_root (GMount *m) { return g_object_ref (((FakeMount *) m)->root); }
static char *mount_uuid (GMount *m) { return NULL; }
static GDrive *mount_drive (GMount *m) { return NULL; }
static gboolean mount_no (GMount *m) { return FALSE; }

static GVolume *
mount_volume (GMount *m)
{
  GVolume *volume = ((FakeMount *) m)->volume;

  return volume != NULL ? g_object_ref (volume) : NULL;
}

static void
fake_mount_iface (GMountIface *iface)
{
  iface->get_name = mount_name;
  iface->get_root = mount_root;
  iface->get_uuid = mount_uuid;
  iface->get_drive = mount_drive;
  iface->get_volume = mount_volume;
  iface->can_unmount = iface->can_eject = mount_no;
}

static void
fake_mount_finalize (GObject *object)
{
  g_free (((FakeMount *) object)->name);
  g_object_unref (((FakeMount *) object)->root);
  G_OBJECT_CLASS (fake_mount_parent_class)->finalize (object);
}

static void fake_mount_class_init (FakeMountClass *klass) { klass->finalize = fake_mount_finalize; }
static void fake_mount_init (FakeMount *self) { }

static GObject *
fake_mount_new (const char *name, GFile *root, GVolume *volume)
{
  FakeMount *self = g_object_new (fake_mount_get_type (), NULL);

  self->name = g_strdup (name);
  self->root = g_object_ref (root);
  self->volume = volume;
  return G_OBJECT (self);
}

/* The volume */

static char *volume_name (GVolume *v) { return g_strdup (((FakeVolume *) v)->name); }
static GDrive *volume_drive (GVolume *v) { return NULL; }
static gboolean volume_can_mount (GVolume *v) { return TRUE; }
static gboolean volume_can_eject (GVolume *v) { return FALSE; }

static char *
volume_uuid (GVolume *v)
{
  const char *uuid = ((FakeVolume *) v)->uuid;

  return g_str_equal (uuid, "-") ? NULL : g_strdup (uuid);
}

static char *
volume_identifier (GVolume *v, const char *kind)
{
  return g_str_equal (kind, G_VOLUME_IDENTIFIER_KIND_UNIX_DEVICE) ? g_strdup (((FakeVolume *) v)->key) : NULL;
}

static GMount *
volume_mount (GVolume *v)
{
  GObject *mount = ((FakeVolume *) v)->mount;

  return mount != NULL ? G_MOUNT (g_object_ref (mount)) : NULL;
}

static void
silence_ended (GCancellable *cancellable, GTask *task)
{
  g_task_return_error_if_cancelled (task);
  g_object_unref (task);
}

static gboolean
tell_late (gpointer data)
{
  FakeVolume *self = data;

  if (self->mount != NULL)
    g_signal_emit_by_name (self->monitor, "mount-added", self->mount);
  return G_SOURCE_REMOVE;
}

static void
volume_mount_it (GVolume *v, GMountMountFlags flags, GMountOperation *operation, GCancellable *cancellable,
                 GAsyncReadyCallback callback, gpointer data)
{
  FakeVolume *self = (FakeVolume *) v;
  GTask *task = g_task_new (v, cancellable, callback, data);

  if (g_str_equal (self->how, "silent"))
    {
      g_signal_connect (cancellable, "cancelled", G_CALLBACK (silence_ended), task);
      return;
    }
  if (g_str_equal (self->how, "refused"))
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "not today");
  else if (g_str_equal (self->how, "denied"))
    g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "Not authorized to perform operation");
  else
    {
      self->mount = fake_mount_new (self->name, self->root, v);
      if (g_str_equal (self->how, "late"))
        g_timeout_add_full (G_PRIORITY_DEFAULT, 300, tell_late, g_object_ref (self), g_object_unref);
      else
        g_signal_emit_by_name (self->monitor, "mount-added", self->mount);
      g_task_return_boolean (task, TRUE);
    }
  g_object_unref (task);
}

static gboolean
volume_mount_done (GVolume *v, GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

static void
fake_volume_iface (GVolumeIface *iface)
{
  iface->get_name = volume_name;
  iface->get_uuid = volume_uuid;
  iface->get_drive = volume_drive;
  iface->get_mount = volume_mount;
  iface->get_identifier = volume_identifier;
  iface->can_mount = volume_can_mount;
  iface->can_eject = volume_can_eject;
  iface->mount_fn = volume_mount_it;
  iface->mount_finish = volume_mount_done;
}

static void
fake_volume_finalize (GObject *object)
{
  FakeVolume *self = (FakeVolume *) object;

  g_free (self->key);
  g_free (self->name);
  g_free (self->uuid);
  g_free (self->how);
  g_object_unref (self->root);
  g_clear_object (&self->mount);
  G_OBJECT_CLASS (fake_volume_parent_class)->finalize (object);
}

static void fake_volume_class_init (FakeVolumeClass *klass) { klass->finalize = fake_volume_finalize; }
static void fake_volume_init (FakeVolume *self) { }

/* The monitor */

static GList *
list_of (GPtrArray *array)
{
  GList *list = NULL;

  for (guint i = 0; i < array->len; i++)
    list = g_list_prepend (list, g_object_ref (array->pdata[i]));
  return list;
}

static GList *monitor_volumes (GVolumeMonitor *m) { return list_of (((FakeMonitor *) m)->volumes); }
static GList *monitor_drives (GVolumeMonitor *m) { return NULL; }

static GList *
monitor_mounts (GVolumeMonitor *m)
{
  FakeMonitor *self = (FakeMonitor *) m;
  GList *list = list_of (self->mounts);

  for (guint i = 0; i < self->volumes->len; i++)
    if (((FakeVolume *) self->volumes->pdata[i])->mount != NULL)
      list = g_list_prepend (list, g_object_ref (((FakeVolume *) self->volumes->pdata[i])->mount));
  return list;
}

static void
fake_monitor_finalize (GObject *object)
{
  FakeMonitor *self = (FakeMonitor *) object;

  g_ptr_array_unref (self->volumes);
  g_ptr_array_unref (self->mounts);
  g_free (self->text);
  G_OBJECT_CLASS (fake_monitor_parent_class)->finalize (object);
}

static void
fake_monitor_class_init (FakeMonitorClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = fake_monitor_finalize;
  klass->get_volumes = monitor_volumes;
  klass->get_mounts = monitor_mounts;
  klass->get_connected_drives = monitor_drives;
}

static void
fake_monitor_init (FakeMonitor *self)
{
  self->volumes = g_ptr_array_new_with_free_func (g_object_unref);
  self->mounts = g_ptr_array_new_with_free_func (g_object_unref);
}

GVolumeMonitor *
fake_disks_new (void)
{
  return g_object_new (fake_monitor_get_type (), NULL);
}

void
fake_disks_set (GVolumeMonitor *monitor, const char *text)
{
  FakeMonitor *self = (FakeMonitor *) monitor;
  g_auto (GStrv) lines = g_strsplit (text, "\n", -1);

  if (g_strcmp0 (text, self->text) == 0)
    return;
  g_free (self->text);
  self->text = g_strdup (text);
  g_ptr_array_set_size (self->volumes, 0);
  g_ptr_array_set_size (self->mounts, 0);
  for (char **line = lines; *line != NULL; line++)
    {
      g_auto (GStrv) words = g_strsplit (*line, " ", 5);
      g_autoptr (GFile) root = NULL;
      FakeVolume *volume;

      if (g_strv_length (words) < 5)
        continue;
      root = g_file_new_for_commandline_arg (words[4]);
      if (g_str_equal (words[0], "net"))
        {
          g_ptr_array_add (self->mounts, fake_mount_new (words[1], root, NULL));
          if (g_str_equal (words[3], "shadowed"))
            g_mount_shadow (self->mounts->pdata[self->mounts->len - 1]);
          continue;
        }
      volume = g_object_new (fake_volume_get_type (), NULL);
      volume->monitor = self;
      volume->key = g_strdup (words[0]);
      volume->name = g_strdup (words[1]);
      volume->uuid = g_strdup (words[2]);
      volume->how = g_strdup (words[3]);
      volume->root = g_object_ref (root);
      if (g_str_equal (volume->how, "connected"))
        volume->mount = fake_mount_new (volume->name, root, G_VOLUME (volume));
      g_ptr_array_add (self->volumes, volume);
    }
  /* GIO tells of each; one word is enough for who looks at all of them. */
  if (self->volumes->len > 0)
    g_signal_emit_by_name (self, "volume-added", self->volumes->pdata[0]);
  else
    {
      g_autoptr (GObject) gone = fake_mount_new ("gone", g_file_new_for_path ("/nowhere"), NULL);

      g_object_unref (((FakeMount *) gone)->root);
      g_signal_emit_by_name (self, "mount-removed", gone);
    }
}

#ifdef FAKE_DISKS_PRELOAD
static gboolean
look (gpointer data)
{
  g_autofree char *text = NULL;

  if (g_file_get_contents (g_getenv ("FAKE_DISKS"), &text, NULL, NULL))
    fake_disks_set (data, text);
  return G_SOURCE_CONTINUE;
}

GVolumeMonitor *
g_volume_monitor_get (void)
{
  static GVolumeMonitor *monitor;

  if (monitor == NULL)
    {
      monitor = fake_disks_new ();
      look (monitor);
      g_timeout_add (100, look, monitor);
    }
  return g_object_ref (monitor);
}
#endif
