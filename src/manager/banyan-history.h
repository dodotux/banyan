/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-place.h"

G_BEGIN_DECLS

typedef struct _BanyanHistory BanyanHistory;

BanyanHistory *banyan_history_new (void);
void banyan_history_free (BanyanHistory *self);
void banyan_history_visit (BanyanHistory *self, const BanyanPlace *place, BanyanChange how);
void banyan_history_remember (BanyanHistory *self, const BanyanPlace *place);
void banyan_history_move (BanyanHistory *self, GFile *from, GFile *to);
gboolean banyan_history_can_step (const BanyanHistory *self, int by);
const BanyanPlace *banyan_history_step (BanyanHistory *self, int by);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (BanyanHistory, banyan_history_free)

G_END_DECLS
