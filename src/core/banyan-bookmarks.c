/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The bookmarks of GTK, a file that is shared with other file managers and with every file chooser: a line
 * is an address and, after a space, what the user calls it. It is read when it changes and when it is
 * asked to be; both in a thread.
 *
 * It is written only when the user asks for something, one thing after the other. Each is done to the file as
 * it is at that moment, not as it was last read, and to the one line it is about: every other byte stays,
 * whether it is understood or not. The file is replaced as a whole or not at all; when another program has
 * written it in between, the same is done to what that one has made of it. When it cannot be replaced (it has
 * a second name, its folder is closed) it is not written over instead: that could lose what it holds.
 *
 * Signals: "changed", what banyan_bookmarks_get() gives is another list; "failed", with a text for the user:
 * something could not be written, and the file is what it was.
 */
#include "banyan-bookmarks.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib/gstdio.h>

/* How often another program may come in between before it is given up. */
#define TRIES 5
/* How long the end of the program waits for what the user asked for last. */
#define FINISH_USEC (2 * G_USEC_PER_SEC)

struct _BanyanBookmarks
{
  GObject parent_instance;

  char *path;
  GPtrArray *list; /* BanyanBookmark */
  GBytes *text;    /* what LIST was made of */
  char **watched;       /* the file, and each one a link leads to on the way to what is read */
  GPtrArray *monitors;  /* GFileMonitor, of those; NULL: of none yet */
  gboolean wanted; /* the list; without that the file is only written */
  gboolean reading;
  gboolean again; /* it has changed since that began */
  GQueue edits;   /* Edit; the first is being done */
};

typedef struct
{
  char *path;
  BanyanBookmarkEdit how;
  GFile *file;
  GFile *before; /* NULL: the last */
} Edit;

/* From the thread that reads. */
typedef struct
{
  GBytes *text;
  char **watched;      /* what is watched; from the thread, what is to be */
  GPtrArray *monitors; /* NULL: those there are will do */
} Reading;

enum
{
  CHANGED,
  FAILED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanBookmarks, banyan_bookmarks, G_TYPE_OBJECT)

static void
bookmark_free (gpointer data)
{
  BanyanBookmark *bookmark = data;

  g_object_unref (bookmark->file);
  g_free (bookmark->label);
  g_free (bookmark);
}

/* The address a line of so many bytes begins with; NULL: it has none. LABEL, if wanted, is what comes after it. */
static GFile *
line_file (const char *line, gsize size, char **label)
{
  g_autofree char *uri = g_strndup (line, size);
  g_autofree char *scheme = NULL;
  char *space = strchr (uri, ' ');

  if (space != NULL)
    *space++ = '\0';
  if (!g_utf8_validate (uri, -1, NULL) || (scheme = g_uri_parse_scheme (g_strchomp (uri))) == NULL)
    return NULL;
  if (label != NULL && space != NULL && *g_strstrip (space) != '\0' && g_utf8_validate (space, -1, NULL))
    *label = g_strdup (space);
  return g_file_new_for_uri (uri);
}

/* A line that is no address is passed over, and so is one for a folder that is there already. */
GPtrArray *
banyan_bookmarks_parse (const char *text, gsize length)
{
  GPtrArray *list = g_ptr_array_new_with_free_func (bookmark_free);
  const char *end = text + length;

  for (const char *line = text; line < end;)
    {
      const char *stop = memchr (line, '\n', (gsize) (end - line));
      gsize size = (gsize) ((stop != NULL ? stop : end) - line);
      char *label = NULL;
      GFile *file = line_file (line, size, &label);
      BanyanBookmark *bookmark;
      gboolean known = FALSE;

      line += size + 1;
      if (file == NULL)
        continue;
      bookmark = g_new0 (BanyanBookmark, 1);
      bookmark->file = file;
      bookmark->label = label;
      for (guint i = 0; i < list->len; i++)
        known = known || g_file_equal (((BanyanBookmark *) list->pdata[i])->file, bookmark->file);
      if (known)
        bookmark_free (bookmark);
      else
        g_ptr_array_add (list, bookmark);
    }
  return list;
}

static void
add_line (GString *text, const char *line, gsize size)
{
  if (text->len > 0 && text->str[text->len - 1] != '\n')
    g_string_append_c (text, '\n');
  g_string_append_len (text, line, (gssize) size);
}

/* TEXT with what the user asks for done to it; NULL: there is nothing to do. A folder that is there already
 * and is not to be put before another one stays where it is; one that is moved takes its label along, and of
 * several lines for it the first counts. */
GBytes *
banyan_bookmarks_edit (const char *text, gsize length, BanyanBookmarkEdit how, GFile *file, GFile *before)
{
  g_autoptr (GString) result = g_string_sized_new (length + 64);
  g_autoptr (GString) mine = g_string_new (NULL); /* its line, with its end */
  const char *end = text + length;
  gsize place = G_MAXSIZE; /* in RESULT */

  for (const char *line = text; line < end;)
    {
      const char *stop = memchr (line, '\n', (gsize) (end - line));
      gsize size = (gsize) ((stop != NULL ? stop + 1 : end) - line);
      g_autoptr (GFile) its = line_file (line, stop != NULL ? size - 1 : size, NULL);

      if (its != NULL && g_file_equal (its, file))
        {
          if (mine->len == 0)
            g_string_append_len (mine, line, (gssize) size);
          if (how == BANYAN_BOOKMARK_PUT && (before == NULL || g_file_equal (before, file)))
            return NULL;
        }
      else
        {
          if (its != NULL && before != NULL && place == G_MAXSIZE && g_file_equal (its, before))
            place = result->len;
          add_line (result, line, size);
        }
      line += size;
    }
  if (how != BANYAN_BOOKMARK_REMOVE)
    {
      if (mine->len == 0)
        {
          g_autofree char *uri = g_file_get_uri (file);

          g_string_append (mine, uri);
        }
      if (mine->str[mine->len - 1] != '\n')
        g_string_append_c (mine, '\n');
      if (place != G_MAXSIZE)
        g_string_insert_len (result, (gssize) place, mine->str, (gssize) mine->len);
      else
        add_line (result, mine->str, mine->len);
    }
  if (result->len == length && memcmp (result->str, text, length) == 0)
    return NULL;
  return g_string_free_to_bytes (g_steal_pointer (&result));
}

/* PATH, taken, with its folder as it really is: a ".." after a link is not the folder before that link, and GFile
 * would take it for that. */
static char *
in_real_folder (char *path)
{
  g_autofree char *mine = path;
  g_autofree char *dir = g_path_get_dirname (path);
  g_autofree char *base = g_path_get_basename (path);
  char *real = realpath (dir, NULL), *result;

  if (real == NULL)
    return g_steal_pointer (&mine);
  result = g_build_filename (real, base, NULL);
  free (real);
  return result;
}

/* The files a link at PATH leads to, by way of others too: PATH, what it leads to, and so on to the one that is
 * no link, whether that is there or not. */
static GPtrArray *
follow_links (const char *path)
{
  GPtrArray *way = g_ptr_array_new_with_free_func (g_free);

  g_ptr_array_add (way, in_real_folder (g_strdup (path)));
  while (way->len < 40)
    {
      const char *at = way->pdata[way->len - 1];
      g_autofree char *target = g_file_read_link (at, NULL);
      g_autofree char *dir = g_path_get_dirname (at);

      if (target == NULL)
        break;
      g_ptr_array_add (way, in_real_folder (g_path_is_absolute (target) ? g_steal_pointer (&target)
                                                                        : g_build_filename (dir, target, NULL)));
    }
  return way;
}

static void
reading_free (gpointer data)
{
  Reading *reading = data;

  g_clear_pointer (&reading->text, g_bytes_unref);
  g_strfreev (reading->watched);
  g_clear_pointer (&reading->monitors, g_ptr_array_unref);
  g_free (reading);
}

static void
stop_watching (BanyanBookmarks *self)
{
  for (guint i = 0; self->monitors != NULL && i < self->monitors->len; i++)
    {
      g_signal_handlers_disconnect_by_data (self->monitors->pdata[i], self);
      g_file_monitor_cancel (self->monitors->pdata[i]);
    }
  g_clear_pointer (&self->monitors, g_ptr_array_unref);
  g_clear_pointer (&self->watched, g_strfreev);
}

/* What the file holds, to be freed; NULL: there is none, or it cannot be read, which is an ERROR then. */
static GBytes *
read_file (const char *path, GError **error)
{
  g_autoptr (GError) failure = NULL;
  char *text;
  gsize length;
  GStatBuf info;

  /* Anything else than a file might never come to its end, and is not to be replaced by one. */
  if (g_lstat (path, &info) == 0 && !S_ISREG (info.st_mode))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_REGULAR_FILE, "it is not a regular file");
      return NULL;
    }
  /* By the very path it is looked at and replaced by, which a GFile might not be. */
  if (g_file_get_contents (path, &text, &length, &failure))
    return g_bytes_new_take (text, length);
  if (!g_error_matches (failure, G_FILE_ERROR, G_FILE_ERROR_NOENT))
    g_propagate_error (error, g_steal_pointer (&failure));
  return NULL;
}

static void
file_changed (BanyanBookmarks *self)
{
  banyan_bookmarks_refresh (self);
}

static void
reading_done (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanBookmarks *self = BANYAN_BOOKMARKS (source);
  Reading *reading = g_task_get_task_data (G_TASK (result));

  self->reading = FALSE;
  if (reading->monitors != NULL)
    {
      stop_watching (self);
      self->monitors = g_steal_pointer (&reading->monitors);
      self->watched = g_steal_pointer (&reading->watched);
      for (guint i = 0; i < self->monitors->len; i++)
        g_signal_connect_swapped (self->monitors->pdata[i], "changed", G_CALLBACK (file_changed), self);
      /* It may have changed before anybody listened. */
      self->again = TRUE;
    }
  if (self->text == NULL || !g_bytes_equal (reading->text, self->text))
    {
      g_clear_pointer (&self->text, g_bytes_unref);
      self->text = g_steal_pointer (&reading->text);
      g_ptr_array_unref (self->list);
      self->list = banyan_bookmarks_parse (g_bytes_get_data (self->text, NULL), g_bytes_get_size (self->text));
      g_signal_emit (self, signals[CHANGED], 0);
    }
  if (self->again)
    banyan_bookmarks_refresh (self);
}

/* Another program writes the file a link leads to, not the link: each on the WAY there is watched. */
static void
watch_way (Reading *reading, GPtrArray *way)
{
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
  g_auto (GStrv) names = NULL;

  for (guint i = 0; i < way->len; i++)
    {
      g_autofree char *dir = g_path_get_dirname (way->pdata[i]);

      /* GLib would look every few seconds whether a folder that is not there has come. */
      if (g_file_test (dir, G_FILE_TEST_IS_DIR))
        g_strv_builder_add (builder, way->pdata[i]);
    }
  names = g_strv_builder_end (builder);
  if (g_strv_equal ((const char *const *) names, (const char *const *) reading->watched))
    return;
  g_strfreev (reading->watched);
  reading->watched = g_steal_pointer (&names);
  reading->monitors = g_ptr_array_new_with_free_func (g_object_unref);
  for (char **name = reading->watched; *name != NULL; name++)
    {
      g_autoptr (GFile) file = g_file_new_for_path (*name);
      GFileMonitor *monitor = g_file_monitor_file (file, G_FILE_MONITOR_NONE, NULL, NULL);

      if (monitor != NULL)
        g_ptr_array_add (reading->monitors, monitor);
    }
}

static void
reading_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Reading *reading = data;
  g_autoptr (GPtrArray) way = follow_links (g_object_get_data (G_OBJECT (task), "path"));

  watch_way (reading, way);
  /* One that cannot be read is no bookmarks at all. */
  reading->text = read_file (way->pdata[way->len - 1], NULL);
  if (reading->text == NULL)
    reading->text = g_bytes_new (NULL, 0);
  g_task_return_boolean (task, TRUE);
}

/* Reads the file once more; it is told of only when it is another. */
void
banyan_bookmarks_refresh (BanyanBookmarks *self)
{
  g_autoptr (GTask) task = NULL;
  Reading *reading;

  g_return_if_fail (BANYAN_IS_BOOKMARKS (self));

  self->wanted = TRUE;
  self->again = self->reading;
  if (self->reading)
    return;
  self->reading = TRUE;
  task = g_task_new (self, NULL, reading_done, NULL);
  reading = g_new0 (Reading, 1);
  reading->watched = self->watched != NULL ? g_strdupv (self->watched) : g_new0 (char *, 1);
  g_task_set_task_data (task, reading, reading_free);
  g_object_set_data_full (G_OBJECT (task), "path", g_strdup (self->path), g_free);
  g_task_run_in_thread (task, reading_thread);
}

static void
edit_free (gpointer data)
{
  Edit *edit = data;

  g_free (edit->path);
  g_object_unref (edit->file);
  g_clear_object (&edit->before);
  g_free (edit);
}

/* Why the last call failed, and that it did. */
static gboolean
failed_with (GError **error, int number)
{
  g_set_error_literal (error, G_IO_ERROR, g_io_error_from_errno (number), g_strerror (number));
  return FALSE;
}

/* The file may be replaced: it holds OLD (NULL: there is none) and has no second name, which would go on with
 * what it held. Of another program that has written meanwhile it says G_IO_ERROR_WRONG_ETAG. */
static gboolean
is_still (const char *path, GBytes *old, GError **error)
{
  g_autoptr (GError) failure = NULL;
  g_autoptr (GBytes) now = read_file (path, &failure);
  GStatBuf info;

  if (failure != NULL)
    {
      g_propagate_error (error, g_steal_pointer (&failure));
      return FALSE;
    }
  if ((now == NULL) != (old == NULL) || (now != NULL && !g_bytes_equal (now, old)))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_WRONG_ETAG, "another program is writing them");
      return FALSE;
    }
  if (now != NULL && g_lstat (path, &info) == 0 && info.st_nlink > 1)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "the file has a second name (a hard link)");
      return FALSE;
    }
  return TRUE;
}

static gboolean
write_all (int fd, GBytes *text)
{
  gsize left;
  const char *at = g_bytes_get_data (text, &left);

  while (left > 0)
    {
      ssize_t n = write (fd, at, left);

      if (n < 0 && errno == EINTR)
        continue;
      if (n < 0)
        return FALSE;
      at += n;
      left -= (gsize) n;
    }
  return TRUE;
}

/* Puts TEXT in the place of the file, which holds OLD (NULL: there is none). It is written beside it and is
 * whole on the disk before it takes its place, for the same owner and with the same permissions.
 *
 * Not by g_file_replace(): that writes over the file when it has a second name or its folder is closed, and
 * looks whether another program has written it long before it takes its place. Here that is looked at last;
 * without a lock that all programs know, what is written in the very moment between the two is still lost. */
static gboolean
replace_file (const char *path, GBytes *old, GBytes *text, GError **error)
{
  g_autofree char *dir = g_path_get_dirname (path);
  g_autofree char *beside = g_build_filename (dir, ".bookmarks.XXXXXX", NULL);
  GStatBuf info = { 0 };
  gboolean done;
  int fd;

  /* One the user has closed stays as it is, though its folder would let it be replaced. */
  if (old != NULL && (g_access (path, W_OK) != 0 || g_stat (path, &info) != 0))
    return failed_with (error, errno);
  fd = g_mkstemp_full (beside, O_WRONLY | O_CLOEXEC, old != NULL ? 0600 : 0666);
  if (fd < 0)
    return failed_with (error, errno);
  done = (old == NULL || (fchown (fd, info.st_uid, info.st_gid) == 0 && fchmod (fd, info.st_mode & 07777) == 0))
         && write_all (fd, text) && fsync (fd) == 0;
  if (!done)
    failed_with (error, errno);
  if (close (fd) != 0 && done)
    done = failed_with (error, errno);
  done = done && is_still (path, old, error);
  if (done && rename (beside, path) != 0)
    done = failed_with (error, errno);
  if (!done)
    unlink (beside);
  return done;
}

/* TRUE: done, or nothing to do. */
static gboolean
edit_once (const Edit *edit, const char *path, GError **error)
{
  g_autoptr (GError) failure = NULL;
  g_autoptr (GBytes) old = read_file (path, &failure);
  g_autoptr (GBytes) result = NULL;
  gsize length = 0;
  const char *text = old != NULL ? g_bytes_get_data (old, &length) : NULL;

  /* One that is there and cannot be read must not be taken for an empty one. */
  if (failure != NULL)
    {
      g_propagate_error (error, g_steal_pointer (&failure));
      return FALSE;
    }
  result = banyan_bookmarks_edit (text != NULL ? text : "", length, edit->how, edit->file, edit->before);
  return result == NULL || replace_file (path, old, result, error);
}

static void
edit_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  const Edit *edit = data;
  /* What a link leads to is replaced: the link stays. */
  g_autoptr (GPtrArray) way = follow_links (edit->path);
  const char *path = way->pdata[way->len - 1];
  g_autofree char *dir = g_path_get_dirname (path);
  g_autoptr (GError) error = NULL;

  if (edit->how != BANYAN_BOOKMARK_REMOVE && g_mkdir_with_parents (dir, 0700) != 0)
    {
      failed_with (&error, errno);
      g_task_return_error (task, g_steal_pointer (&error));
      return;
    }
  for (int i = 0; i < TRIES; i++)
    {
      g_clear_error (&error);
      if (edit_once (edit, path, &error))
        {
          g_task_return_boolean (task, TRUE);
          return;
        }
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WRONG_ETAG))
        break;
    }
  g_task_return_error (task, g_steal_pointer (&error));
}

static void edit_next (BanyanBookmarks *self);

static void
edit_done (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanBookmarks *self = BANYAN_BOOKMARKS (source);
  g_autoptr (GError) error = NULL;

  g_queue_pop_head (&self->edits);
  if (!g_task_propagate_boolean (G_TASK (result), &error))
    {
      g_autofree char *text = g_strdup_printf ("Cannot change the favorites: %s", error->message);

      g_signal_emit (self, signals[FAILED], 0, text);
    }
  edit_next (self);
  if (self->wanted)
    banyan_bookmarks_refresh (self);
}

static void
edit_next (BanyanBookmarks *self)
{
  Edit *edit = g_queue_peek_head (&self->edits);
  g_autoptr (GTask) task = NULL;

  if (edit == NULL)
    return;
  task = g_task_new (self, NULL, edit_done, NULL);
  g_task_set_task_data (task, edit, edit_free);
  g_task_run_in_thread (task, edit_thread);
}

static void
edit_add (BanyanBookmarks *self, BanyanBookmarkEdit how, GFile *file, GFile *before)
{
  Edit *edit = g_new0 (Edit, 1);

  edit->path = g_strdup (self->path);
  edit->how = how;
  edit->file = g_object_ref (file);
  edit->before = before != NULL ? g_object_ref (before) : NULL;
  g_queue_push_tail (&self->edits, edit);
  if (g_queue_get_length (&self->edits) == 1)
    edit_next (self);
}

/* FILE is a bookmark from now on, the last one; where it is, when it is one. */
void
banyan_bookmarks_add (BanyanBookmarks *self, GFile *file)
{
  g_return_if_fail (BANYAN_IS_BOOKMARKS (self));

  edit_add (self, BANYAN_BOOKMARK_PUT, file, NULL);
}

/* The bookmark FILE, which is made if there is none, stands before BEFORE; NULL: it is the last. */
void
banyan_bookmarks_move (BanyanBookmarks *self, GFile *file, GFile *before)
{
  g_return_if_fail (BANYAN_IS_BOOKMARKS (self));

  edit_add (self, before != NULL ? BANYAN_BOOKMARK_PUT : BANYAN_BOOKMARK_LAST, file, before);
}

void
banyan_bookmarks_remove (BanyanBookmarks *self, GFile *file)
{
  g_return_if_fail (BANYAN_IS_BOOKMARKS (self));

  edit_add (self, BANYAN_BOOKMARK_REMOVE, file, NULL);
}

/* The program ends: what the user asked for last is written before that. */
void
banyan_bookmarks_finish (BanyanBookmarks *self)
{
  gint64 end = g_get_monotonic_time () + FINISH_USEC;

  g_return_if_fail (BANYAN_IS_BOOKMARKS (self));

  while (!g_queue_is_empty (&self->edits) && g_get_monotonic_time () < end)
    if (!g_main_context_iteration (NULL, FALSE))
      g_usleep (1000);
}

/* The list, which belongs to SELF and is good until the next "changed": BanyanBookmark. */
GPtrArray *
banyan_bookmarks_get (BanyanBookmarks *self)
{
  g_return_val_if_fail (BANYAN_IS_BOOKMARKS (self), NULL);

  return self->list;
}

/* The file has been read, or found not to be there: an empty list is one. */
gboolean
banyan_bookmarks_known (BanyanBookmarks *self)
{
  g_return_val_if_fail (BANYAN_IS_BOOKMARKS (self), FALSE);

  return self->text != NULL;
}

static void
banyan_bookmarks_dispose (GObject *object)
{
  BanyanBookmarks *self = BANYAN_BOOKMARKS (object);

  stop_watching (self);
  G_OBJECT_CLASS (banyan_bookmarks_parent_class)->dispose (object);
}

static void
banyan_bookmarks_finalize (GObject *object)
{
  BanyanBookmarks *self = BANYAN_BOOKMARKS (object);

  g_free (self->path);
  g_ptr_array_unref (self->list);
  g_clear_pointer (&self->text, g_bytes_unref);
  g_queue_clear_full (&self->edits, edit_free);
  G_OBJECT_CLASS (banyan_bookmarks_parent_class)->finalize (object);
}

static void
banyan_bookmarks_class_init (BanyanBookmarksClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_bookmarks_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_bookmarks_finalize;
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_BOOKMARKS, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
  signals[FAILED] = g_signal_new ("failed", BANYAN_TYPE_BOOKMARKS, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                  G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
banyan_bookmarks_init (BanyanBookmarks *self)
{
  self->list = g_ptr_array_new_with_free_func (bookmark_free);
  g_queue_init (&self->edits);
}

/* PATH is the file; NULL: the one of the user. It is read with the first banyan_bookmarks_refresh(). */
BanyanBookmarks *
banyan_bookmarks_new (const char *path)
{
  BanyanBookmarks *self = g_object_new (BANYAN_TYPE_BOOKMARKS, NULL);

  self->path = path != NULL ? g_strdup (path) : g_build_filename (g_get_user_config_dir (), "gtk-3.0", "bookmarks", NULL);
  return self;
}
