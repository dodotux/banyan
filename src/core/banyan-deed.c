/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
/*
 * All that Banyan does to the files of the user: a file gets another name, files go to the trash, and the last of that is
 * undone. Each has a thread of its own: a disk that does not answer never holds the window.
 *
 * No file ever takes the place of another one. The kernel is asked to see to that in the same step (RENAME_NOREPLACE): who
 * looks first and renames then may find a file there that came in between. Nothing is deleted: what the trash does not take
 * stays where it is.
 *
 * GIO puts a file into the trash and does not tell where. To have it back it is looked for there by what the disk knows
 * it by, its inode, which it keeps under any name. Once a file is no more another one may have that number: so the note
 * the trash has with it has to name the place it was in, too.
 */
#define _GNU_SOURCE /* renameat2() */
#include "banyan-deed.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* A file by what its disk knows it by. */
typedef struct
{
  dev_t disk;
  ino_t number; /* 0: not known */
} Id;

typedef struct
{
  GFile *was;
  GFile *is; /* NULL: in the trash */
  Id id;
} Item;

struct _BanyanDeed
{
  gatomicrefcount ref_count;
  BanyanDeedKind kind;
  GPtrArray *items; /* Item */
  guint n_failed;
  GError *error; /* of the first that failed */
  GFile *failed;
};

static void
item_free (gpointer data)
{
  Item *item = data;

  g_object_unref (item->was);
  g_clear_object (&item->is);
  g_free (item);
}

static BanyanDeed *
deed_new (BanyanDeedKind kind)
{
  BanyanDeed *self = g_new0 (BanyanDeed, 1);

  g_atomic_ref_count_init (&self->ref_count);
  self->kind = kind;
  self->items = g_ptr_array_new_with_free_func (item_free);
  return self;
}

BanyanDeed *
banyan_deed_ref (BanyanDeed *self)
{
  g_atomic_ref_count_inc (&self->ref_count);
  return self;
}

void
banyan_deed_unref (BanyanDeed *self)
{
  if (!g_atomic_ref_count_dec (&self->ref_count))
    return;
  g_ptr_array_unref (self->items);
  g_clear_error (&self->error);
  g_clear_object (&self->failed);
  g_free (self);
}

static void
deed_add (BanyanDeed *self, GFile *was, GFile *is, Id id)
{
  Item *item = g_new (Item, 1);

  *item = (Item) { g_object_ref (was), is != NULL ? g_object_ref (is) : NULL, id };
  g_ptr_array_add (self->items, item);
}

/* ERROR is taken. */
static void
deed_fail (BanyanDeed *self, GFile *file, GError *error)
{
  if (self->n_failed++ > 0)
    {
      g_error_free (error);
      return;
    }
  self->error = error;
  self->failed = g_object_ref (file);
}

static gboolean
same (Id a, Id b)
{
  return a.number != 0 && a.number == b.number && a.disk == b.disk;
}

/* What is at PATH itself: a link is a link. */
static gboolean
look (const char *path, Id *id)
{
  struct stat info;

  if (lstat (path, &info) != 0)
    return FALSE;
  *id = (Id) { info.st_dev, info.st_ino };
  return TRUE;
}

static GError *
error_from (int code)
{
  return g_error_new_literal (G_IO_ERROR, (int) g_io_error_from_errno (code), g_strerror (code));
}

static GError *
error_exists (const char *path)
{
  g_autofree char *name = g_path_get_basename (path);
  g_autofree char *display_name = g_filename_display_name (name);

  return g_error_new (G_IO_ERROR, G_IO_ERROR_EXISTS, "“%s” is there already", display_name);
}

/* FROM and TO are one file on a disk that does not tell large letters from small ones, and differ in those alone. */
static gboolean
is_other_case (const char *from, const char *to)
{
  g_autofree char *display_from = g_filename_display_name (from), *display_to = g_filename_display_name (to);
  g_autofree char *folded_from = g_utf8_casefold (display_from, -1), *folded_to = g_utf8_casefold (display_to, -1);
  struct stat a, b;

  if (strcmp (folded_from, folded_to) != 0 || lstat (from, &a) != 0 || lstat (to, &b) != 0)
    return FALSE;
  /* On a disk that does tell them apart these may be two names of one file. */
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino && (S_ISDIR (a.st_mode) || a.st_nlink == 1);
}

/* FROM becomes TO, and never in the place of another file. */
static gboolean
move (const char *from, const char *to, GError **error)
{
  struct stat info;
  int code;

  if (renameat2 (AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0)
    return TRUE;
  code = errno;
  if (code == EEXIST && !is_other_case (from, to))
    {
      g_propagate_error (error, error_exists (to));
      return FALSE;
    }
  /* Some file systems cannot see to it in one step. */
  if ((code == EINVAL || code == ENOSYS) && lstat (to, &info) == 0)
    {
      g_propagate_error (error, error_exists (to));
      return FALSE;
    }
  if (code == EEXIST || code == EINVAL || code == ENOSYS)
    code = rename (from, to) == 0 ? 0 : errno;
  if (code == 0)
    return TRUE;
  g_propagate_error (error, error_from (code));
  return FALSE;
}

/* Why no file can be called NAME; NULL: one can, as far as is known without the disk. */
const char *
banyan_deed_refuse_name (const char *name)
{
  if (*name == '\0')
    return "A file needs a name";
  if (strcmp (name, ".") == 0 || strcmp (name, "..") == 0)
    return "“.” and “..” have a meaning of their own";
  if (strchr (name, '/') != NULL)
    return "A name cannot have “/” in it";
  if (strlen (name) > NAME_MAX)
    return "This name is too long";
  return NULL;
}

/* Another name */

typedef struct
{
  GFile *file;
  char *name;
} Renaming;

static void
renaming_free (gpointer data)
{
  Renaming *renaming = data;

  g_object_unref (renaming->file);
  g_free (renaming->name);
  g_free (renaming);
}

static GFile *
rename_file (GFile *file, const char *name, Id *id, GError **error)
{
  g_autoptr (GFile) parent = g_file_get_parent (file);
  g_autoptr (GFile) to = NULL;
  g_autofree char *on_disk = NULL;
  const char *refusal = banyan_deed_refuse_name (name);

  if (refusal != NULL || parent == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME, refusal != NULL ? refusal : "It cannot have another name");
      return NULL;
    }
  if (!g_file_is_native (file))
    return g_file_set_display_name (file, name, NULL, error);
  on_disk = g_filename_from_utf8 (name, -1, NULL, NULL, error);
  if (on_disk == NULL)
    return NULL;
  to = g_file_get_child (parent, on_disk);
  if (!look (g_file_peek_path (file), id))
    {
      g_propagate_error (error, error_from (errno));
      return NULL;
    }
  return move (g_file_peek_path (file), g_file_peek_path (to), error) ? g_steal_pointer (&to) : NULL;
}

static void
rename_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Renaming *renaming = data;
  BanyanDeed *deed = deed_new (BANYAN_DEED_RENAME);
  GError *error = NULL;
  Id id = { 0 };
  g_autoptr (GFile) is = rename_file (renaming->file, renaming->name, &id, &error);

  if (is != NULL)
    deed_add (deed, renaming->file, is, id);
  else
    deed_fail (deed, renaming->file, error);
  g_task_return_pointer (task, deed, (GDestroyNotify) banyan_deed_unref);
}

/* FILE gets the name NAME, in UTF-8, where it is. */
void
banyan_deed_rename (GFile *file, const char *name, GAsyncReadyCallback ready, gpointer data)
{
  g_autoptr (GTask) task = g_task_new (NULL, NULL, ready, data);
  Renaming *renaming = g_new (Renaming, 1);

  *renaming = (Renaming) { g_object_ref (file), g_strdup (name) };
  g_task_set_task_data (task, renaming, renaming_free);
  g_task_run_in_thread (task, rename_thread);
}

/* To the trash */

/* Adds to IDS those of PATH and of all the folders it is in. */
static void
add_way (GArray *ids, const char *path)
{
  g_autofree char *at = realpath (path, NULL);

  while (at != NULL)
    {
      Id id;
      char *up;

      if (look (at, &id))
        g_array_append_val (ids, id);
      up = strcmp (at, "/") != 0 ? g_path_get_dirname (at) : NULL;
      g_free (at);
      at = up;
    }
}

/* FILE is one of IDS, the folders the user lives in. */
static gboolean
is_home (GArray *ids, Id id)
{
  for (guint i = 0; i < ids->len; i++)
    if (same (g_array_index (ids, Id, i), id))
      return TRUE;
  return FALSE;
}

/* In words of ours: those of GIO name its functions and the whole path. */
static GError *
trash_error (GError *error)
{
  const char *text = NULL;

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED))
    text = "there is no trash for the disk it is on";
  else if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED))
    text = "you are not allowed to";
  if (text != NULL)
    {
      g_free (error->message);
      error->message = g_strdup (text);
    }
  return error;
}

static void
trash_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  GPtrArray *files = data;
  BanyanDeed *deed = deed_new (BANYAN_DEED_TRASH);
  g_autoptr (GArray) home = g_array_new (FALSE, FALSE, sizeof (Id));

  add_way (home, g_get_home_dir ());
  add_way (home, g_get_user_data_dir ());
  for (guint i = 0; i < files->len; i++)
    {
      GFile *file = files->pdata[i];
      GError *error = NULL;
      Id id = { 0 };

      if (g_file_is_native (file) && !look (g_file_peek_path (file), &id))
        error = error_from (errno);
      else if (is_home (home, id))
        error = g_error_new_literal (G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "your home folder is in it");
      else if (!g_file_trash (file, NULL, &error))
        error = trash_error (error);
      if (error == NULL)
        deed_add (deed, file, NULL, id);
      else if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
        /* It is gone, and that is what was asked for. */
        g_error_free (error);
      else
        deed_fail (deed, file, error);
    }
  g_task_return_pointer (task, deed, (GDestroyNotify) banyan_deed_unref);
}

/* FILES, of GFile, go to the trash, one after the other. */
void
banyan_deed_trash (GPtrArray *files, GAsyncReadyCallback ready, gpointer data)
{
  g_autoptr (GTask) task = g_task_new (NULL, NULL, ready, data);

  g_task_set_task_data (task, g_ptr_array_ref (files), (GDestroyNotify) g_ptr_array_unref);
  g_task_run_in_thread (task, trash_thread);
}

/* And back */

/* The top of the disk PATH is on, whether it is there itself or not. The way to it may lead over a link to another disk. */
static char *
dup_top (const char *path)
{
  char *at = g_path_get_dirname (path), *real;
  Id id, above;

  while ((real = realpath (at, NULL)) == NULL && strcmp (at, "/") != 0)
    {
      char *up = g_path_get_dirname (at);

      g_free (at);
      at = up;
    }
  g_free (at);
  at = real != NULL ? real : g_strdup ("/");
  while (strcmp (at, "/") != 0 && look (at, &id))
    {
      char *up = g_path_get_dirname (at);

      if (!look (up, &above) || above.disk != id.disk)
        {
          g_free (up);
          break;
        }
      g_free (at);
      at = up;
    }
  return at;
}

/* The note of the trash says that the file NAME in there was at PATH. TOP: what its places are counted from, where they do not
 * begin at "/". */
static gboolean
note_names (const char *trash, const char *name, const char *top, const char *path)
{
  g_autofree char *note = g_strdup_printf ("%s/info/%s.trashinfo", trash, name);
  g_autoptr (GKeyFile) keys = g_key_file_new ();
  g_autofree char *escaped = NULL, *relative = NULL, *place = NULL, *folder = NULL, *its_folder = NULL;
  g_autofree char *base = NULL, *its_base = NULL;
  struct stat a, b;

  if (!g_key_file_load_from_file (keys, note, G_KEY_FILE_NONE, NULL))
    return FALSE;
  escaped = g_key_file_get_string (keys, "Trash Info", "Path", NULL);
  relative = escaped != NULL ? g_uri_unescape_string (escaped, NULL) : NULL;
  if (relative == NULL)
    return FALSE;
  place = g_path_is_absolute (relative) ? g_strdup (relative) : g_build_filename (top, relative, NULL);
  if (strcmp (place, path) == 0)
    return TRUE;
  /* The same place by another way. */
  base = g_path_get_basename (place);
  its_base = g_path_get_basename (path);
  folder = g_path_get_dirname (place);
  its_folder = g_path_get_dirname (path);
  return strcmp (base, its_base) == 0 && stat (folder, &a) == 0 && stat (its_folder, &b) == 0 && a.st_dev == b.st_dev
         && a.st_ino == b.st_ino;
}

/* Where ITEM is in TRASH; NULL: it is not there. */
static char *
find_in (const char *trash, const char *top, const Item *item)
{
  g_autofree char *files = g_build_filename (trash, "files", NULL);
  DIR *dir = opendir (files);
  const struct dirent *entry;
  char *found = NULL;

  if (dir == NULL)
    return NULL;
  while (found == NULL && (entry = readdir (dir)) != NULL)
    {
      g_autofree char *path = g_build_filename (files, entry->d_name, NULL);
      Id id;

      if (look (path, &id) && same (id, item->id) && note_names (trash, entry->d_name, top, g_file_peek_path (item->was)))
        found = g_strdup (entry->d_name);
    }
  closedir (dir);
  return found;
}

static gboolean
bring_back (const Item *item, GError **error)
{
  g_autofree char *top = dup_top (g_file_peek_path (item->was));
  g_autofree char *user = g_strdup_printf ("%u", (guint) getuid ());
  g_autofree char *own = g_strconcat (".Trash-", user, NULL);
  char *places[] = { g_build_filename (g_get_user_data_dir (), "Trash", NULL), g_build_filename (top, ".Trash", user, NULL),
                     g_build_filename (top, own, NULL) };
  gboolean found = FALSE, done = FALSE;

  for (guint i = 0; i < G_N_ELEMENTS (places) && !found; i++)
    {
      g_autofree char *name = find_in (places[i], top, item);
      g_autofree char *from = NULL, *note = NULL;

      if (name == NULL)
        continue;
      found = TRUE;
      from = g_build_filename (places[i], "files", name, NULL);
      note = g_strdup_printf ("%s/info/%s.trashinfo", places[i], name);
      done = move (from, g_file_peek_path (item->was), error);
      if (done)
        unlink (note);
    }
  for (guint i = 0; i < G_N_ELEMENTS (places); i++)
    g_free (places[i]);
  if (!found)
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "it is no longer in the trash");
  return done;
}

static gboolean
name_back (const Item *item, GError **error)
{
  Id id;

  /* Another file may have the name by now. */
  if (!look (g_file_peek_path (item->is), &id) || !same (id, item->id))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "it is no longer there");
      return FALSE;
    }
  return move (g_file_peek_path (item->is), g_file_peek_path (item->was), error);
}

static void
undo_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  BanyanDeed *deed = data, *undone = deed_new (deed->kind);

  /* The last one first: of two files that were in one place after each other, that is the one to be there. */
  for (guint i = deed->items->len; i > 0; i--)
    {
      const Item *item = deed->items->pdata[i - 1];
      GError *error = NULL;

      if (deed->kind == BANYAN_DEED_TRASH ? bring_back (item, &error) : name_back (item, &error))
        deed_add (undone, item->is != NULL ? item->is : item->was, item->was, item->id);
      else
        deed_fail (undone, item->was, error);
    }
  g_task_return_pointer (task, undone, (GDestroyNotify) banyan_deed_unref);
}

/* All is as before DEED, where nothing else has come in the way. What could not be undone stays as it is. */
void
banyan_deed_undo (BanyanDeed *deed, GAsyncReadyCallback ready, gpointer data)
{
  g_autoptr (GTask) task = g_task_new (NULL, NULL, ready, data);

  g_return_if_fail (banyan_deed_can_undo (deed));

  g_task_set_task_data (task, banyan_deed_ref (deed), (GDestroyNotify) banyan_deed_unref);
  g_task_run_in_thread (task, undo_thread);
}

/* What has been done; of an undoing, what has been undone. */
BanyanDeed *
banyan_deed_finish (GAsyncResult *result)
{
  return g_task_propagate_pointer (G_TASK (result), NULL);
}

BanyanDeedKind
banyan_deed_get_kind (BanyanDeed *self)
{
  return self->kind;
}

guint
banyan_deed_get_n_done (BanyanDeed *self)
{
  return self->items->len;
}

GFile *
banyan_deed_get_was (BanyanDeed *self, guint i)
{
  return ((Item *) self->items->pdata[i])->was;
}

/* NULL: it is in the trash. */
GFile *
banyan_deed_get_is (BanyanDeed *self, guint i)
{
  return ((Item *) self->items->pdata[i])->is;
}

/* Something was done, and all of it on disks of this computer: elsewhere a file is not known again. */
gboolean
banyan_deed_can_undo (BanyanDeed *self)
{
  for (guint i = 0; i < self->items->len; i++)
    if (((Item *) self->items->pdata[i])->id.number == 0)
      return FALSE;
  return self->items->len > 0;
}

guint
banyan_deed_get_n_failed (BanyanDeed *self)
{
  return self->n_failed;
}

/* Why the first that failed did, and which that is; NULL: none did. */
const GError *
banyan_deed_get_error (BanyanDeed *self, GFile **file)
{
  if (file != NULL)
    *file = self->failed;
  return self->error;
}
