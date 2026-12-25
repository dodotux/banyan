/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-state.h"
#include "banyan-view.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_SINGLE (banyan_single_get_type ())
G_DECLARE_FINAL_TYPE (BanyanSingle, banyan_single, BANYAN, SINGLE, GtkWidget)

GtkWidget *banyan_single_new (BanyanViewKind kind, GSettings *settings, BanyanState *state);

G_END_DECLS
