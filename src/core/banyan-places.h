/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-bookmarks.h"
#include "banyan-disks.h"

G_BEGIN_DECLS

/* The parts of the sidebar. */
typedef enum
{
  BANYAN_SECTION_PLACES,
  BANYAN_SECTION_FAVORITES,
  BANYAN_SECTION_DEVICES,
  BANYAN_N_SECTIONS
} BanyanSection;

typedef struct
{
  BanyanSection section;
  char *id;       /* what the settings call it */
  char *name;
  GIcon *icon;    /* of one colour */
  GFile *file;    /* where it leads; NULL: a disk that is not connected */
  GFile *root;    /* what belongs to it: that folder, or the whole disk; NULL as above */
  double used;    /* how full the disk is, 0 to 1; less than 0: no disk, or not known */
  gboolean shown; /* not hidden by the user */
  gboolean here;  /* on this machine and on its disk, as far as is known */
} BanyanSpot;

BanyanSpot *banyan_spot_copy (const BanyanSpot *self);
void banyan_spot_free (BanyanSpot *self);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (BanyanSpot, banyan_spot_free)

const char *banyan_section_id (BanyanSection section);
const char *banyan_section_name (BanyanSection section);

/* Lists of names, as the settings keep them. */
char **banyan_names_without (const char *const *names, const char *name);
char **banyan_names_put (const char *const *names, const char *name, const char *before);
char **banyan_names_restore (const char *const *names, const char *name, const char *const *order);

#define BANYAN_TYPE_PLACES (banyan_places_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPlaces, banyan_places, BANYAN, PLACES, GObject)

BanyanPlaces *banyan_places_new (GSettings *settings, BanyanBookmarks *bookmarks, BanyanDisks *disks);
void banyan_places_start (BanyanPlaces *self);
gboolean banyan_places_started (BanyanPlaces *self);
void banyan_places_refresh (BanyanPlaces *self);
BanyanDisks *banyan_places_get_disks (BanyanPlaces *self);

GArray *banyan_places_get_sections (BanyanPlaces *self);
gboolean banyan_places_no_favorites (BanyanPlaces *self);
GPtrArray *banyan_places_get (BanyanPlaces *self, BanyanSection section);
GFile *banyan_places_dup_top (BanyanPlaces *self, GFile *dir);

gboolean banyan_places_section_shown (BanyanPlaces *self, BanyanSection section);
void banyan_places_show_section (BanyanPlaces *self, BanyanSection section, gboolean show);
gboolean banyan_places_folded (BanyanPlaces *self, BanyanSection section);
void banyan_places_fold (BanyanPlaces *self, BanyanSection section, gboolean fold);
void banyan_places_show (BanyanPlaces *self, BanyanSection section, const char *id, gboolean show);
void banyan_places_move_section (BanyanPlaces *self, BanyanSection section, int before);
void banyan_places_move (BanyanPlaces *self, BanyanSection section, const char *id, const char *before);
void banyan_places_add (BanyanPlaces *self, BanyanSection section, GFile *dir);
void banyan_places_put (BanyanPlaces *self, BanyanSection section, GFile *dir, const char *before);
void banyan_places_remove_favorite (BanyanPlaces *self, const char *id);
void banyan_places_finish (BanyanPlaces *self);

G_END_DECLS
