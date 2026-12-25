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
#include "banyan-above.h"
#include "banyan-cell.h"
#include "banyan-column.h"
#include "banyan-drag.h"
#include "banyan-widths.h"

/* An arrow held down: files selected closer together than this are passed by, and the folder of the last
 * one opens when the key has rested for so long. */
#define HELD_USEC (150 * 1000)
#define REST_MSEC 120
/* Letters typed closer together than this are of one name. */
#define TYPED_USEC (1000 * 1000)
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
  BanyanAbove *above;
  int active;
  gboolean opening; /* the chain is being made: what gets selected meanwhile changes nothing */

  /* A folder that waits for the key to rest. */
  guint rest_id;
  int rest_at;
  gboolean by_key;
  gint64 selected_time;
  gboolean by_disk;  /* what is being done now follows from the disk */
  gboolean arriving; /* or from a folder that is read at last */
  BanyanFile *link;      /* owned; the user has selected this one, and what it leads to is not known yet */
  BanyanChange link_how; /* by going there, or on the way through the files */

  GString *typed; /* the beginning of a name */
  gint64 typed_time;

  BanyanWidths widths;
  int drag_column; /* -1: none */
  int drag_widths[BANYAN_COLUMNS_MAX];

  GtkAdjustment *position;
  GtkWidget *scrollbar;
  gboolean allocating;
  gboolean reveal; /* at the next layout, at once */
  int last_width;
  int room_from, room_to; /* while a panel beside the view is on its way */
  double room_done;       /* 1: none is */
  guint slide_id;
  gint64 slide_start;
  double slide_from, slide_to;
};

static void banyan_columns_view_init (BanyanViewInterface *iface);
static gboolean columns_follow (BanyanColumns *self, int i);
static void columns_go (BanyanColumns *self, int i);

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

/* FILE: what opens; NULL: nothing does. */
static BanyanChange
columns_how (BanyanColumns *self, BanyanFile *file)
{
  /* That its disk takes its time does not make it the disk's doing; nor is it what the user asks for now. */
  if (file != NULL && file == self->link)
    return self->link_how == BANYAN_CHANGE_WALK ? BANYAN_CHANGE_ARRIVED : BANYAN_CHANGE_CAME;
  if (self->by_disk)
    return BANYAN_CHANGE_DISK;
  if (self->arriving)
    return BANYAN_CHANGE_ARRIVED;
  return self->by_key ? BANYAN_CHANGE_WALK : BANYAN_CHANGE_GO;
}

static void
columns_say (BanyanColumns *self)
{
  g_autoptr (GString) way = g_string_new (NULL);

  for (guint i = 0; i < self->chain->len; i++)
    {
      g_autofree char *title = banyan_dir_title (banyan_column_get_dir (column_at (self, (int) i)));

      g_string_append_printf (way, "%s%s", i > 0 ? "/" : "", title);
    }
  g_debug ("columns '%s'", way->str);
}

static void
columns_changed (BanyanColumns *self, BanyanChange how)
{
  banyan_above_set (self->above, banyan_column_get_dir (column_at (self, 0)));
  columns_say (self);
  banyan_view_changed (BANYAN_VIEW (self), how);
}

/* Where the columns stand */

static int
columns_width (BanyanColumns *self, int room, int *widths)
{
  int total = 0;

  if (self->room_done < 1)
    banyan_widths_between (&self->widths, self->room_from, self->room_to, self->room_done, self->chain->len, widths);
  else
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
  g_debug ("row to %d", to);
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
  if (width != self->last_width && self->room_done >= 1)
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

/* A column before column I waits for the key to rest, and then I may have to close. Nothing that I itself
 * says may lead there at once: it may be in the middle of selecting or scrolling, and GTK with it. The
 * end of the wait looks at I too. */
static gboolean
columns_wait_before (BanyanColumns *self, int i)
{
  return self->rest_id != 0 && self->rest_at < i;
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

/* Those from column I on are in what was FROM and is TO now, or are it. */
static void
columns_move (BanyanColumns *self, int i, GFile *from, GFile *to)
{
  for (; i < (int) self->chain->len; i++)
    {
      g_autofree char *deeper = g_file_get_relative_path (from, banyan_column_get_dir (column_at (self, i)));
      g_autoptr (GFile) dir = deeper != NULL ? g_file_resolve_relative_path (to, deeper) : g_object_ref (to);

      banyan_column_move (column_at (self, i), dir);
    }
  columns_changed (self, BANYAN_CHANGE_DISK);
}

/* Something above the first column got another name. */
static void
above_moved (GFile *from, GFile *to, gpointer data)
{
  BanyanColumns *self = data;
  GFile *first = self->chain->len > 0 ? banyan_column_get_dir (column_at (self, 0)) : NULL;

  if (first == NULL)
    return;
  banyan_view_moved (BANYAN_VIEW (self), from, to);
  if (g_file_equal (first, from) || g_file_has_prefix (first, from))
    columns_move (self, 0, from, to);
}

/* Something in COLUMN got another name. When it is the one open after it, that goes on under the new name,
 * and so do those deeper; at once, before any of them finds nothing under the old one. */
static void
column_renamed (BanyanColumns *self, const char *old_name, const char *new_name, BanyanColumn *column)
{
  int i = index_of (self, column);
  g_autoptr (GFile) from = g_file_get_child (banyan_column_get_dir (column), old_name);
  g_autoptr (GFile) to = g_file_get_child (banyan_column_get_dir (column), new_name);

  if (i < 0)
    return;
  banyan_view_moved (BANYAN_VIEW (self), from, to);
  if (link_at (self, i + 1) == NULL || !g_file_equal (from, banyan_column_get_dir (column_at (self, i + 1))))
    return;
  banyan_column_await_instead (column, old_name, new_name);
  columns_move (self, i + 1, from, to);
}

/* The disk said something of a column: the folder open after it may be gone, or a file by now, and what is
 * selected may have become a folder. */
static void
columns_look_again (BanyanColumns *self, BanyanColumn *column)
{
  int i = index_of (self, column);
  Link *next = link_at (self, i + 1);
  g_autoptr (GtkBitset) selected = NULL;

  if (i < 0 || self->opening || columns_wait_before (self, i))
    return;
  if (banyan_column_failed (column))
    {
      /* One that is not there any more: the column before it knows whether it was moved or deleted. */
      if (next != NULL && (i == 0 || !banyan_column_is_gone (column)))
        {
          banyan_view_leaving (BANYAN_VIEW (self));
          columns_cut (self, i + 1);
          columns_changed (self, BANYAN_CHANGE_DISK);
          columns_reveal (self);
        }
      return;
    }
  if (!banyan_column_is_ready (column))
    return;
  selected = gtk_selection_model_get_selection (banyan_column_get_selection (column));
  if (next != NULL && gtk_bitset_is_empty (selected))
    {
      g_autofree char *name = g_file_get_basename (banyan_column_get_dir (next->column));

      /* The list did not have the open folder, or lost sight of it: selecting it leads to columns_follow(). */
      if (banyan_column_lists (column, name))
        {
          banyan_column_select (column, name);
          return;
        }
    }
  if (i < BANYAN_COLUMNS_MAX - 1)
    columns_follow (self, i);
}

static void
column_updated (BanyanColumns *self, BanyanColumn *column)
{
  BanyanColumn *before = column_at (self, index_of (self, column) - 1);

  /* Something was put into the folder, or taken out: its time is another one, which the folder it is in is not told of. */
  if (before != NULL)
    {
      g_autofree char *name = g_file_get_basename (banyan_column_get_dir (column));

      banyan_column_look_again (before, name);
    }
  self->by_disk = TRUE;
  columns_look_again (self, column);
  self->by_disk = FALSE;
  /* A link that is known by now has been opened, or is no folder; what becomes of it later the disk does. */
  if (self->link != NULL && banyan_file_get_kind (self->link) != BANYAN_KIND_LINK)
    g_clear_object (&self->link);
  /* What is selected may have another name by now, though nothing else has changed. While a key rests, what
   * is selected may be a folder on the way to be opened. */
  if (index_of (self, column) >= 0 && !self->opening && self->rest_id == 0)
    banyan_view_changed (BANYAN_VIEW (self), BANYAN_CHANGE_DISK);
}

static gboolean
key_rested (gpointer data)
{
  BanyanColumns *self = data;

  self->rest_id = 0;
  columns_go (self, self->rest_at);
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
  if (columns_wait_before (self, i))
    return;
  if (!held)
    {
      gboolean by_disk = self->by_disk;

      /* A name on the way to an open folder was found at last: what is not as it was then, the disk did. */
      self->by_disk = by_disk || (!by_user && link_at (self, i + 1) != NULL);
      self->arriving = !by_user;
      columns_go (self, i);
      self->arriving = FALSE;
      self->by_disk = by_disk;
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
      g_autoptr (BanyanFile) selected = banyan_column_get_selected (column);

      /* For a double click the first of the two has opened it already. */
      if (!self->by_key || columns_wait_before (self, index_of (self, column)))
        return;
      /* The focus may be on another file than the selection. */
      if (selected != file)
        banyan_column_select (column, banyan_file_get_name (file));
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
  banyan_view_changed (BANYAN_VIEW (self), columns_how (self, NULL));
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
  g_signal_connect_swapped (column, "updated", G_CALLBACK (column_updated), self);
  g_signal_connect_swapped (column, "renamed", G_CALLBACK (column_renamed), self);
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

/* Whether the column after I is the one that belongs there: the folder FILE (NULL: no single folder is
 * selected), or one the column does not list, a hidden one on the way to where the user went. */
static gboolean
columns_fit (BanyanColumns *self, int i, BanyanFile *file)
{
  BanyanColumn *column = column_at (self, i);
  Link *next = link_at (self, i + 1);
  g_autoptr (GtkBitset) selected = NULL;

  if (next == NULL)
    return file == NULL;
  /* A folder that is gone may only have moved: the column before it is about to say. */
  if (i > 0 && banyan_column_is_gone (column))
    return TRUE;
  if (file == NULL)
    {
      selected = gtk_selection_model_get_selection (banyan_column_get_selection (column));
      return next->file == NULL && gtk_bitset_is_empty (selected);
    }
  if (is_child (column, file, banyan_column_get_dir (next->column)))
    {
      g_set_object (&next->file, file);
      return TRUE;
    }
  /* It has just got another name, and the list is about to learn it. */
  return file == next->file && !banyan_column_is_settled (column);
}

/* After every column from I on comes the one folder selected in it, or nothing: the first that differs is
 * put right, and nothing stands after it. */
static gboolean
columns_follow (BanyanColumns *self, int i)
{
  int first, rested = self->rest_id != 0 ? self->rest_at : -1;

  /* An earlier column that waits for the key to rest goes first: this one may not stay. */
  if (rested >= 0)
    i = MIN (i, rested);
  columns_forget_rest (self);
  for (first = i; i < (int) self->chain->len; i++)
    {
      BanyanColumn *column = column_at (self, i);
      g_autoptr (BanyanFile) file = banyan_column_get_selected (column);

      /* A link that has not been followed yet may lead to a folder: what is open after it stays, and
       * nothing opens. */
      if (file != NULL && banyan_file_get_kind (file) == BANYAN_KIND_LINK && link_at (self, i + 1) != NULL
          && is_child (column, file, banyan_column_get_dir (column_at (self, i + 1))))
        continue;
      if (file != NULL && !banyan_file_is_folder (file))
        g_clear_object (&file);
      /* The way back past the first column closes the row at its end: only the user opens that again. */
      if (columns_fit (self, i, file) || (i == BANYAN_COLUMNS_MAX - 1 && i > first))
        continue;
      banyan_view_leaving (BANYAN_VIEW (self));
      columns_cut (self, i + 1);
      if (file != NULL)
        {
          g_autoptr (GFile) dir = g_file_get_child (banyan_column_get_dir (column), banyan_file_get_name (file));

          columns_append (self, dir);
          link_at (self, (int) self->chain->len - 1)->file = g_object_ref (file);
        }
      columns_changed (self, i == rested ? BANYAN_CHANGE_WALK : columns_how (self, file));
      g_clear_object (&self->link);
      columns_reveal (self);
      return TRUE;
    }
  /* The wait is over, and what was selected meanwhile has not been told yet. */
  if (rested >= 0)
    banyan_view_changed (BANYAN_VIEW (self), BANYAN_CHANGE_WALK);
  return FALSE;
}

/* The user selected something in column I. */
static void
columns_go (BanyanColumns *self, int i)
{
  g_autoptr (BanyanFile) file = banyan_column_get_selected (column_at (self, i));

  g_clear_object (&self->link);
  if (columns_follow (self, i))
    return;
  if (file != NULL && banyan_file_get_kind (file) == BANYAN_KIND_LINK && !self->by_disk && !self->arriving)
    {
      self->link = g_object_ref (file);
      self->link_how = columns_how (self, NULL);
    }
  /* The folders are the same, what is selected is not. */
  banyan_view_changed (BANYAN_VIEW (self), columns_how (self, NULL));
  columns_reveal (self);
}

/* What a folder is dragged by, and its menu */

/* The folder whose row is at X, Y; NULL: none is. */
static BanyanCell *
folder_at (BanyanColumns *self, double x, double y)
{
  GtkWidget *widget = gtk_widget_pick (GTK_WIDGET (self), x, y, GTK_PICK_DEFAULT), *cell;
  BanyanFile *file;

  /* The row is wider than what it shows. */
  while (widget != NULL && widget != GTK_WIDGET (self) && !BANYAN_IS_CELL (widget) && !BANYAN_IS_CELL (gtk_widget_get_first_child (widget)))
    widget = gtk_widget_get_parent (widget);
  if (widget == NULL || widget == GTK_WIDGET (self))
    return NULL;
  cell = BANYAN_IS_CELL (widget) ? widget : gtk_widget_get_first_child (widget);
  file = banyan_cell_get_file (BANYAN_CELL (cell));
  return file != NULL && banyan_file_is_folder (file) ? BANYAN_CELL (cell) : NULL;
}

static GdkContentProvider *
folder_drag_prepare (GtkDragSource *source, double x, double y, gpointer data)
{
  BanyanColumns *self = data;
  BanyanCell *cell = edge_at (self, x) < 0 ? folder_at (self, x, y) : NULL;
  g_autoptr (GFile) folder = NULL;
  g_autofree char *name = NULL;
  g_autoptr (GIcon) icon = NULL;

  if (cell == NULL)
    return NULL;
  folder = banyan_cell_dup_location (cell);
  name = banyan_file_dup_display_name (banyan_cell_get_file (cell));
  icon = banyan_file_dup_icon (banyan_cell_get_file (cell));
  banyan_drag_set_name (source, name, icon);
  return banyan_drag_provider (BANYAN_DRAG_FOLDER, 0, NULL, folder);
}

static void
columns_open_menu (BanyanColumns *self, BanyanCell *cell, double x, double y)
{
  g_autoptr (GFile) folder = banyan_cell_dup_location (cell);

  banyan_view_menu (BANYAN_VIEW (self), folder, x, y);
}

static void
menu_pressed (GtkGestureClick *gesture, int n_press, double x, double y, BanyanColumns *self)
{
  BanyanCell *cell = folder_at (self, x, y);

  gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  if (cell != NULL)
    columns_open_menu (self, cell, x, y);
}

/* The same by a key, for the row with the focus. */
static gboolean
columns_menu_key (BanyanColumns *self)
{
  GtkWidget *focus = gtk_root_get_focus (gtk_widget_get_root (GTK_WIDGET (self)));
  GtkWidget *cell = focus != NULL ? gtk_widget_get_first_child (focus) : NULL;
  graphene_rect_t place;

  if (cell == NULL || !BANYAN_IS_CELL (cell) || !gtk_widget_compute_bounds (cell, GTK_WIDGET (self), &place)
      || banyan_cell_get_file (BANYAN_CELL (cell)) == NULL || !banyan_file_is_folder (banyan_cell_get_file (BANYAN_CELL (cell))))
    return FALSE;
  columns_open_menu (self, BANYAN_CELL (cell), place.origin.x + 24, place.origin.y + place.size.height);
  return TRUE;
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
  banyan_view_changed (BANYAN_VIEW (self), BANYAN_CHANGE_WALK);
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
      columns_changed (self, BANYAN_CHANGE_WALK);
    }
  else
    {
      columns_focus (self, self->active - 1, FALSE);
      banyan_view_changed (BANYAN_VIEW (self), BANYAN_CHANGE_WALK);
    }
  columns_reveal (self);
}

/* The first letters of a name lead to it in the active column; one letter again and again goes through the
 * names that begin with it. FALSE: the key is no letter. */
static gboolean
columns_type (BanyanColumns *self, guint keyval)
{
  BanyanColumn *column = column_at (self, self->active);
  gunichar letter = gdk_keyval_to_unicode (keyval);
  gint64 now = g_get_monotonic_time ();
  gboolean same = TRUE;

  if (now - self->typed_time > TYPED_USEC)
    g_string_truncate (self->typed, 0);
  /* A space begins no name: it has a use of its own. */
  if (!g_unichar_isprint (letter) || (letter == ' ' && self->typed->len == 0))
    return FALSE;
  g_string_append_unichar (self->typed, letter);
  self->typed_time = now;
  for (const char *p = self->typed->str; *p != '\0'; p = g_utf8_next_char (p))
    same = same && g_unichar_tolower (g_utf8_get_char (p)) == g_unichar_tolower (letter);
  if (!banyan_column_select_prefix (column, self->typed->str) && same)
    {
      char one[7] = "";

      g_unichar_to_utf8 (letter, one);
      banyan_column_select_prefix (column, one);
    }
  return TRUE;
}

static gboolean
columns_key_pressed (BanyanColumns *self, guint keyval, guint keycode, GdkModifierType state,
                     GtkEventController *controller)
{
  GdkEvent *event = gtk_event_controller_get_current_event (controller);

  self->by_key = TRUE;
  state &= gtk_accelerator_get_default_mod_mask ();
  if (self->chain->len == 0 || gtk_widget_get_focus_child (GTK_WIDGET (self)) == NULL
      || (event != NULL && gdk_key_event_is_modifier (event)))
    return GDK_EVENT_PROPAGATE;
  if ((state & ~GDK_SHIFT_MASK) == 0 && columns_type (self, keyval))
    return GDK_EVENT_STOP;
  /* Any other key ends the name. */
  g_string_truncate (self->typed, 0);
  if ((keyval == GDK_KEY_Menu && state == 0) || (keyval == GDK_KEY_F10 && state == GDK_SHIFT_MASK))
    return columns_menu_key (self);
  if (state != 0)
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
      /* The list alone would pass over a file that already has the focus. */
      return banyan_column_select_one (column_at (self, self->active),
                                       keyval == GDK_KEY_Home || keyval == GDK_KEY_KP_Home);
    default:
      return GDK_EVENT_PROPAGATE;
    }
}

static void
columns_pressed (BanyanColumns *self)
{
  self->by_key = FALSE;
  g_string_truncate (self->typed, 0);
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
banyan_columns_open (BanyanView *view, const BanyanPlace *place)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);
  BanyanColumn *column = column_at (self, 0);
  GFile *dir = place->dir;
  g_autoptr (GPtrArray) way = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GFile) first = NULL;
  guint keep = 0;

  if (column != NULL)
    banyan_view_leaving (view);
  columns_forget_rest (self);
  g_clear_object (&self->link);
  self->opening = TRUE;
  if (place->root != NULL && (g_file_equal (dir, place->root) || g_file_has_prefix (dir, place->root)))
    first = g_object_ref (place->root);
  else if (column != NULL && (g_file_equal (dir, banyan_column_get_dir (column))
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
      g_autofree char *name = i + 1 < way->len ? g_file_get_basename (way->pdata[i + 1])
                                                 : g_strdup (place->selected);

      column = i < keep ? column_at (self, (int) i) : columns_append (self, way->pdata[i]);
      banyan_column_select (column, name);
      if (i < place->n_offsets)
        banyan_column_set_offset (column, place->offsets[i]);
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
  columns_focus (self, MAX (0, (int) self->chain->len - 1 - (int) place->above), FALSE);
  columns_changed (self, BANYAN_CHANGE_GO);
  columns_reveal (self);
  /* What was a folder may be a file by now, and the other way round. */
  self->by_disk = TRUE;
  if (!columns_follow (self, 0) && place->selected != NULL)
    columns_follow (self, (int) self->chain->len - 1);
  self->by_disk = FALSE;
}

static BanyanPlace *
banyan_columns_get_place (BanyanView *view)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);
  BanyanColumn *last = column_at (self, (int) self->chain->len - 1);
  g_autofree char *selected = NULL;
  g_autoptr (BanyanFile) file = NULL;
  BanyanPlace *place;

  if (last == NULL)
    return NULL;
  /* A link may turn out to be a folder, and that is the next place, not this one. */
  file = banyan_column_get_selected (last);
  if (file == NULL || banyan_file_get_kind (file) != BANYAN_KIND_LINK)
    selected = banyan_column_dup_selected_name (last);
  place = banyan_place_new (banyan_column_get_dir (column_at (self, 0)), banyan_column_get_dir (last), selected);
  place->above = self->chain->len - 1 - (guint) self->active;
  for (guint i = 0; i < self->chain->len; i++)
    place->offsets[place->n_offsets++] = banyan_column_get_offset (column_at (self, (int) i));
  return place;
}

static GFile *
banyan_columns_get_root (BanyanView *view)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);

  return self->chain->len > 0 ? banyan_column_get_dir (column_at (self, 0)) : NULL;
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
    banyan_column_take_focus_back (column_at (self, self->active));
}

static void
banyan_columns_slide (BanyanView *view, int from, int to, double done)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);

  self->room_from = from;
  self->room_to = to;
  self->room_done = done;
}

/* Of the folders of a disk that is gone only the first stays, and says so. */
static void
banyan_columns_disk (BanyanView *view, GFile *root, const char *gone)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);
  gboolean first = TRUE;

  for (guint i = 0; i < self->chain->len; i++)
    {
      BanyanColumn *column = column_at (self, (int) i);
      GFile *dir = banyan_column_get_dir (column);

      if (!(g_file_equal (dir, root) || g_file_has_prefix (dir, root)))
        continue;
      if (first || gone == NULL)
        banyan_column_set_disk_gone (column, gone);
      if (first && gone != NULL)
        {
          columns_forget_rest (self);
          column_updated (self, column);
        }
      first = FALSE;
    }
}

static void
banyan_columns_retitle (BanyanView *view)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);

  for (guint i = 0; i < self->chain->len; i++)
    banyan_column_update_title (column_at (self, (int) i));
  columns_say (self);
}

static void
banyan_columns_refresh (BanyanView *view)
{
  BanyanColumns *self = BANYAN_COLUMNS (view);

  for (guint i = 0; i < self->chain->len; i++)
    banyan_column_look_again (column_at (self, (int) i), NULL);
}

static void
banyan_columns_view_init (BanyanViewInterface *iface)
{
  iface->refresh = banyan_columns_refresh;
  iface->retitle = banyan_columns_retitle;
  iface->disk = banyan_columns_disk;
  iface->open = banyan_columns_open;
  iface->get_place = banyan_columns_get_place;
  iface->get_root = banyan_columns_get_root;
  iface->get_dir = banyan_columns_get_dir;
  iface->get_selection = banyan_columns_get_selection;
  iface->take_focus = banyan_columns_take_focus;
  iface->slide = banyan_columns_slide;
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
  g_clear_object (&self->link);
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
  banyan_above_free (BANYAN_COLUMNS (object)->above);
  g_string_free (BANYAN_COLUMNS (object)->typed, TRUE);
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
  self->typed = g_string_new (NULL);
  self->above = banyan_above_new (above_moved, self);
  g_array_set_clear_func (self->chain, link_clear);
  self->drag_column = -1;
  self->room_done = 1;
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
  banyan_drag_add_source (widget, folder_drag_prepare);
  controller = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (controller), GDK_BUTTON_SECONDARY);
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect (controller, "pressed", G_CALLBACK (menu_pressed), self);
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
  self->view_settings = banyan_view_settings_new ("columns");
  g_signal_connect_object (self->view_settings, "changed::striped-rows", G_CALLBACK (columns_stripes_changed), self,
                           G_CONNECT_SWAPPED);
  columns_stripes_changed (self);
  return GTK_WIDGET (self);
}
