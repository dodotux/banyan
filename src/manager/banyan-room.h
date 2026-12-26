/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* The width of the sidebar, in logical pixels: as it is at first, with its icons alone, the least with names
 * and the most. */
#define BANYAN_SIDEBAR_WIDTH 190
#define BANYAN_SIDEBAR_ICONS 44
#define BANYAN_SIDEBAR_MIN 140
#define BANYAN_SIDEBAR_MAX 400

/* What is asked for beside the columns. */
typedef struct
{
  int sidebar;           /* the width it was given: less than BANYAN_SIDEBAR_MIN, its icons; 0: it is not shown */
  gboolean preview;      /* where there is room for it */
  gboolean preview_over; /* over the columns, where there is none */
} BanyanPanels;

/* What each part gets, in logical pixels; 0: it is not there. */
typedef struct
{
  int sidebar;
  int sidebar_most; /* so wide it may be made in this window */
  int preview;
  int preview_over;
  gboolean preview_fits; /* there is room for the pane beside the columns, whether it is shown or not */
  int columns;
  gboolean narrow_bar; /* the toolbar has to fold what it can */
} BanyanRoom;

void banyan_room_share (int width, const BanyanPanels *panels, BanyanRoom *room);
int banyan_room_drag (int width, int most);

G_END_DECLS
