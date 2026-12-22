/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The order of a folder (docs/interface.md, "Settings and state"): needs no disk and no display.
 */
#include <locale.h>
#include <string.h>

#include "banyan-sort.h"

/* One file of a case: a name, whether it is a folder, a size, a time. */
typedef struct
{
  const char *name;
  BanyanKind kind;
  gint64 size;
  gint64 modified;
} Sample;

static void
check_order (BanyanOrder order, const Sample *samples, guint n, const char *expected)
{
  g_autoptr (GArray) entries = banyan_entries_new ();
  g_autoptr (GString) keys = g_string_new (NULL);
  g_autoptr (GString) names = g_string_new (NULL);
  g_autoptr (GPtrArray) one_by_one = g_ptr_array_new_with_free_func (g_object_unref);

  for (guint i = 0; i < n; i++)
    {
      BanyanEntry entry = { 0 };
      g_autofree char *key = banyan_sort_key (samples[i].name);

      entry.facts.kind = samples[i].kind;
      entry.facts.size = samples[i].size;
      entry.facts.modified = samples[i].modified;
      entry.facts.type = banyan_type_of_name (samples[i].name, samples[i].kind);
      entry.file = banyan_file_new (samples[i].name, &entry.facts);
      entry.name = keys->len;
      g_string_append_len (keys, samples[i].name, (gssize) strlen (samples[i].name) + 1);
      entry.key = keys->len;
      g_string_append_len (keys, key, (gssize) strlen (key) + 1);
      g_array_append_val (entries, entry);
      g_ptr_array_insert (one_by_one, (int) banyan_order_search (&order, one_by_one, entry.file),
                          g_object_ref (entry.file));
    }
  banyan_order_sort (&order, entries, keys->str);
  for (guint i = 0; i < n; i++)
    {
      BanyanFile *file = g_array_index (entries, BanyanEntry, i).file;

      g_string_append_printf (names, "%s%s", i > 0 ? "|" : "", banyan_file_get_name (file));
      /* Files put in place one at a time end up where the whole sort puts them. */
      g_assert_true (file == g_ptr_array_index (one_by_one, i));
    }
  g_assert_cmpstr (names->str, ==, expected);
}

#define CHECK(order_, expected_, ...) \
  G_STMT_START { \
    const Sample samples_[] = { __VA_ARGS__ }; \
    check_order ((BanyanOrder) order_, samples_, G_N_ELEMENTS (samples_), expected_); \
  } G_STMT_END
#define ORDER(...) { __VA_ARGS__ }
#define FILE_(name_) { name_, BANYAN_KIND_FILE, 0, 0 }
#define FOLDER_(name_) { name_, BANYAN_KIND_FOLDER, 0, 0 }

static void
test_numbers (void)
{
  CHECK (ORDER (BANYAN_SORT_NAME, FALSE, TRUE), "file1|file2|file10|file11",
         FILE_ ("file10"), FILE_ ("file2"), FILE_ ("file11"), FILE_ ("file1"));
}

static void
test_folders_first (void)
{
  CHECK (ORDER (BANYAN_SORT_NAME, FALSE, TRUE), "b|d|z|a|c",
         FILE_ ("a"), FOLDER_ ("b"), FILE_ ("c"), FOLDER_ ("d"), { "z", BANYAN_KIND_LINK_FOLDER, 0, 0 });
  CHECK (ORDER (BANYAN_SORT_NAME, FALSE, FALSE), "a|b|c|d", FILE_ ("a"), FOLDER_ ("d"), FILE_ ("c"), FOLDER_ ("b"));
}

static void
test_reversed (void)
{
  /* Folders stay first; each group is reversed. */
  CHECK (ORDER (BANYAN_SORT_NAME, TRUE, TRUE), "d|b|c|a", FILE_ ("a"), FOLDER_ ("b"), FILE_ ("c"), FOLDER_ ("d"));
}

static void
test_size (void)
{
  const Sample small = { "small", BANYAN_KIND_FILE, 1, 0 }, big = { "big", BANYAN_KIND_FILE, 5000000000, 0 };
  const Sample same_b = { "same-b", BANYAN_KIND_FILE, 7, 0 }, same_a = { "same-a", BANYAN_KIND_FILE, 7, 0 };

  CHECK (ORDER (BANYAN_SORT_SIZE, FALSE, TRUE), "dir1|dir2|small|same-a|same-b|big",
         big, same_b, FOLDER_ ("dir2"), small, same_a, FOLDER_ ("dir1"));
  /* Equal sizes stay in the order of their names. */
  CHECK (ORDER (BANYAN_SORT_SIZE, TRUE, TRUE), "dir1|dir2|big|same-a|same-b|small",
         same_b, small, FOLDER_ ("dir2"), big, same_a, FOLDER_ ("dir1"));
  CHECK (ORDER (BANYAN_SORT_SIZE, FALSE, FALSE), "dir|small|big", big, small, FOLDER_ ("dir"));
}

static void
test_modified (void)
{
  CHECK (ORDER (BANYAN_SORT_MODIFIED, FALSE, FALSE), "old|folder|new",
         { "new", BANYAN_KIND_FILE, 0, 30 }, { "folder", BANYAN_KIND_FOLDER, 0, 20 }, { "old", BANYAN_KIND_FILE, 0, 10 });
}

static void
test_type (void)
{
  CHECK (ORDER (BANYAN_SORT_TYPE, FALSE, TRUE), "dir|b.png|z.png|a.txt|c.txt",
         FILE_ ("z.png"), FILE_ ("c.txt"), FOLDER_ ("dir"), FILE_ ("a.txt"), FILE_ ("b.png"));
}

static void
test_other_names (void)
{
  /* Three Cyrillic letters, in alphabetical order. */
  CHECK (ORDER (BANYAN_SORT_NAME, FALSE, TRUE), "\u0430|\u0431|\u0432",
         FILE_ ("\u0432"), FILE_ ("\u0430"), FILE_ ("\u0431"));
  /* Two names that are not UTF-8 look the same and still have an order of their own. */
  CHECK (ORDER (BANYAN_SORT_NAME, FALSE, TRUE), "\xe0|\xe1", FILE_ ("\xe1"), FILE_ ("\xe0"));
}

int
main (int argc, char **argv)
{
  setlocale (LC_ALL, "C.UTF-8");
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/sort/numbers", test_numbers);
  g_test_add_func ("/sort/folders-first", test_folders_first);
  g_test_add_func ("/sort/reversed", test_reversed);
  g_test_add_func ("/sort/size", test_size);
  g_test_add_func ("/sort/modified", test_modified);
  g_test_add_func ("/sort/type", test_type);
  g_test_add_func ("/sort/other-names", test_other_names);
  return g_test_run ();
}
