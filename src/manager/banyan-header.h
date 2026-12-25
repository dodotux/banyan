/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-look.h"
#include "banyan-state.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_HEADER (banyan_header_get_type ())
G_DECLARE_FINAL_TYPE (BanyanHeader, banyan_header, BANYAN, HEADER, GtkWidget)

GtkWidget *banyan_header_new (GSettings *settings, BanyanLook *look, BanyanState *state);

G_END_DECLS
