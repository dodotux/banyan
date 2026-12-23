/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Miller columns: the view that shows the way to a folder as well as the folder.
 *
 * The chain of columns is not a state of its own, it follows from what is selected: after a column comes
 * the one folder that is selected in it, and with a file or several files selected the chain ends there.
 * A column knows the record of the folder it shows in the column before it, so a folder that gets another
 * name stays open under the new one.
 *
 * The user is in the deepest folder; the keys go to the active column, the one with the focus.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-columns.h"
#include "banyan-column.h"
#include "banyan-widths.h"

/* An arrow held down: files selected closer together than this are passed by, and the folder of the last
 * one opens when the key has rested for so long. */
#define HELD_USEC (150 * 1000)
#define REST_MSEC 120
/* The way of the columns to where the active one is seen. */
#define SLIDE_USEC (160 * 1000)
/* So close to the edge of a column the pointer takes hold of it. */
#define EDGE_REACH 3
#define WHEEL_STEP 60

typedef struct
{
  BanyanColumn *column; /* a child of the view */
  BanyanFile *file;     /* owned; its folder in the column before; NULL: not found there (yet) */
} Link;

struct _BanyanColumns
{
  GtkWidget parent_instance;

  GSettings *settings;
  GSettings *view_settings;
  GArray *chain; /* Link */
  int active;
  gboolean opening; /* the chain is being made: what gets selected meanwhile changes nothing */

  /* A folder that waits for the key to rest. */
  guint rest_id;
  int rest_at;
  gboolean by_key;
  gint64 selected_time;

  BanyanWidths widths;
  int drag_column; /* -1: none */
  int drag_widths[BANYAN_COLUMNS_MAX];

  GtkAdjustment *position;
  GtkWidget *scrollbar;
  gboolean allocating;
  gboolean reveal; /* at the next layout, at once */
  int last_width;
  guint slide_id;
  gint64 slide_start;
  double slide_from, slide_to;
};

static void banyan_columns_view_init (BanyanViewInterface *iface);
static void columns_follow (BanyanColumns *self, int i);

G_DEFINE_FINAL_TYPE_WITH_CODE (BanyanColumns, banyan_columns, GTK_TYPE_WIDGET,
                               G_IMPLEMENT_INTERFACE (BANYAN_TYPE_VIEW, banyan_columns_view_init))

static Link *
link_at (BanyanColumns *self, int i)
{
  return i >= 0 && i < (int) self->chain->len ? &g_array_index (self->chain, Link, i) : NULL;
}

static BanyanColumn *
column_at (BanyanColumns *self, int i)
{
  Link *link = link_at (self, i);

  return link != NULL ? link->column : NULL;
}

static int
index_of (BanyanColumns *self, BanyanColumn *column)
{
  for (guint i = 0; i < self->chain->len; i++)
    if (column_at (self, (int) i) == column)
      return (int) i;
  return -1;
}

static void
columns_changed (BanyanColumns *self)
{
  g_autoptr (GString) way = g_string_new (NULL);

  for (guint i = 0; i < self->chain->len; i++)
    {
      g_autofree char *title = banyan_dir_title (banyan_column_get_dir (column_at (self, (int) i)));

      g_string_append_printf (way, "%s%s", i > 0 ? "/" : "", title);
    }
  g_debug ("columns '%s'", way->str);
  banyan_view_changed (BANYAN_VIEW (self));
}

/* Where the columns stand */

static int
columns_width (BanyanColumns *self, int room, int *widths)
{
  int total = 0;

  banyan_widths_fill (&self->widths, room, self->chain->len, widths);
  for (guint i = 0; i < self->chain->len; i++)
    total += widths[i];
  return total;
}

/* How far the row has to be scrolled to show the active column and, where both fit, the one after it. */
static int
reveal_position (BanyanColumns *self, int room, double now)
{
  int widths[BANYAN_COLUMNS_MAX], total = columns_width (self, room, widths), x = 0, left = 0, right = 0;

  for (int i = 0; i < (int) self->chain->len; i++)
    {
      if (i == self->active)
        {
          left = x;
          right = x + widths[i];
        }
      else if (i == self->active + 1 && x + widths[i] - left <= room)
        right = x + widths[i];
      x += widths[i];
    }
  if (right - now > room)
    now = right - room;
  if (left < now)
    now = left;
  return (int) CLAMP (now, 0, MAX (0, total - room));
}

static gboolean
columns_slide (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanColumns *self = BANYAN_COLUMNS (widget);
  double t = (double) (gdk_frame_clock_get_frame_time (clock) - self->slide_start) / SLIDE_USEC;
  double rest = 1 - CLAMP (t, 0, 1);

  if (rest <= 0)
    self->slide_id = 0;
  gtk_adjustment_set_value (self->position,
                            self->slide_to + (self->slide_from - self->slide_to) * rest * rest * rest);
  return rest > 0 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void
columns_stop_slide (BanyanColumns *self)
{
  if (self->slide_id != 0)
    gtk_widget_remove_tick_callback (GTK_WIDGET (self), self->slide_id);
  self->slide_id = 0;
}

static void
columns_reveal (BanyanColumns *self)
{
  GtkWidget *widget = GTK_WIDGET (self);
  int widths[BANYAN_COLUMNS_MAX], room = gtk_widget_get_width (widget), to;
  double now = gtk_adjustment_get_value (self->position);
  gboolean animate;

  gtk_widget_queue_allocate (widget);
  if (!gtk_widget_get_mapped (widget) || room == 0 || self->reveal)
    {
      self->reveal = TRUE;
      return;
    }
  to = reveal_position (self, room, now);
  columns_stop_slide (self);
  if (to == (int) now)
    return;
  g_object_get (gtk_widget_get_settings (widget), "gtk-enable-animations", &animate, NULL);
  if (!animate)
    {
      self->reveal = TRUE;
      return;
    }
  /* The row may have grown since the last layout. */
  gtk_adjustment_set_upper (self->position, MAX (columns_width (self, room, widths), room));
  self->slide_from = now;
  self->slide_to = to;
  self->slide_start = gdk_frame_clock_get_frame_time (gtk_widget_get_frame_clock (widget));
  self->slide_id = gtk_widget_add_tick_callback (widget, columns_slide, NULL, NULL);
}

static void
columns_scrolled_to (BanyanColumns *self)
{
  if (!self->allocating)
    gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
banyan_columns_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanColumns *self = BANYAN_COLUMNS (widget);
  int widths[BANYAN_COLUMNS_MAX], total = columns_width (self, width, widths), x, bar;
  double value = gtk_adjustment_get_value (self->position);

  /* The columns are narrower or wider than when the row was scrolled there. */
  if (self->reveal || (width != self->last_width && self->drag_column < 0))
    {
      columns_stop_slide (self);
      value = reveal_position (self, width, value);
    }
  if (width != self->last_width)
    {
      int seen[BANYAN_COLUMNS_MAX];
      g_autoptr (GString) text = g_string_new (NULL);

      banyan_widths_fill (&self->widths, width, banyan_widths_seen (width), seen);
      for (guint i = 0; i < banyan_widths_seen (width); i++)
        g_string_append_printf (text, " %d", seen[i]);
      g_debug ("room %d:%s", width, text->str);
    }
  self->reveal = FALSE;
  self->last_width = width;
  self->allocating = TRUE;
  /* A row that got shorter stays where it is, with room left at its end: an edge being dragged must not
   * run away from the pointer. The next step of the user brings it back. */
  value = MAX (0, value);
  gtk_adjustment_configure (self->position, value, 0, MAX (total, value + width), WHEEL_STEP, width, width);
  self->allocating = FALSE;

  x = -(int) gtk_adjustment_get_value (self->position);
  for (guint i = 0; i < self->chain->len; i++)
    {
      GtkWidget *column = GTK_WIDGET (column_at (self, (int) i));

      /* One out of sight is not read, unless the keys go there. */
      gtk_widget_set_child_visible (column, (x + widths[i] > 0 && x < width) || (int) i == self->active);
      gtk_widget_size_allocate (column, &(GtkAllocation) { x, 0, widths[i], height }, -1);
      x += widths[i];
    }
  gtk_widget_measure (self->scrollbar, GTK_ORIENTATION_VERTICAL, -1, &bar, NULL, NULL, NULL);
  gtk_widget_set_child_visible (self->scrollbar, total > width);
  gtk_widget_size_allocate (self->scrollbar, &(GtkAllocation) { 0, height - bar, width, bar }, -1);
}

static void
banyan_columns_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                        int *minimum_baseline, int *natural_baseline)
{
  *minimum = *natural = 0;
  /* Every child has to be asked before it is given its place. */
  for (GtkWidget *child = gtk_widget_get_first_child (widget); child != NULL; child = gtk_widget_get_next_sibling (child))
    {
      int child_minimum, child_natural;

      gtk_widget_measure (child, orientation, -1, &child_minimum, &child_natural, NULL, NULL);
      if (orientation == GTK_ORIENTATION_VERTICAL)
        {
          *minimum = MAX (*minimum, child_minimum);
          *natural = MAX (*natural, child_natural);
        }
    }
  if (orientation == GTK_ORIENTATION_HORIZONTAL)
    {
      *minimum = BANYAN_COLUMN_MIN;
      *natural = 3 * BANYAN_COLUMN_MIN;
    }
}

/* The edge between two columns */

/* The column whose right edge is at X; -1: none. */
static int
edge_at (BanyanColumns *self, double x)
{
  int widths[BANYAN_COLUMNS_MAX];
  double edge = -gtk_adjustment_get_value (self->position);

  columns_width (self, gtk_widget_get_width (GTK_WIDGET (self)), widths);
  for (guint i = 0; i < self->chain->len; i++)
    {
      edge += widths[i];
      if (ABS (x - edge) <= EDGE_REACH)
        return (int) i;
    }
  return -1;
}

static void
pointer_moved (BanyanColumns *self, double x, double y)
{
  gboolean edge = self->drag_column >= 0 || edge_at (self, x) >= 0;

  gtk_widget_set_cursor_from_name (GTK_WIDGET (self), edge ? "col-resize" : NULL);
}

static void
edge_drag_begin (GtkGestureDrag *gesture, double x, double y, BanyanColumns *self)
{
  self->drag_column = edge_at (self, x);
  if (self->drag_column < 0)
    {
      gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_DENIED);
      return;
    }
  gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  columns_width (self, gtk_widget_get_width (GTK_WIDGET (self)), self->drag_widths);
}

static void
edge_drag_update (GtkGestureDrag *gesture, double dx, double dy, BanyanColumns *self)
{
  /* A click on the edge is no drag. */
  if (self->drag_column < 0 || (self->widths.own[self->drag_column] == 0 && ABS (dx) < 2))
    return;
  banyan_widths_drag (&self->widths, (guint) self->drag_column, self->drag_widths,
                      self->drag_widths[self->drag_column] + (int) dx);
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
edge_drag_end (GtkGestureDrag *gesture, double dx, double dy, BanyanColumns *self)
{
  self->drag_column = -1;
}

static void
edge_pressed (GtkGestureClick *gesture, int n_press, double x, double y, BanyanColumns *self)
{
  int i = edge_at (self, x);

  if (i < 0 || n_press != 2)
    return;
  banyan_widths_release (&self->widths, (guint) i);
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

/* A wheel turned sideways, or with Shift, moves the row of columns. */
static gboolean
columns_wheel (GtkEventControllerScroll *controller, double dx, double dy, BanyanColumns *self)
{
  GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (controller));

  if ((state & GDK_SHIFT_MASK) != 0 && dx == 0)
    dx = dy;
  if (dx == 0)
    return GDK_EVENT_PROPAGATE;
  if (gtk_event_controller_scroll_get_unit (controller) == GDK_SCROLL_UNIT_WHEEL)
    dx *= WHEEL_STEP;
  columns_stop_slide (self);
  gtk_adjustment_set_value (self->position, gtk_adjustment_get_value (self->position) + dx);
  return GDK_EVENT_STOP;
}

/* The chain */

static void
columns_set_active (BanyanColumns *self, int i)
{
  if (i != self->active && link_at (self, i) != NULL)
    {
      g_autofree char *title = banyan_dir_title (banyan_column_get_dir (column_at (self, i)));

      g_debug ("active '%s'", title);
    }
  self->active = i;
  for (guint k = 0; k < self->chain->len; k++)
    if ((int) k == i)
      gtk_widget_add_css_class (GTK_WIDGET (column_at (self, (int) k)), "active");
    else
      gtk_widget_remove_css_class (GTK_WIDGET (column_at (self, (int) k)), "active");
}

static void
columns_focus (BanyanColumns *self, int i, gboolean select_first)
{
  columns_set_active (self, i);
  /* It has to be on the screen to take the focus. */
  gtk_widget_set_child_visible (GTK_WIDGET (column_at (self, i)), TRUE);
  banyan_column_take_focus (column_at (self, i), select_first);
}

static void
link_clear (gpointer data)
{
  Link *link = data;

  g_clear_object (&link->file);
  g_signal_handlers_disconnect_matched (link->column, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL,
                                        gtk_widget_get_parent (GTK_WIDGET (link->column)));
  gtk_widget_unparent (GTK_WIDGET (link->column));
}

static void
columns_set_stale (BanyanColumns *self, int from)
{
  for (int i = 0; i < (int) self->chain->len; i++)
    if (i >= from)
      gtk_widget_add_css_class (GTK_WIDGET (column_at (self, i)), "stale");
    else
      gtk_widget_remove_css_class (GTK_WIDGET (column_at (self, i)), "stale");
}

static void
columns_forget_rest (BanyanColumns *self)
{
  g_clear_handle_id (&self->rest_id, g_source_remove);
  columns_set_stale (self, BANYAN_COLUMNS_MAX);
}

/* Only the first N columns stay. */
static void
columns_cut (BanyanColumns *self, int n)
{
  gboolean had_focus = FALSE;

  if ((int) self->chain->len <= n)
    return;
  for (int i = n; i < (int) self->chain->len; i++)
    had_focus = had_focus || gtk_widget_get_focus_child (GTK_WIDGET (self)) == GTK_WIDGET (column_at (self, i));
  /* Before the column with the focus goes, or GTK looks for another place for it. */
  if (n > 0 && had_focus)
    columns_focus (self, n - 1, FALSE);
  g_array_set_size (self->chain, (guint) n);
  if (self->active >= n)
    columns_set_active (self, n - 1);
}

static gboolean
is_child (BanyanColumn *column, BanyanFile *file, GFile *dir)
{
  g_autoptr (GFile) child = g_file_get_child (banyan_column_get_dir (column), banyan_file_get_name (file));

  return g_file_equal (child, dir);
}

/* The folder of column I + 1 got another name: it goes on under that, and so do those deeper. */
static void
columns_move (BanyanColumns *self, int i, BanyanFile *file)
{
  g_autoptr (GFile) from = g_object_ref (banyan_column_get_dir (column_at (self, i + 1)));
  g_autoptr (GFile) to = g_file_get_child (banyan_column_get_dir (column_at (self, i)), banyan_file_get_name (file));

  for (int k = i + 1; k < (int) self->chain->len; k++)
    {
      g_autofree char *deeper = g_file_get_relative_path (from, banyan_column_get_dir (column_at (self, k)));
      g_autoptr (GFile) dir = deeper != NULL ? g_file_resolve_relative_path (to, deeper) : g_object_ref (to);

      banyan_column_move (column_at (self, k), dir);
    }
  columns_changed (self);
}

/* The files of a column are others now: is the folder that is open after it still there, and called the
 * same? One the column does not list, a hidden one on the way to where the user went, stays open. */
static void
column_listed (BanyanColumns *self, BanyanColumn *column)
{
  int i = index_of (self, column);
  Link *next = link_at (self, i + 1);
  g_autoptr (BanyanFile) file = NULL;

  if (i < 0 || self->opening || next == NULL || next->file == NULL || !banyan_column_is_ready (column))
    return;
  file = banyan_column_get_selected (column);
  if (file != next->file || !banyan_file_is_folder (file))
    columns_follow (self, i);
  else if (!is_child (column, file, banyan_column_get_dir (next->column)))
    columns_move (self, i, file);
}

static gboolean
key_rested (gpointer data)
{
  BanyanColumns *self = data;

  self->rest_id = 0;
  columns_follow (self, self->rest_at);
  return G_SOURCE_REMOVE;
}

static void
column_selected (BanyanColumns *self, gboolean by_user, BanyanColumn *column)
{
  gint64 now = g_get_monotonic_time ();
  gboolean held = by_user && self->by_key && now - self->selected_time < HELD_USEC;
  int i = index_of (self, column);

  if (i < 0 || self->opening)
    return;
  self->selected_time = now;
  if (by_user)
    columns_set_active (self, i);
  if (!held)
    {
      columns_follow (self, i);
      return;
    }
  /* What stands to the right belongs to a row passed by. */
  g_clear_handle_id (&self->rest_id, g_source_remove);
  columns_set_stale (self, i + 1);
  self->rest_at = i;
  self->rest_id = g_timeout_add (REST_MSEC, key_rested, self);
}

static void columns_enter (BanyanColumns *self);

static void
column_activate (BanyanColumns *self, BanyanFile *file, BanyanColumn *column)
{
  g_autoptr (GFile) location = g_file_get_child (banyan_column_get_dir (column), banyan_file_get_name (file));

  if (banyan_file_is_folder (file))
    {
      /* Enter goes there; for a double click the first of the two has opened it already. */
      if (self->by_key)
        columns_enter (self);
    }
  else
    banyan_view_activate (BANYAN_VIEW (self), location);
}

static void
column_focused (GtkEventController *controller, BanyanColumns *self)
{
  int i = index_of (self, BANYAN_COLUMN (gtk_event_controller_get_widget (controller)));

  if (i < 0 || i == self->active)
    return;
  columns_set_active (self, i);
  columns_reveal (self);
}

/* DIR becomes the column at I, before those already there. */
static BanyanColumn *
columns_insert (BanyanColumns *self, int i, GFile *dir)
{
  GtkWidget *column = banyan_column_new (dir, self->settings, self->view_settings);
  GtkWidget *before = i < (int) self->chain->len ? GTK_WIDGET (column_at (self, i)) : self->scrollbar;
  Link link = { BANYAN_COLUMN (column), NULL };
  GtkEventController *focus = gtk_event_controller_focus_new ();

  g_signal_connect_swapped (column, "selected", G_CALLBACK (column_selected), self);
  g_signal_connect_swapped (column, "listed", G_CALLBACK (column_listed), self);
  g_signal_connect_swapped (column, "activate", G_CALLBACK (column_activate), self);
  g_signal_connect (focus, "enter", G_CALLBACK (column_focused), self);
  gtk_widget_add_controller (column, focus);
  /* Whether it is in sight, and has to be read, the layout knows. */
  gtk_widget_set_child_visible (column, FALSE);
  gtk_widget_insert_before (column, GTK_WIDGET (self), before);
  g_array_insert_val (self->chain, (guint) i, link);
  return link.column;
}

/* A column more at the end; when there are too many the first one goes. */
static BanyanColumn *
columns_append (BanyanColumns *self, GFile *dir)
{
  if (self->chain->len == BANYAN_COLUMNS_MAX)
    {
      g_array_remove_index (self->chain, 0);
      g_clear_object (&link_at (self, 0)->file);
      banyan_widths_shift (&self->widths, -1);
      self->active = MAX (0, self->active - 1);
    }
  return columns_insert (self, (int) self->chain->len, dir);
}

/* After column I comes the one folder selected in it, or nothing. */
static void
columns_follow (BanyanColumns *self, int i)
{
  BanyanColumn *column = column_at (self, i);
  Link *next = link_at (self, i + 1);
  g_autoptr (BanyanFile) file = NULL;

  columns_forget_rest (self);
  if (column == NULL)
    return;
  file = banyan_column_get_selected (column);
  if (file != NULL && !banyan_file_is_folder (file))
    g_clear_object (&file);
  if (next != NULL && file != NULL && is_child (column, file, banyan_column_get_dir (next->column)))
    g_set_object (&next->file, file);
  else if (next != NULL || file != NULL)
    {
      columns_cut (self, i + 1);
      if (file != NULL)
        {
          g_autoptr (GFile) dir = g_file_get_child (banyan_column_get_dir (column), banyan_file_get_name (file));

          columns_append (self, dir);
          link_at (self, (int) self->chain->len - 1)->file = g_object_ref (file);
        }
      columns_changed (self);
    }
  else
    /* One file or another: the folder is the same, what is selected is not. */
    banyan_view_changed (BANYAN_VIEW (self));
  columns_reveal (self);
}

/* Keys */

static void
columns_enter (BanyanColumns *self)
{
  if (self->rest_id != 0)
    columns_follow (self, self->rest_at);
  if (link_at (self, self->active + 1) == NULL)
    return;
  columns_focus (self, self->active + 1, TRUE);
  columns_reveal (self);
}

/* To the column before; before the first comes the folder it is in. */
static void
columns_leave (BanyanColumns *self)
{
  BanyanColumn *first = column_at (self, 0);
  g_autoptr (GFile) up = NULL;
  g_autofree char *name = NULL;

  if (self->rest_id != 0)
    columns_follow (self, self->rest_at);
  if (self->active == 0)
    {
      up = g_file_get_parent (banyan_column_get_dir (first));
      if (up == NULL)
        return;
      name = g_file_get_basename (banyan_column_get_dir (first));
      columns_cut (self, BANYAN_COLUMNS_MAX - 1);
      banyan_widths_shift (&self->widths, 1);
      columns_insert (self, 0, up);
      self->active = 1;
      banyan_column_select (column_at (self, 0), name);
      columns_focus (self, 0, FALSE);
      columns_changed (self);
    }
  else
    columns_focus (self, self->active - 1, FALSE);
  columns_reveal (self);
}

static gboolean
columns_key_pressed (BanyanColumns *self, guint keyval, guint keycode, GdkModifierType state)
{
  self->by_key = TRUE;
  if ((state & gtk_accelerator_get_default_mod_mask ()) != 0 || self->chain->len == 0
      || gtk_widget_get_focus_child (GTK_WIDGET (self)) == NULL)
    return GDK_EVENT_PROPAGATE;
  switch (keyval)
    {
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
    case GDK_KEY_BackSpace:
      columns_leave (self);
      return GDK_EVENT_STOP;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
      columns_enter (self);
      return GDK_EVENT_STOP;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
    case GDK_KEY_Home:
    case GDK_KEY_KP_Home:
      /* The list alone would pass over the first file, as it already has the focus. */
      return banyan_column_select_first (column_at (self, self->active));
    default:
      return GDK_EVENT_PROPAGATE;
    }
}

static void
columns_pressed (BanyanColumns *self)
{
  self->by_key = FALSE;
}

/* The view */

/* The first column on the way to DIR: the home folder when DIR is in it, else the top of the disk. */
static GFile *
first_folder (GFile *dir)
{
  g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());
  GFile *top = g_object_ref (dir), *up;

  if (g_file_equal (dir, home) || g_file_has_prefix (dir, home))
    {
      g_object_unref (top);
      return g_steal_pointer (&home);
    }
  while ((up = g_file_get_parent (top)) != NULL)
    {
      g_object_unref (top);
      top = up;
    }
  return top;
}

/* The columns that are open stay as far as they lead there. */
static void
banyan_columns_open (BanyanView *view, GFile *dir, const char *select)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);
  BanyanColumn *column = column_at (self, 0);
  g_autoptr (GPtrArray) way = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GFile) first = NULL;
  guint keep = 0;

  columns_forget_rest (self);
  self->opening = TRUE;
  if (column != NULL && (g_file_equal (dir, banyan_column_get_dir (column))
                         || g_file_has_prefix (dir, banyan_column_get_dir (column))))
    first = g_object_ref (banyan_column_get_dir (column));
  else
    first = first_folder (dir);
  for (GFile *at = g_object_ref (dir); at != NULL;)
    {
      GFile *up = g_file_equal (at, first) ? NULL : g_file_get_parent (at);

      g_ptr_array_insert (way, 0, at);
      at = up;
    }
  if (way->len > BANYAN_COLUMNS_MAX)
    g_ptr_array_remove_range (way, 0, way->len - BANYAN_COLUMNS_MAX);
  while (keep < way->len && (column = column_at (self, (int) keep)) != NULL
         && g_file_equal (banyan_column_get_dir (column), way->pdata[keep]))
    keep++;
  columns_cut (self, (int) keep);
  for (guint i = 0; i < way->len; i++)
    {
      g_autofree char *name = i + 1 < way->len ? g_file_get_basename (way->pdata[i + 1]) : g_strdup (select);

      column = i < keep ? column_at (self, (int) i) : columns_append (self, way->pdata[i]);
      banyan_column_select (column, name);
    }
  self->opening = FALSE;
  for (guint i = 0; i + 1 < self->chain->len; i++)
    {
      Link *next = link_at (self, (int) i + 1);
      g_autoptr (BanyanFile) file = banyan_column_get_selected (column_at (self, (int) i));

      if (file != NULL && is_child (column_at (self, (int) i), file, banyan_column_get_dir (next->column)))
        g_set_object (&next->file, file);
    }
  self->by_key = FALSE;
  columns_focus (self, (int) self->chain->len - 1, FALSE);
  columns_changed (self);
  columns_reveal (self);
  /* A folder selected in the last column opens, as one selected by hand does. */
  if (select != NULL)
    columns_follow (self, (int) self->chain->len - 1);
}

static GFile *
banyan_columns_get_dir (BanyanView *view)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);

  return self->chain->len > 0 ? banyan_column_get_dir (column_at (self, (int) self->chain->len - 1)) : NULL;
}

static GtkSelectionModel *
banyan_columns_get_selection (BanyanView *view)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);

  return self->chain->len > 0 ? banyan_column_get_selection (column_at (self, self->active)) : NULL;
}

static void
banyan_columns_take_focus (BanyanView *view)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);

  if (self->chain->len > 0)
    columns_focus (self, self->active, FALSE);
}

static void
banyan_columns_view_init (BanyanViewInterface *iface)
{
  iface->open = banyan_columns_open;
  iface->get_dir = banyan_columns_get_dir;
  iface->get_selection = banyan_columns_get_selection;
  iface->take_focus = banyan_columns_take_focus;
}

/* The widget */

static void
columns_stripes_changed (BanyanColumns *self)
{
  if (g_settings_get_boolean (self->view_settings, "striped-rows"))
    gtk_widget_add_css_class (GTK_WIDGET (self), "striped");
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), "striped");
}

static void
banyan_columns_dispose (GObject *object)
{
  BanyanColumns *self = BANYAN_COLUMNS (object);

  g_clear_handle_id (&self->rest_id, g_source_remove);
  self->opening = TRUE;
  g_array_set_size (self->chain, 0);
  g_clear_pointer (&self->scrollbar, gtk_widget_unparent);
  g_clear_object (&self->position);
  g_clear_object (&self->settings);
  g_clear_object (&self->view_settings);
  G_OBJECT_CLASS (banyan_columns_parent_class)->dispose (object);
}

static void
banyan_columns_finalize (GObject *object)
{
  g_array_unref (BANYAN_COLUMNS (object)->chain);
  G_OBJECT_CLASS (banyan_columns_parent_class)->finalize (object);
}

static void
banyan_columns_class_init (BanyanColumnsClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->dispose = banyan_columns_dispose;
  object_class->finalize = banyan_columns_finalize;
  widget_class->measure = banyan_columns_measure;
  widget_class->size_allocate = banyan_columns_size_allocate;
  gtk_widget_class_set_css_name (widget_class, "columns");
}

static void
banyan_columns_init (BanyanColumns *self)
{
  GtkWidget *widget = GTK_WIDGET (self);
  GtkEventController *controller;

  self->chain = g_array_new (FALSE, TRUE, sizeof (Link));
  g_array_set_clear_func (self->chain, link_clear);
  self->drag_column = -1;
  gtk_widget_set_overflow (widget, GTK_OVERFLOW_HIDDEN);
  self->position = g_object_ref_sink (gtk_adjustment_new (0, 0, 0, 0, 0, 0));
  g_signal_connect_object (self->position, "value-changed", G_CALLBACK (columns_scrolled_to), self, G_CONNECT_SWAPPED);
  self->scrollbar = gtk_scrollbar_new (GTK_ORIENTATION_HORIZONTAL, self->position);
  gtk_widget_add_css_class (self->scrollbar, "overlay-indicator");
  gtk_widget_set_parent (self->scrollbar, widget);

  /* All of them before the lists, which have uses of their own for the arrows and the clicks. */
  controller = gtk_event_controller_key_new ();
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "key-pressed", G_CALLBACK (columns_key_pressed), self);
  gtk_widget_add_controller (widget, controller);
  controller = gtk_event_controller_motion_new ();
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "motion", G_CALLBACK (pointer_moved), self);
  gtk_widget_add_controller (widget, controller);
  controller = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "pressed", G_CALLBACK (columns_pressed), self);
  g_signal_connect (controller, "pressed", G_CALLBACK (edge_pressed), self);
  gtk_widget_add_controller (widget, controller);
  controller = GTK_EVENT_CONTROLLER (gtk_gesture_drag_new ());
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect (controller, "drag-begin", G_CALLBACK (edge_drag_begin), self);
  g_signal_connect (controller, "drag-update", G_CALLBACK (edge_drag_update), self);
  g_signal_connect (controller, "drag-end", G_CALLBACK (edge_drag_end), self);
  gtk_widget_add_controller (widget, controller);
  controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect (controller, "scroll", G_CALLBACK (columns_wheel), self);
  gtk_widget_add_controller (widget, controller);
}

GtkWidget *
banyan_columns_new (GSettings *settings)
{
  BanyanColumns *self = g_object_new (BANYAN_TYPE_COLUMNS, NULL);

  self->settings = g_object_ref (settings);
  self->view_settings = g_settings_new_with_path ("org.dodotux.banyan.view", "/org/dodotux/banyan/views/columns/");
  g_signal_connect_object (self->view_settings, "changed::striped-rows", G_CALLBACK (columns_stripes_changed), self,
                           G_CONNECT_SWAPPED);
  columns_stripes_changed (self);
  return GTK_WIDGET (self);
}
