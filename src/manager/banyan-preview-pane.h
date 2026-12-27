/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_PREVIEW_PANE (banyan_preview_pane_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPreviewPane, banyan_preview_pane, BANYAN, PREVIEW_PANE, GtkWidget)

GtkWidget *banyan_preview_pane_new (GSettings *settings);
void banyan_preview_pane_set_words_alone (BanyanPreviewPane *self, gboolean alone);
void banyan_preview_pane_follow (BanyanPreviewPane *self, GtkSelectionModel *selection);

G_END_DECLS
