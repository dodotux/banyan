/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-view.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_COLUMNS (banyan_columns_get_type ())
G_DECLARE_FINAL_TYPE (BanyanColumns, banyan_columns, BANYAN, COLUMNS, GtkWidget)

GtkWidget *banyan_columns_new (GSettings *settings);

G_END_DECLS
