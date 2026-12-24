/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef struct _BanyanMounts BanyanMounts;

BanyanMounts *banyan_mounts_read (void);
void banyan_mounts_free (BanyanMounts *self);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (BanyanMounts, banyan_mounts_free)

int banyan_mounts_find (const BanyanMounts *self, const char *path);

G_END_DECLS
