/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* Who gives way in a narrow window: no window needed. */
#include "banyan-room.h"

static void
check (int width, gboolean sidebar, gboolean preview, gboolean over, const char *expected)
{
  BanyanPanels panels = { sidebar, preview, over };
  BanyanRoom room;
  g_autofree char *have = NULL;

  banyan_room_share (width, &panels, &room);
  have = g_strdup_printf ("%d+%d+%d over %d%s", room.sidebar, room.columns, room.preview, room.preview_over,
                          room.narrow_bar ? " narrow" : "");
  g_assert_cmpstr (have, ==, expected);
}

static void
test_both (void)
{
  check (1137, TRUE, TRUE, FALSE, "190+687+260 over 0");
  check (1050, TRUE, TRUE, FALSE, "190+600+260 over 0");
  check (1049, TRUE, TRUE, FALSE, "44+775+230 over 0");
  check (874, TRUE, TRUE, FALSE, "44+600+230 over 0");
  check (873, TRUE, TRUE, FALSE, "44+829+0 over 0");
  check (873, TRUE, TRUE, TRUE, "44+829+0 over 260");
  /* Asked for over the columns, it does not come where there is room beside them. */
  check (874, TRUE, FALSE, TRUE, "190+684+0 over 0");
}

static void
test_alone (void)
{
  check (960, FALSE, FALSE, FALSE, "0+960+0 over 0");
  check (860, FALSE, TRUE, FALSE, "0+600+260 over 0");
  check (859, FALSE, TRUE, FALSE, "0+629+230 over 0");
  check (829, FALSE, TRUE, FALSE, "0+829+0 over 0");
  check (790, TRUE, FALSE, FALSE, "190+600+0 over 0");
  check (789, TRUE, FALSE, FALSE, "44+745+0 over 0");
}

static void
test_bar (void)
{
  check (520, FALSE, FALSE, FALSE, "0+520+0 over 0");
  check (519, FALSE, FALSE, FALSE, "0+519+0 over 0 narrow");
  check (564, TRUE, FALSE, FALSE, "44+520+0 over 0");
  check (563, TRUE, FALSE, FALSE, "44+519+0 over 0 narrow");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/room/both", test_both);
  g_test_add_func ("/room/alone", test_alone);
  g_test_add_func ("/room/bar", test_bar);
  return g_test_run ();
}
