/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the sidebar offers, in three sections: Places, the folders everybody has and those the user put
 * there; Favorites, the bookmarks of GTK; Devices, the disks. What of it is shown and in which order the
 * settings say (docs/interface.md, "The sidebar"): Places is a list of what is in it; of Favorites and
 * Devices, whose lists are made elsewhere, the settings know what is hidden, and of the disks the order.
 *
 * Whether a folder is there is asked in a thread, and never of one on the net.
 *
 * Signals: "changed": something of it is another; "failed", with a text for the user: what was asked for
 * could not be written.
 */
#include "banyan-places.h"

#include <string.h>

struct _BanyanPlaces
{
  GObject parent_instance;

  GSettings *settings;
  BanyanBookmarks *bookmarks;
  BanyanDisks *disks;
  GPtrArray *spots[BANYAN_N_SECTIONS]; /* BanyanSpot; NULL: to be made */
  GHashTable *missing;                 /* addresses of folders that are not there */
  guint changed_id;
  gboolean asking;
  gboolean started;
};

enum
{
  CHANGED,
  FAILED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanPlaces, banyan_places, G_TYPE_OBJECT)

static const struct
{
  const char *id, *name;
} sections[BANYAN_N_SECTIONS] = { { "places", "Places" }, { "favorites", "Favorites" }, { "devices", "Devices" } };

#define NO_DIRECTORY G_USER_N_DIRECTORIES

/* What `sidebar-places` may call by a name; the first are there by default, all in this order. */
static const struct
{
  const char *id, *name, *icon;
  GUserDirectory directory;
} standard[] = {
  { "home", "Home", "user-home-symbolic", NO_DIRECTORY },
  { "desktop", NULL, "user-desktop-symbolic", G_USER_DIRECTORY_DESKTOP },
  { "documents", NULL, "folder-documents-symbolic", G_USER_DIRECTORY_DOCUMENTS },
  { "downloads", NULL, "folder-download-symbolic", G_USER_DIRECTORY_DOWNLOAD },
  { "music", NULL, "folder-music-symbolic", G_USER_DIRECTORY_MUSIC },
  { "pictures", NULL, "folder-pictures-symbolic", G_USER_DIRECTORY_PICTURES },
  { "videos", NULL, "folder-videos-symbolic", G_USER_DIRECTORY_VIDEOS },
  { "public", NULL, "folder-publicshare-symbolic", G_USER_DIRECTORY_PUBLIC_SHARE },
  { "templates", NULL, "folder-templates-symbolic", G_USER_DIRECTORY_TEMPLATES },
  { "trash", "Trash", "user-trash-symbolic", NO_DIRECTORY },
};

const char *
banyan_section_id (BanyanSection section)
{
  return sections[section].id;
}

const char *
banyan_section_name (BanyanSection section)
{
  return sections[section].name;
}

BanyanSpot *
banyan_spot_copy (const BanyanSpot *self)
{
  BanyanSpot *copy = g_new (BanyanSpot, 1);

  *copy = *self;
  copy->id = g_strdup (self->id);
  copy->name = g_strdup (self->name);
  g_object_ref (copy->icon);
  if (copy->file != NULL)
    g_object_ref (copy->file);
  if (copy->root != NULL)
    g_object_ref (copy->root);
  return copy;
}

void
banyan_spot_free (BanyanSpot *self)
{
  g_free (self->id);
  g_free (self->name);
  g_object_unref (self->icon);
  g_clear_object (&self->file);
  g_clear_object (&self->root);
  g_free (self);
}

/* Lists of names */

char **
banyan_names_without (const char *const *names, const char *name)
{
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();

  for (; *names != NULL; names++)
    if (!g_str_equal (*names, name))
      g_strv_builder_add (builder, *names);
  return g_strv_builder_end (builder);
}

/* NAME stands before BEFORE (NULL, or not there: at the end), and nowhere else. */
char **
banyan_names_put (const char *const *names, const char *name, const char *before)
{
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
  gboolean done = FALSE;

  for (; *names != NULL; names++)
    {
      /* Before itself: where it is. */
      if (!done && before != NULL && g_str_equal (*names, before))
        {
          g_strv_builder_add (builder, name);
          done = TRUE;
        }
      if (!g_str_equal (*names, name))
        g_strv_builder_add (builder, *names);
    }
  if (!done)
    g_strv_builder_add (builder, name);
  return g_strv_builder_end (builder);
}

/* NAME comes back to where it was among its neighbours in ORDER. */
char **
banyan_names_restore (const char *const *names, const char *name, const char *const *order)
{
  const char *const *at = order;

  while (*at != NULL && !g_str_equal (*at, name))
    at++;
  if (*at != NULL)
    for (at++; *at != NULL; at++)
      if (g_strv_contains (names, *at))
        return banyan_names_put (names, name, *at);
  return banyan_names_put (names, name, NULL);
}

/* The spots */

static char *
name_of (GFile *file)
{
  g_autofree char *base = g_file_get_basename (file);

  return base != NULL ? g_filename_display_name (base) : g_file_get_uri (file);
}

static BanyanSpot *
spot_new (BanyanSection section, const char *id, const char *name, const char *icon, GFile *file)
{
  BanyanSpot *spot = g_new0 (BanyanSpot, 1);

  spot->section = section;
  spot->id = g_strdup (id);
  spot->name = name != NULL ? g_strdup (name) : name_of (file);
  spot->icon = g_themed_icon_new_with_default_fallbacks (
      icon != NULL ? icon : g_file_is_native (file) ? "folder-symbolic" : "folder-remote-symbolic");
  spot->file = g_object_ref (file);
  spot->root = g_object_ref (file);
  spot->used = -1;
  spot->here = TRUE;
  return spot;
}

static gboolean
is_missing (BanyanPlaces *self, GFile *file)
{
  g_autofree char *uri = g_file_get_uri (file);

  return g_hash_table_contains (self->missing, uri);
}

/* NULL: this machine has no such folder. */
static GFile *
standard_folder (guint i)
{
  const char *path;

  if (g_str_equal (standard[i].id, "home"))
    return g_file_new_for_path (g_get_home_dir ());
  if (standard[i].directory == NO_DIRECTORY)
    return g_strv_contains (g_vfs_get_supported_uri_schemes (g_vfs_get_default ()), "trash") ? g_file_new_for_uri ("trash:///")
                                                                                              : NULL;
  /* Where xdg-user-dirs has no folder of its own for something it names the home folder. */
  path = g_get_user_special_dir (standard[i].directory);
  return path != NULL && g_strcmp0 (path, g_get_home_dir ()) != 0 ? g_file_new_for_path (path) : NULL;
}

static BanyanSpot *
standard_spot (BanyanPlaces *self, guint i)
{
  g_autoptr (GFile) file = standard_folder (i);

  if (file == NULL || is_missing (self, file))
    return NULL;
  return spot_new (BANYAN_SECTION_PLACES, standard[i].id, standard[i].name, standard[i].icon, file);
}

static void
make_places (BanyanPlaces *self, GPtrArray *spots)
{
  g_auto (GStrv) names = g_settings_get_strv (self->settings, "sidebar-places");
  g_autoptr (GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);

  for (char **name = names; *name != NULL; name++)
    {
      BanyanSpot *spot = NULL;
      g_autofree char *scheme = g_uri_parse_scheme (*name);

      if (!g_hash_table_add (seen, *name))
        continue;
      for (guint i = 0; i < G_N_ELEMENTS (standard); i++)
        if (g_str_equal (*name, standard[i].id))
          spot = standard_spot (self, i);
      if (spot == NULL && scheme != NULL)
        {
          g_autoptr (GFile) file = g_file_new_for_uri (*name);

          spot = spot_new (BANYAN_SECTION_PLACES, *name, NULL, NULL, file);
          spot->here = !is_missing (self, file);
        }
      if (spot == NULL)
        continue;
      spot->shown = TRUE;
      g_ptr_array_add (spots, spot);
    }
  /* Those that could be there: to be brought back. */
  for (guint i = 0; i < G_N_ELEMENTS (standard); i++)
    if (!g_hash_table_contains (seen, standard[i].id))
      {
        BanyanSpot *spot = standard_spot (self, i);

        if (spot != NULL)
          g_ptr_array_add (spots, spot);
      }
}

static void
make_favorites (BanyanPlaces *self, GPtrArray *spots, const char *const *hidden)
{
  GPtrArray *bookmarks = banyan_bookmarks_get (self->bookmarks);

  for (guint i = 0; i < bookmarks->len; i++)
    {
      const BanyanBookmark *bookmark = bookmarks->pdata[i];
      g_autofree char *uri = g_file_get_uri (bookmark->file);
      BanyanSpot *spot = spot_new (BANYAN_SECTION_FAVORITES, uri, bookmark->label, NULL, bookmark->file);

      spot->here = !is_missing (self, bookmark->file);
      spot->shown = !g_strv_contains (hidden, uri);
      g_ptr_array_add (spots, spot);
    }
}

static void
make_devices (BanyanPlaces *self, GPtrArray *spots, const char *const *hidden)
{
  g_auto (GStrv) order = g_settings_get_strv (self->settings, "sidebar-devices");
  GPtrArray *disks = banyan_disks_get (self->disks);
  guint n_order = g_strv_length (order);

  /* Those the user has put in order, each where it is named first, then the others as the system has them. */
  for (guint k = 0; k <= n_order; k++)
    for (guint i = 0; i < disks->len; i++)
      {
        const BanyanDisk *disk = disks->pdata[i];
        BanyanSpot *spot;
        guint at = 0;

        while (at < n_order && !g_str_equal (order[at], disk->id))
          at++;
        if (at != k)
          continue;
        spot = g_new0 (BanyanSpot, 1);
        spot->section = BANYAN_SECTION_DEVICES;
        spot->id = g_strdup (disk->id);
        spot->name = g_strdup (disk->name);
        spot->icon = g_object_ref (disk->icon);
        spot->file = disk->location != NULL ? g_object_ref (disk->location) : NULL;
        spot->root = disk->root != NULL ? g_object_ref (disk->root) : NULL;
        spot->used = disk->used;
        spot->here = disk->root != NULL;
        spot->shown = !g_strv_contains (hidden, disk->id);
        g_ptr_array_add (spots, spot);
      }
}

/* What is in SECTION, hidden or not, in its order; it belongs to SELF and is good until the next
 * "changed": BanyanSpot. */
GPtrArray *
banyan_places_get (BanyanPlaces *self, BanyanSection section)
{
  g_return_val_if_fail (BANYAN_IS_PLACES (self) && section < BANYAN_N_SECTIONS, NULL);

  if (self->spots[section] == NULL)
    {
      g_auto (GStrv) hidden = g_settings_get_strv (self->settings, "sidebar-hidden");
      GPtrArray *spots = g_ptr_array_new_with_free_func ((GDestroyNotify) banyan_spot_free);

      if (section == BANYAN_SECTION_PLACES)
        make_places (self, spots);
      else if (section == BANYAN_SECTION_FAVORITES)
        make_favorites (self, spots, (const char *const *) hidden);
      else
        make_devices (self, spots, (const char *const *) hidden);
      self->spots[section] = spots;
    }
  return self->spots[section];
}

/* There are none, which is another thing than not having looked yet. */
gboolean
banyan_places_no_favorites (BanyanPlaces *self)
{
  return banyan_bookmarks_known (self->bookmarks) && banyan_bookmarks_get (self->bookmarks)->len == 0;
}

/* Told of a turn later: one act of the user may change several settings, and whoever hears of it may be
 * in the middle of that act. */
static gboolean
tell (gpointer data)
{
  BanyanPlaces *self = data;

  self->changed_id = 0;
  for (guint i = 0; i < BANYAN_N_SECTIONS; i++)
    g_clear_pointer (&self->spots[i], g_ptr_array_unref);
  g_signal_emit (self, signals[CHANGED], 0);
  return G_SOURCE_REMOVE;
}

static void
places_changed (BanyanPlaces *self)
{
  if (self->changed_id == 0)
    self->changed_id = g_idle_add_full (G_PRIORITY_DEFAULT, tell, self, NULL);
}

/* Which folders are there */

static void
ask_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  GHashTable *missing = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  GPtrArray *files = data;

  for (guint i = 0; i < files->len; i++)
    {
      g_autoptr (GError) error = NULL;
      g_autoptr (GFileInfo) info = g_file_query_info (files->pdata[i], G_FILE_ATTRIBUTE_STANDARD_TYPE,
                                                      G_FILE_QUERY_INFO_NONE, NULL, &error);

      if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
        g_hash_table_add (missing, g_file_get_uri (files->pdata[i]));
    }
  g_task_return_pointer (task, missing, (GDestroyNotify) g_hash_table_unref);
}

static gboolean
same_names (GHashTable *a, GHashTable *b)
{
  GHashTableIter iter;
  gpointer name;

  g_hash_table_iter_init (&iter, a);
  while (g_hash_table_iter_next (&iter, &name, NULL))
    if (!g_hash_table_contains (b, name))
      return FALSE;
  return g_hash_table_size (a) == g_hash_table_size (b);
}

static void
asked (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanPlaces *self = BANYAN_PLACES (source);
  g_autoptr (GHashTable) missing = g_task_propagate_pointer (G_TASK (result), NULL);

  self->asking = FALSE;
  if (same_names (missing, self->missing))
    return;
  g_hash_table_unref (self->missing);
  self->missing = g_steal_pointer (&missing);
  places_changed (self);
}

static void
ask (BanyanPlaces *self)
{
  g_autoptr (GTask) task = NULL;
  g_auto (GStrv) names = g_settings_get_strv (self->settings, "sidebar-places");
  GPtrArray *files, *bookmarks = banyan_bookmarks_get (self->bookmarks);

  /* One of them may be on a disk that does not answer: it holds one thread and no more. */
  if (self->asking)
    return;
  self->asking = TRUE;
  files = g_ptr_array_new_with_free_func (g_object_unref);
  for (guint i = 0; i < G_N_ELEMENTS (standard); i++)
    {
      GFile *file = standard_folder (i);

      if (file != NULL)
        g_ptr_array_add (files, file);
    }
  for (char **name = names; *name != NULL; name++)
    if (strstr (*name, ":/") != NULL)
      g_ptr_array_add (files, g_file_new_for_uri (*name));
  for (guint i = 0; i < bookmarks->len; i++)
    g_ptr_array_add (files, g_object_ref (((BanyanBookmark *) bookmarks->pdata[i])->file));
  for (guint i = files->len; i > 0; i--)
    if (!g_file_is_native (files->pdata[i - 1]))
      g_ptr_array_remove_index (files, i - 1);
  task = g_task_new (self, NULL, asked, NULL);
  g_task_set_task_data (task, files, (GDestroyNotify) g_ptr_array_unref);
  g_task_run_in_thread (task, ask_thread);
}

/* Somebody looks at it from now on: until then it costs nothing. The disks are begun with apart
 * (banyan_disks_start()). */
void
banyan_places_start (BanyanPlaces *self)
{
  g_return_if_fail (BANYAN_IS_PLACES (self));

  if (self->started)
    return;
  self->started = TRUE;
  banyan_places_refresh (self);
}

gboolean
banyan_places_started (BanyanPlaces *self)
{
  return self->started;
}

/* Looks again at what does not tell of its changes itself: the user comes back to a window. */
void
banyan_places_refresh (BanyanPlaces *self)
{
  g_return_if_fail (BANYAN_IS_PLACES (self));

  if (!self->started)
    return;
  banyan_bookmarks_refresh (self->bookmarks);
  banyan_disks_refresh (self->disks);
  ask (self);
}

static void
bookmarks_changed (BanyanPlaces *self)
{
  places_changed (self);
  ask (self);
}

/* The sections */

static int
section_named (const char *id)
{
  for (int i = 0; i < BANYAN_N_SECTIONS; i++)
    if (g_str_equal (sections[i].id, id))
      return i;
  return -1;
}

/* Those that are shown, in their order: BanyanSection. */
GArray *
banyan_places_get_sections (BanyanPlaces *self)
{
  GArray *list = g_array_new (FALSE, FALSE, sizeof (BanyanSection));
  g_auto (GStrv) names = g_settings_get_strv (self->settings, "sidebar-sections");

  for (char **name = names; *name != NULL; name++)
    {
      int section = section_named (*name);
      gboolean known = section < 0;

      for (guint i = 0; i < list->len; i++)
        known = known || (int) g_array_index (list, BanyanSection, i) == section;
      if (!known)
        g_array_append_vals (list, &(BanyanSection) { (BanyanSection) section }, 1);
    }
  return list;
}

static gboolean
key_has (BanyanPlaces *self, const char *key, const char *name)
{
  g_auto (GStrv) names = g_settings_get_strv (self->settings, key);

  return g_strv_contains ((const char *const *) names, name);
}

static void
key_take (BanyanPlaces *self, const char *key, char **names)
{
  g_auto (GStrv) mine = names;

  g_settings_set_strv (self->settings, key, (const char *const *) mine);
}

/* NAME is in the list KEY, or is not; where, does not matter. */
static void
key_set (BanyanPlaces *self, const char *key, const char *name, gboolean there)
{
  g_auto (GStrv) names = g_settings_get_strv (self->settings, key);

  if (g_strv_contains ((const char *const *) names, name) == there)
    return;
  key_take (self, key, there ? banyan_names_put ((const char *const *) names, name, NULL)
                             : banyan_names_without ((const char *const *) names, name));
}

/* The same for a list whose order counts: it comes back where it is by default. */
static void
key_restore (BanyanPlaces *self, const char *key, const char *name, const char *const *order)
{
  g_auto (GStrv) names = g_settings_get_strv (self->settings, key);

  if (!g_strv_contains ((const char *const *) names, name))
    key_take (self, key, banyan_names_restore ((const char *const *) names, name, order));
}

gboolean
banyan_places_section_shown (BanyanPlaces *self, BanyanSection section)
{
  return key_has (self, "sidebar-sections", sections[section].id);
}

void
banyan_places_show_section (BanyanPlaces *self, BanyanSection section, gboolean show)
{
  const char *order[BANYAN_N_SECTIONS + 1] = { NULL };

  for (guint i = 0; i < BANYAN_N_SECTIONS; i++)
    order[i] = sections[i].id;
  if (show)
    key_restore (self, "sidebar-sections", sections[section].id, order);
  else
    key_set (self, "sidebar-sections", sections[section].id, FALSE);
}

gboolean
banyan_places_folded (BanyanPlaces *self, BanyanSection section)
{
  return key_has (self, "sidebar-folded", sections[section].id);
}

void
banyan_places_fold (BanyanPlaces *self, BanyanSection section, gboolean fold)
{
  key_set (self, "sidebar-folded", sections[section].id, fold);
}

/* SECTION goes before the section BEFORE; -1: to the end. */
void
banyan_places_move_section (BanyanPlaces *self, BanyanSection section, int before)
{
  g_auto (GStrv) names = g_settings_get_strv (self->settings, "sidebar-sections");

  key_take (self, "sidebar-sections",
            banyan_names_put ((const char *const *) names, sections[section].id, before >= 0 ? sections[before].id : NULL));
}

/* Hides ID, or shows it again. Of the places one that is hidden is not in the list any more. */
void
banyan_places_show (BanyanPlaces *self, BanyanSection section, const char *id, gboolean show)
{
  const char *order[G_N_ELEMENTS (standard) + 1] = { NULL };

  if (section != BANYAN_SECTION_PLACES)
    {
      key_set (self, "sidebar-hidden", id, !show);
      return;
    }
  for (guint i = 0; i < G_N_ELEMENTS (standard); i++)
    order[i] = standard[i].id;
  if (show)
    key_restore (self, "sidebar-places", id, order);
  else
    key_set (self, "sidebar-places", id, FALSE);
}

/* ID goes before BEFORE in its section; NULL: to the end. */
void
banyan_places_move (BanyanPlaces *self, BanyanSection section, const char *id, const char *before)
{
  if (section == BANYAN_SECTION_PLACES)
    {
      g_auto (GStrv) names = g_settings_get_strv (self->settings, "sidebar-places");

      key_take (self, "sidebar-places", banyan_names_put ((const char *const *) names, id, before));
    }
  else if (section == BANYAN_SECTION_DEVICES)
    {
      g_auto (GStrv) known = g_settings_get_strv (self->settings, "sidebar-devices");
      g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
      g_auto (GStrv) names = NULL;
      GPtrArray *spots = banyan_places_get (self, section);

      /* The order there is now, with the disks that are known and not there at its end. */
      for (guint i = 0; i < spots->len; i++)
        g_strv_builder_add (builder, ((BanyanSpot *) spots->pdata[i])->id);
      for (char **name = known; *name != NULL; name++)
        if (banyan_disks_find (self->disks, *name) == NULL)
          g_strv_builder_add (builder, *name);
      names = g_strv_builder_end (builder);
      key_take (self, "sidebar-devices", banyan_names_put ((const char *const *) names, id, before));
    }
  else
    {
      g_autoptr (GFile) file = g_file_new_for_uri (id);
      g_autoptr (GFile) other = before != NULL ? g_file_new_for_uri (before) : NULL;

      banyan_bookmarks_move (self->bookmarks, file, other);
    }
}

/* What a folder that is put in SECTION goes by there. One that was hidden there is asked for again. */
static char *
id_for (BanyanPlaces *self, BanyanSection section, GFile *dir)
{
  char *id = g_file_get_uri (dir);

  if (section == BANYAN_SECTION_FAVORITES)
    {
      key_set (self, "sidebar-hidden", id, FALSE);
      return id;
    }
  /* One of those that have a name goes by it. */
  for (guint i = 0; i < G_N_ELEMENTS (standard); i++)
    {
      g_autoptr (GFile) file = standard_folder (i);

      if (file != NULL && g_file_equal (file, dir))
        {
          g_free (id);
          return g_strdup (standard[i].id);
        }
    }
  return id;
}

/* The folder DIR is in SECTION from now on, Places or Favorites: where it is already, or the last. */
void
banyan_places_add (BanyanPlaces *self, BanyanSection section, GFile *dir)
{
  g_autofree char *id = NULL;

  g_return_if_fail (BANYAN_IS_PLACES (self) && section != BANYAN_SECTION_DEVICES);

  id = id_for (self, section, dir);
  if (section == BANYAN_SECTION_FAVORITES)
    banyan_bookmarks_add (self->bookmarks, dir);
  else
    key_set (self, "sidebar-places", id, TRUE);
}

/* The same, and there it stands before BEFORE; NULL: it is the last. */
void
banyan_places_put (BanyanPlaces *self, BanyanSection section, GFile *dir, const char *before)
{
  g_autofree char *id = NULL;

  g_return_if_fail (BANYAN_IS_PLACES (self) && section != BANYAN_SECTION_DEVICES);

  id = id_for (self, section, dir);
  banyan_places_move (self, section, id, before);
}

/* The bookmark ID is none any more, for other programs too. */
void
banyan_places_remove_favorite (BanyanPlaces *self, const char *id)
{
  g_autoptr (GFile) file = g_file_new_for_uri (id);

  banyan_bookmarks_remove (self->bookmarks, file);
  key_set (self, "sidebar-hidden", id, FALSE);
}

/* The program ends: what was asked for last is written first. */
void
banyan_places_finish (BanyanPlaces *self)
{
  banyan_bookmarks_finish (self->bookmarks);
}

static void
bookmarks_failed (BanyanPlaces *self, const char *text)
{
  g_signal_emit (self, signals[FAILED], 0, text);
}

BanyanDisks *
banyan_places_get_disks (BanyanPlaces *self)
{
  return self->disks;
}

/* Where the way to DIR begins when nothing else says so: the home folder, or the top of its disk. */
GFile *
banyan_places_dup_top (BanyanPlaces *self, GFile *dir)
{
  g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());
  GPtrArray *disks = banyan_disks_get (self->disks);
  GFile *top = NULL;

  if (g_file_equal (dir, home) || g_file_has_prefix (dir, home))
    return g_steal_pointer (&home);
  /* The way must not begin elsewhere for a window that is opened first. */
  if (!banyan_disks_started (self->disks))
    {
      banyan_disks_start (self->disks, NULL);
      disks = banyan_disks_get (self->disks);
    }
  for (guint i = 0; i < disks->len; i++)
    {
      GFile *root = ((BanyanDisk *) disks->pdata[i])->root;

      if (root != NULL && (g_file_equal (dir, root) || g_file_has_prefix (dir, root))
          && (top == NULL || g_file_has_prefix (root, top)))
        top = root;
    }
  return top != NULL ? g_object_ref (top) : NULL;
}

/* The object */

static void
banyan_places_dispose (GObject *object)
{
  BanyanPlaces *self = BANYAN_PLACES (object);

  g_clear_handle_id (&self->changed_id, g_source_remove);
  g_clear_object (&self->settings);
  g_clear_object (&self->bookmarks);
  g_clear_object (&self->disks);
  G_OBJECT_CLASS (banyan_places_parent_class)->dispose (object);
}

static void
banyan_places_finalize (GObject *object)
{
  BanyanPlaces *self = BANYAN_PLACES (object);

  for (guint i = 0; i < BANYAN_N_SECTIONS; i++)
    g_clear_pointer (&self->spots[i], g_ptr_array_unref);
  g_hash_table_unref (self->missing);
  G_OBJECT_CLASS (banyan_places_parent_class)->finalize (object);
}

static void
banyan_places_class_init (BanyanPlacesClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_places_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_places_finalize;
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_PLACES, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[FAILED] = g_signal_new ("failed", BANYAN_TYPE_PLACES, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                  G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
banyan_places_init (BanyanPlaces *self)
{
  self->missing = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
}

BanyanPlaces *
banyan_places_new (GSettings *settings, BanyanBookmarks *bookmarks, BanyanDisks *disks)
{
  static const char *const keys[] = { "sections", "places", "devices", "folded", "hidden" };
  BanyanPlaces *self = g_object_new (BANYAN_TYPE_PLACES, NULL);

  self->settings = g_object_ref (settings);
  self->bookmarks = g_object_ref (bookmarks);
  self->disks = g_object_ref (disks);
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    {
      g_autofree char *name = g_strdup_printf ("changed::sidebar-%s", keys[i]);

      g_signal_connect_object (settings, name, G_CALLBACK (places_changed), self, G_CONNECT_SWAPPED);
    }
  g_signal_connect_object (bookmarks, "changed", G_CALLBACK (bookmarks_changed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (bookmarks, "failed", G_CALLBACK (bookmarks_failed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (disks, "changed", G_CALLBACK (places_changed), self, G_CONNECT_SWAPPED);
  return self;
}
