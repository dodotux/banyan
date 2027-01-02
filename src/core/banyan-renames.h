/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Who got which name in a folder, since a list of it was right the last time. */
typedef struct _BanyanRenames BanyanRenames;

BanyanRenames *banyan_renames_new (void);
BanyanRenames *banyan_renames_copy (const BanyanRenames *self);
void banyan_renames_free (BanyanRenames *self);
void banyan_renames_note (BanyanRenames *self, const char *from, const char *to);
BanyanRenames *banyan_renames_join (BanyanRenames *earlier, BanyanRenames *later);

gboolean banyan_renames_is_empty (const BanyanRenames *self);
const char *banyan_renames_get_listed (const BanyanRenames *self, const char *name);
gboolean banyan_renames_knows (const BanyanRenames *self, const char *name);
gboolean banyan_renames_go_round (const BanyanRenames *self, const char *name);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (BanyanRenames, banyan_renames_free)

G_END_DECLS
