/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Folders with links over disks that hang, wake, are slow, go, come and lie over each other, at random; what the model
 * shows is compared with what the kernel says. A disk is a directory, and every step onto it waits as long as the
 * disk is silent; only for the threads that go the ways of links, or the folders themselves could not be read. What
 * must hold after each round:
 *
 *   right     a link whose way touches no silent disk is what the kernel says, and as large when they go by size
 *   quiet     nothing is asked while nothing happens
 *   bounded   to read the folders again, or to connect some other disk, adds no thread that waits
 *   recovery  once the disks are there and answer all links are right, with nothing done in the folders
 *
 * Usage: fuzz-links SEED SECONDS. Exit: 0 all held, 1 with what did not and what was done before.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <pthread.h>
#include <locale.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <gio/gunixmounts.h>
#include <glib/gstdio.h>

#include "banyan-folder.h"

#define N_LINKS 12
#define N_FOLDERS 3
/* The first are mounts of their own, the others are below one mount, as the shares of a network are. */
#define N_MOUNTS 3
static const char *const disk_names[] = { "m0", "m1", "m2", "g/s0", "g/s1", "g/s2" };
#define N_DISKS ((int) G_N_ELEMENTS (disk_names))

typedef struct
{
  char *top;
  int hangs;
  int slow;
  int life;    /* another number once it has been connected anew: who waits from before waits for ever */
  int n_asked;
  int n_waits; /* of this life */
  gboolean gone;
} Disk;

static Disk disks[G_N_ELEMENTS (disk_names)];
static char *root;
static gboolean armed;

static ssize_t
kernel_readlink (const char *path, char *text, size_t size)
{
  return syscall (SYS_readlinkat, AT_FDCWD, path, text, size);
}

static void
disk_wait (Disk *disk)
{
  int life = g_atomic_int_get (&disk->life);
  char thread[32] = "";

  pthread_getname_np (pthread_self (), thread, sizeof thread);
  if (strcmp (thread, "banyan links") != 0)
    return;
  g_atomic_int_inc (&disk->n_asked);
  g_atomic_int_inc (&disk->n_waits);
  if (g_atomic_int_get (&disk->slow))
    g_usleep (130 * 1000);
  while (g_atomic_int_get (&disk->life) == life && g_atomic_int_get (&disk->hangs))
    g_usleep (2000);
  g_atomic_int_add (&disk->n_waits, -1);
  while (g_atomic_int_get (&disk->life) != life)
    g_usleep (G_USEC_PER_SEC);
}

/* The disks PATH comes by, as bits, on the way the kernel goes; WAIT: and waits at each. */
static guint
go_way (const char *path, gboolean follow, gboolean wait)
{
  g_autoptr (GString) at = g_string_new (NULL);
  g_autofree char *rest = g_strdup (path);
  char *step = rest, text[4096];
  guint bits = 0, n_links = 0;

  while (*step != '\0')
    {
      gsize length = strcspn (step, "/"), before = at->len;
      ssize_t size;
      char *left;

      if (length == 0 || (length == 1 && *step == '.'))
        {
          step += MAX (length, 1);
          continue;
        }
      if (length == 2 && step[0] == '.' && step[1] == '.')
        {
          const char *slash = strrchr (at->str, '/');

          g_string_truncate (at, slash != NULL ? (gsize) (slash - at->str) : 0);
          step += length;
          continue;
        }
      g_string_append_c (at, '/');
      g_string_append_len (at, step, (gssize) length);
      step += length;
      for (int i = 0; i < N_DISKS; i++)
        if (g_str_has_prefix (at->str, disks[i].top) && strchr ("/", at->str[strlen (disks[i].top)]) != NULL)
          {
            bits |= 1u << i;
            if (wait)
              disk_wait (&disks[i]);
          }
      if (!follow && step[strspn (step, "/")] == '\0')
        break;
      size = kernel_readlink (at->str, text, sizeof text - 1);
      if (size < 0 && errno == EINVAL)
        continue;
      if (size < 0 || ++n_links > 40)
        break;
      text[size] = '\0';
      g_string_truncate (at, *text == '/' ? 0 : before);
      left = g_strconcat (text, step, NULL);
      g_free (rest);
      rest = step = left;
    }
  return bits;
}

static gboolean
is_ours (const char *path)
{
  return g_atomic_int_get (&armed) && g_str_has_prefix (path, root);
}

int
statx (int fd, const char *restrict path, int flags, unsigned int mask, struct statx *restrict result)
{
  if (is_ours (path))
    go_way (path, (flags & AT_SYMLINK_NOFOLLOW) == 0, TRUE);
  return (int) syscall (SYS_statx, fd, path, flags, mask, result);
}

ssize_t
readlink (const char *restrict path, char *restrict text, size_t size)
{
  if (is_ours (path))
    go_way (path, FALSE, TRUE);
  return kernel_readlink (path, text, size);
}

int
lstat (const char *restrict path, struct stat *restrict status)
{
  if (is_ours (path))
    go_way (path, FALSE, TRUE);
  return (int) syscall (SYS_newfstatat, AT_FDCWD, path, status, AT_SYMLINK_NOFOLLOW);
}

/* What the kernel says is mounted. */
static char *table;

int
open (const char *path, int flags, ...)
{
  const char *text = g_atomic_pointer_get (&table);
  int mode = 0, to;

  if ((flags & (O_CREAT | O_TMPFILE)) != 0)
    {
      va_list list;

      va_start (list, flags);
      mode = va_arg (list, int);
      va_end (list);
    }
  if (text == NULL || strcmp (path, "/proc/self/mountinfo") != 0)
    return (int) syscall (SYS_openat, AT_FDCWD, path, flags, mode);
  to = memfd_create ("mounts", MFD_CLOEXEC);
  g_assert_cmpint (syscall (SYS_write, to, text, strlen (text)), ==, strlen (text));
  lseek (to, 0, SEEK_SET);
  return to;
}

static GPtrArray *lines; /* in the order they were mounted */
static int n_sticks;     /* disks nothing leads to */

static void
tell_mounts (void)
{
  GString *text = g_string_new ("1 0 0:1 / / rw - ext4 x x\n");
  g_autoptr (GUnixMountMonitor) monitor = g_unix_mount_monitor_get ();

  g_string_append_printf (text, "890 1 0:49 / %s/g rw - fuse.gvfsd-fuse x x\n", root);
  for (guint i = 0; i < lines->len; i++)
    g_string_append_printf (text, "%s\n", (const char *) lines->pdata[i]);
  for (int i = 0; i < n_sticks; i++)
    g_string_append_printf (text, "%d 1 8:%d / /media/stick%d rw - vfat x x\n", 700 + i, i, i);
  /* Another thread may be reading the one before. */
  g_atomic_pointer_set (&table, g_string_free (text, FALSE));
  g_signal_emit_by_name (monitor, "mounts-changed");
}

static gboolean taken[4096]; /* numbers of mounts that are gone, but not for those who wait for them */

/* The kernel gives a number again once it is free: the lowest there is. */
static void
mount_line (int i, const char *below)
{
  static const char *const types[] = { "nfs4", "lustre", "fuse.sshfs" };
  int id = 900;

  for (guint k = 0; k < lines->len; k++)
    if (taken[id] || atoi (lines->pdata[k]) == id)
      {
        id++;
        k = (guint) -1;
      }
  g_ptr_array_add (lines, g_strdup_printf ("%d 1 0:%d / %s%s rw - %s x x", id, 50 + i, disks[i].top, below, types[i]));
}

static void
unmount_lines (int i)
{
  for (guint k = lines->len; k > 0; k--)
    if (strstr (lines->pdata[k - 1], disks[i].top) != NULL)
      {
        taken[atoi (lines->pdata[k - 1])] = g_atomic_int_get (&disks[i].n_waits) > 0;
        g_ptr_array_remove_index (lines, k - 1);
      }
}

/* What is done */

static GRand *dice;
static GString *story;

static int
roll (int n)
{
  return g_rand_int_range (dice, 0, n);
}

static void G_GNUC_PRINTF (1, 2)
tell (const char *format, ...)
{
  va_list list;

  va_start (list, format);
  g_string_append_vprintf (story, format, list);
  va_end (list);
}

static void
spin (int msec)
{
  gint64 end = g_get_monotonic_time () + msec * 1000;

  while (g_get_monotonic_time () < end)
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (300);
}

static void
point (const char *path, const char *target)
{
  g_autofree char *new = g_build_filename (root, "new", NULL);

  g_assert_no_errno (symlink (target, new));
  g_assert_no_errno (g_rename (new, path));
}

/* The last is on a disk, and is opened by way of a link to that disk. */
static const char *const homes[] = { "home", "home2", "door/home3" };
#define N_HOMES ((int) G_N_ELEMENTS (homes))

/* Link number I of a home gets another target. */
static void
point_link (int home, int i)
{
  static const char *const ends[] = {
    "d0", "d0/", "d1", "f0", "f0/", "f0/../d0", "d0/../f1", "s/d0", "s/f0", "s//./f1", "none", "k", "k/d0", "d0/.",
  };
  const char *end = ends[roll (G_N_ELEMENTS (ends))];
  g_autofree char *up = roll (4) == 0 ? g_strconcat (root, "/", NULL) : g_strdup (home == 2 ? "../../" : "../");
  g_autofree char *name = g_strdup_printf ("l%d", i);
  g_autofree char *path = g_build_filename (root, homes[home], name, NULL);
  g_autofree char *target = NULL;
  int where = roll (8);

  if (where == 0 && i > 0)
    target = g_strdup_printf ("l%d", roll (i));
  else if (where == 1)
    target = g_strdup_printf ("%svia/v%d/%s", up, roll (3), end);
  else if (where <= 3)
    target = g_strdup_printf ("%slocal/%s", up, end);
  else
    target = g_strdup_printf ("%s%s/%s", up, disk_names[roll (N_DISKS)], end);
  tell ("%s/%s>%s ", homes[home], name, target);
  point (path, target);
}

/* A file links lead to gets another size. */
static void
write_target (void)
{
  int where = roll (N_DISKS + 1), size = 1 + roll (9);
  const char *disk = where < N_DISKS ? disk_names[where] : "local";
  g_autofree char *path = g_strdup_printf ("%s/%s/%sf%d", root, disk, roll (2) ? "s/" : "", roll (2));

  if (where < N_DISKS && disks[where].gone)
    return;
  tell ("write:%s=%d ", path + strlen (root) + 1, size);
  /* In place: another file would be another change. */
  {
    int file = open (path, O_WRONLY | O_TRUNC);

    g_assert_no_errno (file < 0 ? -1 : 0);
    g_assert_cmpint (syscall (SYS_write, file, "123456789", size), ==, size);
    close (file);
  }
}

/* A link on the way of others, in a folder that is not open. */
static void
point_via (int i)
{
  static const char *const targets[] = { "../m0", "../m1", "../local", "../g/s0", "../m2/s/.." };
  const char *target = targets[roll (G_N_ELEMENTS (targets))];
  g_autofree char *path = g_strdup_printf ("%s/via/v%d", root, i);

  tell ("v%d>%s ", i, target);
  point (path, target);
}

static BanyanFolder *folders[N_FOLDERS];
static int home_of[N_FOLDERS];

static void
open_folder (int i)
{
  g_autofree char *path = NULL;
  g_autoptr (GFile) dir = NULL;

  home_of[i] = roll (N_HOMES);
  path = g_build_filename (root, homes[home_of[i]], NULL);
  dir = g_file_new_for_path (path);
  tell ("open%d:%s ", i, homes[home_of[i]]);
  g_clear_object (&folders[i]);
  folders[i] = banyan_folder_new (dir);
  /* The size is what is checked: mostly they go by that. */
  if (roll (4) > 0)
    g_object_set (folders[i], "sort-by", BANYAN_SORT_SIZE, NULL);
  banyan_folder_load (folders[i]);
}

static void
reload (void)
{
  tell ("reload ");
  for (int i = 0; i < N_FOLDERS; i++)
    if (folders[i] != NULL)
      banyan_folder_reload (folders[i]);
}

static void
look_again (void)
{
  tell ("look ");
  for (int i = 0; i < N_FOLDERS; i++)
    if (folders[i] != NULL)
      banyan_folder_look_again (folders[i], NULL);
}

static void
end_life (int i)
{
  g_atomic_int_inc (&disks[i].life);
  g_atomic_int_set (&disks[i].hangs, FALSE);
}

/* The folder a disk was mounted at is there without it, and empty. */
static void
swap_disk (int i, gboolean gone)
{
  g_autofree char *hidden = g_strdup_printf ("%s/hidden%d", root, i);

  if (gone)
    {
      g_assert_no_errno (g_rename (disks[i].top, hidden));
      g_assert_no_errno (g_mkdir (disks[i].top, 0755));
    }
  else
    {
      g_assert_no_errno (g_rmdir (disks[i].top));
      g_assert_no_errno (g_rename (hidden, disks[i].top));
    }
  disks[i].gone = gone;
}

/* A mount goes. Not the one a folder is on: that would be another folder. */
static void
disconnect (int i)
{
  if (disks[i].gone || i == 1)
    return;
  tell ("gone%d ", i);
  unmount_lines (i);
  end_life (i);
  swap_disk (i, TRUE);
  tell_mounts ();
}

/* A mount comes: for the first time, in place of the one there was, or over it and what is mounted below. */
static void
connect_anew (int i)
{
  tell ("anew%d ", i);
  if (disks[i].gone)
    swap_disk (i, FALSE);
  else if (roll (2) == 0)
    unmount_lines (i);
  else
    tell ("over ");
  end_life (i);
  mount_line (i, "");
  if (roll (2) == 0)
    mount_line (i, "/s");
  tell_mounts ();
}

static void
do_something (gboolean *unseen)
{
  int i = roll (N_DISKS);

  switch (roll (17))
    {
    case 0:
    case 1:
    case 2:
      if (disks[i].gone)
        break;
      tell ("hang%d ", i);
      g_atomic_int_set (&disks[i].hangs, TRUE);
      break;
    case 3:
      tell ("wake%d ", i);
      g_atomic_int_set (&disks[i].hangs, FALSE);
      break;
    case 4:
      connect_anew (i % N_MOUNTS);
      break;
    case 5:
      g_atomic_int_set (&disks[i].slow, !disks[i].slow);
      tell ("slow%d:%d ", i, disks[i].slow);
      break;
    case 6:
      n_sticks = (n_sticks + 1) % 5;
      tell ("stick ");
      tell_mounts ();
      break;
    case 7:
    case 8:
      point_link (roll (N_HOMES), roll (N_LINKS));
      break;
    case 9:
      point_via (roll (3));
      *unseen = TRUE;
      break;
    case 10:
      i = roll (N_FOLDERS);
      if (folders[i] != NULL)
        {
          static const BanyanSortBy orders[] = { BANYAN_SORT_SIZE, BANYAN_SORT_SIZE, BANYAN_SORT_SIZE, BANYAN_SORT_NAME,
                                                 BANYAN_SORT_MODIFIED, BANYAN_SORT_TYPE };
          BanyanSortBy by = orders[roll (G_N_ELEMENTS (orders))];

          tell ("sort%d:%d ", i, by);
          g_object_set (folders[i], "sort-by", by, "sort-reversed", roll (2), NULL);
        }
      break;
    case 11:
      open_folder (roll (N_FOLDERS));
      break;
    case 12:
      disconnect (i % N_MOUNTS);
      /* What was there before is not looked at again for that. */
      *unseen = TRUE;
      break;
    case 13:
    case 14:
      write_target ();
      break;
    case 15:
      look_again ();
      break;
    default:
      reload ();
      break;
    }
}

/* What must hold */

/* The first link that is not what it should be; NULL: there is none. */
static char *
find_wrong (void)
{
  for (int i = 0; i < N_FOLDERS; i++)
    for (int k = 0; folders[i] != NULL && k < N_LINKS; k++)
      {
        g_autofree char *name = g_strdup_printf ("l%d", k);
        g_autofree char *path = g_build_filename (root, homes[home_of[i]], name, NULL);
        g_autoptr (BanyanFile) file = NULL;
        guint bits = go_way (path, TRUE, FALSE), position;
        gboolean silent = FALSE;
        struct stat status;
        BanyanKind kind;

        for (int d = 0; d < N_DISKS; d++)
          silent = silent || ((bits >> d & 1) != 0 && g_atomic_int_get (&disks[d].hangs));
        if (silent)
          continue;
        if (syscall (SYS_newfstatat, AT_FDCWD, path, &status, 0) != 0)
          kind = BANYAN_KIND_LINK_BROKEN;
        else
          kind = S_ISDIR (status.st_mode) ? BANYAN_KIND_LINK_FOLDER : BANYAN_KIND_LINK_FILE;
        if (banyan_folder_find (folders[i], name, &position))
          file = g_list_model_get_item (G_LIST_MODEL (folders[i]), position);
        if (file != NULL && kind == BANYAN_KIND_LINK_FILE && banyan_file_get_kind (file) == kind)
          {
            BanyanSortBy by;

            g_object_get (folders[i], "sort-by", &by, NULL);
            if (by == BANYAN_SORT_SIZE && banyan_file_get_facts (file)->size != status.st_size)
              return g_strdup_printf ("folder %d: %s has the size %d, not %d", i, name, (int) banyan_file_get_facts (file)->size,
                                      (int) status.st_size);
          }
        if (file == NULL || banyan_file_get_kind (file) != kind)
          return g_strdup_printf ("folder %d: %s is of kind %d, not %d", i, name, file != NULL ? (int) banyan_file_get_kind (file) : -1, kind);
      }
  return NULL;
}

static int n_failed;

static void
fail (const char *what, const char *how)
{
  n_failed++;
  g_print ("FAIL %s: %s\n  %s\n", what, how, story->str);
}

static gboolean
all_settled (void)
{
  for (int i = 0; i < N_FOLDERS; i++)
    if (folders[i] != NULL && !banyan_folder_is_settled (folders[i]))
      return FALSE;
  return TRUE;
}

static void
check_right (const char *what)
{
  gint64 end = g_get_monotonic_time () + 8 * G_USEC_PER_SEC;
  g_autofree char *wrong = NULL;

  do
    {
      g_free (wrong);
      spin (40);
      wrong = find_wrong ();
    }
  while ((wrong != NULL || !all_settled ()) && g_get_monotonic_time () < end);
  if (wrong != NULL)
    fail (what, wrong);
}

static int
count_asked (void)
{
  int n = 0;

  for (int i = 0; i < N_DISKS; i++)
    n += g_atomic_int_get (&disks[i].n_asked);
  return n;
}

static int
count_waits (void)
{
  int n = 0;

  for (int i = 0; i < N_DISKS; i++)
    n += g_atomic_int_get (&disks[i].n_waits);
  return n;
}

static void
check_quiet (void)
{
  /* A folder that changes a lot is looked at again after a pause of up to 2 s. */
  gint64 end = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
  int before;

  do
    {
      before = count_asked ();
      spin (400);
      if (count_asked () == before)
        return;
    }
  while (g_get_monotonic_time () < end);
  fail ("quiet", "the disks are asked again and again");
}

static void
check_bounded (void)
{
  int before;

  reload ();
  spin (600);
  before = count_waits ();
  for (int i = 0; i < 3; i++)
    {
      reload ();
      look_again ();
      spin (160);
      n_sticks = (n_sticks + 1) % 5;
      tell_mounts ();
      spin (100);
    }
  spin (300);
  if (count_waits () > before)
    {
      g_autofree char *how = g_strdup_printf ("%d threads waited, and %d after three readings", before, count_waits ());

      fail ("bounded", how);
    }
}

static void
make_disk (const char *name)
{
  for (int deep = 0; deep < 2; deep++)
    {
      g_autofree char *top = g_build_filename (root, name, deep ? "s" : NULL, NULL);
      g_autofree char *link = g_build_filename (top, "k", NULL);

      for (int i = 0; i < 2; i++)
        {
          g_autofree char *folder = g_strdup_printf ("%s/d%d/d0", top, i);
          g_autofree char *file = g_strdup_printf ("%s/f%d", top, i);

          g_assert_no_errno (g_mkdir_with_parents (folder, 0755));
          g_assert_true (g_file_set_contents (file, "x", 1, NULL));
        }
      g_assert_no_errno (symlink (deep ? "../d0" : "s", link));
    }
}

static int
remove_one (const char *path, const struct stat *status, int type, struct FTW *where)
{
  return remove (path);
}

int
main (int argc, char **argv)
{
  static const char *const others[] = { "home", "home2", "m1/home3", "via" };
  static const int pauses[] = { 0, 0, 5, 60, 140, 260, 700 };
  g_autofree char *made = g_dir_make_tmp ("banyan-links.XXXXXX", NULL);
  gint64 end;
  int round;

  setlocale (LC_ALL, "C.UTF-8");
  if (argc != 3 || made == NULL)
    {
      g_printerr ("fuzz-links: usage: fuzz-links SEED SECONDS\n");
      return 2;
    }
  root = realpath (made, NULL);
  dice = g_rand_new_with_seed ((guint32) atoi (argv[1]));
  end = g_get_monotonic_time () + atoi (argv[2]) * G_USEC_PER_SEC;
  story = g_string_new (NULL);
  for (int i = 0; i < N_DISKS; i++)
    {
      make_disk (disk_names[i]);
      disks[i].top = g_build_filename (root, disk_names[i], NULL);
    }
  make_disk ("local");
  lines = g_ptr_array_new_with_free_func (g_free);
  for (int i = 0; i < N_MOUNTS; i++)
    mount_line (i, "");
  mount_line (2, "/s");
  for (guint i = 0; i < G_N_ELEMENTS (others); i++)
    {
      g_autofree char *path = g_build_filename (root, others[i], NULL);

      g_assert_no_errno (g_mkdir (path, 0755));
    }
  {
    g_autofree char *door = g_build_filename (root, "door", NULL);

    point (door, "m1");
  }
  for (int i = 0; i < 3; i++)
    point_via (i);
  for (int i = 0; i < N_HOMES * N_LINKS; i++)
    point_link (i / N_LINKS, i % N_LINKS);
  tell_mounts ();
  g_atomic_int_set (&armed, TRUE);

  for (round = 0; g_get_monotonic_time () < end && n_failed == 0; round++)
    {
      gboolean unseen = FALSE;

      g_string_printf (story, "seed %s round %d: ", argv[1], round);
      if (folders[0] == NULL)
        open_folder (0);
      for (int n = 2 + roll (7); n > 0; n--)
        {
          int pause = pauses[roll (G_N_ELEMENTS (pauses))];

          do_something (&unseen);
          tell ("%d ", pause);
          spin (pause);
        }
      /* Nobody is told of what changes in a folder that is not open. */
      if (unseen)
        reload ();
      else
        look_again ();
      check_right ("right");
      for (int i = 0; i < N_DISKS; i++)
        g_atomic_int_set (&disks[i].slow, FALSE);
      check_quiet ();
      if (roll (3) == 0)
        check_bounded ();
      if (roll (2) == 0)
        {
          tell ("all-wake ");
          for (int i = 0; i < N_DISKS; i++)
            {
              g_atomic_int_set (&disks[i].hangs, FALSE);
              if (disks[i].gone)
                connect_anew (i);
            }
          check_right ("recovery");
        }
    }
  g_print ("seed %s: %d rounds, %d failed\n", argv[1], round, n_failed);
  g_atomic_int_set (&armed, FALSE);
  nftw (root, remove_one, 16, FTW_DEPTH | FTW_PHYS);
  /* Not by the usual way: there are threads that wait for ever. */
  fflush (NULL);
  _exit (n_failed > 0 ? 1 : 0);
}
