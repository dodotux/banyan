/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-file.h"

G_BEGIN_DECLS

char *banyan_words_in_one (const char *text);
char *banyan_words_for_time (gint64 modified, GDateTime *now);
char *banyan_words_for_size (BanyanFile *file);
char *banyan_words_for_modified (BanyanFile *file, GDateTime *now);
char *banyan_words_for_type (BanyanFile *file);

G_END_DECLS
