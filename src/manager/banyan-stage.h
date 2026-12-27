/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-file.h"

G_BEGIN_DECLS

/* How the pictures lie. */
typedef enum
{
  BANYAN_STAGE_ONE,   /* one, as large as there is room */
  BANYAN_STAGE_FOUR,  /* those that are in a folder, up to four */
  BANYAN_STAGE_STACK, /* several files, one over another, up to three */
} BanyanStageKind;

#define BANYAN_TYPE_STAGE (banyan_stage_get_type ())
G_DECLARE_FINAL_TYPE (BanyanStage, banyan_stage, BANYAN, STAGE, GtkWidget)

GtkWidget *banyan_stage_new (gboolean large);
gboolean banyan_stage_is_large (BanyanStage *self);
void banyan_stage_begin (BanyanStage *self, GFile *file, GIcon *icon, GdkTexture *picture, gboolean awaits, gboolean passing);
GdkTexture *banyan_stage_get_ready (BanyanStage *self, GFile *file, BanyanStamp stamp);
void banyan_stage_set_next (BanyanStage *self, GFile *file, BanyanStamp stamp);
void banyan_stage_show_icon (BanyanStage *self);
void banyan_stage_clear (BanyanStage *self);
void banyan_stage_set_text (BanyanStage *self, const char *text);
void banyan_stage_set_pictures (BanyanStage *self, BanyanStageKind kind, GPtrArray *files, GArray *stamps);

G_END_DECLS
