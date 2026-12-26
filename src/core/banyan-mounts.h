/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <sys/types.h>

#include <glib.h>

G_BEGIN_DECLS

typedef struct _BanyanMounts BanyanMounts;

BanyanMounts *banyan_mounts_read (void);
BanyanMounts *banyan_mounts_ref (BanyanMounts *self);
void banyan_mounts_unref (BanyanMounts *self);

const char *banyan_mounts_find (const BanyanMounts *self, const char *path);
gboolean banyan_mounts_is_remote (const BanyanMounts *self, dev_t device);
gboolean banyan_mounts_have_come (const BanyanMounts *self, const BanyanMounts *before);

G_END_DECLS
