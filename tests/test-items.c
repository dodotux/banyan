/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What can stand in the toolbar: each thing has a name of its own and all it needs to be shown, the toolbar
 * that comes with Banyan holds only such things, and the icons of the program, those of the toolbar and the
 * others, are in the icon theme of GTK itself or in the program, so that no other one has to be installed. Needs a display:
 * tests/style.sh.
 */
#include "../src/manager/banyan-items.c"

static gboolean
is_button (const BanyanItem *item)
{
  return item->kind == BANYAN_ITEM_BUTTON || item->kind == BANYAN_ITEM_TOGGLE || item->kind == BANYAN_ITEM_OPTIONS;
}

static void
test_items (void)
{
  for (guint i = 0; i < G_N_ELEMENTS (items); i++)
    {
      guint key;
      GdkModifierType mods;

      /* The first of that name: there is no second. */
      g_assert_true (banyan_items_find (items[i].name) == &items[i]);
      g_assert_true (items[i].accel == NULL || gtk_accelerator_parse (items[i].accel, &key, &mods));
      g_assert_true (items[i].accel == NULL || items[i].action != NULL);
      if (is_button (&items[i]))
        {
          g_assert_nonnull (items[i].icon);
          g_assert_nonnull (items[i].label);
          g_assert_nonnull (items[i].tooltip);
        }
    }
  g_assert_null (banyan_items_find ("no such thing"));
  for (guint i = 0; i < G_N_ELEMENTS (views); i++)
    {
      guint key;
      GdkModifierType mods;

      g_assert_true (banyan_items_get_view (i) == &views[i]);
      g_assert_true (gtk_accelerator_parse (views[i].accel, &key, &mods));
      g_assert_cmpstr (views[i].action, ==, "win.view");
    }
  g_assert_null (banyan_items_get_view (G_N_ELEMENTS (views)));
}

/* No key does two things. */
/* The pane has two: its button tells of the first, and the other one works as well. */
static void
test_two_keys (void)
{
  g_autoptr (GtkApplication) application = gtk_application_new ("org.dodotux.banyan.test", G_APPLICATION_NON_UNIQUE);
  g_autofree char *tooltip = banyan_items_dup_tooltip (banyan_items_find ("preview"));
  g_auto (GStrv) accels = NULL;

  banyan_items_add_accels (application);
  accels = gtk_application_get_accels_for_action (application, "win.preview");
  g_assert_cmpstrv (accels, ((const char *const[]) { "F7", "<Shift><Control>p", NULL }));
  g_assert_cmpstr (tooltip, ==, "Preview (F7)");
}

static void
test_keys (void)
{
  g_autoptr (GHashTable) seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  g_autoptr (GPtrArray) all = g_ptr_array_new ();

  for (guint i = 0; i < G_N_ELEMENTS (items); i++)
    if (items[i].accel != NULL)
      g_ptr_array_add (all, (gpointer) items[i].accel);
  for (guint i = 0; i < G_N_ELEMENTS (views); i++)
    g_ptr_array_add (all, (gpointer) views[i].accel);
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    for (guint k = 0; keys[i].accels[k] != NULL; k++)
      g_ptr_array_add (all, (gpointer) keys[i].accels[k]);
  for (guint i = 0; i < all->len; i++)
    {
      guint key;
      GdkModifierType mods;

      g_assert_true (gtk_accelerator_parse (all->pdata[i], &key, &mods));
      g_assert_cmpuint (key, !=, 0);
      g_assert_true (g_hash_table_add (seen, gtk_accelerator_name (key, mods)));
    }
}

static void
test_default (void)
{
  g_autoptr (GSettings) settings = g_settings_new ("org.dodotux.banyan");
  g_auto (GStrv) names = g_settings_get_strv (settings, "toolbar-items");

  g_assert_cmpuint (g_strv_length (names), >, 0);
  for (char **name = names; *name != NULL; name++)
    g_assert_nonnull (banyan_items_find (*name));
}

static void
test_icons (void)
{
  static const char *const others[] = { "edit-copy-symbolic", "pan-end-symbolic", "emblem-symbolic-link",
                                        "changes-prevent-symbolic", "dialog-warning-symbolic", "folder",
                                        "text-x-generic" };
  GtkIconTheme *theme;

  g_object_set (gtk_settings_get_default (), "gtk-icon-theme-name", "Adwaita", NULL);
  theme = gtk_icon_theme_get_for_display (gdk_display_get_default ());
  /* GtkApplication does that for the program. */
  gtk_icon_theme_add_resource_path (theme, "/org/dodotux/Banyan/icons");
  for (guint i = 0; i < G_N_ELEMENTS (views); i++)
    if (!gtk_icon_theme_has_icon (theme, views[i].icon))
      g_error ("no icon '%s'", views[i].icon);
  for (guint i = 0; i < G_N_ELEMENTS (items); i++)
    if (is_button (&items[i]) && !gtk_icon_theme_has_icon (theme, items[i].icon))
      g_error ("no icon '%s'", items[i].icon);
  for (guint i = 0; i < G_N_ELEMENTS (others); i++)
    if (!gtk_icon_theme_has_icon (theme, others[i]))
      g_error ("no icon '%s'", others[i]);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  gtk_init ();
  g_test_add_func ("/items/items", test_items);
  g_test_add_func ("/items/keys", test_keys);
  g_test_add_func ("/items/two-keys", test_two_keys);
  g_test_add_func ("/items/default", test_default);
  g_test_add_func ("/items/icons", test_icons);
  return g_test_run ();
}
