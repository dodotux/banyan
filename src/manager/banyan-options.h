/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-place.h"

G_BEGIN_DECLS

GtkWidget *banyan_options_new (GSettings *settings, BanyanViewKind view);

G_END_DECLS
