/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* Who gives way in a narrow window: no window needed. */
#include "banyan-room.h"

static void
check (int width, int sidebar, gboolean preview, gboolean over, const char *expected)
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
  check (1137, 190, TRUE, FALSE, "190+687+260 over 0");
  check (1050, 190, TRUE, FALSE, "190+600+260 over 0");
  check (1049, 190, TRUE, FALSE, "44+775+230 over 0");
  check (874, 190, TRUE, FALSE, "44+600+230 over 0");
  /* Without room for the pane the sidebar is as it would be without it. */
  check (873, 190, TRUE, FALSE, "190+683+0 over 0");
  check (873, 190, TRUE, TRUE, "190+683+0 over 260");
  check (789, 190, TRUE, TRUE, "44+745+0 over 260");
  /* Asked for over the columns, it does not come where there is room beside them. */
  check (874, 190, FALSE, TRUE, "190+684+0 over 0");
}

static void
test_alone (void)
{
  check (960, 0, FALSE, FALSE, "0+960+0 over 0");
  check (860, 0, TRUE, FALSE, "0+600+260 over 0");
  check (859, 0, TRUE, FALSE, "0+629+230 over 0");
  check (829, 0, TRUE, FALSE, "0+829+0 over 0");
  check (790, 190, FALSE, FALSE, "190+600+0 over 0");
  check (789, 190, FALSE, FALSE, "44+745+0 over 0");
}

static void
test_bar (void)
{
  check (520, 0, FALSE, FALSE, "0+520+0 over 0");
  check (519, 0, FALSE, FALSE, "0+519+0 over 0 narrow");
  check (564, 190, FALSE, FALSE, "44+520+0 over 0");
  check (563, 190, FALSE, FALSE, "44+519+0 over 0 narrow");
}

/* A sidebar with a width of its own: what it has over the usual one goes first, then its names. */
static void
test_own (void)
{
  check (1000, 400, FALSE, FALSE, "400+600+0 over 0");
  check (999, 400, FALSE, FALSE, "399+600+0 over 0");
  check (790, 400, FALSE, FALSE, "190+600+0 over 0");
  check (789, 400, FALSE, FALSE, "44+745+0 over 0");
  check (1050, 300, TRUE, FALSE, "190+600+260 over 0");
  check (1049, 300, TRUE, FALSE, "44+775+230 over 0");
  check (740, 140, FALSE, FALSE, "140+600+0 over 0");
  check (739, 140, FALSE, FALSE, "44+695+0 over 0");
  check (1200, 139, FALSE, FALSE, "44+1156+0 over 0");
  check (1200, 44, TRUE, FALSE, "44+896+260 over 0");
  check (1200, 4000, FALSE, FALSE, "400+800+0 over 0");
}

static void
test_drag (void)
{
  static const int drags[][3] = { { -50, 400, 44 }, { 91, 400, 44 }, { 92, 400, 140 }, { 141, 400, 141 },
                                  { 390, 400, 390 }, { 401, 400, 400 }, { 390, 358, 358 }, { 100, 140, 140 } };

  for (guint i = 0; i < G_N_ELEMENTS (drags); i++)
    g_assert_cmpint (banyan_room_drag (drags[i][0], drags[i][1]), ==, drags[i][2]);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/room/both", test_both);
  g_test_add_func ("/room/alone", test_alone);
  g_test_add_func ("/room/bar", test_bar);
  g_test_add_func ("/room/own", test_own);
  g_test_add_func ("/room/drag", test_drag);
  return g_test_run ();
}
