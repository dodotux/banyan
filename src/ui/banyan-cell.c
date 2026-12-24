/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One file in a list: its icon, its name, and a chevron after a folder. While it shows a file it asks the
 * folder for that file's icon, and lets it go with the file.
 *
 * It draws all of it itself: a widget for each part costs twice the memory of a row, and GTK keeps two
 * hundred rows for a list. Nothing it draws with is kept; the pictures of icons are shared
 * (banyan-icons.c).
 */
#include "banyan-cell.h"
#include "banyan-icons.h"

/* Between the icon, the name and the chevron. */
#define GAP 7
#define CHEVRON 12
#define NAME_MIN 40
/* Hidden files stand back. */
#define HIDDEN_OPACITY 0.6

struct _BanyanCell
{
  GtkWidget parent_instance;

  GtkListItem *item; /* the owner of this widget */
  BanyanFolder *folder;
  BanyanFile *file;
  gulong changed_id;
  int height;
};

G_DEFINE_FINAL_TYPE (BanyanCell, banyan_cell, GTK_TYPE_WIDGET)

/* Whole steps, as an icon is sharp only in the sizes it was drawn for. */
static int
icon_size (int height)
{
  return height < 27 ? 16 : height < 31 ? 20 : 24;
}

static void
banyan_cell_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanCell *self = BANYAN_CELL (widget);
  gboolean from_right = gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL;
  int width = gtk_widget_get_width (widget), height = gtk_widget_get_height (widget);
  int size = icon_size (self->height), text_height, name_x = size + GAP, name_width;
  gboolean folder, hidden;
  g_autoptr (GIcon) icon = NULL;
  g_autofree char *name = NULL;
  g_autoptr (PangoLayout) layout = NULL;
  GdkRGBA color;

  if (self->file == NULL)
    return;
  folder = banyan_file_is_folder (self->file);
  hidden = banyan_file_is_hidden (self->file);
  icon = banyan_file_dup_icon (self->file);
  name = banyan_file_dup_display_name (self->file);
  gtk_widget_get_color (widget, &color);

  if (hidden)
    gtk_snapshot_push_opacity (snapshot, HIDDEN_OPACITY);
  banyan_icons_draw (widget, snapshot, icon, size, from_right ? width - size : 0, (height - size) / 2);
  if (banyan_kind_is_link (banyan_file_get_kind (self->file)))
    {
      g_autoptr (GIcon) emblem = g_themed_icon_new ("emblem-symbolic-link");
      int x = size / 2 + 3;

      banyan_icons_draw (widget, snapshot, emblem, size / 2, from_right ? width - x - size / 2 : x,
                         (height - size) / 2 + size / 2 + 2);
    }

  /* Both ends of a name tell files apart: the number and the extension are at the end. */
  name_width = MAX (0, width - name_x - (folder ? CHEVRON + GAP : 0));
  layout = gtk_widget_create_pango_layout (widget, name);
  pango_layout_set_single_paragraph_mode (layout, TRUE);
  pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_MIDDLE);
  pango_layout_set_width (layout, name_width * PANGO_SCALE);
  pango_layout_set_auto_dir (layout, FALSE);
  pango_layout_get_pixel_size (layout, NULL, &text_height);
  gtk_snapshot_save (snapshot);
  gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) (from_right ? width - name_x - name_width : name_x),
                                                         (float) ((height - text_height) / 2)));
  gtk_snapshot_append_layout (snapshot, layout, &color);
  gtk_snapshot_restore (snapshot);

  if (folder)
    {
      color.alpha *= 0.7F;
      banyan_icons_draw_symbolic (widget, snapshot, "pan-end-symbolic", CHEVRON, from_right ? 0 : width - CHEVRON,
                                  (height - CHEVRON) / 2, &color);
    }
  if (hidden)
    gtk_snapshot_pop (snapshot);
}

static void
banyan_cell_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                     int *minimum_baseline, int *natural_baseline)
{
  BanyanCell *self = BANYAN_CELL (widget);

  if (orientation == GTK_ORIENTATION_VERTICAL)
    *minimum = *natural = self->height;
  else
    *minimum = *natural = icon_size (self->height) + GAP + NAME_MIN + GAP + CHEVRON;
}

static void
banyan_cell_update (BanyanCell *self)
{
  g_autofree char *name = self->file != NULL ? banyan_file_dup_display_name (self->file) : NULL;

  /* A row with no text in it has to tell its name to a screen reader. */
  gtk_list_item_set_accessible_label (self->item, name != NULL ? name : "");
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
cell_let_go (BanyanCell *self)
{
  if (self->file == NULL)
    return;
  g_clear_signal_handler (&self->changed_id, self->file);
  banyan_folder_drop_details (self->folder, self->file);
  g_clear_object (&self->file);
  g_clear_object (&self->folder);
}

/* FILE of FOLDER, or NULL and NULL: nothing. */
void
banyan_cell_set_file (BanyanCell *self, BanyanFolder *folder, BanyanFile *file)
{
  g_return_if_fail (BANYAN_IS_CELL (self));

  cell_let_go (self);
  if (file != NULL)
    {
      self->file = g_object_ref (file);
      self->folder = g_object_ref (folder);
      self->changed_id = g_signal_connect_swapped (file, "changed", G_CALLBACK (banyan_cell_update), self);
      banyan_folder_want_details (folder, file);
    }
  banyan_cell_update (self);
}

/* The place in the list of the file it shows. */
guint
banyan_cell_get_position (BanyanCell *self)
{
  return gtk_list_item_get_position (self->item);
}

/* NULL: it shows none now. */
BanyanFile *
banyan_cell_get_file (BanyanCell *self)
{
  return self->file;
}

GFile *
banyan_cell_dup_location (BanyanCell *self)
{
  g_return_val_if_fail (BANYAN_IS_CELL (self) && self->file != NULL, NULL);

  return g_file_get_child (banyan_folder_get_dir (self->folder), banyan_file_get_name (self->file));
}

void
banyan_cell_set_height (BanyanCell *self, int height)
{
  g_return_if_fail (BANYAN_IS_CELL (self));

  height = CLAMP (height, BANYAN_ROW_HEIGHT_MIN, BANYAN_ROW_HEIGHT_MAX);
  if (height == self->height)
    return;
  self->height = height;
  gtk_widget_queue_resize (GTK_WIDGET (self));
}

static void
banyan_cell_dispose (GObject *object)
{
  /* The list item may be on its way out as well: only the file is let go. */
  cell_let_go (BANYAN_CELL (object));
  G_OBJECT_CLASS (banyan_cell_parent_class)->dispose (object);
}

static void
banyan_cell_class_init (BanyanCellClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_cell_dispose;
  widget_class->snapshot = banyan_cell_snapshot;
  widget_class->measure = banyan_cell_measure;
  gtk_widget_class_set_css_name (widget_class, "cell");
}

static void
banyan_cell_init (BanyanCell *self)
{
  self->height = BANYAN_ROW_HEIGHT_MIN;
}

/* The child of ITEM, which it has to be given to. */
GtkWidget *
banyan_cell_new (GtkListItem *item)
{
  BanyanCell *self = g_object_new (BANYAN_TYPE_CELL, NULL);

  self->item = item;
  return GTK_WIDGET (self);
}
