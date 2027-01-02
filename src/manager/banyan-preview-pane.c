/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The preview pane: the words about what is selected, below its picture; who follows that, and when the disk is asked, is
 * banyan-subject.c. The name changes with the selection, and so does what is known of the file without asking: what its row
 * says. No word about the file before is shown under the name of another.
 *
 * While it is not in sight it keeps nothing but which files it is to follow, and asks nothing.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-preview-pane.h"
#include "banyan-items.h"
#include "banyan-subject.h"
#include "banyan-view.h"
#include "banyan-words.h"

#include <string.h>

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

  BanyanSubject *subject;
  GtkWidget *scrolled;
  GtkWidget *stage;
  GtkWidget *name;
  GtkWidget *problem; /* why nothing is known of it */
  GtkWidget *acts;    /* what can be done with what is selected */
  GtkWidget *names[N_FACTS];
  GtkWidget *facts[N_FACTS];
};

G_DEFINE_FINAL_TYPE (BanyanPreviewPane, banyan_preview_pane, GTK_TYPE_WIDGET)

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

/* What the only file that is selected is called, FILE; or how many are, N; or with none the folder. In one line. TRUE: that is another
 * name than before. */
static gboolean
preview_say_name (BanyanPreviewPane *self, BanyanFile *file, guint64 n)
{
  g_autofree char *name = file != NULL ? banyan_file_dup_display_name (file)
                          : n > 1      ? g_strdup_printf ("%" G_GUINT64_FORMAT " items", n)
                                       : banyan_dir_title (banyan_subject_get_dir (self->subject));
  g_autofree char *words = banyan_words_in_one (name);

  if (strcmp (gtk_label_get_label (GTK_LABEL (self->name)), words) == 0)
    return FALSE;
  gtk_label_set_label (GTK_LABEL (self->name), words);
  return TRUE;
}

static void
preview_began (BanyanFile *file, guint64 n, gpointer data)
{
  BanyanPreviewPane *self = data;

  preview_say_name (self, file, n);
  g_debug ("preview of '%s'", gtk_label_get_label (GTK_LABEL (self->name)));
  preview_tell_at_once (self, file);
  gtk_widget_set_visible (self->acts, n > 0);
}

static void
preview_seen_again (BanyanFile *file, guint64 n, gpointer data)
{
  BanyanPreviewPane *self = data;

  if (preview_say_name (self, file, n))
    g_debug ("preview of '%s'", gtk_label_get_label (GTK_LABEL (self->name)));
}

/* SELECTION: the files of the active column, or of the folder that is shown. */
void
banyan_preview_pane_follow (BanyanPreviewPane *self, GtkSelectionModel *selection)
{
  g_return_if_fail (BANYAN_IS_PREVIEW_PANE (self));

  banyan_subject_follow (self->subject, selection);
}

/* The view beside it shows the picture. */
void
banyan_preview_pane_set_words_alone (BanyanPreviewPane *self, gboolean alone)
{
  g_return_if_fail (BANYAN_IS_PREVIEW_PANE (self));

  banyan_subject_set_words_alone (self->subject, alone);
}

static void
banyan_preview_pane_map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_preview_pane_parent_class)->map (widget);
  banyan_subject_set_seen (BANYAN_PREVIEW_PANE (widget)->subject, TRUE);
}

static void
banyan_preview_pane_unmap (GtkWidget *widget)
{
  BanyanPreviewPane *self = BANYAN_PREVIEW_PANE (widget);

  banyan_subject_set_seen (self->subject, FALSE);
  preview_say_nothing (self);
  g_debug ("preview gone");
  GTK_WIDGET_CLASS (banyan_preview_pane_parent_class)->unmap (widget);
}

static void
banyan_preview_pane_dispose (GObject *object)
{
  BanyanPreviewPane *self = BANYAN_PREVIEW_PANE (object);

  g_clear_pointer (&self->subject, banyan_subject_free);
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
  static const char *const acts[] = { "rename", "trash" };
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0), *grid = gtk_grid_new ();

  self->stage = banyan_stage_new (FALSE);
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
  self->acts = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (self->acts, "acts");
  for (guint i = 0; i < G_N_ELEMENTS (acts); i++)
    {
      const BanyanItem *item = banyan_items_find (acts[i]);
      GtkWidget *button = gtk_button_new_from_icon_name (item->icon);

      gtk_actionable_set_action_name (GTK_ACTIONABLE (button), item->action);
      banyan_items_dress (item, button);
      gtk_box_append (GTK_BOX (self->acts), button);
    }
  gtk_widget_set_visible (self->acts, FALSE);
  gtk_box_append (GTK_BOX (box), self->acts);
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
  static const BanyanSubjectFuncs funcs = { preview_began, preview_seen_again, preview_tell };
  BanyanPreviewPane *self = g_object_new (BANYAN_TYPE_PREVIEW_PANE, NULL);

  self->subject = banyan_subject_new ("preview", settings, BANYAN_STAGE (self->stage), &funcs, self);
  return GTK_WIDGET (self);
}
