/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-sort.h"

G_BEGIN_DECLS

/* What a name in a folder turned out to be now. */
typedef struct
{
  char *name;
  enum { BANYAN_PROBE_FOUND, BANYAN_PROBE_GONE, BANYAN_PROBE_FAILED } result;
  BanyanFacts facts;
} BanyanProbe;

/* The icon of one file, for a row on the screen. */
typedef struct
{
  BanyanFile *file; /* owned; the reading thread does not look into it */
  char *name;
  GIcon *icon; /* NULL: could not be read */
} BanyanDetail;

typedef void (*BanyanPartFunc) (GArray *entries, gpointer data);

GArray *banyan_read_folder (GFile *dir, const BanyanOrder *order, GPtrArray *known,
                            BanyanPartFunc part, gpointer data,
                            GCancellable *cancellable, GError **error);

GArray *banyan_probes_new (void);
void banyan_probe (GFile *dir, const BanyanOrder *order, GArray *probes, GCancellable *cancellable);

GArray *banyan_details_new (void);
void banyan_read_details (GFile *dir, GArray *details, GCancellable *cancellable);

G_END_DECLS
