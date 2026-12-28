/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The text in a file, in UTF-8, as far as BANYAN_TEXT_MOST_BYTES go: to the last whole line of them where there is more. Read in a thread.
 *
 * A line is laid out as a whole, in the main thread, and what that takes grows faster than the line does: with letters that go to the left
 * among others that go to the right, a line of 200 kB takes 13 seconds. So of each line there are BANYAN_TEXT_MOST_OF_LINE at most.
 */
#include "banyan-text.h"

#include <string.h>

/* So much tells whether it is a text, before all of a film is read for one. */
#define FIRST_BYTES 4096

typedef struct
{
  char *text;
  gsize length;
  gboolean more;
  gboolean cut; /* some lines are longer */
} Text;

static void
text_free (gpointer data)
{
  g_free (((Text *) data)->text);
  g_free (data);
}

/* BYTES are UTF-8, but that the last letter may be there by half when they are CUT; END: of the whole letters. */
static gboolean
is_text (const char *bytes, gsize length, gboolean cut, const char **end)
{
  return g_utf8_validate_len (bytes, length, end) || (cut && length - (gsize) (*end - bytes) < 4 && memchr (*end, '\0', length - (gsize) (*end - bytes)) == NULL);
}

/* Of the LENGTH bytes at BYTES, no line longer than BANYAN_TEXT_MOST_OF_LINE; NULL: there is none. */
static GString *
cut_lines (const char *bytes, gsize length)
{
  const char *end = bytes + length, *done = bytes;
  GString *text = NULL;

  for (const char *line = bytes; line < end;)
    {
      const char *its_end = line;

      while (its_end < end && *its_end != '\n' && *its_end != '\r')
        its_end++;
      if (its_end - line > BANYAN_TEXT_MOST_OF_LINE)
        {
          const char *last = line + BANYAN_TEXT_MOST_OF_LINE;

          /* Between two letters. */
          while (((guchar) *last & 0xc0) == 0x80)
            last--;
          if (text == NULL)
            text = g_string_new (NULL);
          g_string_append_len (text, done, last - done);
          g_string_append (text, "\xe2\x80\xa6");
          done = its_end;
        }
      line = its_end + 1;
    }
  if (text != NULL)
    g_string_append_len (text, done, end - done);
  return text;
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
  GString *cut;
  Text *text;

  if (stream != NULL)
    {
      /* One more than is shown tells whether there is more. */
      bytes = g_malloc (BANYAN_TEXT_MOST_BYTES + 1);
      g_input_stream_read_all (G_INPUT_STREAM (stream), bytes, FIRST_BYTES, &length, cancellable, &error);
      if (error == NULL && length == FIRST_BYTES && is_text (bytes, length, TRUE, &end))
        {
          g_input_stream_read_all (G_INPUT_STREAM (stream), bytes + FIRST_BYTES, BANYAN_TEXT_MOST_BYTES + 1 - FIRST_BYTES, &length, cancellable, &error);
          length += FIRST_BYTES;
        }
    }
  if (error != NULL)
    {
      g_task_return_error (task, g_steal_pointer (&error));
      return;
    }
  more = length > BANYAN_TEXT_MOST_BYTES;
  length = MIN (length, BANYAN_TEXT_MOST_BYTES);
  if (!is_text (bytes, length, more, &end))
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
  cut = cut_lines (bytes + begins, length - begins);
  text->cut = cut != NULL;
  text->length = cut != NULL ? cut->len : length - begins;
  text->text = cut != NULL ? g_string_free (cut, FALSE) : g_strndup (bytes + begins, text->length);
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

/* The text, LENGTH bytes of it; MORE: there is more in the file; CUT: and in some of the lines. */
char *
banyan_text_load_finish (GAsyncResult *result, gsize *length, gboolean *more, gboolean *cut, GError **error)
{
  Text *text = g_task_propagate_pointer (G_TASK (result), error);
  char *its;

  if (text == NULL)
    return NULL;
  its = g_steal_pointer (&text->text);
  *length = text->length;
  *more = text->more;
  *cut = text->cut;
  text_free (text);
  return its;
}
