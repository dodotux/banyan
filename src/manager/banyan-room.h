/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* What is asked for beside the columns. */
typedef struct
{
  gboolean sidebar;
  gboolean preview;      /* where there is room for it */
  gboolean preview_over; /* over the columns, where there is none */
} BanyanPanels;

/* What each part gets, in logical pixels; 0: it is not there. */
typedef struct
{
  int sidebar;
  int preview;
  int preview_over;
  int columns;
  gboolean narrow_bar; /* the toolbar has to fold what it can */
} BanyanRoom;

void banyan_room_share (int width, const BanyanPanels *panels, BanyanRoom *room);

G_END_DECLS
