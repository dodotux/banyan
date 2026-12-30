/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Where the parts of the window stand: the status line below all of it, above that the sidebar, and right of it the
 * toolbar and the middle with the preview pane. How the width is shared: banyan-room.c.
 *
 * A panel that comes, goes or is given another width does so in 200 ms, slower towards the end. Nothing runs
 * after that, and with GTK's animations off it happens at once. One that only follows the edge of the window is
 * at every step where it belongs. The edges of both can be dragged, and
 * the panel goes with the pointer; the files stand still under it until it is let go, and are laid out once.
 *
 * Signals: "resized", with the width the user gave the sidebar; "preview-resized", the same of the pane; "slide", with the width of the middle when a panel set out, the width it will have in the end,
 * and how much of the way is done, 0 to 1. The columns share the last one from the start: shared out of
 * the room of each frame, their number would jump on the way. "hold", while an edge is held, with the width the middle had
 * when it was taken and where that began, from where it begins now; 0 and 0: it is not held.
 */
#include "banyan-frame.h"
#include "banyan-widths.h"

#define BAR_HEIGHT 33
#define STATUS_HEIGHT 26
#define WIDTH_MIN 480
#define HEIGHT_MIN 320
#define SLIDE_USEC (200 * 1000)
/* So close to the edge of the sidebar the pointer takes hold of it. That of the pane is held almost from its own side
 * alone: on the other one is the scrollbar of the files. */
#define EDGE_REACH 3
#define EDGE_OUTSIDE 1
#define EDGE_INSIDE 5

typedef enum
{
  EDGE_NONE,
  EDGE_SIDEBAR,
  EDGE_PREVIEW,
} Edge;

struct _BanyanFrame
{
  GtkWidget parent_instance;

  GtkWidget *middle;
  GtkWidget *bar;
  GtkWidget *status;
  GtkWidget *sidebar; /* NULL: none */
  GtkWidget *preview; /* NULL: none; the last child, as it may lie over the middle */

  BanyanPanels panels;
  gboolean asked; /* they have changed since the last layout */
  BanyanRoom from, now, to; /* narrow_bar and columns: only of the last */
  int middle_from;
  guint slide_id;
  gint64 slide_start;
  double done;
  int whole;      /* the widest the sidebar is on its way */
  Edge held;      /* by the pointer */
  int held_width; /* of the panel when its edge was taken, and the one it had been given */
  int held_asked;
  int held_side;  /* where the middle began then, and how wide it was */
  int held_middle;
  int held_most;  /* the pane may be made so wide: known before the sidebar gets its names back for a narrower one */
};

enum
{
  RESIZED,
  PREVIEW_RESIZED,
  HOLD,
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
    *minimum = *natural = MAX (WIDTH_MIN, MAX (status, MAX (bar, middle) + (self->panels.sidebar > 0 ? BANYAN_SIDEBAR_ICONS : 0)));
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

/* Whether a panel is there, has names, and where it is: all but how wide. */
static gboolean
is_alike (const BanyanRoom *a, const BanyanRoom *b)
{
  return (a->sidebar > 0) == (b->sidebar > 0) && (a->sidebar >= BANYAN_SIDEBAR_MIN) == (b->sidebar >= BANYAN_SIDEBAR_MIN)
         && (a->preview > 0) == (b->preview > 0) && (a->preview_over > 0) == (b->preview_over > 0);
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
  if (self->middle_from > 0 && gtk_widget_get_mapped (widget) && self->held == EDGE_NONE)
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
  int right = MAX (least (self->middle, GTK_ORIENTATION_HORIZONTAL, 0), least (self->bar, GTK_ORIENTATION_HORIZONTAL, 0));
  int body = height - bar - status, side, beside, shown;
  BanyanRoom to;

  banyan_room_share (width, &self->panels, &to);
  /* The window alone has another width: one that is on its way goes on, to where it belongs by now. To set out anew at every
   * step would be never to arrive. */
  if ((to.sidebar != self->to.sidebar || to.preview != self->to.preview || to.preview_over != self->to.preview_over)
      && (self->asked || !is_alike (&to, &self->to)))
    frame_set_out (self, &to);
  self->asked = FALSE;
  self->to = to;
  beside = on_the_way (self->from.preview, to.preview, self->done);
  /* A window that gets narrow in one step has no room for a sidebar still on its way: two columns stay, and what there is by
   * now of a pane, as far as that is not wider than usual. */
  side = MIN (on_the_way (self->from.sidebar, to.sidebar, self->done),
              MAX (to.sidebar, width - MAX (right, 2 * BANYAN_COLUMN_MIN + MIN (beside, BANYAN_PREVIEW_WIDTH))));
  self->now.sidebar = side;
  /* Nor for a pane that is wider: the two columns stay all the way. */
  self->now.preview = MIN (beside, MAX (0, width - side - 2 * BANYAN_COLUMN_MIN));
  self->now.preview_over = on_the_way (self->from.preview_over, to.preview_over, self->done);
  shown = MAX (self->now.preview, self->now.preview_over);

  g_signal_emit (self, signals[SLIDE], 0, self->middle_from, to.columns, self->done);
  g_signal_emit (self, signals[HOLD], 0, self->held != EDGE_NONE ? self->held_middle : 0, self->held != EDGE_NONE ? self->held_side - side : 0);
  place (self->bar, side, 0, width - side, bar);
  place (self->middle, side, bar, width - side - self->now.preview, body);
  place (self->status, 0, height - status, width, status);
  if (self->sidebar != NULL)
    {
      gtk_widget_set_child_visible (self->sidebar, side > 0);
      if (side > 0)
        place (self->sidebar, 0, 0, MAX (side, least (self->sidebar, GTK_ORIENTATION_HORIZONTAL, 0)), height - status);
    }
  if (self->preview != NULL)
    {
      int from = MAX (self->from.preview, self->from.preview_over), there = MAX (to.preview, to.preview_over);
      /* One that comes or goes is moved past the edge, as wide as it is when it stands: its text does not flow anew. One that
       * gets another width has it step by step, or what is in it would jump at the end. */
      int whole = self->done < 1 && (from == 0 || there == 0) ? MAX (from, there) : shown;

      gtk_widget_set_child_visible (self->preview, shown > 0);
      if (shown > 0)
        place (self->preview, width - shown, bar, whole, body);
    }
}

/* The edges of the panels */

static int
preview_width (BanyanFrame *self)
{
  return MAX (self->now.preview, self->now.preview_over);
}

static Edge
edge_at (BanyanFrame *self, double x, double y)
{
  double before = x - (gtk_widget_get_width (GTK_WIDGET (self)) - preview_width (self));
  graphene_rect_t body;

  /* Below the panels is the status line, whose buttons are not to be taken for an edge. */
  if (self->done < 1 || (gtk_widget_compute_bounds (self->status, GTK_WIDGET (self), &body) && y >= body.origin.y))
    return EDGE_NONE;
  /* Where there is no room for names it has nowhere to go. */
  if (self->now.sidebar > 0 && self->to.sidebar_most >= BANYAN_SIDEBAR_MIN && ABS (x - self->now.sidebar) <= EDGE_REACH)
    return EDGE_SIDEBAR;
  if (preview_width (self) > 0 && before >= -EDGE_OUTSIDE && before <= EDGE_INSIDE
      && gtk_widget_compute_bounds (self->preview, GTK_WIDGET (self), &body) && y >= body.origin.y
      && y < body.origin.y + body.size.height)
    return EDGE_PREVIEW;
  return EDGE_NONE;
}

static void
pointer_moved (BanyanFrame *self, double x, double y)
{
  gboolean edge = self->held != EDGE_NONE || edge_at (self, x, y) != EDGE_NONE;

  gtk_widget_set_cursor_from_name (GTK_WIDGET (self), edge ? "col-resize" : NULL);
}

/* The width the user gave the panel of that EDGE. */
static int
frame_get_asked (BanyanFrame *self, Edge edge)
{
  return edge == EDGE_SIDEBAR ? self->panels.sidebar : MAX (self->panels.preview, self->panels.preview_over);
}

static void
frame_resize (BanyanFrame *self, Edge edge, int width)
{
  if (width == frame_get_asked (self, edge))
    return;
  self->asked = TRUE;
  if (edge == EDGE_SIDEBAR)
    self->panels.sidebar = width;
  if (edge == EDGE_PREVIEW && self->panels.preview > 0)
    self->panels.preview = width;
  if (edge == EDGE_PREVIEW && self->panels.preview_over > 0)
    self->panels.preview_over = width;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
frame_resized (BanyanFrame *self, Edge edge)
{
  int width = frame_get_asked (self, edge);

  g_debug ("%s is %d wide", edge == EDGE_SIDEBAR ? "sidebar" : "preview", width);
  g_signal_emit (self, signals[edge == EDGE_SIDEBAR ? RESIZED : PREVIEW_RESIZED], 0, width);
}

static void
edge_drag_begin (GtkGestureDrag *gesture, double x, double y, BanyanFrame *self)
{
  self->held = edge_at (self, x, y);
  self->held_width = self->held == EDGE_PREVIEW ? preview_width (self) : self->now.sidebar;
  self->held_asked = frame_get_asked (self, self->held);
  self->held_most = self->to.preview_most;
  self->held_side = self->now.sidebar;
  self->held_middle = gtk_widget_get_width (self->middle);
  gtk_gesture_set_state (GTK_GESTURE (gesture), self->held != EDGE_NONE ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}

static void
edge_drag_update (GtkGestureDrag *gesture, double dx, double dy, BanyanFrame *self)
{
  /* A click on the edge is no drag, and what the window has no room for now is not forgotten by one. */
  if (self->held == EDGE_NONE || (ABS (dx) < 2 && frame_get_asked (self, self->held) == self->held_asked))
    return;
  frame_resize (self, self->held,
                self->held == EDGE_SIDEBAR ? banyan_room_drag (self->held_width + (int) dx, self->to.sidebar_most)
                                           : banyan_room_drag_preview (self->held_width - (int) dx, self->held_most));
}

static void
edge_drag_end (GtkGestureDrag *gesture, double dx, double dy, BanyanFrame *self)
{
  Edge edge = self->held;

  self->held = EDGE_NONE;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
  if (edge != EDGE_NONE && frame_get_asked (self, edge) != self->held_asked)
    frame_resized (self, edge);
}

/* As it was at first. */
static void
edge_pressed (GtkGestureClick *gesture, int n_press, double x, double y, BanyanFrame *self)
{
  Edge edge = edge_at (self, x, y);

  if (n_press != 2 || edge == EDGE_NONE)
    return;
  self->held = EDGE_NONE;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
  frame_resize (self, edge, edge == EDGE_SIDEBAR ? BANYAN_SIDEBAR_WIDTH : BANYAN_PREVIEW_WIDTH);
  frame_resized (self, edge);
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
  signals[PREVIEW_RESIZED] = g_signal_new ("preview-resized", BANYAN_TYPE_FRAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                           G_TYPE_NONE, 1, G_TYPE_INT);
  signals[HOLD] = g_signal_new ("hold", BANYAN_TYPE_FRAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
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
  self->asked = self->asked || panels->sidebar != self->panels.sidebar || panels->preview != self->panels.preview
                || panels->preview_over != self->panels.preview_over;
  self->panels = *panels;
  /* It goes from under the hand that drags its edge. */
  if ((self->held == EDGE_SIDEBAR && panels->sidebar == 0)
      || (self->held == EDGE_PREVIEW && (self->to.preview_fits ? panels->preview : panels->preview_over) == 0))
    self->held = EDGE_NONE;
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
