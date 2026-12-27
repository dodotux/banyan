/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

void banyan_open_with (GtkWidget *widget, GFile *file, GAppInfo *program, GAsyncReadyCallback ready, gpointer data);
void banyan_open_file (GtkWidget *widget, GFile *file, GAsyncReadyCallback ready, gpointer data);
gboolean banyan_open_finish (GAsyncResult *result, GError **error);

G_END_DECLS
