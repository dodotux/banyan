/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The names of the fields above the list, each where the field stands in the rows below. A click on one sorts by
 * it, a second click turns the order round: it writes the settings, and shows what they say with an arrow. No key
 * leads here, as the view options sort too.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-header.h"

/* From the edge of the listing to where the rows begin: their margin and their padding. */
#define SIDE 10

struct _BanyanHeader
{
  GtkWidget parent_instance;

  GSettings *settings;
  BanyanLook *look;
  GtkWidget *buttons[BANYAN_N_FIELDS];
  GtkWidget *arrows[BANYAN_N_FIELDS];
  int last_width;
};

static const struct
{
  const char *name;
  const char *sort_by; /* the nick of the key of that name */
} fields[BANYAN_N_FIELDS] = {
  [BANYAN_FIELD_NAME] = { "Name", "name" },
  [BANYAN_FIELD_MODIFIED] = { "Modified", "modified" },
  [BANYAN_FIELD_SIZE] = { "Size", "size" },
  [BANYAN_FIELD_TYPE] = { "Type", "type" },
};

G_DEFINE_FINAL_TYPE (BanyanHeader, banyan_header, GTK_TYPE_WIDGET)

static void
header_update (BanyanHeader *self)
{
  g_autofree char *by = g_settings_get_string (self->settings, "sort-by");
  gboolean reversed = g_settings_get_boolean (self->settings, "sort-reversed");

  for (int i = 0; i < BANYAN_N_FIELDS; i++)
    {
      gboolean sorted = g_str_equal (by, fields[i].sort_by);

      if (sorted)
        gtk_widget_add_css_class (self->buttons[i], "sorted");
      else
        gtk_widget_remove_css_class (self->buttons[i], "sorted");
      gtk_image_set_from_icon_name (GTK_IMAGE (self->arrows[i]), reversed ? "pan-down-symbolic" : "pan-up-symbolic");
      gtk_widget_set_visible (self->arrows[i], sorted);
      gtk_accessible_update_state (GTK_ACCESSIBLE (self->buttons[i]), GTK_ACCESSIBLE_STATE_PRESSED,
                                   sorted ? GTK_ACCESSIBLE_TRISTATE_TRUE : GTK_ACCESSIBLE_TRISTATE_FALSE, -1);
    }
}

static void
field_clicked (GtkWidget *button, BanyanHeader *self)
{
  g_autofree char *by = g_settings_get_string (self->settings, "sort-by");
  int i = 0;

  while (self->buttons[i] != button)
    i++;
  if (g_str_equal (by, fields[i].sort_by))
    {
      g_settings_set_boolean (self->settings, "sort-reversed", !g_settings_get_boolean (self->settings, "sort-reversed"));
      return;
    }
  g_settings_set_boolean (self->settings, "sort-reversed", FALSE);
  g_settings_set_string (self->settings, "sort-by", fields[i].sort_by);
}

static void
banyan_header_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                       int *minimum_baseline, int *natural_baseline)
{
  *minimum = *natural = 0;
  for (GtkWidget *child = gtk_widget_get_first_child (widget); child != NULL; child = gtk_widget_get_next_sibling (child))
    {
      int child_minimum, child_natural;

      gtk_widget_measure (child, orientation, -1, &child_minimum, &child_natural, NULL, NULL);
      if (orientation == GTK_ORIENTATION_VERTICAL)
        {
          *minimum = MAX (*minimum, child_minimum);
          *natural = MAX (*natural, child_natural);
        }
    }
}

static void
banyan_header_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanHeader *self = BANYAN_HEADER (widget);
  gboolean from_right = gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL;
  int widths[BANYAN_N_FIELDS], x = SIDE;

  banyan_fields_fill (self->look->own, MAX (0, width - 2 * SIDE), widths);
  for (int i = 0; i < BANYAN_N_FIELDS; x += widths[i++])
    {
      gtk_widget_set_child_visible (self->buttons[i], widths[i] > 0);
      if (widths[i] > 0)
        gtk_widget_size_allocate (self->buttons[i],
                                  &(GtkAllocation) { from_right ? width - x - widths[i] : x, 0, widths[i], height }, -1);
    }
  if (width != self->last_width)
    g_debug ("fields %d %d %d %d", widths[BANYAN_FIELD_NAME], widths[BANYAN_FIELD_MODIFIED], widths[BANYAN_FIELD_SIZE],
             widths[BANYAN_FIELD_TYPE]);
  self->last_width = width;
}

static void
banyan_header_dispose (GObject *object)
{
  BanyanHeader *self = BANYAN_HEADER (object);

  for (int i = 0; i < BANYAN_N_FIELDS; i++)
    g_clear_pointer (&self->buttons[i], gtk_widget_unparent);
  g_clear_object (&self->settings);
  g_clear_pointer (&self->look, banyan_look_unref);
  G_OBJECT_CLASS (banyan_header_parent_class)->dispose (object);
}

static void
banyan_header_class_init (BanyanHeaderClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_header_dispose;
  GTK_WIDGET_CLASS (klass)->measure = banyan_header_measure;
  GTK_WIDGET_CLASS (klass)->size_allocate = banyan_header_size_allocate;
  gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "fields");
}

static void
banyan_header_init (BanyanHeader *self)
{
  for (int i = 0; i < BANYAN_N_FIELDS; i++)
    {
      GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0), *label = gtk_label_new (fields[i].name);

      gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
      self->arrows[i] = gtk_image_new ();
      gtk_box_append (GTK_BOX (box), label);
      gtk_box_append (GTK_BOX (box), self->arrows[i]);
      gtk_widget_set_halign (box, i == BANYAN_FIELD_SIZE ? GTK_ALIGN_END : GTK_ALIGN_START);
      self->buttons[i] = gtk_button_new ();
      gtk_button_set_child (GTK_BUTTON (self->buttons[i]), box);
      gtk_widget_set_focusable (self->buttons[i], FALSE);
      if (i == BANYAN_FIELD_NAME)
        gtk_widget_add_css_class (self->buttons[i], "first");
      g_signal_connect (self->buttons[i], "clicked", G_CALLBACK (field_clicked), self);
      gtk_widget_set_parent (self->buttons[i], GTK_WIDGET (self));
    }
}

/* SETTINGS are Banyan's; LOOK is that of the rows below. */
GtkWidget *
banyan_header_new (GSettings *settings, BanyanLook *look)
{
  BanyanHeader *self = g_object_new (BANYAN_TYPE_HEADER, NULL);

  self->settings = g_object_ref (settings);
  self->look = banyan_look_ref (look);
  g_signal_connect_object (settings, "changed::sort-by", G_CALLBACK (header_update), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (settings, "changed::sort-reversed", G_CALLBACK (header_update), self, G_CONNECT_SWAPPED);
  header_update (self);
  return GTK_WIDGET (self);
}
