/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The picture in the preview pane, from one file to the next: what was there goes little by little as the new one comes,
 * and is let go of then; nothing runs after that; a file that may have a picture has no icon for a moment; and with GTK's
 * animations off, or while the user passes by, all of it happens at once. Needs a display: tests/style.sh.
 */
#include "../src/manager/banyan-stage.c"

static GtkWidget *window, *stage;

static gboolean
stop (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static void
run (guint msec)
{
  gboolean done = FALSE;

  g_timeout_add (msec, stop, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

static void
animate (gboolean on)
{
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", on, NULL);
}

static GdkTexture *
picture_new (void)
{
  g_autoptr (GBytes) bytes = g_bytes_new_take (g_malloc0 (40 * 30 * 4), 40 * 30 * 4);

  return gdk_memory_texture_new (40, 30, GDK_MEMORY_DEFAULT, bytes, 40 * 4);
}

/* What is on the stage now; NULL: nothing. */
static GskRenderNode *
drawn (void)
{
  GtkSnapshot *snapshot = gtk_snapshot_new ();

  GTK_WIDGET_GET_CLASS (stage)->snapshot (stage, snapshot);
  return gtk_snapshot_free_to_node (snapshot);
}

/* As it would be drawn half on the way, if it is on its way. */
static gboolean
is_changing (void)
{
  g_autoptr (GskRenderNode) node = NULL;
  double done = BANYAN_STAGE (stage)->done;

  BANYAN_STAGE (stage)->done = 0.5;
  node = drawn ();
  BANYAN_STAGE (stage)->done = done;
  return node != NULL && gsk_render_node_get_node_type (node) == GSK_CROSS_FADE_NODE;
}

static gboolean
is_empty (void)
{
  g_autoptr (GskRenderNode) node = drawn ();

  return node == NULL;
}

/* Another file, called NAME, of which there is a PICTURE in memory or none. */
static void
show (const char *name, GdkTexture *picture, gboolean awaits, gboolean passing)
{
  g_autoptr (GFile) file = g_file_new_build_filename ("/nowhere", name, NULL);
  g_autoptr (GIcon) icon = g_themed_icon_new ("text-x-generic");

  banyan_stage_begin (BANYAN_STAGE (stage), file, icon, picture, awaits, passing);
}

static void
test_change (void)
{
  g_autoptr (GdkTexture) next = picture_new ();
  GdkTexture *first = picture_new ();
  GWeakRef seen;

  animate (TRUE);
  show ("a", first, TRUE, FALSE);
  run (500);
  g_weak_ref_init (&seen, first);
  g_object_unref (first);
  g_assert_false (is_changing ());
  g_assert_false (is_empty ());

  show ("b", next, TRUE, FALSE);
  g_assert_true (is_changing ());
  /* Turned to another file on the way, what is seen is where that begins. */
  run (50);
  show ("c", next, TRUE, FALSE);
  g_assert_true (is_changing ());
  run (500);
  g_assert_false (is_changing ());
  g_assert_false (is_empty ());
  g_assert_cmpuint (BANYAN_STAGE (stage)->tick_id, ==, 0);
  first = g_weak_ref_get (&seen);
  g_assert_null (first);
  g_weak_ref_clear (&seen);
}

static void
test_at_once (void)
{
  g_autoptr (GdkTexture) picture = picture_new ();

  animate (FALSE);
  show ("a", picture, TRUE, FALSE);
  g_assert_false (is_changing ());
  g_assert_false (is_empty ());
  animate (TRUE);
  show ("b", picture, TRUE, TRUE);
  g_assert_false (is_changing ());
  /* Nor is anything waited for on the way. */
  show ("c", NULL, TRUE, TRUE);
  g_assert_false (is_changing ());
  g_assert_false (is_empty ());
}

static void
test_wait (void)
{
  animate (FALSE);
  show ("a", NULL, TRUE, FALSE);
  g_assert_true (is_empty ());
  run (400);
  g_assert_false (is_empty ());
  /* What nobody has a picture of. */
  show ("b", NULL, FALSE, FALSE);
  g_assert_false (is_empty ());
  /* Or who should have one has none. */
  show ("c", NULL, TRUE, FALSE);
  g_assert_true (is_empty ());
  banyan_stage_show_icon (BANYAN_STAGE (stage));
  g_assert_false (is_empty ());
}

static void
test_text (void)
{
  g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GArray) stamps = g_array_new (FALSE, FALSE, sizeof (BanyanStamp));
  const BanyanStamp its = { 1, 1 };

  animate (TRUE);
  show ("a", NULL, FALSE, FALSE);
  run (400);
  banyan_stage_set_text (BANYAN_STAGE (stage), "one\ntwo");
  g_assert_true (is_changing ());
  run (400);
  g_assert_false (is_changing ());
  /* The same, looked at once more. */
  banyan_stage_set_text (BANYAN_STAGE (stage), "one\ntwo");
  g_assert_false (is_changing ());
  /* It is something else by now, a picture that is still to come. */
  g_ptr_array_add (files, g_file_new_for_path ("/nowhere/a"));
  g_array_append_val (stamps, its);
  banyan_stage_set_pictures (BANYAN_STAGE (stage), BANYAN_STAGE_ONE, files, stamps);
  g_assert_null (BANYAN_STAGE (stage)->text);
  g_assert_false (gtk_widget_has_css_class (stage, "sheet"));
  run (400);
  g_assert_false (is_empty ());
  banyan_stage_clear (BANYAN_STAGE (stage));
  g_assert_true (is_empty ());
}

/* A large one gets what the strip leaves, and that may be nothing. */
static void
test_no_room (void)
{
  GtkWidget *other = gtk_window_new (), *before = stage;
  g_autoptr (GskRenderNode) node = NULL;

  gtk_window_set_default_size (GTK_WINDOW (other), 260, 200);
  stage = banyan_stage_new (TRUE);
  gtk_widget_set_valign (stage, GTK_ALIGN_START);
  gtk_window_set_child (GTK_WINDOW (other), stage);
  gtk_window_present (GTK_WINDOW (other));
  run (300);
  g_assert_cmpint (gtk_widget_get_height (stage), ==, 0);
  show ("a", NULL, FALSE, TRUE);
  node = drawn ();
  g_assert_null (node);
  gtk_window_destroy (GTK_WINDOW (other));
  stage = before;
}

int
main (int argc, char **argv)
{
  int code;

  g_test_init (&argc, &argv, NULL);
  gtk_init ();
  window = gtk_window_new ();
  gtk_window_set_default_size (GTK_WINDOW (window), 260, 200);
  stage = banyan_stage_new (FALSE);
  gtk_window_set_child (GTK_WINDOW (window), stage);
  gtk_window_present (GTK_WINDOW (window));
  run (500);
  g_test_add_func ("/stage/change", test_change);
  g_test_add_func ("/stage/at-once", test_at_once);
  g_test_add_func ("/stage/wait", test_wait);
  g_test_add_func ("/stage/text", test_text);
  g_test_add_func ("/stage/no-room", test_no_room);
  code = g_test_run ();
  gtk_window_destroy (GTK_WINDOW (window));
  return code;
}
