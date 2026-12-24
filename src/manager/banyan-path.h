/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_PATH (banyan_path_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPath, banyan_path, BANYAN, PATH, GtkWidget)

GtkWidget *banyan_path_new (void);
void banyan_path_set (BanyanPath *self, GFile *root, GFile *dir);
void banyan_path_edit (BanyanPath *self);
gboolean banyan_path_is_edited (BanyanPath *self);

G_END_DECLS
