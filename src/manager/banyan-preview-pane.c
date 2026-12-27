/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The preview pane: what is selected, or the folder that is open when nothing is. The name changes with the selection,
 * and so does what is known of the file without asking: what its row says, and a picture of it that is in memory. The rest
 * is asked of the disk (banyan-about.c), once the user stays at a file: an arrow that is held down asks about the one it
 * stops at. No word about the file before is shown under the name of another, and its picture goes (banyan-stage.c).
 *
 * While it is not in sight it keeps nothing but which files it is to follow, and asks nothing.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-preview-pane.h"
#include "banyan-about.h"
#include "banyan-folder.h"
#include "banyan-stage.h"
#include "banyan-thumbs.h"
#include "banyan-view.h"
#include "banyan-words.h"

#include <string.h>

/* The user stays: no other file was selected for so long. */
#define STAY_MSEC 120
/* More files than this are counted, and nothing is asked about them. */
#define MOST_FILES 10000

typedef enum
{
  TYPE,
  INSIDE,
  FILES,
  SIZE,
  MODIFIED,
  LINK,
  N_FACTS
} Fact;

static const char *const fact_names[N_FACTS] = { "Type", "Inside", "Files", "Size", "Modified", "Link to" };

struct _BanyanPreviewPane
{
  GtkWidget parent_instance;

  GSettings *settings;
  GtkWidget *scrolled;
  GtkWidget *stage;
  GtkWidget *name;
  GtkWidget *problem; /* why nothing is known of it */
  GtkWidget *names[N_FACTS];
  GtkWidget *facts[N_FACTS];

  GtkSelectionModel *selection; /* that it is to follow; NULL: none yet */
  gboolean follows;             /* and does, being in sight */
  BanyanAsker *asker;
  guint ask_id;
  gint64 changed; /* when the selection was changed last */
};

G_DEFINE_FINAL_TYPE (BanyanPreviewPane, banyan_preview_pane, GTK_TYPE_WIDGET)

static BanyanFolder *
preview_get_folder (BanyanPreviewPane *self)
{
  return BANYAN_FOLDER (gtk_multi_selection_get_model (GTK_MULTI_SELECTION (self->selection)));
}

/* TEXT: NULL or empty, and the line is not there. */
static void
preview_say (BanyanPreviewPane *self, Fact fact, const char *text)
{
  gboolean there = text != NULL && *text != '\0';

  if (strcmp (gtk_label_get_label (GTK_LABEL (self->facts[fact])), there ? text : "") == 0)
    return;
  gtk_label_set_label (GTK_LABEL (self->facts[fact]), there ? text : "");
  gtk_widget_set_visible (self->names[fact], there);
  gtk_widget_set_visible (self->facts[fact], there);
  if (there)
    g_debug ("preview %s '%s'", fact_names[fact], text);
  else
    g_debug ("preview without %s", fact_names[fact]);
}

static void
preview_say_nothing (BanyanPreviewPane *self)
{
  for (int i = 0; i < N_FACTS; i++)
    preview_say (self, (Fact) i, NULL);
  gtk_widget_set_visible (self->problem, FALSE);
}

static char *
words_for_items (guint n, gboolean more)
{
  if (more)
    return g_strdup_printf ("more than %u items", n);
  return n == 0 ? g_strdup ("nothing") : g_strdup_printf ("%u item%s", n, n == 1 ? "" : "s");
}

static void
preview_tell_of_several (BanyanPreviewPane *self, const BanyanAbout *about)
{
  guint files = about->n_files - about->n_folders;
  g_autofree char *folders = g_strdup_printf ("%u folder%s", about->n_folders, about->n_folders == 1 ? "" : "s");
  g_autofree char *size = files > 0 ? g_format_size (about->bytes) : NULL;
  g_autofree char *text = files == 0             ? g_strdup (folders)
                          : about->n_folders > 0 ? g_strdup_printf ("%u, and %s", files, folders)
                                                 : g_strdup_printf ("%u", files);

  preview_say (self, FILES, text);
  preview_say (self, SIZE, size);
  banyan_stage_set_pictures (BANYAN_STAGE (self->stage), BANYAN_STAGE_STACK, about->pictures, about->stamps);
}

static void
preview_tell (const BanyanAbout *about, gpointer data)
{
  BanyanPreviewPane *self = data;
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autofree char *inside = NULL, *size = NULL, *modified = NULL, *target = NULL;
  gboolean known = about->details.icon != NULL;

  if (about->n_files > 1)
    {
      preview_tell_of_several (self, about);
      return;
    }
  if (about->is_folder && about->error == NULL)
    inside = words_for_items (about->n_inside, about->more_inside);
  if (known && !about->is_folder && !about->is_broken)
    size = g_format_size ((guint64) about->details.size);
  if (known && !about->is_broken)
    modified = banyan_words_for_time (about->details.modified, now);
  preview_say (self, TYPE, about->is_broken ? "Broken link" : about->details.type);
  preview_say (self, INSIDE, inside);
  preview_say (self, FILES, NULL);
  preview_say (self, SIZE, size);
  preview_say (self, MODIFIED, modified);
  target = about->target != NULL ? banyan_words_in_one (about->target) : NULL;
  preview_say (self, LINK, target);
  gtk_label_set_label (GTK_LABEL (self->problem), about->error != NULL ? about->error->message : "");
  gtk_widget_set_visible (self->problem, about->error != NULL);
  if (about->error != NULL)
    g_debug ("preview problem '%s'", about->error->message);
  if (about->text != NULL)
    {
      g_autofree char *line = g_strndup (about->text, strcspn (about->text, "\n"));

      g_debug ("preview text '%s'", line);
      banyan_stage_set_text (BANYAN_STAGE (self->stage), about->text);
      return;
    }
  if (about->pictures->len == 0)
    {
      banyan_stage_show_icon (BANYAN_STAGE (self->stage));
      return;
    }
  banyan_stage_set_pictures (BANYAN_STAGE (self->stage), about->is_folder ? BANYAN_STAGE_FOUR : BANYAN_STAGE_ONE, about->pictures,
                             about->stamps);
}

static gboolean
preview_ask (gpointer data)
{
  BanyanPreviewPane *self = data;
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);
  GFile *dir = banyan_folder_get_dir (preview_get_folder (self));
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
  g_debug ("preview asks about %u", files->len);
  banyan_asker_ask (self->asker, files, g_settings_get_boolean (self->settings, "show-hidden"));
  return G_SOURCE_REMOVE;
}

static void
preview_ask_after (BanyanPreviewPane *self, guint msec)
{
  g_clear_handle_id (&self->ask_id, g_source_remove);
  self->ask_id = g_timeout_add (msec, preview_ask, self);
}

/* What the row of FILE says of it; NULL, or nothing is known yet: no words at all. */
static void
preview_tell_at_once (BanyanPreviewPane *self, BanyanFile *file)
{
  const BanyanDetails *details = file != NULL ? banyan_file_get_details (file) : NULL;
  BanyanKind kind = file != NULL ? banyan_file_get_kind (file) : BANYAN_KIND_LINK;
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autofree char *size = NULL, *modified = NULL;
  gboolean broken = kind == BANYAN_KIND_LINK_BROKEN;

  gtk_widget_set_visible (self->problem, FALSE);
  if (details == NULL || kind == BANYAN_KIND_LINK)
    {
      preview_say_nothing (self);
      return;
    }
  if (!broken && !banyan_file_is_folder (file))
    size = g_format_size ((guint64) details->size);
  if (!broken)
    modified = banyan_words_for_time (details->modified, now);
  preview_say (self, TYPE, broken ? "Broken link" : details->type);
  /* Its line has its place already, or those below it would move. */
  preview_say (self, INSIDE, banyan_file_is_folder (file) ? "…" : NULL);
  preview_say (self, FILES, NULL);
  preview_say (self, SIZE, size);
  preview_say (self, MODIFIED, modified);
  preview_say (self, LINK, NULL);
}

/* What there may be to see of FILE beside its icon: a picture, or the text. */
static gboolean
is_worth_waiting (BanyanFile *file)
{
  const char *type = banyan_type_of_name (banyan_file_get_name (file), banyan_file_get_kind (file));

  return g_str_has_prefix (type, "image/") || g_str_has_prefix (type, "video/") || g_str_has_prefix (type, "text/");
}

/* What the only file that is selected is called, FILE; or how many are, N; or with none the folder. In one line. TRUE: that is another
 * name than before. */
static gboolean
preview_say_name (BanyanPreviewPane *self, BanyanFile *file, guint64 n)
{
  g_autofree char *name = file != NULL ? banyan_file_dup_display_name (file)
                          : n > 1      ? g_strdup_printf ("%" G_GUINT64_FORMAT " items", n)
                                       : banyan_dir_title (banyan_folder_get_dir (preview_get_folder (self)));
  g_autofree char *words = banyan_words_in_one (name);

  if (strcmp (gtk_label_get_label (GTK_LABEL (self->name)), words) == 0)
    return FALSE;
  gtk_label_set_label (GTK_LABEL (self->name), words);
  return TRUE;
}

/* The only file that is selected; NULL: none or several are, N of them. */
static BanyanFile *
preview_get_file (BanyanPreviewPane *self, guint64 *n)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);

  *n = gtk_bitset_get_size (selected);
  return *n == 1 ? g_list_model_get_item (G_LIST_MODEL (self->selection), gtk_bitset_get_minimum (selected)) : NULL;
}

/* The name of what is selected now, and what is known of it; the rest is asked for. */
static void
preview_selection_changed (BanyanPreviewPane *self)
{
  guint64 n;
  g_autoptr (BanyanFile) file = preview_get_file (self, &n);
  g_autoptr (GIcon) icon = NULL;
  gint64 now = g_get_monotonic_time ();
  gboolean passing = now - self->changed < 3 * STAY_MSEC * 1000;
  g_autoptr (GFile) location = NULL;
  const BanyanDetails *details = NULL;

  banyan_asker_stop (self->asker);
  if (file != NULL)
    {
      icon = banyan_file_dup_icon (file);
      location = g_file_get_child (banyan_folder_get_dir (preview_get_folder (self)), banyan_file_get_name (file));
      details = banyan_file_get_details (file);
    }
  else
    icon = g_content_type_get_icon (n > 1 ? "text/plain" : "inode/directory");
  preview_say_name (self, file, n);
  g_debug ("preview of '%s'", gtk_label_get_label (GTK_LABEL (self->name)));
  banyan_stage_begin (BANYAN_STAGE (self->stage), location, icon,
                      details != NULL ? banyan_thumb_peek (location, banyan_details_get_stamp (details)) : NULL, file != NULL && is_worth_waiting (file),
                      passing);
  preview_tell_at_once (self, file);
  /* One click is answered at once; a file that is one of many the user goes through waits until this is the last. */
  preview_ask_after (self, passing ? STAY_MSEC : 0);
  self->changed = now;
}

/* The same is selected, and may be something else by now, or be called something else. */
static void
preview_look_again (BanyanPreviewPane *self)
{
  if (self->follows)
    {
      guint64 n;
      g_autoptr (BanyanFile) file = preview_get_file (self, &n);

      if (preview_say_name (self, file, n))
        g_debug ("preview of '%s'", gtk_label_get_label (GTK_LABEL (self->name)));
    }
  if (self->follows && self->ask_id == 0)
    preview_ask_after (self, STAY_MSEC);
}

static void
preview_stop (BanyanPreviewPane *self)
{
  if (!self->follows)
    return;
  self->follows = FALSE;
  g_signal_handlers_disconnect_by_data (self->selection, self);
  g_signal_handlers_disconnect_by_data (preview_get_folder (self), self);
  g_clear_handle_id (&self->ask_id, g_source_remove);
  banyan_asker_stop (self->asker);
}

static void
preview_start (BanyanPreviewPane *self)
{
  if (self->follows || self->selection == NULL || !gtk_widget_get_mapped (GTK_WIDGET (self)))
    return;
  self->follows = TRUE;
  g_signal_connect_swapped (self->selection, "selection-changed", G_CALLBACK (preview_selection_changed), self);
  g_signal_connect_swapped (preview_get_folder (self), "updated", G_CALLBACK (preview_look_again), self);
  preview_selection_changed (self);
}

/* SELECTION: the files of the active column, or of the folder that is shown. */
void
banyan_preview_pane_follow (BanyanPreviewPane *self, GtkSelectionModel *selection)
{
  g_return_if_fail (BANYAN_IS_PREVIEW_PANE (self));

  if (selection == self->selection)
    return;
  preview_stop (self);
  g_set_object (&self->selection, selection);
  preview_start (self);
}

static void
banyan_preview_pane_map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_preview_pane_parent_class)->map (widget);
  preview_start (BANYAN_PREVIEW_PANE (widget));
}

static void
banyan_preview_pane_unmap (GtkWidget *widget)
{
  BanyanPreviewPane *self = BANYAN_PREVIEW_PANE (widget);

  preview_stop (self);
  banyan_stage_clear (BANYAN_STAGE (self->stage));
  preview_say_nothing (self);
  g_debug ("preview gone");
  GTK_WIDGET_CLASS (banyan_preview_pane_parent_class)->unmap (widget);
}

static void
banyan_preview_pane_dispose (GObject *object)
{
  BanyanPreviewPane *self = BANYAN_PREVIEW_PANE (object);

  if (self->selection != NULL)
    preview_stop (self);
  g_clear_pointer (&self->asker, banyan_asker_free);
  g_clear_object (&self->selection);
  g_clear_object (&self->settings);
  g_clear_pointer (&self->scrolled, gtk_widget_unparent);
  G_OBJECT_CLASS (banyan_preview_pane_parent_class)->dispose (object);
}

static void
banyan_preview_pane_class_init (BanyanPreviewPaneClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_preview_pane_dispose;
  widget_class->map = banyan_preview_pane_map;
  widget_class->unmap = banyan_preview_pane_unmap;
  gtk_widget_class_set_layout_manager_type (widget_class, GTK_TYPE_BIN_LAYOUT);
  gtk_widget_class_set_css_name (widget_class, "preview");
}

static GtkWidget *
label_new (const char *text)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_wrap (GTK_LABEL (label), TRUE);
  /* A name may be one long word. */
  gtk_label_set_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
  return label;
}

static void
banyan_preview_pane_init (BanyanPreviewPane *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0), *grid = gtk_grid_new ();

  self->asker = banyan_asker_new (preview_tell, self);
  self->stage = banyan_stage_new ();
  self->name = label_new ("");
  gtk_label_set_lines (GTK_LABEL (self->name), 3);
  gtk_label_set_ellipsize (GTK_LABEL (self->name), PANGO_ELLIPSIZE_MIDDLE);
  gtk_widget_add_css_class (self->name, "name");
  self->problem = label_new ("");
  gtk_widget_set_visible (self->problem, FALSE);
  gtk_box_append (GTK_BOX (box), self->stage);
  gtk_box_append (GTK_BOX (box), self->name);
  gtk_box_append (GTK_BOX (box), self->problem);
  gtk_box_append (GTK_BOX (box), grid);
  for (int i = 0; i < N_FACTS; i++)
    {
      self->names[i] = gtk_label_new (fact_names[i]);
      gtk_label_set_xalign (GTK_LABEL (self->names[i]), 0);
      gtk_label_set_yalign (GTK_LABEL (self->names[i]), 0);
      gtk_widget_add_css_class (self->names[i], "of");
      self->facts[i] = label_new ("");
      gtk_widget_set_hexpand (self->facts[i], TRUE);
      gtk_grid_attach (GTK_GRID (grid), self->names[i], 0, i, 1, 1);
      gtk_grid_attach (GTK_GRID (grid), self->facts[i], 1, i, 1, 1);
      gtk_widget_set_visible (self->names[i], FALSE);
      gtk_widget_set_visible (self->facts[i], FALSE);
    }
  self->scrolled = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (self->scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (self->scrolled), box);
  gtk_widget_set_parent (self->scrolled, GTK_WIDGET (self));
  /* It is there to be looked at: the keys stay with the files. */
  gtk_widget_set_can_focus (GTK_WIDGET (self), FALSE);
}

GtkWidget *
banyan_preview_pane_new (GSettings *settings)
{
  BanyanPreviewPane *self = g_object_new (BANYAN_TYPE_PREVIEW_PANE, NULL);

  self->settings = g_object_ref (settings);
  g_signal_connect_object (settings, "changed::thumbnails", G_CALLBACK (preview_look_again), self, G_CONNECT_SWAPPED);
  return GTK_WIDGET (self);
}
