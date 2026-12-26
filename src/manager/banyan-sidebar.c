/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The sidebar: the name of the whole, and below it places, favorites and devices, as banyan-places.c has them. A
 * click goes there, one on a heading folds its section; the right button has what else can be done: on a row about that row, on a
 * heading what of its section is shown, beside them which sections are. It changes nothing itself: it says
 * what the user wants to the places, and shows what they are by then. Rows and headings are dragged to where
 * they are to stand, and a folder from a column to where it is to be kept (banyan-side-drop.c).
 *
 * Signals: "go", with a folder to begin the way at; "connect", with the id of a disk to connect and go to.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-sidebar.h"
#include "banyan-drag.h"
#include "banyan-look.h"
#include "banyan-menu.h"
#include "banyan-side-row.h"
#include "banyan-style.h"

#include <stdlib.h>

/* The edge of the sidebar and what is left free on both sides of the rows (banyan-style.c). */
#define BESIDE_ROWS 13

struct _BanyanSidebar
{
  GtkWidget parent_instance;

  BanyanPlaces *places;
  GSettings *view_settings;
  GtkWidget *scrolled;
  GtkWidget *box; /* of BanyanSideRow */
  GtkWidget *popover; /* NULL: none is open */
  char *said;     /* the last line for the tests */
  int whole;      /* the width the rows are drawn for */

  GFile *root, *dir; /* where the user is; NULL: nowhere yet */
  char *visited;     /* the id of the row that was clicked last, and its section: one folder may be in two */
  BanyanSection visited_section;

  int mark;            /* where something dragged would go, in the box; -1: nowhere */
  GtkWidget *drop_row; /* borrowed: the row that would take it as a whole; NULL: none */
};

enum
{
  GO,
  CONNECT,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanSidebar, banyan_sidebar, GTK_TYPE_WIDGET)

static BanyanSideRow *
first_row (BanyanSidebar *self)
{
  return (BanyanSideRow *) gtk_widget_get_first_child (self->box);
}

static BanyanSideRow *
next_row (BanyanSideRow *row)
{
  return (BanyanSideRow *) gtk_widget_get_next_sibling (GTK_WIDGET (row));
}

/* What of the sidebar has the focus of the window; NULL: nothing. GTK keeps the last child that had it as the
 * "focus child" when the focus is long elsewhere. */
static GtkWidget *
sidebar_get_focus (BanyanSidebar *self)
{
  GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));
  GtkWidget *focus = root != NULL ? gtk_root_get_focus (root) : NULL;

  return focus != NULL && gtk_widget_is_ancestor (focus, GTK_WIDGET (self)) ? focus : NULL;
}

static void sidebar_unmark (BanyanSidebar *self);

static BanyanSideRow *
row_with_focus (BanyanSidebar *self)
{
  GtkWidget *focus = sidebar_get_focus (self);

  return focus != NULL && BANYAN_IS_SIDE_ROW (focus) ? BANYAN_SIDE_ROW (focus) : NULL;
}

/* Where the user is */

/* The nearest place above the open folder: the deepest of those it is in. Of two for the same folder the one
 * that was clicked. */
static BanyanSideRow *
row_here (BanyanSidebar *self)
{
  BanyanSideRow *best = NULL;

  for (BanyanSideRow *row = first_row (self); row != NULL && self->dir != NULL; row = next_row (row))
    {
      const BanyanSpot *spot = banyan_side_row_get_spot (row), *than = best != NULL ? banyan_side_row_get_spot (best) : NULL;

      if (spot == NULL || spot->root == NULL
          || !(g_file_equal (self->dir, spot->root) || g_file_has_prefix (self->dir, spot->root)))
        continue;
      if (than == NULL || g_file_has_prefix (spot->root, than->root)
          || (g_file_equal (spot->root, than->root) && spot->section == self->visited_section
              && g_strcmp0 (spot->id, self->visited) == 0))
        best = row;
    }
  return best;
}

static void
sidebar_mark (BanyanSidebar *self)
{
  BanyanSideRow *here = row_here (self);

  for (BanyanSideRow *row = first_row (self); row != NULL; row = next_row (row))
    {
      gboolean was = gtk_widget_has_css_class (GTK_WIDGET (row), "here");

      if (row == here && !was)
        {
          gtk_widget_add_css_class (GTK_WIDGET (row), "here");
          gtk_accessible_update_state (GTK_ACCESSIBLE (row), GTK_ACCESSIBLE_STATE_SELECTED, TRUE, -1);
          g_debug ("here is '%s' [%s]", banyan_side_row_get_spot (row)->name, banyan_section_id (banyan_side_row_get_section (row)));
        }
      else if (row != here && was)
        {
          gtk_widget_remove_css_class (GTK_WIDGET (row), "here");
          gtk_accessible_reset_state (GTK_ACCESSIBLE (row), GTK_ACCESSIBLE_STATE_SELECTED);
        }
    }
}

/* DIR is the open folder, ROOT where the way to it begins. */
void
banyan_sidebar_follow (BanyanSidebar *self, GFile *root, GFile *dir)
{
  g_return_if_fail (BANYAN_IS_SIDEBAR (self));

  g_set_object (&self->root, root);
  g_set_object (&self->dir, dir);
  sidebar_mark (self);
}

/* The rows */

static void
row_visit (BanyanSidebar *self, BanyanSideRow *row)
{
  const BanyanSpot *spot = banyan_side_row_get_spot (row);

  if (banyan_side_row_is_heading (row))
    {
      BanyanSection section = banyan_side_row_get_section (row);

      banyan_places_fold (self->places, section, !banyan_places_folded (self->places, section));
    }
  if (spot == NULL)
    return;
  g_free (self->visited);
  self->visited = g_strdup (spot->id);
  self->visited_section = spot->section;
  /* One that was not there may be by now, and the other way round. */
  banyan_places_refresh (self->places);
  if (spot->file != NULL)
    g_signal_emit (self, signals[GO], 0, spot->file);
  else
    g_signal_emit (self, signals[CONNECT], 0, spot->id);
}

static void
row_released (GtkGestureClick *gesture, int n_press, double x, double y, BanyanSidebar *self)
{
  GtkWidget *row = gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (gesture));

  /* Let go beside it: the user has thought better of it. The second click of two is none of its own. */
  if ((n_press == 1 || banyan_side_row_is_heading (BANYAN_SIDE_ROW (row))) && gtk_widget_contains (row, x, y))
    row_visit (self, BANYAN_SIDE_ROW (row));
}

/* What stands in the sidebar, in order: the name of the whole, unless the places come first and have it for their
 * heading; then a heading, then the spots of its section, or a hint. */
typedef struct
{
  BanyanSection section;
  const BanyanSpot *spot; /* NULL: a heading, a hint or the name of the whole */
  gboolean top;           /* that name */
  gboolean heading;
  gboolean folded;
} Line;

static gboolean
line_fits (const Line *line, BanyanSideRow *row)
{
  const BanyanSpot *spot = banyan_side_row_get_spot (row);

  return line->top == banyan_side_row_is_top (row) && line->section == banyan_side_row_get_section (row) && line->heading == banyan_side_row_is_heading (row)
         && (line->spot != NULL) == (spot != NULL) && (spot == NULL || g_str_equal (line->spot->id, spot->id));
}

static GArray *
sidebar_lines (BanyanSidebar *self)
{
  GArray *lines = g_array_new (FALSE, FALSE, sizeof (Line));
  g_autoptr (GArray) sections = banyan_places_get_sections (self->places);

  if (sections->len == 0 || g_array_index (sections, BanyanSection, 0) != BANYAN_SECTION_PLACES)
    {
      Line top = { .section = BANYAN_SECTION_PLACES, .top = TRUE };

      g_array_append_val (lines, top);
    }
  for (guint i = 0; i < sections->len; i++)
    {
      Line line = { .section = g_array_index (sections, BanyanSection, i), .heading = TRUE };
      GPtrArray *spots = banyan_places_get (self->places, line.section);
      guint before;

      line.folded = banyan_places_folded (self->places, line.section);
      g_array_append_val (lines, line);
      if (line.folded)
        continue;
      line.heading = FALSE;
      before = lines->len;
      for (guint k = 0; k < spots->len; k++)
        {
          line.spot = spots->pdata[k];
          if (line.spot->shown)
            g_array_append_val (lines, line);
        }
      line.spot = NULL;
      /* What is there and hidden is no reason to ask for more. */
      if (lines->len == before && line.section == BANYAN_SECTION_FAVORITES
          && banyan_places_no_favorites (self->places))
        g_array_append_val (lines, line);
    }
  return lines;
}

static GtkWidget *
row_for (BanyanSidebar *self, const Line *line)
{
  GtkGesture *click;
  GtkWidget *row;

  if (line->top)
    return banyan_side_row_new_top ();
  if (line->heading)
    row = banyan_side_row_new_heading (line->section);
  else if (line->spot == NULL)
    return banyan_side_row_new_hint (line->section, "Drop a folder here");
  else
    row = banyan_side_row_new_spot (line->spot);
  click = gtk_gesture_click_new ();
  g_signal_connect (click, "released", G_CALLBACK (row_released), self);
  gtk_widget_add_controller (row, GTK_EVENT_CONTROLLER (click));
  return row;
}

static void
sidebar_say (BanyanSidebar *self, GArray *lines)
{
  g_autoptr (GString) text = g_string_new (NULL);

  for (guint i = 0; i < lines->len; i++)
    {
      const Line *line = &g_array_index (lines, Line, i);

      if (line->top)
        g_string_append (text, " top");
      else if (line->heading)
        g_string_append_printf (text, " [%s%s]", banyan_section_id (line->section), line->folded ? "-" : "");
      else if (line->spot == NULL)
        g_string_append (text, " hint");
      else
        g_string_append_printf (text, " %s%s%s", line->spot->name, line->spot->here ? "" : "!", line->spot->used >= 0 ? "%" : "");
    }
  if (g_strcmp0 (self->said, text->str) == 0)
    return;
  g_free (self->said);
  self->said = g_strdup (text->str);
  g_debug ("sidebar%s", self->said);
}

/* Puts the row of LINE after AFTER (NULL: first): the one that shows it already, wherever that is, or a new one. */
static BanyanSideRow *
row_put (BanyanSidebar *self, const Line *line, BanyanSideRow *after)
{
  BanyanSideRow *row = after != NULL ? next_row (after) : first_row (self), *next = row;

  while (row != NULL && !line_fits (line, row))
    row = next_row (row);
  if (row == NULL)
    {
      row = (BanyanSideRow *) row_for (self, line);
      gtk_box_insert_child_after (GTK_BOX (self->box), GTK_WIDGET (row), (GtkWidget *) after);
    }
  else if (row != next)
    gtk_box_reorder_child_after (GTK_BOX (self->box), GTK_WIDGET (row), (GtkWidget *) after);
  return row;
}

/* Rows of what is still there are kept, with the focus and what is open over them, and the list stays where it
 * is scrolled to. */
static void
sidebar_update (BanyanSidebar *self)
{
  g_autoptr (GArray) lines = sidebar_lines (self);
  BanyanSideRow *row = NULL, *focus = row_with_focus (self);
  int height = MIN (g_settings_get_int (self->view_settings, "row-height"), BANYAN_ROW_HEIGHT_MAX);
  guint at = 0;

  for (BanyanSideRow *r = first_row (self); focus != NULL && r != focus; r = next_row (r))
    at++;
  sidebar_unmark (self);
  for (guint i = 0; i < lines->len; i++)
    {
      const Line *line = &g_array_index (lines, Line, i);

      row = row_put (self, line, row);
      banyan_side_row_set_height (row, height);
      banyan_side_row_set_whole (row, self->whole);
      if (line->heading)
        banyan_side_row_set_heading (row, i == 0, line->folded);
      if (line->spot != NULL)
        banyan_side_row_set_spot (row, line->spot);
    }
  /* What is left at the end shows nothing any more. When it has the focus, the row in its place gets that, or
   * the last one, before GTK looks for another. */
  for (BanyanSideRow *left = row != NULL ? next_row (row) : first_row (self); left != NULL && focus != NULL; left = next_row (left))
    if (left == focus)
      {
        BanyanSideRow *instead = NULL, *r = first_row (self);

        for (guint i = 0; i < lines->len && i <= at; i++, r = next_row (r))
          if (gtk_widget_get_focusable (GTK_WIDGET (r)))
            instead = r;
        if (instead != NULL)
          gtk_widget_grab_focus (GTK_WIDGET (instead));
      }
  for (BanyanSideRow *left; (left = row != NULL ? next_row (row) : first_row (self)) != NULL;)
    gtk_box_remove (GTK_BOX (self->box), GTK_WIDGET (left));
  sidebar_say (self, lines);
  sidebar_mark (self);
}

/* WHOLE is the width of the sidebar with its names, or without when it has none, whatever there is of it now. */
void
banyan_sidebar_set_whole (BanyanSidebar *self, int whole)
{
  g_return_if_fail (BANYAN_IS_SIDEBAR (self));

  whole -= BESIDE_ROWS;
  if (whole == self->whole)
    return;
  self->whole = whole;
  for (BanyanSideRow *row = first_row (self); row != NULL; row = next_row (row))
    banyan_side_row_set_whole (row, whole);
}

/* The menus */

static void
menu_closed (BanyanSidebar *self)
{
  self->popover = NULL;
}

/* What an entry of a menu is about. */
typedef struct
{
  BanyanSidebar *sidebar;
  BanyanSection section;
  char *id;     /* NULL: the section itself */
  char *before; /* where it is moved */
} About;

typedef void (*EntryFunc) (About *about);

static void
about_free (gpointer data, GClosure *closure)
{
  About *about = data;

  g_free (about->id);
  g_free (about->before);
  g_free (about);
}

static About *
about_new (BanyanSidebar *self, BanyanSection section, const char *id, const char *before)
{
  About *about = g_new0 (About, 1);

  about->sidebar = self;
  about->section = section;
  about->id = g_strdup (id);
  about->before = g_strdup (before);
  return about;
}

static void
entry_clicked (GtkWidget *button, About *about)
{
  EntryFunc func = g_object_get_data (G_OBJECT (button), "func");

  func (about);
}

/* ABOUT is taken. */
static GtkWidget *
menu_add (GtkWidget *popover, const char *text, EntryFunc func, About *about)
{
  GtkWidget *button = banyan_menu_add_button (popover, text);

  g_object_set_data (G_OBJECT (button), "func", (gpointer) func);
  g_signal_connect_data (button, "clicked", G_CALLBACK (entry_clicked), about, about_free, 0);
  return button;
}

static void
check_toggled (GtkCheckButton *button, About *about)
{
  gboolean on = gtk_check_button_get_active (button);

  if (about->id != NULL)
    banyan_places_show (about->sidebar->places, about->section, about->id, on);
  else
    banyan_places_show_section (about->sidebar->places, about->section, on);
}

/* Such a menu stays open: whoever hides one disk hides the next one too. */
static void
menu_add_check (GtkWidget *popover, const char *text, gboolean on, About *about)
{
  GtkWidget *button = gtk_check_button_new_with_label (text);
  GtkWidget *label = gtk_widget_get_last_child (button);

  if (GTK_IS_LABEL (label))
    {
      gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
      gtk_label_set_max_width_chars (GTK_LABEL (label), 32);
    }
  gtk_check_button_set_active (GTK_CHECK_BUTTON (button), on);
  g_signal_connect_data (button, "toggled", G_CALLBACK (check_toggled), about, about_free, 0);
  banyan_menu_add (popover, button);
}

static void
entry_open (About *about)
{
  for (BanyanSideRow *row = first_row (about->sidebar); row != NULL; row = next_row (row))
    {
      const BanyanSpot *spot = banyan_side_row_get_spot (row);

      if (spot != NULL && spot->section == about->section && g_str_equal (spot->id, about->id))
        {
          row_visit (about->sidebar, row);
          return;
        }
    }
}

static void
entry_hide (About *about)
{
  if (about->id != NULL)
    banyan_places_show (about->sidebar->places, about->section, about->id, FALSE);
  else
    banyan_places_show_section (about->sidebar->places, about->section, FALSE);
}

static void
entry_remove_favorite (About *about)
{
  banyan_places_remove_favorite (about->sidebar->places, about->id);
}

static void
entry_move (About *about)
{
  if (about->id != NULL)
    banyan_places_move (about->sidebar->places, about->section, about->id, about->before);
  else
    banyan_places_move_section (about->sidebar->places, about->section, about->before != NULL ? atoi (about->before) : -1);
}

static void
entry_hide_sidebar (About *about)
{
  gtk_widget_activate_action (GTK_WIDGET (about->sidebar), "win.sidebar", NULL);
}

/* UP and DOWN: what it goes before to be one higher or one lower; NOWHERE: it is the first, or the last. */
#define NOWHERE ((const char *) -1)

static void
menu_add_moves (BanyanSidebar *self, GtkWidget *popover, BanyanSection section, const char *id, const char *up, const char *down)
{
  if (up != NOWHERE)
    menu_add (popover, "Move Up", entry_move, about_new (self, section, id, up));
  if (down != NOWHERE)
    menu_add (popover, "Move Down", entry_move, about_new (self, section, id, down));
}

static void
menu_of_spot (BanyanSidebar *self, GtkWidget *popover, BanyanSideRow *row)
{
  const BanyanSpot *spot = banyan_side_row_get_spot (row);
  GPtrArray *spots = banyan_places_get (self->places, spot->section);
  const char *up = NOWHERE, *down = NOWHERE, *last = NOWHERE;
  gboolean passed = FALSE;

  /* Among those that are seen. */
  for (guint i = 0; i < spots->len; i++)
    {
      const BanyanSpot *other = spots->pdata[i];

      if (!other->shown)
        continue;
      if (g_str_equal (other->id, spot->id))
        {
          up = last;
          passed = TRUE;
        }
      else if (passed && down == NOWHERE)
        down = NULL;
      else if (passed && down == NULL)
        {
          down = other->id;
          break;
        }
      last = other->id;
    }
  menu_add (popover, spot->file != NULL ? "Open" : "Connect", entry_open, about_new (self, spot->section, spot->id, NULL));
  banyan_menu_add_line (popover);
  menu_add_moves (self, popover, spot->section, spot->id, up, down);
  menu_add (popover, spot->section == BANYAN_SECTION_PLACES ? "Remove from Places" : "Hide", entry_hide,
            about_new (self, spot->section, spot->id, NULL));
  if (spot->section == BANYAN_SECTION_FAVORITES)
    menu_add (popover, "Remove from Favorites", entry_remove_favorite,
              about_new (self, spot->section, spot->id, NULL));
}

static void
menu_of_section (BanyanSidebar *self, GtkWidget *popover, BanyanSection section)
{
  GPtrArray *spots = banyan_places_get (self->places, section);
  g_autoptr (GArray) sections = banyan_places_get_sections (self->places);
  g_autofree char *hide = g_strdup_printf ("Hide “%s”", banyan_section_name (section));
  char up[2] = "", down[2] = "";
  gboolean may_up = FALSE, may_down = FALSE;

  for (guint i = 0; i < spots->len; i++)
    {
      const BanyanSpot *spot = spots->pdata[i];

      menu_add_check (popover, spot->name, spot->shown, about_new (self, section, spot->id, NULL));
    }
  banyan_menu_add_line (popover);
  for (guint i = 0; i < sections->len; i++)
    if (g_array_index (sections, BanyanSection, i) == section)
      {
        may_up = i > 0;
        may_down = i + 1 < sections->len;
        if (may_up)
          g_snprintf (up, sizeof up, "%d", (int) g_array_index (sections, BanyanSection, i - 1));
        if (i + 2 < sections->len)
          g_snprintf (down, sizeof down, "%d", (int) g_array_index (sections, BanyanSection, i + 2));
      }
  menu_add_moves (self, popover, section, NULL, may_up ? up : NOWHERE, !may_down ? NOWHERE : *down != '\0' ? down : NULL);
  menu_add (popover, hide, entry_hide, about_new (self, section, NULL, NULL));
}

static void
menu_of_sections (BanyanSidebar *self, GtkWidget *popover)
{
  for (guint i = 0; i < BANYAN_N_SECTIONS; i++)
    menu_add_check (popover, banyan_section_name (i), banyan_places_section_shown (self->places, i),
                    about_new (self, i, NULL, NULL));
  banyan_menu_add_line (popover);
  menu_add (popover, "Hide Sidebar", entry_hide_sidebar, about_new (self, 0, NULL, NULL));
}

/* ROW: a BanyanSideRow; NULL: beside them. X, Y: in the sidebar. */
static void
sidebar_open_menu (BanyanSidebar *self, BanyanSideRow *row, double x, double y)
{
  GtkWidget *popover = banyan_menu_new ();

  if (row != NULL && banyan_side_row_get_spot (row) != NULL)
    menu_of_spot (self, popover, row);
  else if (row != NULL)
    menu_of_section (self, popover, banyan_side_row_get_section (row));
  else
    menu_of_sections (self, popover);
  self->popover = popover;
  g_signal_connect_object (popover, "closed", G_CALLBACK (menu_closed), self, G_CONNECT_SWAPPED);
  banyan_menu_open (popover, GTK_WIDGET (self), x, y);
  g_debug ("sidebar menu of '%s'", row == NULL ? "all" : banyan_side_row_get_spot (row) != NULL
                                       ? banyan_side_row_get_spot (row)->name : banyan_section_id (banyan_side_row_get_section (row)));
}

/* NULL: beside them, or on the name of the whole. */
static BanyanSideRow *
row_at (BanyanSidebar *self, double x, double y)
{
  GtkWidget *widget = gtk_widget_pick (GTK_WIDGET (self), x, y, GTK_PICK_DEFAULT);
  GtkWidget *row = widget != NULL ? gtk_widget_get_ancestor (widget, BANYAN_TYPE_SIDE_ROW) : NULL;

  return row != NULL && !banyan_side_row_is_top (BANYAN_SIDE_ROW (row)) ? BANYAN_SIDE_ROW (row) : NULL;
}

static void
menu_pressed (GtkGestureClick *gesture, int n_press, double x, double y, BanyanSidebar *self)
{
  gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  sidebar_open_menu (self, row_at (self, x, y), x, y);
}

/* Dragging */

static GdkContentProvider *
row_drag_prepare (GtkDragSource *source, double x, double y, gpointer data)
{
  BanyanSidebar *self = data;
  BanyanSideRow *row = row_at (self, x, y);
  const BanyanSpot *spot = row != NULL ? banyan_side_row_get_spot (row) : NULL;

  if (row == NULL || (spot == NULL && !banyan_side_row_is_heading (row)))
    return NULL;
  banyan_drag_set_name (source, spot != NULL ? spot->name : banyan_section_name (banyan_side_row_get_section (row)),
                        spot != NULL ? spot->icon : NULL);
  if (spot == NULL)
    return banyan_drag_provider (BANYAN_DRAG_SECTION, banyan_side_row_get_section (row), NULL, NULL);
  return banyan_drag_provider (spot->file != NULL ? BANYAN_DRAG_FOLDER : BANYAN_DRAG_DEVICE, spot->section, spot->id, spot->file);
}

static void
sidebar_unmark (BanyanSidebar *self)
{
  if (self->drop_row != NULL)
    gtk_widget_remove_css_class (self->drop_row, "drop");
  self->drop_row = NULL;
  self->mark = -1;
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* The ids in DROP belong to the rows. */
static void
sidebar_find_drop (BanyanSidebar *self, const BanyanDrag *drag, double x, double y, BanyanSideDrop *drop)
{
  g_autoptr (GArray) lines = g_array_new (FALSE, FALSE, sizeof (BanyanSideLine));
  graphene_point_t point = GRAPHENE_POINT_INIT (0, 0);
  BanyanSideRow *first = first_row (self);
  int i = 0;

  /* Nothing goes above the name of the whole. */
  if (first != NULL && banyan_side_row_is_top (first))
    first = next_row (first);

  if (!gtk_widget_compute_point (GTK_WIDGET (self), self->box, &GRAPHENE_POINT_INIT ((float) x, (float) y), &point))
    point.y = (float) y;
  for (BanyanSideRow *row = first; row != NULL; row = next_row (row))
    {
      const BanyanSpot *spot = banyan_side_row_get_spot (row);
      graphene_rect_t place;
      BanyanSideLine line = { .section = banyan_side_row_get_section (row), .heading = banyan_side_row_is_heading (row),
                              .id = spot != NULL ? spot->id : NULL };

      if (gtk_widget_compute_bounds (GTK_WIDGET (row), self->box, &place))
        {
          line.y = (int) place.origin.y;
          line.height = (int) place.size.height;
        }
      g_array_append_val (lines, line);
    }
  banyan_side_drop ((const BanyanSideLine *) (gpointer) lines->data, lines->len, (int) point.y, drag->kind, drag->section, drag->id, drop);
  sidebar_unmark (self);
  if (!drop->fits)
    return;
  self->mark = drop->y;
  for (BanyanSideRow *row = first; row != NULL && drop->into >= 0; row = next_row (row), i++)
    if (i == drop->into)
      {
        self->drop_row = GTK_WIDGET (row);
        gtk_widget_add_css_class (self->drop_row, "drop");
      }
}

static GdkDragAction
drag_moved (GtkDropTarget *target, double x, double y, BanyanSidebar *self)
{
  const GValue *value = gtk_drop_target_get_value (target);
  const BanyanDrag *drag = value != NULL ? g_value_get_boxed (value) : NULL;
  BanyanSideDrop drop;

  /* It is on its way: said to be welcome until it is known. */
  if (drag == NULL)
    return GDK_ACTION_COPY;
  sidebar_find_drop (self, drag, x, y, &drop);
  return drop.fits ? GDK_ACTION_COPY : 0;
}

static gboolean
drag_dropped (GtkDropTarget *target, const GValue *value, double x, double y, BanyanSidebar *self)
{
  const BanyanDrag *drag = g_value_get_boxed (value);
  BanyanSideDrop drop;

  sidebar_find_drop (self, drag, x, y, &drop);
  sidebar_unmark (self);
  g_debug ("dropped: %s", drop.fits ? "taken" : "refused");
  if (!drop.fits)
    return FALSE;
  if (drag->kind == BANYAN_DRAG_SECTION)
    banyan_places_move_section (self->places, drag->section, drop.before_section);
  else if (drop.moves)
    banyan_places_move (self->places, drop.section, drag->id, drop.before);
  else if (drop.into >= 0)
    banyan_places_add (self->places, drop.section, drag->file);
  else
    banyan_places_put (self->places, drop.section, drag->file, drop.before);
  return TRUE;
}

static void
banyan_sidebar_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanSidebar *self = BANYAN_SIDEBAR (widget);
  graphene_point_t point;
  GdkRGBA color;

  GTK_WIDGET_CLASS (banyan_sidebar_parent_class)->snapshot (widget, snapshot);
  if (self->mark < 0 || !gtk_widget_compute_point (self->box, widget, &GRAPHENE_POINT_INIT (0, (float) self->mark), &point))
    return;
  banyan_style_get_mark (widget, &color);
  gtk_snapshot_append_color (snapshot, &color, &GRAPHENE_RECT_INIT (point.x + 4, point.y - 1,
                                                                    (float) gtk_widget_get_width (self->box) - 8, 2));
}

/* Keys */

static gboolean
sidebar_key_pressed (BanyanSidebar *self, guint keyval, guint keycode, GdkModifierType state)
{
  GtkWidget *focus = (GtkWidget *) row_with_focus (self);
  graphene_rect_t place;

  state &= gtk_accelerator_get_default_mod_mask ();
  if (focus == NULL)
    return GDK_EVENT_PROPAGATE;
  if ((keyval == GDK_KEY_Menu && state == 0) || (keyval == GDK_KEY_F10 && state == GDK_SHIFT_MASK))
    {
      if (gtk_widget_compute_bounds (focus, GTK_WIDGET (self), &place))
        sidebar_open_menu (self, BANYAN_SIDE_ROW (focus), place.origin.x + 32, place.origin.y + place.size.height);
      return GDK_EVENT_STOP;
    }
  if (state != 0)
    return GDK_EVENT_PROPAGATE;
  switch (keyval)
    {
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
      {
        gboolean up = keyval == GDK_KEY_Up || keyval == GDK_KEY_KP_Up;

        do
          focus = up ? gtk_widget_get_prev_sibling (focus) : gtk_widget_get_next_sibling (focus);
        while (focus != NULL && !gtk_widget_get_focusable (focus));
        if (focus != NULL)
          gtk_widget_grab_focus (focus);
        return GDK_EVENT_STOP;
      }
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
    case GDK_KEY_ISO_Enter:
    case GDK_KEY_space:
      row_visit (self, BANYAN_SIDE_ROW (focus));
      return GDK_EVENT_STOP;
    default:
      return GDK_EVENT_PROPAGATE;
    }
}

/* Tab comes to the place the user is in, and goes on to the next part of the window from there, not through
 * every row. */
static gboolean
banyan_sidebar_focus (GtkWidget *widget, GtkDirectionType direction)
{
  BanyanSidebar *self = BANYAN_SIDEBAR (widget);
  BanyanSideRow *row = row_here (self);

  /* An open menu has rows of its own to go through. */
  if (self->popover != NULL && sidebar_get_focus (self) != NULL)
    return gtk_widget_child_focus (self->popover, direction);
  if (sidebar_get_focus (self) != NULL || (direction != GTK_DIR_TAB_FORWARD && direction != GTK_DIR_TAB_BACKWARD))
    return FALSE;
  for (BanyanSideRow *r = first_row (self); r != NULL && row == NULL; r = next_row (r))
    if (gtk_widget_get_focusable (GTK_WIDGET (r)))
      row = r;
  return row != NULL && gtk_widget_grab_focus (GTK_WIDGET (row));
}

/* The widget */

static void
banyan_sidebar_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanSidebar *self = BANYAN_SIDEBAR (widget);

  gtk_widget_size_allocate (self->scrolled, &(GtkAllocation) { 0, 0, width, height }, -1);
  if (self->popover != NULL)
    gtk_popover_present (GTK_POPOVER (self->popover));
}

static void
banyan_sidebar_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                        int *minimum_baseline, int *natural_baseline)
{
  gtk_widget_measure (BANYAN_SIDEBAR (widget)->scrolled, orientation, for_size, minimum, natural, NULL, NULL);
}

static void
banyan_sidebar_dispose (GObject *object)
{
  BanyanSidebar *self = BANYAN_SIDEBAR (object);
  GtkWidget *child;

  /* The open menu, and one that is closed and not gone yet. */
  while ((child = gtk_widget_get_last_child (GTK_WIDGET (self))) != NULL)
    {
      gtk_widget_unparent (child);
      if (child == self->scrolled)
        break;
    }
  g_clear_object (&self->places);
  g_clear_object (&self->view_settings);
  g_clear_object (&self->root);
  g_clear_object (&self->dir);
  g_clear_pointer (&self->visited, g_free);
  g_clear_pointer (&self->said, g_free);
  G_OBJECT_CLASS (banyan_sidebar_parent_class)->dispose (object);
}

static void
banyan_sidebar_class_init (BanyanSidebarClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_sidebar_dispose;
  widget_class->measure = banyan_sidebar_measure;
  widget_class->size_allocate = banyan_sidebar_size_allocate;
  widget_class->focus = banyan_sidebar_focus;
  widget_class->snapshot = banyan_sidebar_snapshot;
  gtk_widget_class_set_css_name (widget_class, "sidebar");

  signals[GO] = g_signal_new ("go", BANYAN_TYPE_SIDEBAR, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FILE);
  signals[CONNECT] = g_signal_new ("connect", BANYAN_TYPE_SIDEBAR, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
banyan_sidebar_init (BanyanSidebar *self)
{
  GtkWidget *widget = GTK_WIDGET (self);
  GtkEventController *controller;

  self->mark = -1;
  self->box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  self->scrolled = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (self->scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (self->scrolled), self->box);
  gtk_widget_set_parent (self->scrolled, widget);

  controller = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (controller), GDK_BUTTON_SECONDARY);
  g_signal_connect (controller, "pressed", G_CALLBACK (menu_pressed), self);
  gtk_widget_add_controller (widget, controller);
  banyan_drag_add_source (widget, row_drag_prepare);
  controller = GTK_EVENT_CONTROLLER (gtk_drop_target_new (BANYAN_TYPE_DRAG, GDK_ACTION_COPY));
  gtk_drop_target_set_preload (GTK_DROP_TARGET (controller), TRUE);
  g_signal_connect (controller, "enter", G_CALLBACK (drag_moved), self);
  g_signal_connect (controller, "motion", G_CALLBACK (drag_moved), self);
  g_signal_connect_swapped (controller, "leave", G_CALLBACK (sidebar_unmark), self);
  g_signal_connect (controller, "drop", G_CALLBACK (drag_dropped), self);
  gtk_widget_add_controller (widget, controller);
  controller = gtk_event_controller_key_new ();
  g_signal_connect_swapped (controller, "key-pressed", G_CALLBACK (sidebar_key_pressed), self);
  gtk_widget_add_controller (widget, controller);
}

/* VIEW_SETTINGS are those of the view beside it: the rows go with its rows. */
GtkWidget *
banyan_sidebar_new (BanyanPlaces *places, GSettings *view_settings)
{
  BanyanSidebar *self = g_object_new (BANYAN_TYPE_SIDEBAR, NULL);

  self->places = g_object_ref (places);
  self->view_settings = g_object_ref (view_settings);
  g_signal_connect_object (places, "changed", G_CALLBACK (sidebar_update), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (view_settings, "changed::row-height", G_CALLBACK (sidebar_update), self, G_CONNECT_SWAPPED);
  sidebar_update (self);
  return GTK_WIDGET (self);
}
