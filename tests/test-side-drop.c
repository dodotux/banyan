/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* Where something that is dragged over the sidebar goes. */
#include <string.h>

#include "banyan-side-drop.h"

#define P BANYAN_SECTION_PLACES
#define F BANYAN_SECTION_FAVORITES
#define D BANYAN_SECTION_DEVICES

/* Three places, one favorite, two devices; and with the favorites empty (a hint), the devices folded. */
static const BanyanSideLine full[] = {
  { 4, 28, P, TRUE, NULL },    { 32, 26, P, FALSE, "home" }, { 58, 26, P, FALSE, "docs" }, { 84, 26, P, FALSE, "music" },
  { 110, 28, F, TRUE, NULL },  { 138, 26, F, FALSE, "f1" },
  { 164, 28, D, TRUE, NULL },  { 192, 26, D, FALSE, "system" }, { 218, 26, D, FALSE, "data" },
};
static const BanyanSideLine bare[] = {
  { 4, 28, P, TRUE, NULL }, { 32, 26, P, FALSE, "home" }, { 58, 28, F, TRUE, NULL }, { 86, 26, F, FALSE, NULL }, { 114, 28, D, TRUE, NULL },
};

/* "P<docs @58": into Places before docs, marked at 58; "=" for a move; "-" nowhere; "F* 5" into line 5. */
static char *
say (const BanyanSideLine *lines, guint n, int y, BanyanDragKind kind, BanyanSection from, const char *id)
{
  BanyanSideDrop drop;
  g_autoptr (GString) text = g_string_new (NULL);

  banyan_side_drop (lines, n, y, kind, from, id, &drop);
  if (!drop.fits)
    return g_strdup ("-");
  g_string_append_printf (text, "%s%c", drop.moves ? "=" : "", "PFD"[drop.section]);
  if (drop.into >= 0)
    g_string_append_printf (text, "* %d", drop.into);
  else if (kind == BANYAN_DRAG_SECTION)
    g_string_append_printf (text, "<%c @%d", drop.before_section < 0 ? '$' : "PFD"[drop.before_section], drop.y);
  else
    g_string_append_printf (text, "<%s @%d", drop.before != NULL ? drop.before : "$", drop.y);
  return g_string_free (g_steal_pointer (&text), FALSE);
}

typedef struct
{
  int y;
  BanyanDragKind kind;
  BanyanSection from;
  const char *id, *expected;
} Case;

static void
check (const BanyanSideLine *lines, guint n, const Case *cases, guint n_cases)
{
  for (guint i = 0; i < n_cases; i++)
    {
      g_autofree char *have = say (lines, n, cases[i].y, cases[i].kind, cases[i].from, cases[i].id);

      g_test_message ("y %d", cases[i].y);
      g_assert_cmpstr (have, ==, cases[i].expected);
    }
}

#define FOLDER BANYAN_DRAG_FOLDER

/* A folder from a column. */
static void
test_folder (void)
{
  static const Case cases[] = {
    { 0, FOLDER, P, NULL, "P<home @32" },  { 10, FOLDER, P, NULL, "P<home @32" }, { 40, FOLDER, P, NULL, "P<home @32" },
    { 50, FOLDER, P, NULL, "P<docs @58" }, { 100, FOLDER, P, NULL, "P<$ @110" },  { 120, FOLDER, P, NULL, "F<f1 @138" },
    { 160, FOLDER, P, NULL, "F<$ @164" },  { 170, FOLDER, P, NULL, "-" },         { 200, FOLDER, P, NULL, "-" },
    { 900, FOLDER, P, NULL, "-" },
  };
  static const Case into[] = { { 60, FOLDER, P, NULL, "F* 3" }, { 100, FOLDER, P, NULL, "F* 3" }, { 120, FOLDER, P, NULL, "-" } };

  check (full, G_N_ELEMENTS (full), cases, G_N_ELEMENTS (cases));
  check (bare, G_N_ELEMENTS (bare), into, G_N_ELEMENTS (into));
}

/* A row of the sidebar: within its section it moves, in another one it is a folder like any. */
static void
test_row (void)
{
  static const Case cases[] = {
    { 40, FOLDER, P, "docs", "=P<home @32" }, { 50, FOLDER, P, "docs", "-" },            { 60, FOLDER, P, "docs", "-" },
    { 80, FOLDER, P, "docs", "-" },           { 100, FOLDER, P, "docs", "=P<$ @110" },   { 90, FOLDER, P, "home", "=P<music @84" },
    { 150, FOLDER, P, "docs", "F<f1 @138" },  { 155, FOLDER, F, "f1", "-" },             { 100, FOLDER, F, "f1", "P<$ @110" },
    { 195, FOLDER, D, "data", "=D<system @192" }, { 100, FOLDER, D, "data", "P<$ @110" },
    { 195, BANYAN_DRAG_DEVICE, D, "data", "=D<system @192" }, { 100, BANYAN_DRAG_DEVICE, D, "data", "-" },
    { 195, FOLDER, P, "docs", "-" },          { 900, FOLDER, D, "system", "=D<$ @244" },
  };

  check (full, G_N_ELEMENTS (full), cases, G_N_ELEMENTS (cases));
}

static void
test_section (void)
{
  static const Case cases[] = {
    { 0, BANYAN_DRAG_SECTION, D, NULL, "=D<P @4" },     { 100, BANYAN_DRAG_SECTION, D, NULL, "=D<F @110" },
    { 160, BANYAN_DRAG_SECTION, D, NULL, "-" },         { 300, BANYAN_DRAG_SECTION, D, NULL, "-" },
    { 20, BANYAN_DRAG_SECTION, P, NULL, "-" },          { 100, BANYAN_DRAG_SECTION, P, NULL, "-" },
    { 150, BANYAN_DRAG_SECTION, P, NULL, "=P<D @164" }, { 300, BANYAN_DRAG_SECTION, P, NULL, "=P<$ @244" },
    { 100, BANYAN_DRAG_SECTION, F, NULL, "-" },         { 300, BANYAN_DRAG_SECTION, F, NULL, "=F<$ @244" },
    { 10, BANYAN_DRAG_SECTION, F, NULL, "=F<P @4" },
  };

  check (full, G_N_ELEMENTS (full), cases, G_N_ELEMENTS (cases));
}

static void
test_nothing (void)
{
  BanyanSideDrop drop;

  banyan_side_drop (NULL, 0, 10, FOLDER, P, NULL, &drop);
  g_assert_false (drop.fits);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/side-drop/folder", test_folder);
  g_test_add_func ("/side-drop/row", test_row);
  g_test_add_func ("/side-drop/section", test_section);
  g_test_add_func ("/side-drop/nothing", test_nothing);
  return g_test_run ();
}
