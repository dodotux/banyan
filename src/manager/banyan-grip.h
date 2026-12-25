/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* Whether a file of VIEW may be taken hold of at that point, and nothing else is there. */
typedef gboolean (*BanyanGripFunc) (GtkWidget *view, double x, double y);

void banyan_grip_add (GtkWidget *view, BanyanGripFunc free_at);
gboolean banyan_grip_menu_key (GtkWidget *view);

G_END_DECLS
