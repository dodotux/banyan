/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BANYAN_TYPE_PREVIEW_APPLICATION (banyan_preview_application_get_type ())
G_DECLARE_FINAL_TYPE (BanyanPreviewApplication, banyan_preview_application, BANYAN, PREVIEW_APPLICATION, GtkApplication)

BanyanPreviewApplication *banyan_preview_application_new (void);

G_END_DECLS
