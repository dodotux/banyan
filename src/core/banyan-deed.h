/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2027 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

typedef enum
{
  BANYAN_DEED_RENAME,
  BANYAN_DEED_TRASH,
} BanyanDeedKind;

/* What was done to files of the user, as far as it was. */
typedef struct _BanyanDeed BanyanDeed;

const char *banyan_deed_refuse_name (const char *name);

void banyan_deed_rename (GFile *file, const char *name, GAsyncReadyCallback ready, gpointer data);
void banyan_deed_trash (GPtrArray *files, GAsyncReadyCallback ready, gpointer data);
void banyan_deed_undo (BanyanDeed *deed, GAsyncReadyCallback ready, gpointer data);
BanyanDeed *banyan_deed_finish (GAsyncResult *result);

BanyanDeed *banyan_deed_ref (BanyanDeed *self);
void banyan_deed_unref (BanyanDeed *self);
BanyanDeedKind banyan_deed_get_kind (BanyanDeed *self);
guint banyan_deed_get_n_done (BanyanDeed *self);
GFile *banyan_deed_get_was (BanyanDeed *self, guint i);
GFile *banyan_deed_get_is (BanyanDeed *self, guint i);
gboolean banyan_deed_can_undo (BanyanDeed *self);
guint banyan_deed_get_n_failed (BanyanDeed *self);
const GError *banyan_deed_get_error (BanyanDeed *self, GFile **file);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (BanyanDeed, banyan_deed_unref)

G_END_DECLS
