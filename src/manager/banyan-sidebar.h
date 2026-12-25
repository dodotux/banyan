/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-places.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_SIDEBAR (banyan_sidebar_get_type ())
G_DECLARE_FINAL_TYPE (BanyanSidebar, banyan_sidebar, BANYAN, SIDEBAR, GtkWidget)

GtkWidget *banyan_sidebar_new (BanyanPlaces *places, GSettings *view_settings);
void banyan_sidebar_set_whole (BanyanSidebar *self, int whole);
void banyan_sidebar_follow (BanyanSidebar *self, GFile *root, GFile *dir);

G_END_DECLS
