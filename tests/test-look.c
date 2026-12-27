/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * How the fields of the list share the room, and what they say: a name keeps its room before the other fields get
 * any; a time is as short as tells one day from another; what is not known is not made up. Needs no display.
 */
#include "banyan-look.h"
#include "banyan-words.h"

#include <locale.h>

static void
check_widths (int room, int name, int modified, int size, int type)
{
  static const int own[BANYAN_N_FIELDS] = { 0, 150, 76, 150 };
  int widths[BANYAN_N_FIELDS];

  banyan_fields_fill (own, room, widths);
  g_assert_cmpint (widths[BANYAN_FIELD_NAME], ==, name);
  g_assert_cmpint (widths[BANYAN_FIELD_MODIFIED], ==, modified);
  g_assert_cmpint (widths[BANYAN_FIELD_SIZE], ==, size);
  g_assert_cmpint (widths[BANYAN_FIELD_TYPE], ==, type);
}

static void
test_fields (void)
{
  check_widths (938, 562, 150, 76, 150);
  check_widths (536, 160, 150, 76, 150);
  check_widths (535, 309, 150, 76, 0);
  check_widths (386, 160, 150, 76, 0);
  check_widths (385, 309, 0, 76, 0);
  check_widths (236, 160, 0, 76, 0);
  check_widths (235, 235, 0, 0, 0);
  check_widths (0, 0, 0, 0, 0);
}

static void
test_icon (void)
{
  BanyanLook *look = banyan_look_new (BANYAN_LOOK_LIST);

  g_assert_cmpint (banyan_look_icon (look), ==, 16);
  look->row_height = 27;
  g_assert_cmpint (banyan_look_icon (look), ==, 20);
  look->row_height = 35;
  g_assert_cmpint (banyan_look_icon (look), ==, 24);
  g_assert_cmpint (banyan_look_emblem (look), ==, 12);
  look->row_height = 36;
  g_assert_cmpint (banyan_look_icon (look), ==, 32);
  g_assert_cmpint (banyan_look_emblem (look), ==, 12);
  look->row_height = 54;
  g_assert_cmpint (banyan_look_icon (look), ==, 48);
  g_assert_cmpint (banyan_look_emblem (look), ==, 16);
  banyan_look_unref (look);
}

/* Thumbnails: in the list from a row of 36 on, among icons always, in the columns never. */
static void
test_thumb (void)
{
  BanyanLook *look = banyan_look_new (BANYAN_LOOK_LIST);
  int width, height;

  look->row_height = 35;
  g_assert_false (banyan_look_thumb (look, &width, &height));
  look->row_height = 36;
  g_assert_true (banyan_look_thumb (look, &width, &height));
  g_assert_cmpint (width, ==, 32);
  g_assert_cmpint (height, ==, 32);
  look->kind = BANYAN_LOOK_COLUMN;
  g_assert_false (banyan_look_thumb (look, &width, &height));
  look->kind = BANYAN_LOOK_ICONS;
  look->icon_size = 48;
  g_assert_true (banyan_look_thumb (look, &width, &height));
  g_assert_cmpint (width, ==, 76);
  g_assert_cmpint (height, ==, 48);
  look->icon_size = 256;
  g_assert_true (banyan_look_thumb (look, &width, &height));
  g_assert_cmpint (width, ==, 284);
  g_assert_cmpint (height, ==, 256);
  banyan_look_unref (look);
}

static void
test_tiles (void)
{
  BanyanLook *look = banyan_look_new (BANYAN_LOOK_ICONS);

  g_assert_cmpint (banyan_look_icon (look), ==, 64);
  g_assert_cmpint (banyan_look_emblem (look), ==, 20);
  g_assert_cmpint (banyan_look_tile (look), ==, 96);
  g_assert_cmpuint (banyan_look_seen (look, 960), ==, 10);
  g_assert_cmpuint (banyan_look_seen (look, 959), ==, 9);
  look->spacing = 24;
  g_assert_cmpuint (banyan_look_seen (look, 960), ==, 8);
  look->icon_size = 128;
  g_assert_cmpint (banyan_look_emblem (look), ==, 44);
  g_assert_cmpuint (banyan_look_seen (look, 100), ==, 1);
  /* The sign of a link has a size at which nobody misses it. */
  look->icon_size = 256;
  g_assert_cmpint (banyan_look_emblem (look), ==, 48);
  banyan_look_unref (look);
}

/* In the strip below a large picture: thumbnails at any size, and no larger than there is a use for. */
static void
test_strip (void)
{
  BanyanLook *look = banyan_look_new (BANYAN_LOOK_STRIP);
  int width, height;

  g_assert_true (look->names);
  g_assert_cmpint (banyan_look_icon (look), ==, 64);
  g_assert_cmpint (banyan_look_tile (look), ==, 108);
  g_assert_true (banyan_look_thumb (look, &width, &height));
  g_assert_cmpint (width, ==, 92);
  g_assert_cmpint (height, ==, 64);
  look->icon_size = 48;
  g_assert_true (banyan_look_thumb (look, &width, &height));
  g_assert_cmpint (banyan_look_zoom (BANYAN_LOOK_STRIP, 48, -1), ==, 48);
  g_assert_cmpint (banyan_look_zoom (BANYAN_LOOK_STRIP, 64, 1), ==, 96);
  g_assert_cmpint (banyan_look_zoom (BANYAN_LOOK_STRIP, 128, 1), ==, BANYAN_STRIP_ICON_MAX);
  g_assert_cmpint (banyan_look_zoom (BANYAN_LOOK_STRIP, 256, -1), ==, 96);
  banyan_look_unref (look);
}

static void
check_zoom (BanyanLookKind kind, int now, int smaller, int larger)
{
  g_assert_cmpint (banyan_look_zoom (kind, now, -1), ==, smaller);
  g_assert_cmpint (banyan_look_zoom (kind, now, 1), ==, larger);
}

/* A step leads to another size of the icon each time, and from a size between two steps to the nearest one. */
static void
test_zoom (void)
{
  BanyanLook *look = banyan_look_new (BANYAN_LOOK_LIST);
  int size = BANYAN_ROW_HEIGHT_MIN;

  check_zoom (BANYAN_LOOK_ICONS, 48, 48, 64);
  check_zoom (BANYAN_LOOK_ICONS, 64, 48, 96);
  check_zoom (BANYAN_LOOK_ICONS, 72, 64, 96);
  check_zoom (BANYAN_LOOK_ICONS, 160, 128, 192);
  check_zoom (BANYAN_LOOK_ICONS, 256, 192, 256);
  check_zoom (BANYAN_LOOK_LIST, 24, 24, 28);
  check_zoom (BANYAN_LOOK_LIST, 33, 32, 40);
  check_zoom (BANYAN_LOOK_LIST, 56, 40, 56);
  check_zoom (BANYAN_LOOK_COLUMN, 28, 24, 32);
  check_zoom (BANYAN_LOOK_COLUMN, 32, 28, 32);
  /* What the settings say may be beyond what the columns go to. */
  check_zoom (BANYAN_LOOK_COLUMN, 56, 28, 32);
  g_assert_cmpint (banyan_look_zoom (BANYAN_LOOK_ICONS, 64, 3), ==, 160);
  g_assert_cmpint (banyan_look_zoom (BANYAN_LOOK_ICONS, 64, -9), ==, 48);
  while (size < BANYAN_LIST_ROW_HEIGHT_MAX)
    {
      int icon;

      look->row_height = size;
      icon = banyan_look_icon (look);
      look->row_height = size = banyan_look_zoom (BANYAN_LOOK_LIST, size, 1);
      g_assert_cmpint (banyan_look_icon (look), >, icon);
    }
  banyan_look_unref (look);
}

static void
check_time (GDateTime *now, int year, int month, int day, int hour, int minute, const char *expected)
{
  g_autoptr (GDateTime) then = g_date_time_new (g_date_time_get_timezone (now), year, month, day, hour, minute, 59);
  g_autofree char *words = banyan_words_for_time (g_date_time_to_unix (then) * G_USEC_PER_SEC, now);

  g_assert_cmpstr (words, ==, expected);
}

static void
test_time (void)
{
  g_autoptr (GTimeZone) zone = g_time_zone_new_offset (4 * 3600);
  g_autoptr (GDateTime) now = g_date_time_new (zone, 2026, 1, 1, 9, 30, 0);
  g_autofree char *absurd = NULL;
  g_autofree char *old = NULL;

  check_time (now, 2026, 1, 1, 0, 0, "Today 00:00");
  check_time (now, 2026, 1, 1, 23, 59, "Today 23:59");
  /* The day before is in another year. */
  check_time (now, 2025, 12, 31, 23, 59, "Yesterday 23:59");
  check_time (now, 2025, 12, 30, 9, 5, "30 Dec 2025");
  check_time (now, 2026, 1, 2, 0, 0, "2 Jan 00:00");
  check_time (now, 2027, 3, 4, 0, 0, "4 Mar 2027");
  old = banyan_words_for_time (-1, now);
  g_assert_cmpstr (old, ==, "1 Jan 1970");
  absurd = banyan_words_for_time (G_MAXINT64, now);
  g_assert_cmpstr (absurd, ==, "—");
}

static void
check_file (BanyanKind kind, gint64 size, gint64 modified, gboolean read, const char *in_size, const char *in_time, const char *in_type)
{
  g_autoptr (GDateTime) now = g_date_time_new_utc (2026, 12, 25, 12, 0, 0);
  g_autoptr (BanyanFile) file = banyan_file_new ("a", &(BanyanFacts) { .kind = kind, .size = read ? 0 : size, .modified = read ? 0 : modified });
  g_autofree char *its_size = NULL, *its_time = NULL, *its_type = NULL;

  if (read)
    banyan_file_take_details (file, &(BanyanDetails) { .icon = g_themed_icon_new ("x"), .type = "A thing", .size = size, .modified = modified });
  its_size = banyan_words_for_size (file);
  its_time = banyan_words_for_modified (file, now);
  its_type = banyan_words_for_type (file);
  g_assert_cmpstr (its_size, ==, in_size);
  g_assert_cmpstr (its_time, ==, in_time);
  g_assert_cmpstr (its_type, ==, in_type);
}

static void
test_file (void)
{
  const gint64 noon = G_GINT64_CONSTANT (1798200000) * G_USEC_PER_SEC; /* 2026-12-25 12:00 */

  check_file (BANYAN_KIND_FILE, 2500, noon, TRUE, "2.5\302\240kB", "Today 12:00", "A thing");
  /* Before the details are read: what the order had to know, or nothing. */
  check_file (BANYAN_KIND_FILE, 2500, noon, FALSE, "2.5\302\240kB", "Today 12:00", "");
  check_file (BANYAN_KIND_FILE, 0, 0, FALSE, "", "", "");
  check_file (BANYAN_KIND_FILE, 0, noon, TRUE, "0 bytes", "Today 12:00", "A thing");
  check_file (BANYAN_KIND_FOLDER, 4096, noon, TRUE, "—", "Today 12:00", "A thing");
  check_file (BANYAN_KIND_LINK_FOLDER, 4096, noon, TRUE, "—", "Today 12:00", "A thing");
  check_file (BANYAN_KIND_LINK_FILE, 1000, noon, TRUE, "1.0\302\240kB", "Today 12:00", "A thing");
  check_file (BANYAN_KIND_LINK_BROKEN, 0, 0, FALSE, "—", "—", "Broken link");
  /* What is read of it is its own, for the icon. */
  check_file (BANYAN_KIND_LINK_BROKEN, 7, noon, TRUE, "—", "—", "Broken link");
}

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C.UTF-8");
  g_setenv ("TZ", "UTC", TRUE);
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/look/fields", test_fields);
  g_test_add_func ("/look/icon", test_icon);
  g_test_add_func ("/look/thumb", test_thumb);
  g_test_add_func ("/look/tiles", test_tiles);
  g_test_add_func ("/look/strip", test_strip);
  g_test_add_func ("/look/zoom", test_zoom);
  g_test_add_func ("/look/time", test_time);
  g_test_add_func ("/look/file", test_file);
  return g_test_run ();
}
