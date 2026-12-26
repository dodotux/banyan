/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Where the parts of the window stand: the sidebar over the whole height, right of it the toolbar, the
 * middle with the preview pane, and the status line. How the width is shared: banyan-room.c.
 *
 * A panel that comes, goes or changes its width does so in 200 ms, slower towards the end. Nothing runs
 * after that, and with GTK's animations off it happens at once. The edge of the sidebar can be dragged, and the
 * sidebar goes with the pointer.
 *
 * Signals: "resized", with the width the user gave the sidebar; "slide", with the width of the middle when a panel set out, the width it will have in the end,
 * and how much of the way is done, 0 to 1. The columns share the last one from the start: shared out of
 * the room of each frame, their number would jump on the way.
 */
#include "banyan-frame.h"

#define BAR_HEIGHT 33
#define STATUS_HEIGHT 26
#define WIDTH_MIN 480
#define HEIGHT_MIN 320
#define SLIDE_USEC (200 * 1000)
/* So close to the edge of the sidebar the pointer takes hold of it. */
#define EDGE_REACH 3

struct _BanyanFrame
{
  GtkWidget parent_instance;

  GtkWidget *middle;
  GtkWidget *bar;
  GtkWidget *status;
  GtkWidget *sidebar; /* NULL: none */
  GtkWidget *preview; /* NULL: none; the last child, as it may lie over the middle */

  BanyanPanels panels;
  BanyanRoom from, now, to; /* narrow_bar and columns: only of the last */
  int middle_from;
  guint slide_id;
  gint64 slide_start;
  double done;
  int whole;      /* the widest the sidebar is on its way */
  gboolean held;  /* the edge of the sidebar, by the pointer */
  int held_width; /* of the sidebar when it was taken, and the one it had been given */
  int held_asked;
};

enum
{
  RESIZED,
  SLIDE,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanFrame, banyan_frame, GTK_TYPE_WIDGET)

static int
least (GtkWidget *widget, GtkOrientation orientation, int at_least)
{
  int minimum = 0;

  if (widget != NULL)
    gtk_widget_measure (widget, orientation, -1, &minimum, NULL, NULL, NULL);
  return MAX (minimum, at_least);
}

static void
banyan_frame_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                      int *minimum_baseline, int *natural_baseline)
{
  BanyanFrame *self = BANYAN_FRAME (widget);
  int bar = least (self->bar, orientation, 0), middle = least (self->middle, orientation, 0);
  int status = least (self->status, orientation, 0);

  least (self->sidebar, orientation, 0);
  least (self->preview, orientation, 0);
  if (orientation == GTK_ORIENTATION_HORIZONTAL)
    /* The names of the sidebar go before the window has to stay wide for them. */
    *minimum = *natural = MAX (WIDTH_MIN, MAX (bar, MAX (middle, status)) + (self->panels.sidebar > 0 ? BANYAN_SIDEBAR_ICONS : 0));
  else
    *minimum = *natural = MAX (HEIGHT_MIN, MAX (bar, BAR_HEIGHT) + middle + MAX (status, STATUS_HEIGHT));
}

static int
on_the_way (int from, int to, double done)
{
  return from + (int) ((to - from) * done + (to > from ? 0.5 : -0.5));
}

static gboolean
frame_slide (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanFrame *self = BANYAN_FRAME (widget);
  double t = (double) (gdk_frame_clock_get_frame_time (clock) - self->slide_start) / SLIDE_USEC;
  double rest = 1 - CLAMP (t, 0, 1);

  self->done = 1 - rest * rest * rest;
  gtk_widget_queue_allocate (widget);
  if (rest > 0)
    return G_SOURCE_CONTINUE;
  self->slide_id = 0;
  g_debug ("panels stand: %d %d %d", self->to.sidebar, self->to.preview, self->to.preview_over);
  return G_SOURCE_REMOVE;
}

/* The panels have other widths to go to. */
static void
frame_set_out (BanyanFrame *self, const BanyanRoom *to)
{
  GtkWidget *widget = GTK_WIDGET (self);
  gboolean animate = FALSE;

  if (self->done >= 1)
    self->whole = 0;
  self->from = self->now;
  self->to = *to;
  self->whole = MAX (self->whole, MAX (self->from.sidebar, to->sidebar));
  self->middle_from = gtk_widget_get_width (self->middle);
  /* Before the first layout there is nothing to move from. */
  if (self->middle_from > 0 && gtk_widget_get_mapped (widget) && !self->held)
    g_object_get (gtk_widget_get_settings (widget), "gtk-enable-animations", &animate, NULL);
  self->done = animate ? 0 : 1;
  if (!animate)
    {
      if (self->slide_id != 0)
        gtk_widget_remove_tick_callback (widget, self->slide_id);
      self->slide_id = 0;
      return;
    }
  self->slide_start = gdk_frame_clock_get_frame_time (gtk_widget_get_frame_clock (widget));
  if (self->slide_id == 0)
    self->slide_id = gtk_widget_add_tick_callback (widget, frame_slide, NULL, NULL);
}

static void
place (GtkWidget *widget, int x, int y, int width, int height)
{
  gtk_widget_size_allocate (widget, &(GtkAllocation) { x, y, width, height }, -1);
}

static void
banyan_frame_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanFrame *self = BANYAN_FRAME (widget);
  int bar = least (self->bar, GTK_ORIENTATION_VERTICAL, BAR_HEIGHT);
  int status = least (self->status, GTK_ORIENTATION_VERTICAL, STATUS_HEIGHT);
  int right = MAX (least (self->middle, GTK_ORIENTATION_HORIZONTAL, 0),
                   MAX (least (self->bar, GTK_ORIENTATION_HORIZONTAL, 0), least (self->status, GTK_ORIENTATION_HORIZONTAL, 0)));
  int body = height - bar - status, side, shown;
  BanyanRoom to;

  banyan_room_share (width, &self->panels, &to);
  if (to.sidebar != self->to.sidebar || to.preview != self->to.preview || to.preview_over != self->to.preview_over)
    frame_set_out (self, &to);
  self->to = to;
  /* A window that gets narrow in one step has no room for a sidebar still on its way. */
  side = MIN (on_the_way (self->from.sidebar, to.sidebar, self->done), MAX (to.sidebar, width - right));
  self->now.sidebar = side;
  self->now.preview = on_the_way (self->from.preview, to.preview, self->done);
  self->now.preview_over = on_the_way (self->from.preview_over, to.preview_over, self->done);
  shown = MAX (self->now.preview, self->now.preview_over);

  g_signal_emit (self, signals[SLIDE], 0, self->middle_from, to.columns, self->done);
  place (self->bar, side, 0, width - side, bar);
  place (self->middle, side, bar, width - side - self->now.preview, body);
  place (self->status, side, height - status, width - side, status);
  if (self->sidebar != NULL)
    {
      gtk_widget_set_child_visible (self->sidebar, side > 0);
      if (side > 0)
        place (self->sidebar, 0, 0, MAX (side, least (self->sidebar, GTK_ORIENTATION_HORIZONTAL, 0)), height);
    }
  if (self->preview != NULL)
    {
      /* As wide as it is at either end of the way, and moved past the edge: its text does not flow anew. */
      int whole = MAX (MAX (self->from.preview, self->from.preview_over), MAX (to.preview, to.preview_over));

      gtk_widget_set_child_visible (self->preview, shown > 0);
      if (shown > 0)
        place (self->preview, width - shown, bar, self->done < 1 ? whole : shown, body);
    }
}

/* The edge of the sidebar */

static gboolean
is_at_edge (BanyanFrame *self, double x)
{
  /* Where there is no room for names it has nowhere to go. */
  return self->now.sidebar > 0 && self->done >= 1 && self->to.sidebar_most >= BANYAN_SIDEBAR_MIN
         && ABS (x - self->now.sidebar) <= EDGE_REACH;
}

static void
pointer_moved (BanyanFrame *self, double x, double y)
{
  gtk_widget_set_cursor_from_name (GTK_WIDGET (self), self->held || is_at_edge (self, x) ? "col-resize" : NULL);
}

static void
frame_resize (BanyanFrame *self, int width)
{
  if (width == self->panels.sidebar)
    return;
  self->panels.sidebar = width;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
frame_resized (BanyanFrame *self)
{
  g_debug ("sidebar is %d wide", self->panels.sidebar);
  g_signal_emit (self, signals[RESIZED], 0, self->panels.sidebar);
}

static void
edge_drag_begin (GtkGestureDrag *gesture, double x, double y, BanyanFrame *self)
{
  self->held = is_at_edge (self, x);
  self->held_width = self->now.sidebar;
  self->held_asked = self->panels.sidebar;
  gtk_gesture_set_state (GTK_GESTURE (gesture), self->held ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}

static void
edge_drag_update (GtkGestureDrag *gesture, double dx, double dy, BanyanFrame *self)
{
  /* A click on the edge is no drag, and what the window has no room for now is not forgotten by one. */
  if (self->held && (ABS (dx) >= 2 || self->panels.sidebar != self->held_asked))
    frame_resize (self, banyan_room_drag (self->held_width + (int) dx, self->to.sidebar_most));
}

static void
edge_drag_end (GtkGestureDrag *gesture, double dx, double dy, BanyanFrame *self)
{
  gboolean moved = self->held && self->panels.sidebar != self->held_asked;

  self->held = FALSE;
  if (moved)
    frame_resized (self);
}

/* As it was at first. */
static void
edge_pressed (GtkGestureClick *gesture, int n_press, double x, double y, BanyanFrame *self)
{
  if (n_press != 2 || !is_at_edge (self, x))
    return;
  self->held = FALSE;
  frame_resize (self, BANYAN_SIDEBAR_WIDTH);
  frame_resized (self);
}

static void
banyan_frame_dispose (GObject *object)
{
  BanyanFrame *self = BANYAN_FRAME (object);

  g_clear_pointer (&self->preview, gtk_widget_unparent);
  g_clear_pointer (&self->sidebar, gtk_widget_unparent);
  g_clear_pointer (&self->bar, gtk_widget_unparent);
  g_clear_pointer (&self->middle, gtk_widget_unparent);
  g_clear_pointer (&self->status, gtk_widget_unparent);
  G_OBJECT_CLASS (banyan_frame_parent_class)->dispose (object);
}

static void
banyan_frame_class_init (BanyanFrameClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_frame_dispose;
  widget_class->measure = banyan_frame_measure;
  widget_class->size_allocate = banyan_frame_size_allocate;
  gtk_widget_class_set_css_name (widget_class, "frame");

  signals[RESIZED] = g_signal_new ("resized", BANYAN_TYPE_FRAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 1, G_TYPE_INT);
  signals[SLIDE] = g_signal_new ("slide", BANYAN_TYPE_FRAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                 G_TYPE_NONE, 3, G_TYPE_INT, G_TYPE_INT, G_TYPE_DOUBLE);
}

static void
banyan_frame_init (BanyanFrame *self)
{
  GtkWidget *widget = GTK_WIDGET (self);
  GtkEventController *drag = GTK_EVENT_CONTROLLER (gtk_gesture_drag_new ());
  GtkEventController *click = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
  GtkEventController *motion = gtk_event_controller_motion_new ();

  self->done = 1;
  gtk_widget_set_overflow (widget, GTK_OVERFLOW_HIDDEN);
  /* Before what lies on either side of the edge: rows that are dragged, and a bar that moves the window. */
  gtk_event_controller_set_propagation_phase (click, GTK_PHASE_CAPTURE);
  g_signal_connect (click, "pressed", G_CALLBACK (edge_pressed), self);
  gtk_widget_add_controller (widget, click);
  gtk_event_controller_set_propagation_phase (drag, GTK_PHASE_CAPTURE);
  g_signal_connect (drag, "drag-begin", G_CALLBACK (edge_drag_begin), self);
  g_signal_connect (drag, "drag-update", G_CALLBACK (edge_drag_update), self);
  g_signal_connect (drag, "drag-end", G_CALLBACK (edge_drag_end), self);
  gtk_widget_add_controller (widget, drag);
  gtk_gesture_group (GTK_GESTURE (click), GTK_GESTURE (drag));
  gtk_event_controller_set_propagation_phase (motion, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (motion, "motion", G_CALLBACK (pointer_moved), self);
  gtk_widget_add_controller (widget, motion);
}

GtkWidget *
banyan_frame_new (GtkWidget *bar, GtkWidget *middle, GtkWidget *status)
{
  BanyanFrame *self = g_object_new (BANYAN_TYPE_FRAME, NULL);

  self->bar = bar;
  self->middle = middle;
  self->status = status;
  /* In the order Tab goes. */
  gtk_widget_set_parent (bar, GTK_WIDGET (self));
  gtk_widget_set_parent (middle, GTK_WIDGET (self));
  gtk_widget_set_parent (status, GTK_WIDGET (self));
  return GTK_WIDGET (self);
}

/* The panels are given once; whether they are seen, banyan_frame_show_panels() says. */
void
banyan_frame_set_sidebar (BanyanFrame *self, GtkWidget *sidebar)
{
  g_return_if_fail (BANYAN_IS_FRAME (self) && self->sidebar == NULL);

  self->sidebar = sidebar;
  gtk_widget_insert_after (sidebar, GTK_WIDGET (self), NULL);
}

void
banyan_frame_set_preview (BanyanFrame *self, GtkWidget *preview)
{
  g_return_if_fail (BANYAN_IS_FRAME (self) && self->preview == NULL);

  self->preview = preview;
  /* It comes with the next layout, and not for a moment before. */
  gtk_widget_set_child_visible (preview, FALSE);
  gtk_widget_insert_before (preview, GTK_WIDGET (self), NULL);
}

void
banyan_frame_show_panels (BanyanFrame *self, const BanyanPanels *panels)
{
  g_return_if_fail (BANYAN_IS_FRAME (self));

  if ((self->panels.sidebar > 0) != (panels->sidebar > 0))
    gtk_widget_queue_resize (GTK_WIDGET (self));
  self->panels = *panels;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

/* Beside the middle; else it can only lie over that. Known when "slide" is emitted. */
gboolean
banyan_frame_has_room_for_preview (BanyanFrame *self)
{
  g_return_val_if_fail (BANYAN_IS_FRAME (self), FALSE);

  return self->to.preview_fits;
}

/* The width the content of the sidebar is made for: what it has, but while the names come or go, that with all
 * of them, so that nothing moves meanwhile. Known when "slide" is emitted. */
int
banyan_frame_get_sidebar_whole (BanyanFrame *self)
{
  g_return_val_if_fail (BANYAN_IS_FRAME (self), 0);

  if (self->done < 1 && MIN (self->from.sidebar, self->to.sidebar) < BANYAN_SIDEBAR_MIN)
    return self->whole;
  return self->now.sidebar;
}
