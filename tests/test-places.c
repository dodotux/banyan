/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the sidebar offers: the bookmarks as they are read, the disks (tests/fake-disks.c in place of the
 * system's, and this program's own statfs(), which GLib then calls, for how full they are), and the three sections as the settings make them of these. The home folder and the settings are
 * the test's own.
 */
#define _GNU_SOURCE
#include <locale.h>
#include <string.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <glib/gstdio.h>

#include "banyan-places.h"
#include "fake-disks.h"

/* A disk that is full to a quarter, and one like it that does not answer until it is let go. */
static gboolean hung;
static int n_asked; /* the second */

int
statfs (const char *path, struct statfs *result)
{
  int status = (int) syscall (SYS_statfs, path, result);

  if (!g_str_equal (path, "/quarter") && !g_str_equal (path, "/hung"))
    return status;
  if (g_str_equal (path, "/hung"))
    {
      g_atomic_int_inc (&n_asked);
      while (g_atomic_int_get (&hung))
        g_usleep (5000);
    }
  memset (result, 0, sizeof *result);
  result->f_bsize = 4096;
  result->f_blocks = 1000;
  result->f_bfree = result->f_bavail = 750;
  return 0;
}

typedef struct
{
  GSettings *settings;
  GVolumeMonitor *monitor;
  BanyanBookmarks *bookmarks;
  BanyanDisks *disks;
  BanyanPlaces *places;
  guint n_changed;
  GString *told;
} Fixture;

static gboolean
out_of_time (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static void
settle (guint msec)
{
  gboolean done = FALSE;

  g_timeout_add (msec, out_of_time, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

static char *
at_home (const char *name)
{
  return g_build_filename (g_get_home_dir (), name, NULL);
}

static void
write_bookmarks (const char *text)
{
  g_autofree char *path = at_home (".config/gtk-3.0/bookmarks");
  g_autofree char *dir = g_path_get_dirname (path);

  g_assert_no_errno (g_mkdir_with_parents (dir, 0700));
  g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static void
changed (BanyanPlaces *places, Fixture *f)
{
  f->n_changed++;
}

static void
gone (BanyanDisks *disks, const char *name, GFile *root, Fixture *f)
{
  g_autofree char *path = g_file_get_path (root);

  g_string_append_printf (f->told, "-%s %s ", name, path);
}

static void
came (BanyanDisks *disks, GFile *root, Fixture *f)
{
  g_autofree char *path = g_file_get_path (root);

  g_string_append_printf (f->told, "+%s ", path);
}

static void
named (BanyanDisks *disks, GFile *root, Fixture *f)
{
  g_autofree char *uri = g_file_get_uri (root);

  g_string_append_printf (f->told, "%s=%s ", uri, banyan_disks_get_name (disks, root));
}

static void
setup (Fixture *f, gconstpointer data)
{
  static const char *const keys[] = { "sections", "places", "devices", "folded", "hidden" };

  f->settings = g_settings_new ("org.dodotux.banyan");
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    {
      g_autofree char *key = g_strconcat ("sidebar-", keys[i], NULL);

      g_settings_reset (f->settings, key);
    }
  write_bookmarks ("");
  f->told = g_string_new (NULL);
  f->monitor = fake_disks_new ();
  f->bookmarks = banyan_bookmarks_new (NULL);
  f->disks = banyan_disks_new ();
  g_signal_connect (f->disks, "gone", G_CALLBACK (gone), f);
  g_signal_connect (f->disks, "came", G_CALLBACK (came), f);
  f->places = banyan_places_new (f->settings, f->bookmarks, f->disks);
  g_signal_connect (f->places, "changed", G_CALLBACK (changed), f);
  banyan_places_start (f->places);
  settle (100);
}

static void
teardown (Fixture *f, gconstpointer data)
{
  g_object_unref (f->places);
  g_object_unref (f->disks);
  /* The thread that reads holds it until it is done, which takes as long as the disk does. */
  g_object_add_weak_pointer (G_OBJECT (f->bookmarks), (gpointer *) &f->bookmarks);
  g_object_unref (f->bookmarks);
  settle (50);
  for (int i = 0; i < 50 && f->bookmarks != NULL; i++)
    settle (100);
  g_assert_null (f->bookmarks);
  g_assert_finalize_object (f->monitor);
  g_object_unref (f->settings);
  g_string_free (f->told, TRUE);
}

/* "a b (hidden) c!": in parentheses what is hidden, with ! what is not there. */
static char *
spots (Fixture *f, BanyanSection section)
{
  GPtrArray *list = banyan_places_get (f->places, section);
  GString *all = g_string_new (NULL);

  for (guint i = 0; i < list->len; i++)
    {
      const BanyanSpot *spot = list->pdata[i];

      g_string_append_printf (all, "%s%s%s%s%s", i > 0 ? " " : "", spot->shown ? "" : "(", spot->name, spot->here ? "" : "!",
                              spot->shown ? "" : ")");
    }
  return g_string_free (all, FALSE);
}

/* What is written is on the disk before it is read again, and a busy disk takes its time for that. */
#define assert_spots(section, expected) \
  G_STMT_START { \
    g_autofree char *have_ = NULL; \
    settle (120); \
    have_ = spots (f, section); \
    for (int i_ = 0; i_ < 100 && !g_str_equal (have_, expected); i_++) \
      { \
        settle (50); \
        g_free (have_); \
        have_ = spots (f, section); \
      } \
    g_assert_cmpstr (have_, ==, expected); \
  } G_STMT_END

#define assert_key(key, expected) \
  G_STMT_START { \
    g_auto (GStrv) names_ = g_settings_get_strv (f->settings, key); \
    g_autofree char *have_ = g_strjoinv (" ", names_); \
    g_assert_cmpstr (have_, ==, expected); \
  } G_STMT_END

static void
test_parse (void)
{
  static const char text[] = "file:///a/b\n\nfile:///c%20d Name of it\nno address\nsftp://mac/x Mac: x\nfile:///e  \n"
                             "file:///a/b twice\n\xff\xfe:///x\nfile:///g \xff\nfile:///last";
  g_autoptr (GPtrArray) list = banyan_bookmarks_parse (text, sizeof text - 1);
  static const char *const expected[][2] = { { "file:///a/b", NULL }, { "file:///c%20d", "Name of it" }, { "sftp://mac/x", "Mac: x" },
                                             { "file:///e", NULL }, { "file:///g", NULL }, { "file:///last", NULL } };

  g_assert_cmpuint (list->len, ==, G_N_ELEMENTS (expected));
  for (guint i = 0; i < list->len; i++)
    {
      const BanyanBookmark *bookmark = list->pdata[i];
      g_autofree char *uri = g_file_get_uri (bookmark->file);

      g_assert_cmpstr (uri, ==, expected[i][0]);
      g_assert_cmpstr (bookmark->label, ==, expected[i][1]);
    }
}

static void
test_names (void)
{
  static const char *const abc[] = { "a", "b", "c", NULL }, *const ac[] = { "a", "c", NULL }, *const cxa[] = { "c", "x", "a", NULL };
  static const struct
  {
    const char *const *names;
    const char *name, *before, *result;
  } puts[] = { { abc, "c", "a", "cab" }, { abc, "a", "c", "bac" }, { abc, "a", NULL, "bca" }, { abc, "b", "b", "abc" },
               { abc, "a", "gone", "bca" }, { ac, "b", "c", "abc" } };
  g_auto (GStrv) without = banyan_names_without (abc, "b");
  g_autofree char *have = g_strjoinv ("", without);

  g_assert_cmpstr (have, ==, "ac");
  for (guint i = 0; i < G_N_ELEMENTS (puts); i++)
    {
      g_auto (GStrv) names = banyan_names_put (puts[i].names, puts[i].name, puts[i].before);
      g_autofree char *text = g_strjoinv ("", names);

      g_assert_cmpstr (text, ==, puts[i].result);
    }
  /* Between its neighbours; before the next one that is there, wherever the user has put that; or last. */
  {
    g_auto (GStrv) one = banyan_names_restore (ac, "b", abc), other = banyan_names_restore (cxa, "b", abc);
    g_auto (GStrv) last = banyan_names_restore (ac, "z", abc);
    g_autofree char *a = g_strjoinv ("", one), *b = g_strjoinv ("", other), *c = g_strjoinv ("", last);

    g_assert_cmpstr (a, ==, "abc");
    g_assert_cmpstr (b, ==, "bcxa");
    g_assert_cmpstr (c, ==, "acz");
  }
}

/* The folders there are, those that are not there left out, and what the user makes of them. */
static void
test_places (Fixture *f, gconstpointer data)
{
  g_autofree char *music = at_home ("Music"), *own = at_home ("own");
  g_autoptr (GFile) dir = g_file_new_for_path (own);
  g_autoptr (GFile) standard = g_file_new_for_path (music);
  g_autofree char *uri = g_file_get_uri (dir);
  g_autofree char *list = g_strconcat ("home documents music ", uri, NULL);

  assert_spots (BANYAN_SECTION_PLACES, "Home Desktop Documents Downloads Music Pictures (Public)");
  banyan_places_show (f->places, BANYAN_SECTION_PLACES, "downloads", FALSE);
  assert_spots (BANYAN_SECTION_PLACES, "Home Desktop Documents Music Pictures (Downloads) (Public)");
  /* It comes back where it was. */
  banyan_places_show (f->places, BANYAN_SECTION_PLACES, "downloads", TRUE);
  assert_spots (BANYAN_SECTION_PLACES, "Home Desktop Documents Downloads Music Pictures (Public)");
  banyan_places_move (f->places, BANYAN_SECTION_PLACES, "pictures", "home");
  assert_spots (BANYAN_SECTION_PLACES, "Pictures Home Desktop Documents Downloads Music (Public)");

  g_settings_set_strv (f->settings, "sidebar-places", (const char *const[]) { "home", "later", "documents", "home", "music", NULL });
  assert_spots (BANYAN_SECTION_PLACES, "Home Documents Music (Desktop) (Downloads) (Pictures) (Public)");
  g_settings_set_strv (f->settings, "sidebar-places", (const char *const[]) { "home", "documents", "music", NULL });
  banyan_places_add (f->places, BANYAN_SECTION_PLACES, dir);
  banyan_places_add (f->places, BANYAN_SECTION_PLACES, dir);
  assert_key ("sidebar-places", list);
  assert_spots (BANYAN_SECTION_PLACES, "Home Documents Music own (Desktop) (Downloads) (Pictures) (Public)");
  /* A folder that has a name of its own goes by it. */
  banyan_places_show (f->places, BANYAN_SECTION_PLACES, "music", FALSE);
  banyan_places_put (f->places, BANYAN_SECTION_PLACES, standard, "documents");
  assert_spots (BANYAN_SECTION_PLACES, "Home Music Documents own (Desktop) (Downloads) (Pictures) (Public)");

  g_assert_no_errno (g_rmdir (own));
  g_assert_no_errno (g_rmdir (music));
  banyan_places_refresh (f->places);
  assert_spots (BANYAN_SECTION_PLACES, "Home Documents own! (Desktop) (Downloads) (Pictures) (Public)");
  g_assert_no_errno (g_mkdir (own, 0755));
  g_assert_no_errno (g_mkdir (music, 0755));
  banyan_places_refresh (f->places);
  assert_spots (BANYAN_SECTION_PLACES, "Home Music Documents own (Desktop) (Downloads) (Pictures) (Public)");
}

/* The bookmarks are followed; one on the net is not asked for, one that is hidden stays in the file. */
static void
test_favorites (Fixture *f, gconstpointer data)
{
  g_autofree char *text = g_strdup_printf ("file://%s/own\nfile://%s/nowhere Not here\nsftp://mac/Users/me Mac\n", g_get_home_dir (),
                                           g_get_home_dir ());

  g_autofree char *path = at_home ("own");
  g_autoptr (GFile) own = g_file_new_for_path (path);
  g_autofree char *uri = g_file_get_uri (own);

  assert_spots (BANYAN_SECTION_FAVORITES, "");
  write_bookmarks (text);
  assert_spots (BANYAN_SECTION_FAVORITES, "own Not here! Mac");
  banyan_places_show (f->places, BANYAN_SECTION_FAVORITES, "sftp://mac/Users/me", FALSE);
  assert_spots (BANYAN_SECTION_FAVORITES, "own Not here! (Mac)");
  assert_key ("sidebar-hidden", "sftp://mac/Users/me");
  banyan_places_show (f->places, BANYAN_SECTION_FAVORITES, "sftp://mac/Users/me", TRUE);
  assert_key ("sidebar-hidden", "");

  /* One that is hidden and asked for again is shown, where it is; put somewhere it goes there. */
  banyan_places_show (f->places, BANYAN_SECTION_FAVORITES, uri, FALSE);
  assert_spots (BANYAN_SECTION_FAVORITES, "(own) Not here! Mac");
  banyan_places_add (f->places, BANYAN_SECTION_FAVORITES, own);
  assert_spots (BANYAN_SECTION_FAVORITES, "own Not here! Mac");
  banyan_places_show (f->places, BANYAN_SECTION_FAVORITES, uri, FALSE);
  banyan_places_put (f->places, BANYAN_SECTION_FAVORITES, own, NULL);
  assert_spots (BANYAN_SECTION_FAVORITES, "Not here! Mac own");
  assert_key ("sidebar-hidden", "");
  /* Nothing stays behind of one that is taken out. */
  banyan_places_show (f->places, BANYAN_SECTION_FAVORITES, uri, FALSE);
  banyan_places_remove_favorite (f->places, uri);
  assert_spots (BANYAN_SECTION_FAVORITES, "Not here! Mac");
  assert_key ("sidebar-hidden", "");
}

static void
test_devices (Fixture *f, gconstpointer data)
{
  static const char all[] = "sdb Backup u2 apart /b\nsda Data u1 connected /srv/data\nnet mac - connected sftp://mac/\n"
                            "net Covered - shadowed sftp://covered/\nsdc Stick - connected /media/stick\nsdc2 Data u1 connected /again\nsdr Root u9 connected /\n";
  const BanyanDisk *disk;
  g_autofree char *icon = NULL;

  assert_spots (BANYAN_SECTION_DEVICES, "System");
  fake_disks_set (f->monitor, all);
  banyan_disks_start (f->disks, f->monitor);
  /* By the order of the system; a disk with no number goes by its device, and so does the copy of one. */
  assert_spots (BANYAN_SECTION_DEVICES, "System Data Backup! Stick Data mac");
  disk = banyan_disks_find (f->disks, "uuid:u2");
  g_assert_nonnull (disk);
  g_assert_nonnull (disk->volume);
  g_assert_null (disk->root);
  g_assert_nonnull (banyan_disks_find (f->disks, "device:sdc"));
  disk = banyan_disks_find (f->disks, "mount:sftp://mac/");
  g_assert_nonnull (disk);
  icon = g_icon_to_string (disk->icon);
  g_assert_nonnull (strstr (icon, "folder-remote-symbolic"));

  banyan_places_show (f->places, BANYAN_SECTION_DEVICES, "uuid:u2", FALSE);
  banyan_places_move (f->places, BANYAN_SECTION_DEVICES, "mount:sftp://mac/", "system");
  assert_spots (BANYAN_SECTION_DEVICES, "mac System Data (Backup!) Stick Data");

  /* Another name, another plug: still hidden, still in its place. A new one comes last, and is shown. */
  g_string_truncate (f->told, 0);
  fake_disks_set (f->monitor, "sdz Other u2 connected /o\nsda Data u1 connected /srv/data\nsde New u5 apart /n\n");
  assert_spots (BANYAN_SECTION_DEVICES, "System Data (Other) New!");
  g_assert_cmpstr (f->told->str, ==, "-Stick /media/stick -Data /again -mac (null) +/o ");
  banyan_places_move (f->places, BANYAN_SECTION_DEVICES, "uuid:u5", "system");
  /* What is away keeps its place too. */
  fake_disks_set (f->monitor, all);
  assert_spots (BANYAN_SECTION_DEVICES, "System Data (Backup!) mac Stick Data");
  /* A name that is there twice is one disk. */
  g_settings_set_strv (f->settings, "sidebar-devices", (const char *const[]) { "device:sdc", "system", "device:sdc", "gone", "system", NULL });
  assert_spots (BANYAN_SECTION_DEVICES, "Stick System Data (Backup!) Data mac");
}

/* The top folder of a disk goes by its name, and still does when the disk is gone; that is told of when it is
 * another name, and only then. */
static void
test_disk_names (Fixture *f, gconstpointer data)
{
  g_autoptr (GFile) system = g_file_new_for_path ("/");
  g_autoptr (GFile) top = g_file_new_for_path ("/media/1f3d5");
  g_autoptr (GFile) in = g_file_new_for_path ("/media/1f3d5/in");

  g_assert_cmpstr (banyan_disks_get_name (f->disks, system), ==, "System");
  g_assert_null (banyan_disks_get_name (f->disks, top));
  g_signal_connect (f->disks, "named", G_CALLBACK (named), f);
  fake_disks_set (f->monitor, "a Stick u1 apart /media/1f3d5\n");
  banyan_disks_start (f->disks, f->monitor);
  g_assert_null (banyan_disks_get_name (f->disks, top));
  fake_disks_set (f->monitor, "a Stick u1 connected /media/1f3d5\nnet mac - connected sftp://mac/\n");
  g_assert_cmpstr (f->told->str, ==, "file:///media/1f3d5=Stick sftp://mac/=mac +/media/1f3d5 +(null) ");
  g_assert_null (banyan_disks_get_name (f->disks, in));
  g_string_truncate (f->told, 0);
  fake_disks_set (f->monitor, "a Stick u1 connected /media/1f3d5\n");
  fake_disks_set (f->monitor, "a Stick u1 apart /media/1f3d5\n");
  g_assert_cmpstr (banyan_disks_get_name (f->disks, top), ==, "Stick");
  fake_disks_set (f->monitor, "a Stick u1 connected /media/1f3d5\n");
  g_assert_cmpstr (f->told->str, ==, "-mac (null) -Stick /media/1f3d5 +/media/1f3d5 ");
  g_string_truncate (f->told, 0);
  fake_disks_set (f->monitor, "a Photos u1 connected /media/1f3d5\n");
  g_assert_cmpstr (f->told->str, ==, "file:///media/1f3d5=Photos ");
}

/* A copy of a disk that is there: the one that is known stays what it is, whichever comes first, and neither
 * hides the other. */
static void
test_twins (Fixture *f, gconstpointer data)
{
  fake_disks_set (f->monitor, "b Stick u9 connected /b\n");
  banyan_disks_start (f->disks, f->monitor);
  assert_spots (BANYAN_SECTION_DEVICES, "System Stick");
  g_string_truncate (f->told, 0);
  fake_disks_set (f->monitor, "a Copy u9 connected /a\nb Stick u9 connected /b\n");
  assert_spots (BANYAN_SECTION_DEVICES, "System Copy Stick");
  g_assert_cmpstr (f->told->str, ==, "+/a ");
  g_assert_cmpstr (banyan_disks_find (f->disks, "uuid:u9")->name, ==, "Stick");
  g_assert_cmpstr (banyan_disks_find (f->disks, "device:a")->name, ==, "Copy");
  /* Not connected it is known by its device, and connected elsewhere. */
  fake_disks_set (f->monitor, "a Copy u9 connected /a\nb Stick u9 apart /b\n");
  assert_spots (BANYAN_SECTION_DEVICES, "System Copy Stick!");
  g_assert_cmpstr (banyan_disks_find (f->disks, "uuid:u9")->name, ==, "Stick");
  fake_disks_set (f->monitor, "a Copy u9 connected /a\nb Stick u9 connected /elsewhere\n");
  g_assert_cmpstr (banyan_disks_find (f->disks, "uuid:u9")->name, ==, "Stick");
  /* With neither connected there is the device alone to go by. */
  fake_disks_set (f->monitor, "b Stick u9 apart /b\n");
  fake_disks_set (f->monitor, "a Copy u9 apart /a\nb Stick u9 apart /b\n");
  g_assert_cmpstr (banyan_disks_find (f->disks, "uuid:u9")->name, ==, "Stick");
  /* Two parts of one file system have one top folder. */
  fake_disks_set (f->monitor, "a One u9 connected /a\nb Two u9 connected /a\n");
  assert_spots (BANYAN_SECTION_DEVICES, "System One");
}

/* How full a disk is; one that does not answer is asked once, however often anybody looks. */
static void
test_used (Fixture *f, gconstpointer data)
{
  fake_disks_set (f->monitor, "a Full u1 connected /quarter\nb Hung u2 connected /hung\n");
  g_atomic_int_set (&n_asked, 0);
  g_atomic_int_set (&hung, TRUE);
  banyan_disks_start (f->disks, f->monitor);
  for (int i = 0; i < 20; i++)
    {
      banyan_disks_refresh (f->disks);
      settle (20);
    }
  g_assert_cmpint (g_atomic_int_get (&n_asked), ==, 1);
  g_assert_cmpfloat_with_epsilon (banyan_disks_find (f->disks, "uuid:u1")->used, 0.25, 0.001);
  g_assert_cmpfloat (banyan_disks_find (f->disks, "uuid:u2")->used, <, 0);
  g_atomic_int_set (&hung, FALSE);
  settle (200);
  g_assert_cmpfloat_with_epsilon (banyan_disks_find (f->disks, "uuid:u2")->used, 0.25, 0.001);
  banyan_disks_refresh (f->disks);
  settle (100);
  g_assert_cmpint (g_atomic_int_get (&n_asked), ==, 2);
}

/* The way to a folder begins at home, or at the top of the disk it is on. */
static void
test_top (Fixture *f, gconstpointer data)
{
  static const char *const paths[][2] = { { "/srv/data/a/b", "/srv/data" }, { "/srv/data", "/srv/data" }, { "/srv/database", "/" },
                                          { "/etc", "/" }, { "/srv/data/in/x", "/srv/data/in" } };
  g_autofree char *deep = at_home ("a/b");
  g_autoptr (GFile) in_home = g_file_new_for_path (deep);
  g_autoptr (GFile) net = g_file_new_for_uri ("sftp://mac/x");
  g_autoptr (GFile) home = banyan_places_dup_top (f->places, in_home);

  g_assert_false (banyan_disks_started (f->disks));
  fake_disks_set (f->monitor, "a Data u1 connected /srv/data\nb In u2 connected /srv/data/in\n");
  banyan_disks_start (f->disks, f->monitor);
  g_assert_cmpstr (g_file_peek_path (home), ==, g_get_home_dir ());
  g_assert_null (banyan_places_dup_top (f->places, net));
  for (guint i = 0; i < G_N_ELEMENTS (paths); i++)
    {
      g_autoptr (GFile) dir = g_file_new_for_path (paths[i][0]);
      g_autoptr (GFile) top = banyan_places_dup_top (f->places, dir);

      g_assert_cmpstr (g_file_peek_path (top), ==, paths[i][1]);
    }
}

static char *
section_names (Fixture *f)
{
  g_autoptr (GArray) list = banyan_places_get_sections (f->places);
  GString *all = g_string_new (NULL);

  for (guint i = 0; i < list->len; i++)
    g_string_append_c (all, *banyan_section_name (g_array_index (list, BanyanSection, i)));
  return g_string_free (all, FALSE);
}

#define assert_sections(expected) \
  G_STMT_START { \
    g_autofree char *have_ = section_names (f); \
    g_assert_cmpstr (have_, ==, expected); \
  } G_STMT_END

static void
test_sections (Fixture *f, gconstpointer data)
{
  assert_sections ("PFD");
  banyan_places_show_section (f->places, BANYAN_SECTION_FAVORITES, FALSE);
  assert_sections ("PD");
  g_assert_false (banyan_places_section_shown (f->places, BANYAN_SECTION_FAVORITES));
  banyan_places_show_section (f->places, BANYAN_SECTION_FAVORITES, TRUE);
  assert_sections ("PFD");
  banyan_places_move_section (f->places, BANYAN_SECTION_DEVICES, BANYAN_SECTION_PLACES);
  assert_sections ("DPF");
  banyan_places_move_section (f->places, BANYAN_SECTION_DEVICES, -1);
  assert_sections ("PFD");
  g_settings_set_strv (f->settings, "sidebar-sections", (const char *const[]) { "devices", "tags", "devices", NULL });
  assert_sections ("D");
  settle (50);

  /* Several settings at once are one change. */
  f->n_changed = 0;
  banyan_places_fold (f->places, BANYAN_SECTION_DEVICES, TRUE);
  banyan_places_fold (f->places, BANYAN_SECTION_PLACES, TRUE);
  g_assert_cmpuint (f->n_changed, ==, 0);
  settle (50);
  g_assert_cmpuint (f->n_changed, ==, 1);
  assert_key ("sidebar-folded", "devices places");
  banyan_places_fold (f->places, BANYAN_SECTION_DEVICES, FALSE);
  g_assert_true (banyan_places_folded (f->places, BANYAN_SECTION_PLACES));
  g_assert_false (banyan_places_folded (f->places, BANYAN_SECTION_DEVICES));
}

/* Without the folder of the bookmarks nothing looks for it again and again; made later, it is found. */
static void
test_no_config (void)
{
  g_autofree char *path = at_home ("other/bookmarks"), *dir = at_home ("other");
  g_autoptr (BanyanBookmarks) bookmarks = banyan_bookmarks_new (path);

  banyan_bookmarks_refresh (bookmarks);
  settle (100);
  g_assert_cmpuint (banyan_bookmarks_get (bookmarks)->len, ==, 0);
  g_assert_no_errno (g_mkdir (dir, 0755));
  g_assert_true (g_file_set_contents (path, "file:///a\n", -1, NULL));
  banyan_bookmarks_refresh (bookmarks);
  settle (100);
  g_assert_cmpuint (banyan_bookmarks_get (bookmarks)->len, ==, 1);
  g_assert_true (g_file_set_contents (path, "file:///a\nfile:///b\n", -1, NULL));
  settle (300);
  g_assert_cmpuint (banyan_bookmarks_get (bookmarks)->len, ==, 2);
}

#define ADD(name_, func_) g_test_add ("/places/" name_, Fixture, NULL, setup, func_, teardown)

int
main (int argc, char **argv)
{
  static const char *const dirs[] = { "Desktop", "Documents", "Downloads", "Music", "Pictures", "Public", "own", ".config" };
  /* Videos is not there, and Templates has no folder of its own. */
  static const char user_dirs[] = "XDG_DESKTOP_DIR=\"$HOME/Desktop\"\nXDG_DOCUMENTS_DIR=\"$HOME/Documents\"\n"
                                  "XDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\nXDG_MUSIC_DIR=\"$HOME/Music\"\n"
                                  "XDG_PICTURES_DIR=\"$HOME/Pictures\"\nXDG_VIDEOS_DIR=\"$HOME/Videos\"\n"
                                  "XDG_PUBLICSHARE_DIR=\"$HOME/Public\"\nXDG_TEMPLATES_DIR=\"$HOME/\"\n";
  g_autofree char *home = g_dir_make_tmp ("banyan-places.XXXXXX", NULL);
  g_autofree char *config = g_build_filename (home, ".config", NULL);
  g_autofree char *file = g_build_filename (config, "user-dirs.dirs", NULL);
  g_autofree char *clean = g_strdup_printf ("rm -r '%s'", home);
  int status;

  setlocale (LC_ALL, "C.UTF-8");
  g_setenv ("GSETTINGS_BACKEND", "memory", TRUE);
  g_setenv ("HOME", home, TRUE);
  g_setenv ("XDG_CONFIG_HOME", config, TRUE);
  g_test_init (&argc, &argv, NULL);
  for (guint i = 0; i < G_N_ELEMENTS (dirs); i++)
    {
      g_autofree char *path = g_build_filename (home, dirs[i], NULL);

      g_assert_no_errno (g_mkdir (path, 0755));
    }
  g_assert_true (g_file_set_contents (file, user_dirs, -1, NULL));
  g_test_add_func ("/places/parse", test_parse);
  g_test_add_func ("/places/names", test_names);
  ADD ("standard", test_places);
  ADD ("favorites", test_favorites);
  ADD ("devices", test_devices);
  ADD ("disk-names", test_disk_names);
  ADD ("twins", test_twins);
  ADD ("used", test_used);
  ADD ("top", test_top);
  ADD ("sections", test_sections);
  g_test_add_func ("/places/no-config", test_no_config);
  status = g_test_run ();
  g_assert_true (g_spawn_command_line_sync (clean, NULL, NULL, NULL, NULL));
  return status;
}
