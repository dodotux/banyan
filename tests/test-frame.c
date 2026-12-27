/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The parts of the window and the panels on their way, with empty widgets for the parts: a panel comes and
 * goes little by little and slower towards the end, nothing runs once it stands, the middle is told where
 * it goes from the first step on, and with GTK's animations off all of it happens at once. Needs a
 * display: tests/style.sh.
 */
#include "banyan-frame.h"

static GtkWidget *window, *frame, *bar, *middle, *status, *sidebar, *preview;
static GArray *widths; /* of the middle, one for each layout */
static GArray *of_preview; /* the same of the pane */
static GArray *of_side;    /* and of the sidebar */
static int whole, told_from, told_to, layouts;
static double told_done;

static void
slid (BanyanFrame *f, int from, int to, double done, gpointer data)
{
  g_assert_true (done >= told_done || done == 0);
  told_from = from;
  told_to = to;
  told_done = done;
  layouts++;
}

static gboolean
stop (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

static void
run (guint ms)
{
  gboolean done = FALSE;

  g_timeout_add (ms, stop, &done);
  while (!done)
    {
      int width;

      g_main_context_iteration (NULL, TRUE);
      width = gtk_widget_get_width (middle);
      if (widths->len == 0 || g_array_index (widths, int, widths->len - 1) != width)
        g_array_append_val (widths, width);
      width = gtk_widget_get_width (preview);
      if (of_preview->len == 0 || g_array_index (of_preview, int, of_preview->len - 1) != width)
        g_array_append_val (of_preview, width);
      width = gtk_widget_get_width (sidebar);
      if (of_side->len == 0 || g_array_index (of_side, int, of_side->len - 1) != width)
        g_array_append_val (of_side, width);
    }
}

static void
animate (gboolean on)
{
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", on, NULL);
}

static void
show (gboolean with_sidebar, gboolean with_preview)
{
  g_array_set_size (widths, 0);
  told_done = 0;
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { with_sidebar ? 190 : 0, with_preview ? 260 : 0, 0 });
}

static void
assert_place (GtkWidget *widget, int x, int y, int width, int height)
{
  graphene_rect_t r;

  g_assert_true (gtk_widget_compute_bounds (widget, frame, &r));
  g_assert_cmpint ((int) r.origin.x, ==, x);
  g_assert_cmpint ((int) r.origin.y, ==, y);
  g_assert_cmpint ((int) r.size.width, ==, width);
  g_assert_cmpint ((int) r.size.height, ==, height);
}

static void
test_parts (void)
{
  int w = whole, h = gtk_widget_get_height (frame);

  g_assert_cmpint (w, >=, 1100);
  assert_place (bar, 0, 0, w, 33);
  assert_place (middle, 0, 33, w, h - 33 - 26);
  assert_place (status, 0, h - 26, w, 26);
  g_assert_false (gtk_widget_get_child_visible (sidebar));
  g_assert_false (gtk_widget_get_child_visible (preview));
}

static void
test_slide (void)
{
  int before, h = gtk_widget_get_height (frame);

  animate (TRUE);
  show (TRUE, TRUE);
  run (600);
  g_assert_cmpfloat (told_done, ==, 1);
  g_assert_cmpint (told_from, ==, whole);
  g_assert_cmpint (told_to, ==, whole - 450);
  /* On the way, not in one jump, and never back. */
  g_assert_cmpuint (widths->len, >, 3);
  for (guint i = 1; i < widths->len; i++)
    g_assert_cmpint (g_array_index (widths, int, i), <, g_array_index (widths, int, i - 1));
  assert_place (sidebar, 0, 0, 190, h);
  assert_place (bar, 190, 0, whole - 190, 33);
  assert_place (middle, 190, 33, whole - 450, h - 33 - 26);
  assert_place (preview, whole - 260, 33, 260, h - 33 - 26);
  assert_place (status, 190, h - 26, whole - 190, 26);

  before = layouts;
  run (300);
  g_assert_cmpint (layouts, ==, before);
}

/* A pane that gets another width has it little by little, and what is in it with it; one that comes has its own at once. */
static void
test_resize (void)
{
  animate (FALSE);
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { 0, 600, 0 });
  run (200);
  g_assert_cmpint (gtk_widget_get_width (preview), ==, 600);
  animate (TRUE);
  g_array_set_size (of_preview, 0);
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { 0, 260, 0 });
  run (600);
  g_assert_cmpuint (of_preview->len, >, 3);
  for (guint i = 1; i < of_preview->len; i++)
    g_assert_cmpint (g_array_index (of_preview, int, i), <, g_array_index (of_preview, int, i - 1));
  g_assert_cmpint (gtk_widget_get_width (preview), ==, 260);
  assert_place (preview, whole - 260, 33, 260, gtk_widget_get_height (frame) - 33 - 26);

  show (FALSE, FALSE);
  run (600);
  g_array_set_size (of_preview, 0);
  show (FALSE, TRUE);
  run (600);
  g_assert_cmpint (g_array_index (of_preview, int, of_preview->len - 1), ==, 260);
  g_assert_cmpuint (of_preview->len, <=, 2);
}

/* Sent back before it has arrived, a panel turns where it is. */
static void
test_turn (void)
{
  int least = whole;

  animate (TRUE);
  show (FALSE, FALSE);
  run (60);
  show (TRUE, TRUE);
  run (600);
  for (guint i = 0; i < widths->len; i++)
    least = MIN (least, g_array_index (widths, int, i));
  g_assert_cmpint (least, ==, whole - 450);
  g_assert_cmpint (g_array_index (widths, int, 0), <, whole);
  g_assert_cmpint (gtk_widget_get_width (middle), ==, whole - 450);
}

static void
test_at_once (void)
{
  animate (FALSE);
  show (FALSE, FALSE);
  run (300);
  g_assert_cmpuint (widths->len, <=, 2);
  g_assert_cmpint (gtk_widget_get_width (middle), ==, whole);
  g_assert_false (gtk_widget_get_child_visible (sidebar));
  show (FALSE, TRUE);
  run (300);
  g_assert_cmpuint (widths->len, <=, 2);
  g_assert_cmpint (gtk_widget_get_width (middle), ==, whole - 260);
  assert_place (preview, whole - 260, 33, 260, gtk_widget_get_height (frame) - 33 - 26);
}

/* In a narrow window it lies over the middle, which keeps its place. */
static void
test_over (void)
{
  int h = gtk_widget_get_height (frame), narrow;

  animate (FALSE);
  show (FALSE, FALSE);
  g_assert_true (banyan_frame_has_room_for_preview (BANYAN_FRAME (frame)));
  gtk_window_set_default_size (GTK_WINDOW (window), 700, 600);
  run (300);
  narrow = gtk_widget_get_width (frame);
  g_assert_cmpint (narrow, <, 830);
  g_assert_false (banyan_frame_has_room_for_preview (BANYAN_FRAME (frame)));
  g_assert_false (gtk_widget_get_child_visible (preview));
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { 0, 260, 260 });
  run (300);
  g_assert_cmpint (gtk_widget_get_width (middle), ==, narrow);
  assert_place (preview, narrow - 260, 33, 260, h - 33 - 26);
  g_assert_true (gtk_widget_pick (frame, narrow - 100, 200, GTK_PICK_DEFAULT) == preview);
}

/* While the window is made narrower and wider step by step, a wide pane gives way at once and leaves the middle its 400 pixels:
 * at each step, and not when the hand has stopped. */
static void
test_window (void)
{
  int now;

  animate (TRUE);
  gtk_window_set_default_size (GTK_WINDOW (window), 1200, 600);
  run (300);
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { 190, 600, 0 });
  run (600);
  g_assert_cmpint (gtk_widget_get_width (preview), ==, 600);
  g_array_set_size (widths, 0);
  for (int width = 1190; width >= 900; width -= 10)
    {
      gtk_window_set_default_size (GTK_WINDOW (window), width, 600);
      run (30);
    }
  for (guint i = 0; i < widths->len; i++)
    g_assert_cmpint (g_array_index (widths, int, i), >=, 400);
  now = gtk_widget_get_width (preview);
  g_assert_cmpint (now, ==, gtk_widget_get_width (frame) - 44 - 400);
  /* And there is nothing left to do. */
  run (400);
  g_assert_cmpint (gtk_widget_get_width (preview), ==, now);
  /* In one step: the pane goes, and the middle is never narrower than in the end. */
  g_array_set_size (widths, 0);
  gtk_window_set_default_size (GTK_WINDOW (window), 1200, 600);
  run (600);
  g_array_set_size (widths, 0);
  gtk_window_set_default_size (GTK_WINDOW (window), 700, 600);
  run (600);
  for (guint i = 0; i < widths->len; i++)
    g_assert_cmpint (g_array_index (widths, int, i), >=, 400);
}

static void
resize_window (int width)
{
  gtk_window_set_default_size (GTK_WINDOW (window), width, 600);
}

/* A sidebar that was made wide gives way itself: neither the files nor a pane of the usual width are pressed by it while it is
 * still on its way. */
static void
test_wide_side (void)
{
  int side;

  animate (FALSE);
  resize_window (1300);
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { 400, 260, 0 });
  run (300);
  g_assert_cmpint (gtk_widget_get_width (sidebar), ==, 400);
  g_assert_cmpint (gtk_widget_get_width (preview), ==, 260);
  animate (TRUE);
  g_array_set_size (widths, 0);
  g_array_set_size (of_preview, 0);
  resize_window (950);
  run (600);
  for (guint i = 0; i < of_preview->len; i++)
    g_assert_cmpint (g_array_index (of_preview, int, i), ==, 260);
  for (guint i = 0; i < widths->len; i++)
    g_assert_cmpint (g_array_index (widths, int, i), >=, 400);
  g_assert_cmpint (gtk_widget_get_width (sidebar), ==, 44);

  /* A pane that comes takes the room of the sidebar little by little: that does not jump at the first step. */
  animate (FALSE);
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { 300, 0, 0 });
  resize_window (910);
  run (300);
  side = gtk_widget_get_width (sidebar);
  g_assert_cmpint (side, >=, 290);
  animate (TRUE);
  g_array_set_size (of_side, 0);
  banyan_frame_show_panels (BANYAN_FRAME (frame), &(BanyanPanels) { 300, 260, 0 });
  run (600);
  g_assert_cmpuint (of_side->len, >, 4);
  g_assert_cmpint (side - g_array_index (of_side, int, 1), <, 100);
  g_assert_cmpint (gtk_widget_get_width (sidebar), ==, 44);
}

static GtkWidget *
part (void)
{
  return gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
}

int
main (int argc, char **argv)
{
  int code;

  g_test_init (&argc, &argv, NULL);
  gtk_init ();
  widths = g_array_new (FALSE, FALSE, sizeof (int));
  of_preview = g_array_new (FALSE, FALSE, sizeof (int));
  of_side = g_array_new (FALSE, FALSE, sizeof (int));
  window = gtk_window_new ();
  gtk_window_set_decorated (GTK_WINDOW (window), FALSE);
  gtk_window_set_default_size (GTK_WINDOW (window), 1200, 600);
  frame = banyan_frame_new (bar = part (), middle = part (), status = part ());
  banyan_frame_set_sidebar (BANYAN_FRAME (frame), sidebar = part ());
  banyan_frame_set_preview (BANYAN_FRAME (frame), preview = part ());
  g_signal_connect (frame, "slide", G_CALLBACK (slid), NULL);
  gtk_window_set_child (GTK_WINDOW (window), frame);
  gtk_window_present (GTK_WINDOW (window));
  run (500);
  /* The theme may draw a line around a window. */
  whole = gtk_widget_get_width (frame);
  g_test_add_func ("/frame/parts", test_parts);
  g_test_add_func ("/frame/slide", test_slide);
  g_test_add_func ("/frame/resize", test_resize);
  g_test_add_func ("/frame/turn", test_turn);
  g_test_add_func ("/frame/at-once", test_at_once);
  g_test_add_func ("/frame/over", test_over);
  g_test_add_func ("/frame/window", test_window);
  g_test_add_func ("/frame/wide-side", test_wide_side);
  code = g_test_run ();
  gtk_window_destroy (GTK_WINDOW (window));
  g_array_unref (widths);
  g_array_unref (of_preview);
  g_array_unref (of_side);
  return code;
}
