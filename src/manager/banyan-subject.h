/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-about.h"
#include "banyan-stage.h"

G_BEGIN_DECLS

/* What is told of what is selected, for the words beside the picture; each may be NULL. */
typedef struct
{
  /* Something else is selected: FILE, the only one, or N of them, or none: then it is the open folder. */
  void (*began) (BanyanFile *file, guint64 n, gpointer data);
  /* The same is, and may be called something else by now. */
  void (*seen_again) (BanyanFile *file, guint64 n, gpointer data);
  /* The disk has answered. */
  void (*told) (const BanyanAbout *about, gpointer data);
} BanyanSubjectFuncs;

typedef struct _BanyanSubject BanyanSubject;

BanyanSubject *banyan_subject_new (const char *name, GSettings *settings, BanyanStage *stage, const BanyanSubjectFuncs *funcs, gpointer data);
void banyan_subject_follow (BanyanSubject *self, GtkSelectionModel *selection);
void banyan_subject_set_seen (BanyanSubject *self, gboolean seen);
void banyan_subject_set_words_alone (BanyanSubject *self, gboolean alone);
GFile *banyan_subject_get_dir (BanyanSubject *self);
void banyan_subject_look_again (BanyanSubject *self);
void banyan_subject_free (BanyanSubject *self);

G_END_DECLS
