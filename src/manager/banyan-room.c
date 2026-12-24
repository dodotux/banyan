/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Who gives way when the window is narrow. Three columns of 200 pixels stay as long as they can: first the
 * sidebar loses its names and the preview pane some of its width, then the pane goes, and is shown over the
 * columns when it is asked for.
 */
#include "banyan-room.h"
#include "banyan-widths.h"

#define SIDEBAR 190
#define SIDEBAR_ICONS 44
#define PREVIEW 260
#define PREVIEW_NARROW 230
#define THREE_COLUMNS (3 * BANYAN_COLUMN_MIN)
#define BAR_NARROW 520

/* How a window with WIDTH inside its frame is shared. */
void
banyan_room_share (int width, const BanyanPanels *panels, BanyanRoom *room)
{
  int sidebar = panels->sidebar ? SIDEBAR : 0, preview = panels->preview ? PREVIEW : 0;
  int icons = panels->sidebar ? SIDEBAR_ICONS : 0;
  gboolean fits = width >= icons + THREE_COLUMNS + PREVIEW_NARROW;

  if (width < sidebar + THREE_COLUMNS + preview)
    {
      sidebar = icons;
      preview = panels->preview && fits ? PREVIEW_NARROW : 0;
    }
  room->sidebar = sidebar;
  room->preview = preview;
  room->preview_over = panels->preview_over && !fits ? PREVIEW : 0;
  room->columns = width - sidebar - preview;
  room->narrow_bar = width - sidebar < BAR_NARROW;
}
