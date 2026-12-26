/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Who gives way when the window is narrow. Three columns of 200 pixels stay as long as they can: first a
 * sidebar that was made wider goes back to its usual width, then it loses its names and the preview pane some of
 * its width, then the pane goes, and is shown over the columns when it is asked for.
 */
#include "banyan-room.h"
#include "banyan-widths.h"

#define PREVIEW 260
#define PREVIEW_NARROW 230
#define THREE_COLUMNS (3 * BANYAN_COLUMN_MIN)
#define BAR_NARROW 520

/* How a window with WIDTH inside its frame is shared. */
void
banyan_room_share (int width, const BanyanPanels *panels, BanyanRoom *room)
{
  int icons = panels->sidebar > 0 ? BANYAN_SIDEBAR_ICONS : 0;
  gboolean fits = width >= icons + THREE_COLUMNS + PREVIEW_NARROW;
  /* A pane that does not come takes nothing from the sidebar. */
  int preview = panels->preview && fits ? PREVIEW : 0;
  int most = MIN (width - THREE_COLUMNS - preview, BANYAN_SIDEBAR_MAX);
  gboolean names = panels->sidebar >= BANYAN_SIDEBAR_MIN;
  int sidebar = names ? MIN (panels->sidebar, most) : icons;

  if (most < (names ? MIN (panels->sidebar, BANYAN_SIDEBAR_WIDTH) : icons))
    {
      sidebar = icons;
      preview = preview > 0 ? PREVIEW_NARROW : 0;
    }
  room->sidebar = sidebar;
  room->sidebar_most = most;
  room->preview = preview;
  room->preview_fits = fits;
  room->preview_over = panels->preview_over && !fits ? PREVIEW : 0;
  room->columns = width - sidebar - preview;
  room->narrow_bar = width - sidebar < BAR_NARROW;
}

/* The width the sidebar takes when its edge is dragged to WIDTH and it may have MOST, which has room for its
 * names: between those and the icons there is nothing. */
int
banyan_room_drag (int width, int most)
{
  if (width < (BANYAN_SIDEBAR_ICONS + BANYAN_SIDEBAR_MIN) / 2)
    return BANYAN_SIDEBAR_ICONS;
  return CLAMP (width, BANYAN_SIDEBAR_MIN, most);
}
