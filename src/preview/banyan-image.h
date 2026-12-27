/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gdk/gdk.h>

G_BEGIN_DECLS

void banyan_image_load (GFile *file, int width, int height, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data);
GdkTexture *banyan_image_load_finish (GAsyncResult *result, int *width, int *height, GError **error);

G_END_DECLS
