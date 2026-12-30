/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* The descriptor a program in the sandbox has its channel at, when it was given one. */
#define BANYAN_BOX_CHANNEL 3

GHashTable *banyan_box_read_programs (const char *folder, const char *ending, const char *group);
GSubprocess *banyan_box_start (char **program, GFile *file, int side, int channel, GError **error);
void banyan_box_stop (GSubprocess *process);

G_END_DECLS
