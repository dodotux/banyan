/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <glib.h>

/* SILENT: nobody has taken the sound of what plays for a while; FALSE: it is heard. */
typedef void (*BanyanSoundFunc) (gboolean silent, gpointer data);

void banyan_sound_set_up (BanyanSoundFunc func, gpointer data);
