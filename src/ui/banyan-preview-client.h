/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_PREVIEW_CLIENT (banyan_preview_client_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPreviewClient, banyan_preview_client, BANYAN, PREVIEW_CLIENT, GObject)

BanyanPreviewClient *banyan_preview_client_get (GDBusConnection *connection);
void banyan_preview_client_show (BanyanPreviewClient *self, GtkWindow *window, GFile *file, GFile *next, gboolean flip);
gboolean banyan_preview_client_is_of (BanyanPreviewClient *self, GtkWindow *window);
void banyan_preview_client_close (BanyanPreviewClient *self);

G_END_DECLS
