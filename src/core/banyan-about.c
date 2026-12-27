/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the preview pane tells of what is selected: asked of the disk in a thread, for whatever is selected now. Of the
 * questions asked before only the last one is answered.
 *
 * A disk that does not answer holds its thread, never the window. There are AT_ONCE of them at most: when all of them
 * wait, the last question is asked once one is back.
 *
 * Of a text the first TEXT_BYTES are read: it is the one thing Banyan looks into itself.
 *
 * Of a folder the names in it are read and no more, MOST_INSIDE of them; its size would take the whole tree below it.
 */
#include "banyan-about.h"
#include "banyan-reader.h"

#include <string.h>

#define AT_ONCE 4
#ifndef MOST_INSIDE /* tests make no such folders */
#define MOST_INSIDE 10000
#endif
/* Of a text: what is read, and what is told of that. */
#define TEXT_BYTES 4096
#define TEXT_LINES 16
#define TEXT_LINE_LETTERS 160

typedef struct
{
  BanyanAsker *asker; /* of the main thread alone; NULL: gone */
  GPtrArray *files;
  gboolean show_hidden;
  GCancellable *cancellable;
  BanyanAbout about;
} Question;

struct _BanyanAsker
{
  BanyanAboutFunc func;
  gpointer data;
  GPtrArray *asked;  /* Question, each until its thread is back */
  Question *last;    /* the one whose answer is wanted; NULL: none */
  Question *waits;   /* the last one, while all threads are taken; NULL: it was asked */
};

static void
question_free (gpointer data)
{
  Question *question = data;

  g_ptr_array_unref (question->files);
  g_object_unref (question->cancellable);
  g_clear_error (&question->about.error);
  g_clear_object (&question->about.details.icon);
  g_free (question->about.target);
  g_free (question->about.text);
  g_ptr_array_unref (question->about.pictures);
  g_array_unref (question->about.stamps);
  g_free (question);
}

static gboolean
may_be_picture (const char *name)
{
  const char *type = banyan_type_of_name (name, BANYAN_KIND_FILE);

  return g_str_has_prefix (type, "image/") || g_str_has_prefix (type, "video/") || g_str_equal (type, "application/pdf");
}

static void
add_picture (BanyanAbout *about, GFile *file, GFileInfo *info)
{
  BanyanDetails details = { 0 };
  BanyanStamp stamp;

  if (!banyan_details_from_info (&details, info))
    return;
  g_object_unref (details.icon);
  stamp = banyan_details_get_stamp (&details);
  g_ptr_array_add (about->pictures, g_object_ref (file));
  g_array_append_val (about->stamps, stamp);
}

typedef struct
{
  char *name;
  char *key;
} Named;

static void
named_clear (gpointer data)
{
  g_free (((Named *) data)->name);
  g_free (((Named *) data)->key);
}

static int
compare_named (gconstpointer a, gconstpointer b)
{
  return strcmp (((const Named *) a)->key, ((const Named *) b)->key);
}

/* How many files are in DIR, and which pictures come first. */
static void
look_inside (Question *question, GFile *dir)
{
  BanyanAbout *about = &question->about;
  g_autoptr (GArray) named = g_array_new (FALSE, FALSE, sizeof (Named));
  g_autoptr (GFileEnumerator) files = NULL;

  g_array_set_clear_func (named, named_clear);
  files = g_file_enumerate_children (dir, G_FILE_ATTRIBUTE_STANDARD_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE,
                                     G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, question->cancellable, &about->error);
  while (files != NULL)
    {
      g_autoptr (GFileInfo) info = g_file_enumerator_next_file (files, question->cancellable, NULL);
      const char *name = info != NULL ? g_file_info_get_attribute_byte_string (info, G_FILE_ATTRIBUTE_STANDARD_NAME) : NULL;

      if (name == NULL)
        break;
      if (!question->show_hidden && banyan_name_is_hidden (name))
        continue;
      if (about->n_inside == MOST_INSIDE)
        {
          about->more_inside = TRUE;
          break;
        }
      about->n_inside++;
      if (g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) == G_FILE_TYPE_REGULAR && may_be_picture (name))
        {
          g_autofree char *display_name = g_filename_display_name (name);
          Named its = { g_strdup (name), g_utf8_collate_key_for_filename (display_name, -1) };

          g_array_append_val (named, its);
        }
    }
  g_array_sort (named, compare_named);
  for (guint i = 0; i < MIN (named->len, BANYAN_ABOUT_PICTURES); i++)
    {
      g_autoptr (GFile) file = g_file_get_child (dir, g_array_index (named, Named, i).name);
      g_autoptr (GFileInfo) info = g_file_query_info (file, BANYAN_DETAILS, G_FILE_QUERY_INFO_NONE, question->cancellable, NULL);

      add_picture (about, file, info);
    }
}

/* The first lines of what is in DATA, without what is no letter; NULL: that is no text in UTF-8. CUT: there is more of it,
 * and the last letter may be only half there. */
static char *
text_begins (const char *data, gsize length, gboolean cut)
{
  g_autoptr (GString) text = g_string_new (NULL);
  const char *end, *at = data;
  guint lines = 0, letters = 0;

  if (!g_utf8_validate_len (data, length, &end) && !(cut && length - (gsize) (end - data) < 4 && memchr (end, '\0', length - (gsize) (end - data)) == NULL))
    return NULL;
  for (; at < end && lines < TEXT_LINES; at = g_utf8_next_char (at))
    {
      gunichar letter = g_utf8_get_char (at);

      if (letter == '\n')
        {
          g_string_append_c (text, '\n');
          lines++;
          letters = 0;
        }
      else if (letters < TEXT_LINE_LETTERS && letter != 0xfeff && (letter == '\t' || !g_unichar_iscntrl (letter)))
        {
          g_string_append_unichar (text, letter);
          letters++;
        }
    }
  /* Nothing to be seen is nothing to be shown. */
  if (strspn (text->str, " \t\n") == text->len)
    return NULL;
  return g_string_free (g_steal_pointer (&text), FALSE);
}

static void
look_into_text (Question *question, GFile *file)
{
  g_autoptr (GFileInputStream) stream = g_file_read (file, question->cancellable, NULL);
  char data[TEXT_BYTES];
  gsize length = 0;

  if (stream != NULL
      && g_input_stream_read_all (G_INPUT_STREAM (stream), data, sizeof data, &length, question->cancellable, NULL))
    question->about.text = text_begins (data, length, length == sizeof data);
}

static void
look_at_one (Question *question, GFile *file)
{
  BanyanAbout *about = &question->about;
  g_autoptr (GFileInfo) itself
      = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK "," G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET,
                           G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, question->cancellable, NULL);
  g_autoptr (GFileInfo) info = NULL;
  g_autofree char *name = g_file_get_basename (file);

  if (itself != NULL && g_file_info_get_attribute_boolean (itself, G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK))
    about->target = g_filename_display_name (g_file_info_get_attribute_byte_string (itself, G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET));
  info = g_file_query_info (file, BANYAN_DETAILS "," G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NONE, question->cancellable,
                            &about->error);
  if (info == NULL)
    return;
  banyan_details_from_info (&about->details, info);
  /* Followed as it was, it is still a link. */
  about->is_broken = g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) == G_FILE_TYPE_SYMBOLIC_LINK;
  if (about->is_broken)
    return;
  about->is_folder = g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) == G_FILE_TYPE_DIRECTORY;
  if (about->is_folder)
    {
      about->n_folders = 1;
      look_inside (question, file);
      return;
    }
  about->bytes = (guint64) MAX (0, about->details.size);
  /* Whether anybody makes a thumbnail of it, who makes them knows. */
  if (about->details.size > 0 && g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) == G_FILE_TYPE_REGULAR
      && g_content_type_is_a (g_file_info_get_attribute_string (info, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE), "text/plain"))
    look_into_text (question, file);
  if (about->text == NULL && about->details.size > 0 && name != NULL && !g_str_has_prefix (banyan_type_of_name (name, BANYAN_KIND_FILE), "text/"))
    add_picture (about, file, info);
}

static void
question_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Question *question = data;
  BanyanAbout *about = &question->about;

  about->n_files = question->files->len;
  if (question->files->len == 1)
    look_at_one (question, question->files->pdata[0]);
  else
    for (guint i = 0; i < question->files->len && !g_cancellable_is_cancelled (question->cancellable); i++)
      {
        GFile *file = question->files->pdata[i];
        g_autoptr (GFileInfo) info = g_file_query_info (file, BANYAN_DETAILS "," G_FILE_ATTRIBUTE_STANDARD_TYPE,
                                                        G_FILE_QUERY_INFO_NONE, question->cancellable, NULL);

        if (info == NULL)
          continue;
        if (g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) == G_FILE_TYPE_DIRECTORY)
          about->n_folders++;
        else
          about->bytes += g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_STANDARD_SIZE);
        if (about->pictures->len < BANYAN_ABOUT_PICTURES)
          {
            g_autofree char *name = g_file_get_basename (file);

            if (may_be_picture (name))
              add_picture (about, file, info);
          }
      }
  g_task_return_boolean (task, TRUE);
}

static void asker_start (BanyanAsker *self, Question *question);

static void
answered (GObject *source, GAsyncResult *result, gpointer data)
{
  Question *question = data;
  BanyanAsker *self = question->asker;

  if (self == NULL)
    {
      question_free (question);
      return;
    }
  g_ptr_array_remove_fast (self->asked, question);
  if (self->waits != NULL)
    asker_start (self, g_steal_pointer (&self->waits));
  if (question == self->last)
    {
      self->last = NULL;
      /* It may ask again, or free the one who asks. */
      self->func (&question->about, self->data);
    }
  question_free (question);
}

static void
asker_start (BanyanAsker *self, Question *question)
{
  g_autoptr (GTask) task = NULL;

  if (self->asked->len >= AT_ONCE)
    {
      self->waits = question;
      return;
    }
  g_ptr_array_add (self->asked, question);
  task = g_task_new (NULL, NULL, answered, question);
  g_task_set_task_data (task, question, NULL);
  g_task_run_in_thread (task, question_thread);
}

/* What is asked by now is not wanted any more. */
void
banyan_asker_stop (BanyanAsker *self)
{
  if (self->last != NULL)
    g_cancellable_cancel (self->last->cancellable);
  g_clear_pointer (&self->waits, question_free);
  self->last = NULL;
}

/* Asks about FILES (GFile), one or more; the answer comes later, and none to any question before. SHOW_HIDDEN: hidden files
 * count in a folder. */
void
banyan_asker_ask (BanyanAsker *self, GPtrArray *files, gboolean show_hidden)
{
  Question *question = g_new0 (Question, 1);

  banyan_asker_stop (self);
  question->asker = self;
  question->files = g_ptr_array_ref (files);
  question->show_hidden = show_hidden;
  question->cancellable = g_cancellable_new ();
  question->about.pictures = g_ptr_array_new_with_free_func (g_object_unref);
  question->about.stamps = g_array_new (FALSE, FALSE, sizeof (BanyanStamp));
  self->last = question;
  asker_start (self, question);
}

BanyanAsker *
banyan_asker_new (BanyanAboutFunc func, gpointer data)
{
  BanyanAsker *self = g_new0 (BanyanAsker, 1);

  self->func = func;
  self->data = data;
  self->asked = g_ptr_array_new ();
  return self;
}

void
banyan_asker_free (BanyanAsker *self)
{
  banyan_asker_stop (self);
  for (guint i = 0; i < self->asked->len; i++)
    ((Question *) self->asked->pdata[i])->asker = NULL;
  g_ptr_array_unref (self->asked);
  g_free (self);
}
