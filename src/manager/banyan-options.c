/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The view options: what a folder is sorted by, what can be chosen of the view that is shown (the height of a row,
 * stripes, headings), the sidebar and hidden files.
 * They hold nothing themselves: each shows a key of the settings and writes it, and the window follows the
 * settings as it does when `gsettings` changes them.
 */
#include "banyan-options.h"
#include "banyan-look.h"
#include "banyan-view.h"

static GtkWidget *
heading_new (const char *text)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_widget_add_css_class (label, "heading");
  return label;
}

static void
add_line (GtkWidget *box, const char *text, GtkWidget *control)
{
  GtkWidget *line = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0), *label = gtk_label_new_with_mnemonic (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_mnemonic_widget (GTK_LABEL (label), control);
  gtk_widget_set_hexpand (label, !gtk_widget_get_hexpand (control));
  gtk_widget_set_valign (control, GTK_ALIGN_CENTER);
  gtk_accessible_update_relation (GTK_ACCESSIBLE (control), GTK_ACCESSIBLE_RELATION_LABELLED_BY, label, NULL, -1);
  gtk_box_append (GTK_BOX (line), label);
  gtk_box_append (GTK_BOX (line), control);
  gtk_box_append (GTK_BOX (box), line);
}

/* One of the orders of a folder. */
static GtkWidget *
sort_new (GSettings *settings)
{
  static const char *const orders[][2] = { { "name", "Name" }, { "size", "Size" }, { "modified", "Modified" }, { "type", "Type" } };
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  g_autoptr (GSimpleActionGroup) group = g_simple_action_group_new ();
  g_autoptr (GAction) action = g_settings_create_action (settings, "sort-by");

  g_action_map_add_action (G_ACTION_MAP (group), action);
  gtk_widget_insert_action_group (box, "sort", G_ACTION_GROUP (group));
  gtk_widget_add_css_class (box, "choice");
  for (guint i = 0; i < G_N_ELEMENTS (orders); i++)
    {
      GtkWidget *button = gtk_toggle_button_new_with_label (orders[i][1]);

      gtk_widget_set_hexpand (button, TRUE);
      gtk_actionable_set_action_target (GTK_ACTIONABLE (button), "s", orders[i][0]);
      gtk_actionable_set_action_name (GTK_ACTIONABLE (button), "sort.sort-by");
      gtk_box_append (GTK_BOX (box), button);
    }
  return box;
}

static GtkWidget *
height_new (GSettings *view_settings)
{
  GtkWidget *scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, BANYAN_ROW_HEIGHT_MIN, BANYAN_ROW_HEIGHT_MAX, 1);

  gtk_scale_set_digits (GTK_SCALE (scale), 0);
  gtk_scale_set_draw_value (GTK_SCALE (scale), TRUE);
  gtk_scale_set_value_pos (GTK_SCALE (scale), GTK_POS_RIGHT);
  gtk_widget_set_hexpand (scale, TRUE);
  g_settings_bind (view_settings, "row-height", gtk_range_get_adjustment (GTK_RANGE (scale)), "value",
                   G_SETTINGS_BIND_DEFAULT);
  return scale;
}

static GtkWidget *
switch_new (GSettings *settings, const char *key)
{
  GtkWidget *button = gtk_switch_new ();

  g_settings_bind (settings, key, button, "active", G_SETTINGS_BIND_DEFAULT);
  return button;
}

/* SETTINGS are Banyan's, VIEW is the one that is shown. */
GtkWidget *
banyan_options_new (GSettings *settings, BanyanViewKind view)
{
  g_autoptr (GSettings) view_settings = banyan_view_settings_new (banyan_view_kind_name (view));
  GtkWidget *popover = gtk_popover_new (), *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  gtk_widget_add_css_class (popover, "options");
  gtk_widget_set_size_request (box, 290, -1);
  gtk_box_append (GTK_BOX (box), heading_new ("Sort by"));
  gtk_box_append (GTK_BOX (box), sort_new (settings));
  add_line (box, "_Row height", height_new (view_settings));
  add_line (box, "_Striped rows", switch_new (view_settings, "striped-rows"));
  if (view == BANYAN_VIEW_KIND_COLUMNS)
    add_line (box, "_Column headings", switch_new (view_settings, "column-headings"));
  add_line (box, "Side_bar", switch_new (settings, "sidebar"));
  add_line (box, "_Hidden files", switch_new (settings, "show-hidden"));
  gtk_popover_set_child (GTK_POPOVER (popover), box);
  return popover;
}
