/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* Who gives way in a narrow window: no window needed. */
#include "banyan-room.h"

static void
check (int width, int sidebar, int preview, int over, const char *expected)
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
  check (1137, 190, 260, 0, "190+687+260 over 0");
  check (1050, 190, 260, 0, "190+600+260 over 0");
  check (1049, 190, 260, 0, "44+745+260 over 0");
  check (874, 190, 260, 0, "44+600+230 over 0");
  /* Without room for the pane the sidebar is as it would be without it. */
  check (873, 190, 260, 0, "190+683+0 over 0");
  check (873, 190, 260, 260, "190+683+0 over 260");
  check (789, 190, 260, 260, "44+745+0 over 260");
  /* Asked for over the columns, it does not come where there is room beside them. */
  check (874, 190, 0, 260, "190+684+0 over 0");
}

static void
test_alone (void)
{
  check (960, 0, 0, 0, "0+960+0 over 0");
  check (860, 0, 260, 0, "0+600+260 over 0");
  check (859, 0, 260, 0, "0+600+259 over 0");
  check (829, 0, 260, 0, "0+829+0 over 0");
  check (790, 190, 0, 0, "190+600+0 over 0");
  check (789, 190, 0, 0, "44+745+0 over 0");
}

static void
test_bar (void)
{
  check (520, 0, 0, 0, "0+520+0 over 0");
  check (519, 0, 0, 0, "0+519+0 over 0 narrow");
  check (498, 190, 0, 0, "44+454+0 over 0 narrow");
  check (564, 190, 0, 0, "44+520+0 over 0");
  check (563, 190, 0, 0, "44+519+0 over 0 narrow");
}

/* A sidebar with a width of its own: what it has over the usual one goes first, then its names. */
static void
test_own (void)
{
  check (1000, 400, 0, 0, "400+600+0 over 0");
  check (999, 400, 0, 0, "399+600+0 over 0");
  check (790, 400, 0, 0, "190+600+0 over 0");
  check (789, 400, 0, 0, "44+745+0 over 0");
  check (1050, 300, 260, 0, "190+600+260 over 0");
  check (1049, 300, 260, 0, "44+745+260 over 0");
  check (740, 140, 0, 0, "140+600+0 over 0");
  check (739, 140, 0, 0, "44+695+0 over 0");
  check (1200, 139, 0, 0, "44+1156+0 over 0");
  check (1200, 44, 260, 0, "44+896+260 over 0");
  check (1200, 4000, 0, 0, "400+800+0 over 0");
}

/* The same of the pane: what it has over the usual goes after that of the sidebar and before the names there. */
static void
test_own_preview (void)
{
  check (1137, 190, 600, 0, "190+600+347 over 0");
  check (1137, 300, 600, 0, "190+600+347 over 0");
  check (1137, 300, 300, 0, "237+600+300 over 0");
  check (1137, 190, 200, 0, "190+747+200 over 0");
  check (1050, 190, 600, 0, "190+600+260 over 0");
  /* The names are gone: their room is for who asks for more. */
  check (1049, 190, 600, 0, "44+600+405 over 0");
  check (1049, 190, 259, 0, "190+600+259 over 0");
  check (958, 190, 600, 0, "44+600+314 over 0");
  check (958, 190, 260, 0, "44+654+260 over 0");
  check (903, 190, 260, 0, "44+600+259 over 0");
  check (874, 190, 600, 0, "44+600+230 over 0");
  check (874, 190, 200, 0, "44+630+200 over 0");
  check (873, 190, 200, 0, "190+683+0 over 0");
  check (2000, 400, 600, 0, "400+1000+600 over 0");
  /* Widths nobody can have chosen. */
  check (2000, 190, 9999, 0, "190+1210+600 over 0");
  check (2000, 190, 1, 0, "190+1610+200 over 0");
  /* Over the files it leaves 200 of them, but has its usual width in any window. */
  check (873, 190, 600, 600, "190+683+0 over 483");
  check (700, 190, 0, 200, "44+656+0 over 200");
  check (480, 190, 0, 600, "44+436+0 over 260 narrow");
}

static void
check_most (int width, int sidebar, int preview, int over, int sidebar_most, int preview_most)
{
  BanyanPanels panels = { sidebar, preview, over };
  BanyanRoom room;

  banyan_room_share (width, &panels, &room);
  g_assert_cmpint (room.sidebar_most, ==, sidebar_most);
  g_assert_cmpint (room.preview_most, ==, preview_most);
}

/* How far either edge may be dragged. */
static void
test_most (void)
{
  check_most (1137, 190, 260, 0, 277, 347);
  check_most (1137, 190, 600, 0, 190, 347);
  /* Out of its icons the sidebar gets the room it needs from the pane. */
  check_most (1137, 44, 600, 0, 190, 493);
  check_most (1049, 190, 600, 0, 189, 405);
  check_most (958, 190, 260, 0, 98, 314);
  check_most (2000, 190, 260, 0, 400, 600);
  check_most (873, 190, 0, 260, 273, 483);
  check_most (480, 190, 0, 260, -120, 260);
}

static void
test_drag (void)
{
  static const int drags[][3] = { { -50, 400, 44 }, { 91, 400, 44 }, { 92, 400, 140 }, { 141, 400, 141 },
                                  { 390, 400, 390 }, { 401, 400, 400 }, { 390, 358, 358 }, { 100, 140, 140 } };

  for (guint i = 0; i < G_N_ELEMENTS (drags); i++)
    g_assert_cmpint (banyan_room_drag (drags[i][0], drags[i][1]), ==, drags[i][2]);
  g_assert_cmpint (banyan_room_drag_preview (320, 314), ==, 314);
  g_assert_cmpint (banyan_room_drag_preview (300, 314), ==, 300);
  g_assert_cmpint (banyan_room_drag_preview (-20, 314), ==, 200);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/room/both", test_both);
  g_test_add_func ("/room/alone", test_alone);
  g_test_add_func ("/room/bar", test_bar);
  g_test_add_func ("/room/own", test_own);
  g_test_add_func ("/room/own-preview", test_own_preview);
  g_test_add_func ("/room/most", test_most);
  g_test_add_func ("/room/drag", test_drag);
  return g_test_run ();
}
