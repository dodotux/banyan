/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef void (*BanyanPlayerFunc) (gpointer data);

GtkMediaStream *banyan_player_new (void);
gboolean banyan_player_is_silent (void);
void banyan_player_watch (BanyanPlayerFunc func, gpointer data);
void banyan_player_unwatch (gpointer data);

G_END_DECLS
