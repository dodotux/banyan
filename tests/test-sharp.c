/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Pictures on a screen where a point has more than one pixel (docs/interface.md, "The preview window"): one with a pixel for each of the screen is seen as
 * it is. Columns of black and white, a pixel each, are drawn as a window is at that scale, and looked at. No display: by the cairo renderer.
 */
#include "banyan-sharp.h"

#define SIDE 90

static GdkTexture *
columns_new (int width, int height)
{
  guint32 *pixels = g_new (guint32, (gsize) width * (gsize) height);
  g_autoptr (GBytes) bytes = NULL;

  for (int i = 0; i < width * height; i++)
    pixels[i] = i % width % 2 != 0 ? 0xffffffff : 0xff000000;
  bytes = g_bytes_new_take (pixels, 4 * (gsize) width * (gsize) height);
  return gdk_memory_texture_new (width, height, GDK_MEMORY_DEFAULT, bytes, 4 * (gsize) width);
}

/* The darkest and the brightest in the middle of what is seen of TEXTURE at PLACE. */
static void
look (GdkTexture *texture, const graphene_rect_t *place, double scale, guint *dark, guint *bright)
{
  GtkSnapshot *snapshot = gtk_snapshot_new ();
  g_autoptr (GskRenderer) renderer = gsk_cairo_renderer_new ();
  g_autoptr (GskRenderNode) node = NULL;
  g_autoptr (GdkTexture) seen = NULL;
  g_autoptr (GError) error = NULL;
  guint32 pixels[SIDE * SIDE];

  gtk_snapshot_scale (snapshot, (float) scale, (float) scale);
  banyan_sharp_append (snapshot, texture, place, scale);
  node = gtk_snapshot_free_to_node (snapshot);
  gsk_renderer_realize (renderer, NULL, &error);
  g_assert_no_error (error);
  seen = gsk_renderer_render_texture (renderer, node, &GRAPHENE_RECT_INIT (0, 0, SIDE, SIDE));
  gdk_texture_download (seen, (guchar *) pixels, 4 * SIDE);
  gsk_renderer_unrealize (renderer);
  *dark = 255;
  *bright = 0;
  for (int x = 20; x < 50; x++)
    {
      guint green = pixels[40 * SIDE + x] >> 8 & 0xff;

      *dark = MIN (*dark, green);
      *bright = MAX (*bright, green);
    }
}

static void
test_all (void)
{
  static const double scales[] = { 1, 1.25, 1.5, 2 };
  g_autoptr (GdkTexture) texture = columns_new (60, 60);

  for (guint i = 0; i < G_N_ELEMENTS (scales); i++)
    {
      double scale = scales[i];
      graphene_rect_t place = GRAPHENE_RECT_INIT ((float) (6 / scale), (float) (3 / scale), (float) (60 / scale), (float) (60 / scale));
      guint dark, bright;

      look (texture, &place, scale, &dark, &bright);
      g_assert_cmpuint (dark, ==, 0);
      g_assert_cmpuint (bright, ==, 255);
    }
}

/* 60 pixels where there are 61, or 59. */
static void
test_rounded (void)
{
  g_autoptr (GdkTexture) texture = columns_new (60, 60);

  for (int side = 59; side <= 61; side += 2)
    {
      graphene_rect_t place = GRAPHENE_RECT_INIT (4, 2, (float) (side / 1.5), (float) (side / 1.5));
      guint dark, bright;

      look (texture, &place, 1.5, &dark, &bright);
      g_assert_cmpuint (dark, ==, 0);
      g_assert_cmpuint (bright, ==, 255);
    }
}

/* One with more pixels is grey, and no pattern of what was left out. */
static void
test_smaller (void)
{
  g_autoptr (GdkTexture) texture = columns_new (480, 480);
  graphene_rect_t place = GRAPHENE_RECT_INIT (0, 0, 40, 40);
  guint dark, bright;

  look (texture, &place, 1.5, &dark, &bright);
  g_assert_cmpuint (dark, >, 100);
  g_assert_cmpuint (bright, <, 156);
}

static void
test_align (void)
{
  for (int i = 0; i < 30; i++)
    {
      double x = i * 0.37, y = i * 1.21;
      graphene_rect_t place = GRAPHENE_RECT_INIT (5.3F, 7.9F, 10, 10);

      banyan_sharp_align (&place, x, y, 1.5);
      g_assert_cmpfloat_with_epsilon ((x + place.origin.x) * 1.5, (int) ((x + place.origin.x) * 1.5 + 0.5), 0.001);
      g_assert_cmpfloat_with_epsilon ((y + place.origin.y) * 1.5, (int) ((y + place.origin.y) * 1.5 + 0.5), 0.001);
      /* No farther than it has to. */
      g_assert_cmpfloat_with_epsilon (place.origin.x, 5.3, 0.34);
      g_assert_cmpfloat_with_epsilon (place.origin.y, 7.9, 0.34);
    }
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/sharp/all", test_all);
  g_test_add_func ("/sharp/rounded", test_rounded);
  g_test_add_func ("/sharp/smaller", test_smaller);
  g_test_add_func ("/sharp/align", test_align);
  return g_test_run ();
}
