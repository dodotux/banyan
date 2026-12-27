/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What the user looks at: what is selected, or the folder that is open when nothing is; and its picture on a stage. It
 * follows the selection. What is in memory of a file is on the stage at once, the rest is asked of the disk (banyan-about.c),
 * once the user stays at a file: an arrow that is held down asks about the one it stops at. The picture of the file before goes
 * (banyan-stage.c).
 *
 * On a large stage the picture of the file after it, on the way the user goes, is made as well, before it is wanted.
 *
 * While nobody sees it, it keeps nothing but which files it is to follow, and asks nothing.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-subject.h"
#include "banyan-folder.h"
#include "banyan-thumbs.h"

#include <string.h>

/* The user stays: no other file was selected for so long. */
#define STAY_MSEC 120
/* More files than this are counted, and nothing is asked about them. */
#define MOST_FILES 10000
/* On a large stage the picture of a smaller file is there in a moment. Its thumbnail would fill the place, and shrink then: nobody can
 * tell by it how large the picture is. */
#define SOON_BYTES (512 * 1024)

struct _BanyanSubject
{
  const char *name; /* in the g_debug() lines */
  GSettings *settings;
  BanyanStage *stage; /* owned */
  const BanyanSubjectFuncs *funcs;
  gpointer data;

  GtkSelectionModel *selection; /* that it is to follow; NULL: none yet */
  gboolean seen;
  gboolean alone;   /* only the words: the picture is elsewhere */
  gboolean follows; /* and does, being in sight */
  BanyanAsker *asker;
  guint ask_id;
  gint64 changed; /* when the selection was changed last */
  guint position; /* of the file that was selected last, and whether the user came to it from one after it */
  gboolean backwards;
  BanyanFile *unread; /* the next one, of which nothing is known yet; NULL: none is awaited */
};

static BanyanFolder *
subject_get_folder (BanyanSubject *self)
{
  return BANYAN_FOLDER (gtk_multi_selection_get_model (GTK_MULTI_SELECTION (self->selection)));
}

/* The folder the files are in, once it follows some. */
GFile *
banyan_subject_get_dir (BanyanSubject *self)
{
  return banyan_folder_get_dir (subject_get_folder (self));
}

static void
subject_forget_unread (BanyanSubject *self)
{
  if (self->unread != NULL)
    g_signal_handlers_disconnect_by_data (self->unread, self);
  g_clear_object (&self->unread);
}

static void subject_tell_next (BanyanSubject *self, gboolean one);

static void
unread_changed (BanyanSubject *self)
{
  if (banyan_file_get_details (self->unread) != NULL)
    subject_tell_next (self, TRUE);
}

/* The file the user is likely to come to next, if there is a picture of it to be made. */
static void
subject_tell_next (BanyanSubject *self, gboolean one)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  g_autoptr (BanyanFile) file = NULL;
  g_autoptr (GFile) location = NULL;
  const BanyanDetails *details;

  subject_forget_unread (self);
  if (!banyan_stage_is_large (self->stage))
    return;
  if (one && gtk_bitset_get_size (selected) == 1)
    {
      guint n = g_list_model_get_n_items (G_LIST_MODEL (self->selection)), at = gtk_bitset_get_minimum (selected);
      /* From either end there is but one way. */
      gboolean back = at > 0 && (self->backwards || at + 1 >= n);

      file = g_list_model_get_item (G_LIST_MODEL (self->selection), back ? at - 1 : at + 1);
    }
  details = file != NULL ? banyan_file_get_details (file) : NULL;
  /* The strip has it read, in a moment. */
  if (file != NULL && details == NULL)
    {
      self->unread = g_object_ref (file);
      g_signal_connect_swapped (file, "changed", G_CALLBACK (unread_changed), self);
    }
  if (details != NULL && details->size > 0 && !banyan_file_is_folder (file)
      && g_str_has_prefix (banyan_type_of_name (banyan_file_get_name (file), banyan_file_get_kind (file)), "image/"))
    location = g_file_get_child (banyan_subject_get_dir (self), banyan_file_get_name (file));
  banyan_stage_set_next (self->stage, location, location != NULL ? banyan_details_get_stamp (details) : (BanyanStamp) { 0, 0 });
}

/* The disk has answered. */
static void
subject_told (const BanyanAbout *about, gpointer data)
{
  BanyanSubject *self = data;

  if (self->funcs->told != NULL)
    self->funcs->told (about, self->data);
  if (self->alone)
    return;
  if (about->n_files > 1)
    banyan_stage_set_pictures (self->stage, BANYAN_STAGE_STACK, about->pictures, about->stamps);
  else if (about->text != NULL)
    {
      g_autofree char *line = g_strndup (about->text, strcspn (about->text, "\n"));

      g_debug ("%s text '%s'", self->name, line);
      banyan_stage_set_text (self->stage, about->text);
    }
  else if (about->pictures->len == 0)
    banyan_stage_show_icon (self->stage);
  else
    banyan_stage_set_pictures (self->stage, about->is_folder ? BANYAN_STAGE_FOUR : BANYAN_STAGE_ONE, about->pictures, about->stamps);
  subject_tell_next (self, about->n_files == 1);
}

static gboolean
subject_ask (gpointer data)
{
  BanyanSubject *self = data;
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);
  GFile *dir = banyan_subject_get_dir (self);
  GtkBitsetIter iter;
  guint position;

  self->ask_id = 0;
  if (gtk_bitset_get_size (selected) > MOST_FILES)
    return G_SOURCE_REMOVE;
  if (gtk_bitset_iter_init_first (&iter, selected, &position))
    do
      {
        g_autoptr (BanyanFile) file = g_list_model_get_item (G_LIST_MODEL (self->selection), position);

        if (file != NULL)
          g_ptr_array_add (files, g_file_get_child (dir, banyan_file_get_name (file)));
      }
    while (gtk_bitset_iter_next (&iter, &position));
  if (files->len == 0)
    g_ptr_array_add (files, g_object_ref (dir));
  g_debug ("%s asks about %u", self->name, files->len);
  banyan_asker_ask (self->asker, files, g_settings_get_boolean (self->settings, "show-hidden"));
  return G_SOURCE_REMOVE;
}

static void
subject_ask_after (BanyanSubject *self, guint msec)
{
  g_clear_handle_id (&self->ask_id, g_source_remove);
  self->ask_id = g_timeout_add (msec, subject_ask, self);
}

/* What there may be to see of FILE beside its icon: a picture, or the text. */
static gboolean
is_worth_waiting (BanyanFile *file)
{
  const char *type = banyan_type_of_name (banyan_file_get_name (file), banyan_file_get_kind (file));

  return g_str_has_prefix (type, "image/") || g_str_has_prefix (type, "video/") || g_str_has_prefix (type, "text/");
}

/* The only file that is selected; NULL: none or several are, N of them. */
static BanyanFile *
subject_get_file (BanyanSubject *self, guint64 *n)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);

  *n = gtk_bitset_get_size (selected);
  return *n == 1 ? g_list_model_get_item (G_LIST_MODEL (self->selection), gtk_bitset_get_minimum (selected)) : NULL;
}

/* Something else is selected: what is known of it is shown, the rest is asked for. */
static void
subject_changed (BanyanSubject *self)
{
  guint64 n;
  g_autoptr (BanyanFile) file = subject_get_file (self, &n);
  g_autoptr (GIcon) icon = NULL;
  gint64 now = g_get_monotonic_time ();
  gboolean passing = now - self->changed < 3 * STAY_MSEC * 1000;
  g_autoptr (GFile) location = NULL;
  const BanyanDetails *details = NULL;
  gboolean awaits = file != NULL && is_worth_waiting (file);
  GdkTexture *picture = NULL;

  banyan_asker_stop (self->asker);
  subject_forget_unread (self);
  if (file != NULL)
    {
      g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
      guint position = gtk_bitset_get_minimum (selected);

      self->backwards = position < self->position;
      self->position = position;
      icon = banyan_file_dup_icon (file);
      location = g_file_get_child (banyan_subject_get_dir (self), banyan_file_get_name (file));
      details = banyan_file_get_details (file);
    }
  else
    icon = g_content_type_get_icon (n > 1 ? "text/plain" : "inode/directory");
  if (self->funcs->began != NULL)
    self->funcs->began (file, n, self->data);
  if (details != NULL)
    picture = banyan_stage_get_ready (self->stage, location, banyan_details_get_stamp (details));
  if (picture == NULL && details != NULL && (passing || !awaits || details->size >= SOON_BYTES || !banyan_stage_is_large (self->stage)))
    picture = banyan_thumb_peek (location, banyan_details_get_stamp (details));
  if (!self->alone)
    banyan_stage_begin (self->stage, location, icon, picture, awaits, passing);
  /* One click is answered at once; a file that is one of many the user goes through waits until this is the last. */
  subject_ask_after (self, passing ? STAY_MSEC : 0);
  self->changed = now;
}

/* The same is selected, and may be something else by now, or be called something else. */
void
banyan_subject_look_again (BanyanSubject *self)
{
  if (!self->follows)
    return;
  if (self->funcs->seen_again != NULL)
    {
      guint64 n;
      g_autoptr (BanyanFile) file = subject_get_file (self, &n);

      self->funcs->seen_again (file, n, self->data);
    }
  if (self->ask_id == 0)
    subject_ask_after (self, STAY_MSEC);
}

static void
subject_stop (BanyanSubject *self)
{
  if (!self->follows)
    return;
  self->follows = FALSE;
  g_signal_handlers_disconnect_by_data (self->selection, self);
  g_signal_handlers_disconnect_by_data (subject_get_folder (self), self);
  g_clear_handle_id (&self->ask_id, g_source_remove);
  banyan_asker_stop (self->asker);
  subject_forget_unread (self);
}

static void
subject_start (BanyanSubject *self)
{
  if (self->follows || self->selection == NULL || !self->seen)
    return;
  self->follows = TRUE;
  g_signal_connect_swapped (self->selection, "selection-changed", G_CALLBACK (subject_changed), self);
  g_signal_connect_swapped (subject_get_folder (self), "updated", G_CALLBACK (banyan_subject_look_again), self);
  subject_changed (self);
}

/* SELECTION: the files among which the user selects. */
void
banyan_subject_follow (BanyanSubject *self, GtkSelectionModel *selection)
{
  if (selection == self->selection)
    return;
  subject_stop (self);
  g_set_object (&self->selection, selection);
  /* In another folder the way begins anew. */
  self->position = 0;
  self->backwards = FALSE;
  subject_start (self);
}

/* The stage has come into sight, or gone out of it: then it keeps nothing. */
void
banyan_subject_set_seen (BanyanSubject *self, gboolean seen)
{
  self->seen = seen;
  if (seen)
    subject_start (self);
  else
    {
      subject_stop (self);
      banyan_stage_clear (self->stage);
    }
}

/* The picture is shown elsewhere, or here once more. */
void
banyan_subject_set_words_alone (BanyanSubject *self, gboolean alone)
{
  if (alone == self->alone)
    return;
  self->alone = alone;
  gtk_widget_set_visible (GTK_WIDGET (self->stage), !alone);
  if (alone)
    banyan_stage_clear (self->stage);
  else if (self->follows)
    subject_changed (self);
}

void
banyan_subject_free (BanyanSubject *self)
{
  if (self->selection != NULL)
    subject_stop (self);
  g_signal_handlers_disconnect_by_data (self->settings, self);
  banyan_asker_free (self->asker);
  g_clear_object (&self->selection);
  g_object_unref (self->settings);
  g_object_unref (self->stage);
  g_free (self);
}

/* SETTINGS are Banyan's; FUNCS are told with DATA, and outlive it, as does NAME, which the g_debug() lines begin with. */
BanyanSubject *
banyan_subject_new (const char *name, GSettings *settings, BanyanStage *stage, const BanyanSubjectFuncs *funcs, gpointer data)
{
  BanyanSubject *self = g_new0 (BanyanSubject, 1);

  self->name = name;
  self->settings = g_object_ref (settings);
  self->stage = g_object_ref (stage);
  self->funcs = funcs;
  self->data = data;
  self->asker = banyan_asker_new (subject_told, self);
  g_signal_connect_swapped (settings, "changed::thumbnails", G_CALLBACK (banyan_subject_look_again), self);
  return self;
}
