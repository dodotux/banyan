/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The text in a file, in UTF-8, as far as BANYAN_TEXT_MOST_BYTES go: to the last whole line of them where there is more. Read in a thread.
 */
#include "banyan-text.h"

#include <string.h>

typedef struct
{
  char *text;
  gsize length;
  gboolean more;
} Text;

static void
text_free (gpointer data)
{
  g_free (((Text *) data)->text);
  g_free (data);
}

static void
text_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GFileInputStream) stream = g_file_read (data, cancellable, &error);
  g_autofree char *bytes = NULL;
  gsize length = 0, begins = 0;
  const char *end;
  gboolean more;
  Text *text;

  if (stream != NULL)
    {
      /* One more than is shown tells whether there is more. */
      bytes = g_malloc (BANYAN_TEXT_MOST_BYTES + 1);
      g_input_stream_read_all (G_INPUT_STREAM (stream), bytes, BANYAN_TEXT_MOST_BYTES + 1, &length, cancellable, &error);
    }
  if (error != NULL)
    {
      g_task_return_error (task, g_steal_pointer (&error));
      return;
    }
  more = length > BANYAN_TEXT_MOST_BYTES;
  length = MIN (length, BANYAN_TEXT_MOST_BYTES);
  /* The last letter may be there by half. */
  if (!g_utf8_validate_len (bytes, length, &end) && !(more && length - (gsize) (end - bytes) < 4))
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This is no text in UTF-8");
      return;
    }
  length = (gsize) (end - bytes);
  if (more)
    {
      const char *line = g_strrstr_len (bytes, (gssize) length, "\n");

      length = line != NULL ? (gsize) (line - bytes) : length;
    }
  if (length >= 3 && memcmp (bytes, "\xef\xbb\xbf", 3) == 0)
    begins = 3;
  text = g_new (Text, 1);
  text->length = length - begins;
  text->text = g_strndup (bytes + begins, text->length);
  text->more = more;
  g_task_return_pointer (task, text, text_free);
}

void
banyan_text_load (GFile *file, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data)
{
  g_autoptr (GTask) task = g_task_new (NULL, cancellable, ready, data);

  g_task_set_task_data (task, g_object_ref (file), g_object_unref);
  g_task_run_in_thread (task, text_thread);
}

/* The text, LENGTH bytes of it; MORE: there is more in the file. */
char *
banyan_text_load_finish (GAsyncResult *result, gsize *length, gboolean *more, GError **error)
{
  Text *text = g_task_propagate_pointer (G_TASK (result), error);
  char *its;

  if (text == NULL)
    return NULL;
  its = g_steal_pointer (&text->text);
  *length = text->length;
  *more = text->more;
  text_free (text);
  return its;
}
