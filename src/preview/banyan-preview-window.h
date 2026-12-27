/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_PREVIEW_WINDOW (banyan_preview_window_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPreviewWindow, banyan_preview_window, BANYAN, PREVIEW_WINDOW, GtkApplicationWindow)

BanyanPreviewWindow *banyan_preview_window_new (GtkApplication *application);
void banyan_preview_window_set_parent_handle (BanyanPreviewWindow *self, const char *handle);
void banyan_preview_window_show (BanyanPreviewWindow *self, GFile *file);
void banyan_preview_window_prepare (BanyanPreviewWindow *self, GFile *file);
GFile *banyan_preview_window_get_file (BanyanPreviewWindow *self);

G_END_DECLS
