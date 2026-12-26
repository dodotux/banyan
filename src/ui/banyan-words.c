/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What is said of a file beside its name. Until its details are read, that is what the order of the folder knows of
 * it, or nothing; what cannot be known, as the size of a folder, is a dash.
 */
#include "banyan-words.h"

#define NONE "—"

/* TEXT, which may be a name somebody has given a file, without what would begin a line of its own: that could say anything, as
 * if Banyan said it. */
char *
banyan_words_in_one (const char *text)
{
  GString *words = g_string_new (NULL);

  for (; *text != '\0'; text = g_utf8_next_char (text))
    {
      gunichar letter = g_utf8_get_char (text);

      /* The signs for the end of a line and of a paragraph. */
      if (g_unichar_iscntrl (letter) || letter == 0x2028 || letter == 0x2029)
        g_string_append (words, "\xe2\x90\xa4");
      else
        g_string_append_unichar (words, letter);
    }
  return g_string_free (words, FALSE);
}

/* As short as tells one day from another: with the hour while that is of use, with the year when it is not NOW's. */
char *
banyan_words_for_time (gint64 modified, GDateTime *now)
{
  g_autoptr (GDateTime) utc = g_date_time_new_from_unix_utc (modified / G_USEC_PER_SEC - (modified % G_USEC_PER_SEC < 0));
  g_autoptr (GDateTime) then = utc != NULL ? g_date_time_to_timezone (utc, g_date_time_get_timezone (now)) : NULL;
  g_autoptr (GDateTime) yesterday = g_date_time_add_days (now, -1);
  int year, month, day, now_year, now_month, now_day;

  if (then == NULL)
    return g_strdup (NONE);
  g_date_time_get_ymd (then, &year, &month, &day);
  g_date_time_get_ymd (now, &now_year, &now_month, &now_day);
  if (year == now_year && month == now_month && day == now_day)
    return g_date_time_format (then, "Today %H:%M");
  if (yesterday != NULL)
    {
      int last_year, last_month, last_day;

      g_date_time_get_ymd (yesterday, &last_year, &last_month, &last_day);
      if (year == last_year && month == last_month && day == last_day)
        return g_date_time_format (then, "Yesterday %H:%M");
    }
  return g_date_time_format (then, year == now_year ? "%-e %b %H:%M" : "%-e %b %Y");
}

/* The caller owns these; empty: it is not known yet. */
char *
banyan_words_for_modified (BanyanFile *file, GDateTime *now)
{
  const BanyanDetails *details = banyan_file_get_details (file);
  gint64 modified = details != NULL ? details->modified : banyan_file_get_facts (file)->modified;

  /* The details of such a link are its own, and the order does not go by them. */
  if (banyan_file_get_kind (file) == BANYAN_KIND_LINK_BROKEN)
    return g_strdup (NONE);
  if (details == NULL && modified == 0)
    return g_strdup ("");
  return banyan_words_for_time (modified, now);
}

char *
banyan_words_for_size (BanyanFile *file)
{
  const BanyanDetails *details = banyan_file_get_details (file);
  gint64 size = details != NULL ? details->size : banyan_file_get_facts (file)->size;
  BanyanKind kind = banyan_file_get_kind (file);

  if (banyan_kind_is_folder (kind) || kind == BANYAN_KIND_LINK_BROKEN || kind == BANYAN_KIND_OTHER)
    return g_strdup (NONE);
  if (details == NULL && size == 0)
    return g_strdup ("");
  return g_format_size ((guint64) size);
}

char *
banyan_words_for_type (BanyanFile *file)
{
  const BanyanDetails *details = banyan_file_get_details (file);

  if (banyan_file_get_kind (file) == BANYAN_KIND_LINK_BROKEN)
    return g_strdup ("Broken link");
  return g_strdup (details != NULL && details->type != NULL ? details->type : "");
}
