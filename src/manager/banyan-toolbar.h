/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-place.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_TOOLBAR (banyan_toolbar_get_type ())
G_DECLARE_FINAL_TYPE (BanyanToolbar, banyan_toolbar, BANYAN, TOOLBAR, GtkWidget)

GtkWidget *banyan_toolbar_new (GtkWidget *path, GSettings *settings, BanyanViewKind view);
void banyan_toolbar_set_view (BanyanToolbar *self, BanyanViewKind view);

G_END_DECLS
