/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-places.h"
#include "banyan-state.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_WINDOW (banyan_window_get_type ())
G_DECLARE_FINAL_TYPE (BanyanWindow, banyan_window, BANYAN, WINDOW, GtkApplicationWindow)

BanyanWindow *banyan_window_new (GtkApplication *application, GSettings *settings, BanyanPlaces *places, BanyanState *state);
void banyan_window_show_location (BanyanWindow *self, GFile *location);

G_END_DECLS
