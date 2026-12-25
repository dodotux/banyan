/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-file.h"

G_BEGIN_DECLS

/* The nicks are those of the sort-by key of the settings schema. */
typedef enum
{
  BANYAN_SORT_NAME,
  BANYAN_SORT_SIZE,
  BANYAN_SORT_MODIFIED,
  BANYAN_SORT_TYPE,
} BanyanSortBy;

#define BANYAN_TYPE_SORT_BY (banyan_sort_by_get_type ())
GType banyan_sort_by_get_type (void);

typedef struct
{
  BanyanSortBy by;
  gboolean reversed;
  gboolean folders_first;
} BanyanOrder;

/* One file while a folder is being sorted. */
typedef struct
{
  BanyanFile *file; /* owned */
  gsize name;       /* where its name starts in the buffer of keys */
  gsize key;        /* and its key: a thread reads both there, never in the record */
  BanyanFacts facts;
} BanyanEntry;

GArray *banyan_entries_new (void);
gboolean banyan_order_needs_facts (const BanyanOrder *order);

char *banyan_sort_key (const char *name);
int banyan_order_compare (const BanyanOrder *order,
                          const char *name_a, const char *key_a, const BanyanFacts *facts_a,
                          const char *name_b, const char *key_b, const BanyanFacts *facts_b);
void banyan_order_sort (const BanyanOrder *order, GArray *entries, const char *keys);
guint banyan_order_search (const BanyanOrder *order, GPtrArray *files, BanyanFile *file);

G_END_DECLS
