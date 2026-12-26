/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-sort.h"

G_BEGIN_DECLS

/* All that BanyanFacts are made of. */
#define BANYAN_FACTS \
  G_FILE_ATTRIBUTE_STANDARD_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," \
  G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC

/* And BanyanDetails, for which a link is followed. */
#define BANYAN_DETAILS \
  G_FILE_ATTRIBUTE_STANDARD_ICON "," G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," \
  G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC

gint64 banyan_modified_from_info (GFileInfo *info);
gboolean banyan_details_from_info (BanyanDetails *details, GFileInfo *info);
void banyan_facts_from_info (BanyanFacts *facts, GFileInfo *info, const BanyanOrder *order);
void banyan_facts_fit (BanyanFacts *facts, const char *name, const BanyanOrder *order);

/* What a name in a folder turned out to be now. */
typedef struct
{
  char *name;
  enum { BANYAN_PROBE_FOUND, BANYAN_PROBE_GONE, BANYAN_PROBE_FAILED } result;
  BanyanFacts facts;
} BanyanProbe;

/* The details of one file, for a row on the screen. */
typedef struct
{
  BanyanFile *file; /* owned; the reading thread does not look into it */
  char *name;
  BanyanDetails details; /* without an icon: they could not be read */
} BanyanDetail;

/* The records a folder has before it is read again, with their names as they were then: the main thread
 * may rename a record while the reading, given up, still waits for the disk. */
typedef struct
{
  GPtrArray *files; /* owned */
  GString *names;   /* theirs, in the same order, each with its zero */
  GHashTable *links; /* BanyanFile -> BanyanFacts: what those that are links were found to be */
} BanyanKnown;

BanyanKnown *banyan_known_new (GPtrArray *files);
void banyan_known_free (BanyanKnown *known);

typedef void (*BanyanPartFunc) (GArray *entries, gpointer data);
/* The name of an entry is NAMES from its `name` on. */
typedef void (*BanyanLinksFunc) (GArray *entries, const char *names, gpointer data);

guint64 banyan_folder_stamp (GFile *dir, GCancellable *cancellable);

GArray *banyan_read_folder (GFile *dir, const BanyanOrder *order, const BanyanKnown *known,
                            BanyanPartFunc part, BanyanLinksFunc links, gpointer data,
                            GCancellable *cancellable, GError **error);

GArray *banyan_probes_new (void);
void banyan_probe (GFile *dir, const BanyanOrder *order, GArray *probes, GCancellable *cancellable);
void banyan_probe_links (GFile *dir, GArray *probes, GPtrArray *links, GCancellable *cancellable);

GArray *banyan_details_new (void);
void banyan_read_details (GFile *dir, GArray *details, GCancellable *cancellable);

G_END_DECLS
