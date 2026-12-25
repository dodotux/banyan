/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_STATE (banyan_state_get_type ())
G_DECLARE_FINAL_TYPE (BanyanState, banyan_state, BANYAN, STATE, GObject)

BanyanState *banyan_state_new (void);
int banyan_state_get_sidebar (BanyanState *self);
void banyan_state_set_sidebar (BanyanState *self, int width);

G_END_DECLS
