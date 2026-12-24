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
 * written it in between, the same is done to what that one has made of it.
 *
 * Signals: "changed", what banyan_bookmarks_get() gives is another list; "failed", with a text for the user:
 * something could not be written, and the file is what it was.
 */
#include "banyan-bookmarks.h"

#include <errno.h>
#include <string.h>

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
  GFileMonitor *monitor;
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
  char *text;
  gsize length;
  GFileMonitor *monitor; /* NULL: not asked for, or the folder of the file is not there */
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

static void
reading_free (gpointer data)
{
  Reading *reading = data;

  g_free (reading->text);
  g_clear_object (&reading->monitor);
  g_free (reading);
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
  g_autoptr (GBytes) text = NULL;

  self->reading = FALSE;
  if (reading->monitor != NULL)
    {
      self->monitor = g_steal_pointer (&reading->monitor);
      g_signal_connect_swapped (self->monitor, "changed", G_CALLBACK (file_changed), self);
      /* It may have changed before anybody listened. */
      self->again = TRUE;
    }
  text = g_bytes_new_take (g_steal_pointer (&reading->text), reading->length);
  if (self->text == NULL || !g_bytes_equal (text, self->text))
    {
      g_clear_pointer (&self->text, g_bytes_unref);
      self->text = g_steal_pointer (&text);
      g_ptr_array_unref (self->list);
      self->list = banyan_bookmarks_parse (g_bytes_get_data (self->text, NULL), g_bytes_get_size (self->text));
      g_signal_emit (self, signals[CHANGED], 0);
    }
  if (self->again)
    banyan_bookmarks_refresh (self);
}

static void
reading_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Reading *reading = data;
  const char *path = g_object_get_data (G_OBJECT (task), "path");
  g_autofree char *dir = g_path_get_dirname (path);

  /* GLib would look every few seconds whether a folder that is not there has come. */
  if (g_object_get_data (G_OBJECT (task), "watch") != NULL && g_file_test (dir, G_FILE_TEST_IS_DIR))
    {
      g_autoptr (GFile) file = g_file_new_for_path (path);

      reading->monitor = g_file_monitor_file (file, G_FILE_MONITOR_NONE, NULL, NULL);
    }
  /* One that cannot be read is no bookmarks at all. */
  if (!g_file_get_contents (path, &reading->text, &reading->length, NULL))
    reading->text = g_strdup ("");
  g_task_return_boolean (task, TRUE);
}

/* Reads the file once more; it is told of only when it is another. */
void
banyan_bookmarks_refresh (BanyanBookmarks *self)
{
  g_autoptr (GTask) task = NULL;

  g_return_if_fail (BANYAN_IS_BOOKMARKS (self));

  self->wanted = TRUE;
  self->again = self->reading;
  if (self->reading)
    return;
  self->reading = TRUE;
  task = g_task_new (self, NULL, reading_done, NULL);
  g_task_set_task_data (task, g_new0 (Reading, 1), reading_free);
  g_object_set_data_full (G_OBJECT (task), "path", g_strdup (self->path), g_free);
  if (self->monitor == NULL)
    g_object_set_data (G_OBJECT (task), "watch", self);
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

/* The file a link at PATH leads to, by way of others too, whether that is there or not: the link stays. */
static char *
behind_links (const char *path)
{
  char *at = g_strdup (path);

  for (int i = 0; i < 40; i++)
    {
      g_autofree char *target = g_file_read_link (at, NULL);
      g_autofree char *dir = NULL;
      char *next;

      if (target == NULL)
        break;
      dir = g_path_get_dirname (at);
      next = g_path_is_absolute (target) ? g_steal_pointer (&target) : g_build_filename (dir, target, NULL);
      g_free (at);
      at = next;
    }
  return at;
}

/* Puts TEXT in place of what FILE holds, or refuses when that is not what ETAG stands for any more
 * (G_IO_ERROR_WRONG_ETAG); ETAG NULL: there is no such file, or it is G_IO_ERROR_EXISTS.
 *
 * Not by g_file_replace_contents(): when the disk is full that closes what it has written so far, and closing
 * is what puts it in the place of the old file. A stream that is closed cancelled leaves that alone. */
static gboolean
write_file (GFile *file, GBytes *text, const char *etag, GError **error)
{
  g_autoptr (GFileOutputStream) stream = NULL;
  g_autoptr (GCancellable) cancelled = g_cancellable_new ();
  gsize size;
  const char *data = g_bytes_get_data (text, &size);

  if (etag != NULL)
    stream = g_file_replace (file, etag, FALSE, G_FILE_CREATE_NONE, NULL, error);
  else
    stream = g_file_create (file, G_FILE_CREATE_NONE, NULL, error);
  if (stream == NULL)
    return FALSE;
  if (g_output_stream_write_all (G_OUTPUT_STREAM (stream), data, size, NULL, NULL, error))
    {
      if (g_output_stream_close (G_OUTPUT_STREAM (stream), NULL, error))
        return TRUE;
    }
  else
    {
      g_cancellable_cancel (cancelled);
      g_output_stream_close (G_OUTPUT_STREAM (stream), cancelled, NULL);
    }
  /* A new file has no old one to go back to, and half a list would pass for the whole. */
  if (etag == NULL)
    g_file_delete (file, NULL, NULL);
  return FALSE;
}

/* TRUE: done, or nothing to do. */
static gboolean
edit_once (const Edit *edit, GFile *file, GError **error)
{
  g_autofree char *text = NULL;
  g_autofree char *etag = NULL;
  g_autoptr (GBytes) result = NULL;
  g_autoptr (GError) failure = NULL;
  gsize length = 0;
  gboolean there = g_file_load_contents (file, NULL, &text, &length, &etag, &failure);

  /* One that is there and cannot be read must not be taken for an empty one. */
  if (!there && !g_error_matches (failure, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
    {
      g_propagate_error (error, g_steal_pointer (&failure));
      return FALSE;
    }
  result = banyan_bookmarks_edit (there ? text : "", length, edit->how, edit->file, edit->before);
  if (result == NULL)
    return TRUE;
  return write_file (file, result, there ? etag : NULL, error);
}

static void
edit_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  const Edit *edit = data;
  g_autofree char *path = behind_links (edit->path);
  g_autofree char *dir = g_path_get_dirname (path);
  g_autoptr (GFile) file = g_file_new_for_path (path);
  g_autoptr (GError) error = NULL;

  if (edit->how != BANYAN_BOOKMARK_REMOVE && g_mkdir_with_parents (dir, 0700) != 0)
    {
      int number = errno;

      g_task_return_new_error (task, G_IO_ERROR, g_io_error_from_errno (number), "%s", g_strerror (number));
      return;
    }
  for (int i = 0; i < TRIES; i++)
    {
      g_clear_error (&error);
      if (edit_once (edit, file, &error))
        {
          g_task_return_boolean (task, TRUE);
          return;
        }
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WRONG_ETAG) && !g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS))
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

  if (self->monitor != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->monitor, self);
      g_file_monitor_cancel (self->monitor);
    }
  g_clear_object (&self->monitor);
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
