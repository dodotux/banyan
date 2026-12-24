/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What can stand in the toolbar, with the action, the key, the icon and the words of each. The toolbar is
 * built from this list and the keys of the window are taken from it, so that a thing is named in one place.
 * Only what works is here.
 */
#include "banyan-items.h"

static const BanyanItem items[] = {
  { "back", BANYAN_ITEM_BUTTON, "win.back", "<Alt>Left", "go-previous-symbolic", "Back", "Back" },
  { "forward", BANYAN_ITEM_BUTTON, "win.forward", "<Alt>Right", "go-next-symbolic", "Forward", "Forward" },
  { "path", BANYAN_ITEM_PATH, "win.location", "<Control>l", NULL, NULL, NULL },
  { "sidebar", BANYAN_ITEM_TOGGLE, "win.sidebar", "F9", "sidebar-show-symbolic", "Sidebar", "Sidebar" },
  { "favorite", BANYAN_ITEM_BUTTON, "win.favorite", "<Control>d", "bookmark-new-symbolic", "Favorite", "Add to Favorites" },
  { "show-hidden", BANYAN_ITEM_TOGGLE, "win.show-hidden", "<Control>h", "view-reveal-symbolic", "Hidden", "Hidden Files" },
  { "view-options", BANYAN_ITEM_OPTIONS, NULL, NULL, "view-sort-ascending-symbolic", "View", "View Options" },
  { "space", BANYAN_ITEM_SPACE, NULL, NULL, NULL, NULL, NULL },
  { "flexible-space", BANYAN_ITEM_FLEXIBLE_SPACE, NULL, NULL, NULL, NULL, NULL },
};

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

  if (item->accel == NULL || !gtk_accelerator_parse (item->accel, &keyval, &mods))
    return g_strdup (item->tooltip);
  key = gtk_accelerator_get_label (keyval, mods);
  return g_strdup_printf ("%s (%s)", item->tooltip, key);
}

/* The keys work whether or not the item is in the toolbar. */
void
banyan_items_add_accels (GtkApplication *application)
{
  for (guint i = 0; i < G_N_ELEMENTS (items); i++)
    if (items[i].accel != NULL)
      gtk_application_set_accels_for_action (application, items[i].action, (const char *[]) { items[i].accel, NULL });
}
