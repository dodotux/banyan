/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct _BanyanAbove BanyanAbove;

/* What was FROM is TO now. */
typedef void (*BanyanMovedFunc) (GFile *from, GFile *to, gpointer data);

BanyanAbove *banyan_above_new (BanyanMovedFunc moved, gpointer data);
void banyan_above_free (BanyanAbove *self);
void banyan_above_set (BanyanAbove *self, GFile *first);

G_END_DECLS
