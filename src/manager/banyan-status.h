/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_STATUS (banyan_status_get_type ())
G_DECLARE_FINAL_TYPE (BanyanStatus, banyan_status, BANYAN, STATUS, GtkWidget)

GtkWidget *banyan_status_new (void);
void banyan_status_follow (BanyanStatus *self, GFile *dir, GtkSelectionModel *selection);
void banyan_status_refresh (BanyanStatus *self);

G_END_DECLS
