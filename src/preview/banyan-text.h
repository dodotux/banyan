/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* No more of a text is shown. */
#define BANYAN_TEXT_MOST_BYTES (1024 * 1024)
/* And of a line no more than so much. */
#define BANYAN_TEXT_MOST_OF_LINE (16 * 1024)

void banyan_text_load (GFile *file, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data);
char *banyan_text_load_finish (GAsyncResult *result, gsize *length, gboolean *more, gboolean *cut, GError **error);

G_END_DECLS
