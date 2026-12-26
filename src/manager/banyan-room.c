/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Who gives way when the window is narrow. Three columns of 200 pixels stay as long as they can: first a
 * sidebar that was made wider goes back to its usual width, then it loses its names, then the preview pane goes, and is
 * shown over the columns when it is asked for. A pane that the user has made wider than usual takes from the columns too,
 * down to two of them.
 */
#include "banyan-room.h"
#include "banyan-widths.h"

/* The pane does not come where it would be narrower than this beside the icons of the sidebar. */
#define PREVIEW_NARROW 230
#define THREE_COLUMNS (3 * BANYAN_COLUMN_MIN)
#define TWO_COLUMNS (2 * BANYAN_COLUMN_MIN)
#define BAR_NARROW 520

/* How a window with WIDTH inside its frame is shared. */
void
banyan_room_share (int width, const BanyanPanels *panels, BanyanRoom *room)
{
  int icons = panels->sidebar > 0 ? BANYAN_SIDEBAR_ICONS : 0;
  int spare = width - THREE_COLUMNS;
  gboolean fits = spare >= icons + PREVIEW_NARROW;
  /* A pane that does not come takes nothing from the sidebar. */
  int asked = panels->preview > 0 && fits ? CLAMP (panels->preview, BANYAN_PREVIEW_MIN, BANYAN_PREVIEW_MAX) : 0;
  int usual = MIN (asked, BANYAN_PREVIEW_WIDTH);
  gboolean names = panels->sidebar >= BANYAN_SIDEBAR_MIN && MIN (panels->sidebar, BANYAN_SIDEBAR_WIDTH) + usual <= spare;
  int beside = names ? MIN (panels->sidebar, BANYAN_SIDEBAR_WIDTH) : icons;
  int most = MIN (width - TWO_COLUMNS - beside, BANYAN_PREVIEW_MAX);

  room->sidebar_most = MIN (spare - MIN (asked, MAX (usual, spare - BANYAN_SIDEBAR_WIDTH)), BANYAN_SIDEBAR_MAX);
  room->preview = asked > usual ? MIN (asked, most) : asked > 0 ? MIN (asked, spare - beside) : 0;
  /* As wide as it was made only beside three columns. */
  room->sidebar = names ? MIN (panels->sidebar, CLAMP (spare - room->preview, BANYAN_SIDEBAR_WIDTH, BANYAN_SIDEBAR_MAX)) : icons;
  room->preview_fits = fits;
  room->preview_most = fits ? most
                            : CLAMP (width - room->sidebar - BANYAN_COLUMN_MIN, BANYAN_PREVIEW_WIDTH, BANYAN_PREVIEW_MAX);
  room->preview_over = panels->preview_over > 0 && !fits ? CLAMP (panels->preview_over, BANYAN_PREVIEW_MIN, room->preview_most) : 0;
  room->columns = width - room->sidebar - room->preview;
  room->narrow_bar = width - room->sidebar < BAR_NARROW;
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

/* The same for the pane, which has no form but one. */
int
banyan_room_drag_preview (int width, int most)
{
  return CLAMP (width, BANYAN_PREVIEW_MIN, most);
}
