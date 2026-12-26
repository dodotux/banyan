/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* What a PNG is made of, for the tests that write one by hand. */
#pragma once

#include <string.h>

#include <glib.h>

static inline void
add_number (GByteArray *to, guint32 number)
{
  guint32 there = GUINT32_TO_BE (number);

  g_byte_array_append (to, (const guint8 *) &there, 4);
}

static inline void
add_part (GByteArray *to, const char *kind, const void *data, guint length)
{
  guint begins;
  guint32 sum = 0xffffffff;

  add_number (to, length);
  begins = to->len;
  g_byte_array_append (to, (const guint8 *) kind, 4);
  if (length > 0)
    g_byte_array_append (to, data, length);
  for (guint i = begins; i < to->len; i++)
    {
      sum ^= to->data[i];
      for (int bit = 0; bit < 8; bit++)
        sum = sum >> 1 ^ (0xedb88320 & -(sum & 1));
    }
  add_number (to, ~sum);
}

static inline void
add_header (GByteArray *to, guint32 width, guint32 height)
{
  g_autoptr (GByteArray) header = g_byte_array_new ();

  g_byte_array_append (to, (const guint8 *) "\x89PNG\r\n\x1a\n", 8);
  add_number (header, width);
  add_number (header, height);
  g_byte_array_append (header, (const guint8 *) "\x08\x06\0\0\0", 5);
  add_part (to, "IHDR", header->data, header->len);
}
