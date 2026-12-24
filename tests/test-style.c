/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Every colour the rules of Banyan name, and every one it makes itself, is there with the standard theme of
 * GTK, light and dark, which knows none of Chamarel's: GTK says nothing about a name it does not know, the
 * thing is just not drawn. A theme that does give a colour is followed. And the rules themselves are ones
 * GTK understands: of others it only warns, and leaves them out. Needs a display: tests/style.sh.
 */
#include "../src/ui/banyan-style.c"

static gboolean
look_up (const char *name, GdkRGBA *color)
{
  static GtkWidget *window;

  if (window == NULL)
    window = gtk_window_new ();
  /* Deprecated without another way to ask for a colour by its name. */
  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  return gtk_style_context_lookup_color (gtk_widget_get_style_context (window), name, color);
  G_GNUC_END_IGNORE_DEPRECATIONS
}

static void
test_colors (gconstpointer dark)
{
  g_autoptr (GRegex) regex = g_regex_new ("(?:@(?!define-color)|@define-color )([a-z_]+)", 0, 0, NULL);
  g_autofree char *css = g_strconcat (rules, colors, NULL);
  g_autoptr (GMatchInfo) match = NULL;
  GdkRGBA color;
  guint n = 0;

  g_object_set (gtk_settings_get_default (), "gtk-theme-name", "Default", "gtk-application-prefer-dark-theme",
                GPOINTER_TO_INT (dark), NULL);
  for (g_regex_match (regex, css, 0, &match); g_match_info_matches (match); g_match_info_next (match, NULL))
    {
      g_autofree char *name = g_match_info_fetch (match, 1);

      if (!look_up (name, &color))
        g_error ("no colour '%s'", name);
      n++;
    }
  g_assert_cmpuint (n, >, 30);
  g_assert_true (look_up ("view_bg_color", &color));
  g_assert_true ((color.red < 0.5F) == (dark != NULL));
}

static void
test_theme_wins (void)
{
  g_autoptr (GtkCssProvider) theme = gtk_css_provider_new ();
  GdkRGBA color;

  gtk_css_provider_load_from_string (theme, "@define-color chamarel_hover #010203;");
  gtk_style_context_add_provider_for_display (gdk_display_get_default (), GTK_STYLE_PROVIDER (theme),
                                              GTK_STYLE_PROVIDER_PRIORITY_THEME);
  g_assert_true (look_up ("chamarel_hover", &color));
  g_assert_cmpint ((int) (color.red * 255 + 0.5F), ==, 1);
  g_assert_cmpint ((int) (color.blue * 255 + 0.5F), ==, 3);
}

static void
wrong (GtkCssProvider *provider, GtkCssSection *section, const GError *error, gpointer data)
{
  g_autofree char *where = gtk_css_section_to_string (section);

  g_error ("%s: %s", where, error->message);
}

static void
test_rules (void)
{
  g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();

  g_signal_connect (provider, "parsing-error", G_CALLBACK (wrong), NULL);
  gtk_css_provider_load_from_string (provider, colors);
  gtk_css_provider_load_from_string (provider, rules);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  /* GTK 4.20 warns of the switch for a dark theme that 4.14 has. */
  g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
  gtk_init ();
  banyan_style_add (gdk_display_get_default ());
  g_test_add_data_func ("/style/light", GINT_TO_POINTER (FALSE), test_colors);
  g_test_add_data_func ("/style/dark", GINT_TO_POINTER (TRUE), test_colors);
  g_test_add_func ("/style/theme-wins", test_theme_wins);
  g_test_add_func ("/style/rules", test_rules);
  return g_test_run ();
}
