/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
/*
 * The name of a file while the user types another one: a field in the place of the name, and below it why the name will not do.
 * The listing puts it there, knows the other names and lets it go.
 *
 * Signals: "changed", another text; "accept", it is to be the name: by Enter, or as the user goes on elsewhere, with TRUE
 * then; "cancel".
 */
#include "banyan-rename.h"

#include <string.h>

/* What is said of a name is in one line up to this width. */
#define PROBLEM_WIDTH_MAX 280

struct _BanyanRename
{
  GtkWidget parent_instance;

  BanyanFile *file;
  char *old_name; /* as the disk has it: whoever renames the file meanwhile gives the record another one */
  GtkWidget *text;
  GtkWidget *problem;
  GtkAllocation text_place; /* both of them in here */
  GtkAllocation problem_place;
  gulong focus_id;
  gboolean begun;
  gboolean busy; /* the disk has been asked */
};

enum
{
  CHANGED,
  ACCEPT,
  CANCEL,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanRename, banyan_rename, GTK_TYPE_WIDGET)

/* How many letters of NAME come before its ending: those are what the user wants to change most often. Of a folder, and of a
 * name that is all ending, the whole. */
int
banyan_rename_stem (const char *name, gboolean folder)
{
  const char *dot = strrchr (name, '.');

  if (folder || dot == NULL || dot == name)
    return -1;
  /* Of an archive there are two. */
  if (dot - name > 4 && strncmp (dot - 4, ".tar", 4) == 0)
    dot -= 4;
  return (int) g_utf8_pointer_to_offset (name, dot);
}

static void
text_changed (BanyanRename *self)
{
  g_signal_emit (self, signals[CHANGED], 0);
}

static void
text_activated (BanyanRename *self)
{
  if (!self->busy)
    g_signal_emit (self, signals[ACCEPT], 0, FALSE);
}

static gboolean
key_pressed (BanyanRename *self, guint keyval)
{
  if (keyval != GDK_KEY_Escape)
    return GDK_EVENT_PROPAGATE;
  if (!self->busy)
    g_signal_emit (self, signals[CANCEL], 0);
  return GDK_EVENT_STOP;
}

/* Another part of the window has the keys now. That the window itself has lost them does not end it. */
static void
focus_moved (BanyanRename *self, GParamSpec *pspec, GtkWindow *window)
{
  GtkWidget *focus = gtk_window_get_focus (window);

  if (!self->begun || self->busy || (focus != NULL && gtk_widget_is_ancestor (focus, GTK_WIDGET (self))))
    return;
  g_signal_emit (self, signals[ACCEPT], 0, TRUE);
}

/* It has its place: the keys go to it, and what is most likely to be changed is selected. */
void
banyan_rename_begin (BanyanRename *self)
{
  g_autofree char *name = NULL;

  g_return_if_fail (BANYAN_IS_RENAME (self));

  name = banyan_file_dup_display_name (self->file);
  gtk_text_grab_focus_without_selecting (GTK_TEXT (self->text));
  gtk_editable_select_region (GTK_EDITABLE (self->text), 0, banyan_rename_stem (name, banyan_file_is_folder (self->file)));
  self->begun = TRUE;
}

/* Where the two stand is for banyan_rename_place(); every child has to be asked before it is given its place. */
static void
banyan_rename_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                       int *minimum_baseline, int *natural_baseline)
{
  gtk_widget_measure (BANYAN_RENAME (widget)->text, orientation, -1, NULL, natural, NULL, NULL);
  gtk_widget_measure (BANYAN_RENAME (widget)->problem, orientation, -1, NULL, NULL, NULL, NULL);
  *minimum = 0;
}

static void
banyan_rename_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanRename *self = BANYAN_RENAME (widget);

  gtk_widget_size_allocate (self->text, &self->text_place, -1);
  if (gtk_widget_get_visible (self->problem))
    gtk_widget_size_allocate (self->problem, &self->problem_place, -1);
}

/* The field stands at FIELD in the parent, which is WIDTH by HEIGHT, and below it what is said of the name, or above it where there
 * is no room below. CENTRED: with their middles over each other. */
void
banyan_rename_place (BanyanRename *self, const GdkRectangle *field, gboolean centred, int width, int height)
{
  GtkAllocation said = *field, all;

  g_return_if_fail (BANYAN_IS_RENAME (self));

  if (gtk_widget_get_visible (self->problem))
    {
      int minimum, natural;

      gtk_widget_measure (self->problem, GTK_ORIENTATION_HORIZONTAL, -1, &minimum, &natural, NULL, NULL);
      said.width = MAX (minimum, MIN (natural, MIN (PROBLEM_WIDTH_MAX, width - 4)));
      gtk_widget_measure (self->problem, GTK_ORIENTATION_VERTICAL, said.width, NULL, &said.height, NULL, NULL);
      if (centred)
        said.x += (field->width - said.width) / 2;
      said.x = CLAMP (said.x, 2, MAX (2, width - 2 - said.width));
      said.y = field->y + field->height + said.height <= height ? field->y + field->height : field->y - said.height;
    }
  gdk_rectangle_union (field, &said, &all);
  self->text_place = (GtkAllocation) { field->x - all.x, field->y - all.y, field->width, field->height };
  self->problem_place = (GtkAllocation) { said.x - all.x, said.y - all.y, said.width, said.height };
  gtk_widget_queue_allocate (GTK_WIDGET (self));
  gtk_widget_size_allocate (GTK_WIDGET (self), &all, -1);
}

static void
banyan_rename_root (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_rename_parent_class)->root (widget);
  BANYAN_RENAME (widget)->focus_id = g_signal_connect_object (gtk_widget_get_root (widget), "notify::focus-widget",
                                                              G_CALLBACK (focus_moved), widget, G_CONNECT_SWAPPED);
}

static void
banyan_rename_unroot (GtkWidget *widget)
{
  g_clear_signal_handler (&BANYAN_RENAME (widget)->focus_id, gtk_widget_get_root (widget));
  GTK_WIDGET_CLASS (banyan_rename_parent_class)->unroot (widget);
}

static void
banyan_rename_dispose (GObject *object)
{
  BanyanRename *self = BANYAN_RENAME (object);

  g_clear_pointer (&self->text, gtk_widget_unparent);
  g_clear_pointer (&self->problem, gtk_widget_unparent);
  g_clear_object (&self->file);
  G_OBJECT_CLASS (banyan_rename_parent_class)->dispose (object);
}

static void
banyan_rename_finalize (GObject *object)
{
  g_free (BANYAN_RENAME (object)->old_name);
  G_OBJECT_CLASS (banyan_rename_parent_class)->finalize (object);
}

static void
banyan_rename_class_init (BanyanRenameClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_rename_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_rename_finalize;
  widget_class->root = banyan_rename_root;
  widget_class->unroot = banyan_rename_unroot;
  widget_class->measure = banyan_rename_measure;
  widget_class->size_allocate = banyan_rename_size_allocate;
  gtk_widget_class_set_css_name (widget_class, "rename");

  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_RENAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[ACCEPT] = g_signal_new ("accept", BANYAN_TYPE_RENAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                  G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
  signals[CANCEL] = g_signal_new ("cancel", BANYAN_TYPE_RENAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
banyan_rename_init (BanyanRename *self)
{
  GtkEventController *keys = gtk_event_controller_key_new ();

  self->text = gtk_text_new ();
  gtk_text_set_truncate_multiline (GTK_TEXT (self->text), TRUE);
  gtk_accessible_update_property (GTK_ACCESSIBLE (self->text), GTK_ACCESSIBLE_PROPERTY_LABEL, "Name", -1);
  gtk_widget_set_parent (self->text, GTK_WIDGET (self));
  self->problem = gtk_label_new (NULL);
  gtk_label_set_wrap (GTK_LABEL (self->problem), TRUE);
  gtk_label_set_xalign (GTK_LABEL (self->problem), 0);
  gtk_label_set_max_width_chars (GTK_LABEL (self->problem), 60);
  gtk_widget_set_visible (self->problem, FALSE);
  gtk_widget_set_parent (self->problem, GTK_WIDGET (self));
  g_signal_connect_swapped (self->text, "changed", G_CALLBACK (text_changed), self);
  g_signal_connect_swapped (self->text, "activate", G_CALLBACK (text_activated), self);
  gtk_event_controller_set_propagation_phase (keys, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (keys, "key-pressed", G_CALLBACK (key_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), keys);
}

GtkWidget *
banyan_rename_new (BanyanFile *file)
{
  BanyanRename *self = g_object_new (BANYAN_TYPE_RENAME, NULL);
  g_autofree char *name = banyan_file_dup_display_name (file);

  self->file = g_object_ref (file);
  self->old_name = g_strdup (banyan_file_get_name (file));
  gtk_editable_set_text (GTK_EDITABLE (self->text), name);
  return GTK_WIDGET (self);
}

BanyanFile *
banyan_rename_get_file (BanyanRename *self)
{
  return self->file;
}

const char *
banyan_rename_get_old_name (BanyanRename *self)
{
  return self->old_name;
}

const char *
banyan_rename_get_text (BanyanRename *self)
{
  return gtk_editable_get_text (GTK_EDITABLE (self->text));
}

/* So much room the name as it is now needs, with the cursor after it. */
int
banyan_rename_get_wide (BanyanRename *self)
{
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (self->text, banyan_rename_get_text (self));
  int width, around;

  pango_layout_get_pixel_size (layout, &width, NULL);
  gtk_widget_measure (self->text, GTK_ORIENTATION_HORIZONTAL, -1, &around, NULL, NULL, NULL);
  return width + MAX (around, 16);
}

/* Without what is said below it. */
int
banyan_rename_get_field_height (BanyanRename *self)
{
  int height;

  gtk_widget_measure (self->text, GTK_ORIENTATION_VERTICAL, -1, NULL, &height, NULL, NULL);
  return height;
}

/* NULL: there is none. */
void
banyan_rename_set_problem (BanyanRename *self, const char *problem)
{
  g_return_if_fail (BANYAN_IS_RENAME (self));

  if (problem != NULL && strcmp (gtk_label_get_label (GTK_LABEL (self->problem)), problem) != 0)
    g_debug ("name refused '%s'", problem);
  gtk_label_set_label (GTK_LABEL (self->problem), problem != NULL ? problem : "");
  gtk_widget_set_visible (self->problem, problem != NULL);
  if (problem != NULL)
    gtk_widget_add_css_class (GTK_WIDGET (self), "error");
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), "error");
}

/* The name is on its way to the disk, and cannot be another one until that has answered. */
void
banyan_rename_set_busy (BanyanRename *self, gboolean busy)
{
  g_return_if_fail (BANYAN_IS_RENAME (self));

  self->busy = busy;
  gtk_editable_set_editable (GTK_EDITABLE (self->text), !busy);
}

gboolean
banyan_rename_is_busy (BanyanRename *self)
{
  return self->busy;
}

/* A name is being typed in WITHIN: the keys are its. */
gboolean
banyan_rename_has_focus (GtkWidget *within)
{
  GtkRoot *root = gtk_widget_get_root (within);
  GtkWidget *focus = root != NULL ? gtk_root_get_focus (root) : NULL;

  return focus != NULL && gtk_widget_is_ancestor (focus, within) && gtk_widget_get_ancestor (focus, BANYAN_TYPE_RENAME) != NULL;
}
