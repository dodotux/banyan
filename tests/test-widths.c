/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* The widths of the columns: no window needed. */
#include "banyan-widths.h"

#include <string.h>

static char *
widths (const BanyanWidths *own, int room, guint n)
{
  int all[BANYAN_COLUMNS_MAX];
  GString *text = g_string_new (NULL);

  banyan_widths_fill (own, room, n, all);
  for (guint i = 0; i < n; i++)
    g_string_append_printf (text, "%s%d", i > 0 ? " " : "", all[i]);
  return g_string_free (text, FALSE);
}

#define ASSERT_WIDTHS(own, room, n, expected) \
  G_STMT_START { \
    g_autofree char *have_ = widths (own, room, n); \
    g_assert_cmpstr (have_, ==, expected); \
  } G_STMT_END

static void
test_window (void)
{
  BanyanWidths none = { 0 };

  ASSERT_WIDTHS (&none, 960, 3, "320 320 320");
  /* Three are seen down to 200 each, then two, then one. */
  ASSERT_WIDTHS (&none, 600, 3, "200 200 200");
  ASSERT_WIDTHS (&none, 599, 2, "300 299");
  ASSERT_WIDTHS (&none, 399, 1, "399");
  ASSERT_WIDTHS (&none, 150, 1, "200");
  /* The fourth comes when 260 fits four times. */
  g_assert_cmpuint (banyan_widths_seen (1039), ==, 3);
  g_assert_cmpuint (banyan_widths_seen (1040), ==, 4);
  g_assert_cmpuint (banyan_widths_seen (100000), ==, BANYAN_COLUMNS_MAX);
  /* No pixel is lost. */
  ASSERT_WIDTHS (&none, 962, 3, "321 321 320");
  /* Nor anywhere along the row: any three side by side fill the window. */
  ASSERT_WIDTHS (&none, 958, 7, "320 319 319 320 319 319 320");
}

/* While a panel comes the columns go straight to their widths: four of them until then share for three. */
static void
test_between (void)
{
  BanyanWidths none = { 0 };
  int now[4], before[4];

  banyan_widths_between (&none, 1100, 840, 0, 4, now);
  g_assert_cmpint (now[0], ==, 275);
  banyan_widths_between (&none, 1100, 840, 1, 4, now);
  g_assert_cmpint (now[0], ==, 280);
  g_assert_cmpint (now[3], ==, 280);
  for (int i = 0; i <= 100; i++)
    {
      memcpy (before, now, sizeof now);
      banyan_widths_between (&none, 960, 700, i / 100.0, 4, now);
      if (i > 0)
        g_assert_cmpint (before[0] - now[0], <=, 2);
      g_assert_cmpint (now[0], <=, 320);
      g_assert_cmpint (now[0], >=, 233);
    }
}

/* A column is as wide in any company. */
static void
test_depth (void)
{
  BanyanWidths dragged = { 0 };
  int now[3] = { 320, 320, 320 };

  for (int round = 0; round < 2; round++)
    for (int room = 480; room < 4000; room += 7)
      {
        int few[BANYAN_COLUMNS_MAX], many[BANYAN_COLUMNS_MAX];

        banyan_widths_fill (&dragged, room, BANYAN_COLUMNS_MAX, many);
        for (guint n = 1; n < BANYAN_COLUMNS_MAX; n++)
          {
            banyan_widths_fill (&dragged, room, n, few);
            for (guint i = 0; i < n; i++)
              g_assert_cmpint (few[i], ==, many[i]);
          }
        if (round == 0)
          continue;
        for (guint i = 0; i < BANYAN_COLUMNS_MAX; i++)
          g_assert_cmpint (many[i], >=, BANYAN_COLUMN_MIN);
        if (room == 480 + 7 * 100)
          banyan_widths_drag (&dragged, 1, now, 400);
      }
}

static void
test_drag (void)
{
  BanyanWidths own = { 0 };
  int start[3] = { 320, 320, 320 };

  /* What is left of the edge stands still, the rest is shared by those right of it. */
  banyan_widths_drag (&own, 1, start, 380);
  ASSERT_WIDTHS (&own, 960, 4, "320 380 260 260");
  banyan_widths_drag (&own, 1, start, 240);
  ASSERT_WIDTHS (&own, 960, 3, "320 240 400");
  banyan_widths_drag (&own, 1, start, 10);
  ASSERT_WIDTHS (&own, 960, 3, "320 200 440");
  banyan_widths_drag (&own, 1, start, 5000);
  ASSERT_WIDTHS (&own, 960, 3, "320 800 200");
  /* A double click gives back what the drag took. */
  banyan_widths_release (&own, 1);
  ASSERT_WIDTHS (&own, 960, 3, "320 320 320");

  /* One that was dragged itself stays when a later one is released. */
  banyan_widths_drag (&own, 0, start, 250);
  banyan_widths_drag (&own, 2, (int[]) { 250, 355, 355 }, 300);
  ASSERT_WIDTHS (&own, 960, 4, "250 355 300 260");
  banyan_widths_release (&own, 2);
  ASSERT_WIDTHS (&own, 960, 3, "250 355 355");
}

static void
test_shift (void)
{
  BanyanWidths own = { 0 };

  banyan_widths_drag (&own, 0, NULL, 300);
  banyan_widths_shift (&own, 1);
  ASSERT_WIDTHS (&own, 960, 3, "330 300 330");
  banyan_widths_shift (&own, -1);
  ASSERT_WIDTHS (&own, 960, 3, "300 330 330");
  banyan_widths_shift (&own, -1);
  ASSERT_WIDTHS (&own, 960, 3, "320 320 320");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/widths/window", test_window);
  g_test_add_func ("/widths/between", test_between);
  g_test_add_func ("/widths/depth", test_depth);
  g_test_add_func ("/widths/drag", test_drag);
  g_test_add_func ("/widths/shift", test_shift);
  return g_test_run ();
}
