/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What can stand in the toolbar, with the action, the key, the icon and the words of each. The toolbar is
 * built from this list and the keys of the window are taken from it, so that a thing is named in one place.
 * Only what works is here.
 */
#include "banyan-items.h"

static const BanyanItem items[] = {
  { "back", BANYAN_ITEM_BUTTON, "win.back", "<Alt>Left", "go-previous-symbolic", "Back", "Back", NULL },
  { "forward", BANYAN_ITEM_BUTTON, "win.forward", "<Alt>Right", "go-next-symbolic", "Forward", "Forward", NULL },
  { "path", BANYAN_ITEM_PATH, "win.location", "<Control>l", NULL, NULL, NULL, NULL },
  { "sidebar", BANYAN_ITEM_TOGGLE, "win.sidebar", "F9", "sidebar-show-symbolic", "Sidebar", "Sidebar", NULL },
  { "favorite", BANYAN_ITEM_BUTTON, "win.favorite", "<Control>d", "bookmark-new-symbolic", "Favorite", "Add to Favorites", NULL },
  { "rename", BANYAN_ITEM_BUTTON, "win.rename", NULL, "document-edit-symbolic", "Rename", "Rename", "F2" },
  { "trash", BANYAN_ITEM_BUTTON, "win.trash", NULL, "user-trash-symbolic", "Trash", "Move to Trash", "Delete" },
  { "show-hidden", BANYAN_ITEM_TOGGLE, "win.show-hidden", "<Control>h", "view-reveal-symbolic", "Hidden", "Hidden Files", NULL },
  { "views", BANYAN_ITEM_VIEWS, "win.view", NULL, NULL, NULL, NULL, NULL },
  { "view-options", BANYAN_ITEM_OPTIONS, NULL, NULL, "view-sort-ascending-symbolic", "View", "View Options", NULL },
  { "preview", BANYAN_ITEM_TOGGLE, "win.preview", "F7", "sidebar-show-right-symbolic", "Preview", "Preview", NULL },
  { "space", BANYAN_ITEM_SPACE, NULL, NULL, NULL, NULL, NULL, NULL },
  { "flexible-space", BANYAN_ITEM_FLEXIBLE_SPACE, NULL, NULL, NULL, NULL, NULL, NULL },
};

/* The views, which "views" shows; their action is given the name. */
static const BanyanItem views[] = {
  { "icons", BANYAN_ITEM_TOGGLE, "win.view", "<Control>1", "view-grid-symbolic", "Icons", "Icons", NULL },
  { "list", BANYAN_ITEM_TOGGLE, "win.view", "<Control>2", "view-list-symbolic", "List", "List", NULL },
  { "columns", BANYAN_ITEM_TOGGLE, "win.view", "<Control>3", "view-column-symbolic", "Columns", "Columns", NULL },
  { "gallery", BANYAN_ITEM_TOGGLE, "win.view", "<Control>4", "view-coverflow-symbolic", "Gallery", "Gallery", NULL },
};

/* What has keys and no button, or another one beside that its button tells of. */
static const struct
{
  const char *action;
  const char *accels[4];
} keys[] = {
  { "win.preview", { "<Control><Shift>p", NULL } },
  { "win.zoom-in", { "<Control>plus", "<Control>equal", "<Control>KP_Add", NULL } },
  { "win.zoom-out", { "<Control>minus", "<Control>KP_Subtract", NULL } },
  { "win.zoom-reset", { "<Control>0", "<Control>KP_0", NULL } },
};

/* The view that stands at place I, from 0 on; NULL: there are no more. */
const BanyanItem *
banyan_items_get_view (guint i)
{
  return i < G_N_ELEMENTS (views) ? &views[i] : NULL;
}

/* NULL: there is no such item. */
const BanyanItem *
banyan_items_find (const char *name)
{
  for (guint i = 0; i < G_N_ELEMENTS (items); i++)
    if (g_str_equal (items[i].name, name))
      return &items[i];
  return NULL;
}

char *
banyan_items_dup_tooltip (const BanyanItem *item)
{
  g_autofree char *key = NULL;
  guint keyval;
  GdkModifierType mods;
  const char *accel = item->accel != NULL ? item->accel : item->key;

  if (accel == NULL || !gtk_accelerator_parse (accel, &keyval, &mods))
    return g_strdup (item->tooltip);
  key = gtk_accelerator_get_label (keyval, mods);
  return g_strdup_printf ("%s (%s)", item->tooltip, key);
}

/* What every BUTTON has, whatever it does and wherever it stands. */
void
banyan_items_dress (const BanyanItem *item, GtkWidget *button)
{
  g_autofree char *tooltip = banyan_items_dup_tooltip (item);

  gtk_widget_set_tooltip_text (button, tooltip);
  gtk_accessible_update_property (GTK_ACCESSIBLE (button), GTK_ACCESSIBLE_PROPERTY_LABEL, item->tooltip, -1);
  /* A click leaves the keys with the files. */
  gtk_widget_set_focus_on_click (button, FALSE);
  gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
}

/* The keys work whether or not the item is in the toolbar. */
void
banyan_items_add_accels (GtkApplication *application)
{
  for (guint i = 0; i < G_N_ELEMENTS (items); i++)
    if (items[i].accel != NULL)
      gtk_application_set_accels_for_action (application, items[i].action, (const char *[]) { items[i].accel, NULL });
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    {
      g_auto (GStrv) there = gtk_application_get_accels_for_action (application, keys[i].action);
      g_autoptr (GStrvBuilder) all = g_strv_builder_new ();
      g_auto (GStrv) accels = NULL;

      g_strv_builder_addv (all, (const char **) there);
      g_strv_builder_addv (all, (const char **) keys[i].accels);
      accels = g_strv_builder_end (all);
      gtk_application_set_accels_for_action (application, keys[i].action, (const char *const *) accels);
    }
  for (guint i = 0; i < G_N_ELEMENTS (views); i++)
    {
      g_autofree char *action = g_strdup_printf ("%s::%s", views[i].action, views[i].name);

      gtk_application_set_accels_for_action (application, action, (const char *[]) { views[i].accel, NULL });
    }
}
