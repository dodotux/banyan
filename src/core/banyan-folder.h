/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-file.h"
#include "banyan-sort.h"

G_BEGIN_DECLS

typedef enum
{
  BANYAN_FOLDER_READING,
  BANYAN_FOLDER_READY,
  BANYAN_FOLDER_FAILED, /* banyan_folder_get_error() says why; files read before that are still listed */
} BanyanFolderState;

#define BANYAN_TYPE_FOLDER_STATE (banyan_folder_state_get_type ())
GType banyan_folder_state_get_type (void);

#define BANYAN_TYPE_FOLDER (banyan_folder_get_type ())
G_DECLARE_FINAL_TYPE (BanyanFolder, banyan_folder, BANYAN, FOLDER, GObject)

BanyanFolder *banyan_folder_new (GFile *dir);
void banyan_folder_watch (BanyanFolder *self);
void banyan_folder_load (BanyanFolder *self);
void banyan_folder_reload (BanyanFolder *self);
void banyan_folder_move (BanyanFolder *self, GFile *dir);
void banyan_folder_set_show_times (BanyanFolder *self, gboolean show_times);
void banyan_folder_look_again (BanyanFolder *self, const char *name);

GFile *banyan_folder_get_dir (BanyanFolder *self);
BanyanFolderState banyan_folder_get_state (BanyanFolder *self);
const GError *banyan_folder_get_error (BanyanFolder *self);
gboolean banyan_folder_is_settled (BanyanFolder *self);
gboolean banyan_folder_awaits_links (BanyanFolder *self);
gboolean banyan_folder_find (BanyanFolder *self, const char *name, guint *position);
gboolean banyan_folder_find_prefix (BanyanFolder *self, const char *prefix, guint start, guint *position);
guint banyan_folder_get_n_hidden (BanyanFolder *self);

void banyan_folder_want_details (BanyanFolder *self, BanyanFile *file);
void banyan_folder_drop_details (BanyanFolder *self, BanyanFile *file);

G_END_DECLS
