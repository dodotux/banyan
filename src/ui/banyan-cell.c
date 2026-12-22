/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One file in a list: its icon and its name. While it shows a file it asks the folder for that file's
 * icon, and lets it go with the file.
 */
#include "banyan-cell.h"

struct _BanyanCell
{
  GtkWidget parent_instance;

  GtkWidget *icon;
  GtkWidget *name;
  BanyanFolder *folder;
  BanyanFile *file;
  gulong changed_id;
};

G_DEFINE_FINAL_TYPE (BanyanCell, banyan_cell, GTK_TYPE_WIDGET)

static void
banyan_cell_update (BanyanCell *self)
{
  g_autoptr (GIcon) icon = banyan_file_dup_icon (self->file);
  g_autofree char *name = banyan_file_dup_display_name (self->file);

  gtk_image_set_from_gicon (GTK_IMAGE (self->icon), icon);
  gtk_inscription_set_text (GTK_INSCRIPTION (self->name), name);
}

/* FILE of FOLDER, or NULL and NULL: nothing. */
void
banyan_cell_set_file (BanyanCell *self, BanyanFolder *folder, BanyanFile *file)
{
  g_return_if_fail (BANYAN_IS_CELL (self));

  if (self->file != NULL)
    {
      g_clear_signal_handler (&self->changed_id, self->file);
      banyan_folder_drop_details (self->folder, self->file);
      g_clear_object (&self->file);
      g_clear_object (&self->folder);
    }
  if (file == NULL)
    {
      gtk_image_clear (GTK_IMAGE (self->icon));
      gtk_inscription_set_text (GTK_INSCRIPTION (self->name), NULL);
      return;
    }
  self->file = g_object_ref (file);
  self->folder = g_object_ref (folder);
  self->changed_id = g_signal_connect_swapped (file, "changed", G_CALLBACK (banyan_cell_update), self);
  banyan_folder_want_details (folder, file);
  banyan_cell_update (self);
}

static void
banyan_cell_dispose (GObject *object)
{
  BanyanCell *self = BANYAN_CELL (object);

  if (self->file != NULL)
    banyan_cell_set_file (self, NULL, NULL);
  g_clear_pointer (&self->icon, gtk_widget_unparent);
  g_clear_pointer (&self->name, gtk_widget_unparent);
  G_OBJECT_CLASS (banyan_cell_parent_class)->dispose (object);
}

static void
banyan_cell_class_init (BanyanCellClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_cell_dispose;
  gtk_widget_class_set_layout_manager_type (GTK_WIDGET_CLASS (klass), GTK_TYPE_BOX_LAYOUT);
}

static void
banyan_cell_init (BanyanCell *self)
{
  gtk_box_layout_set_spacing (GTK_BOX_LAYOUT (gtk_widget_get_layout_manager (GTK_WIDGET (self))), 6);
  self->icon = gtk_image_new ();
  gtk_widget_set_parent (self->icon, GTK_WIDGET (self));
  self->name = gtk_inscription_new (NULL);
  gtk_inscription_set_text_overflow (GTK_INSCRIPTION (self->name), GTK_INSCRIPTION_OVERFLOW_ELLIPSIZE_END);
  gtk_widget_set_hexpand (self->name, TRUE);
  gtk_widget_set_parent (self->name, GTK_WIDGET (self));
}

GtkWidget *
banyan_cell_new (void)
{
  return g_object_new (BANYAN_TYPE_CELL, NULL);
}
