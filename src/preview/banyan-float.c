/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What is seen of the preview window, in the middle of a window that is as large as it may ever be, and nothing for the rest of it.
 *
 * Only the compositor can move a window, and one that gets another size stays with its corner where it was: a window that is as
 * large as what it shows would go over the edge of the screen from one file to the next. So the window keeps its size, and what is seen
 * of it has its middle always at the same place. Clicks beside that go to the window below, which is what the input region
 * is for; and as the edges of the window are not where one sees them, they are dragged here.
 *
 * Signals: "dragged", the user gives it another size by an edge or a corner; "room", with a width and a height: the window has got so
 * much, which may be less than it asked for. A size that is set then is that of the same frame.
 */
#include "banyan-float.h"

/* So far from an edge, to either side, it can be taken; and from a corner along both. */
#define GRIP 6
#define CORNER 16

struct _BanyanFloat
{
  GtkWidget parent_instance;

  GtkWidget *child;
  int least_width;
  int least_height;
  gboolean filled; /* the child has all of it */
  int width;       /* of the child */
  int height;
  gboolean placed; /* the user has dragged it: its place is ... */
  int x;
  int y;
  GdkRectangle now; /* where it is */
  int room_width;   /* of all of it */
  int room_height;
  gboolean allocating;

  int across; /* the edge that is held, or the pointer is at: -1 left, 1 right, 0 neither */
  int down;   /* the same of top and bottom */
  GdkRectangle from; /* where it was when it was taken */
};

enum
{
  DRAGGED,
  ROOM,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanFloat, banyan_float, GTK_TYPE_WIDGET)

/* Clicks are for what is seen, and a little around it, but not beyond the window: GTK would resize that. */
static void
float_set_region (BanyanFloat *self)
{
  GtkNative *native = gtk_widget_get_native (GTK_WIDGET (self));
  GdkSurface *surface = native != NULL ? gtk_native_get_surface (native) : NULL;
  graphene_point_t there;
  double x, y;
  int around = self->filled ? 0 : GRIP;
  GdkRectangle seen = { self->now.x - around, self->now.y - around, self->now.width + 2 * around, self->now.height + 2 * around };
  cairo_region_t *region;

  gdk_rectangle_intersect (&seen, &(GdkRectangle) { 0, 0, self->room_width, self->room_height }, &seen);
  if (surface == NULL || !gtk_widget_compute_point (GTK_WIDGET (self), GTK_WIDGET (native), &GRAPHENE_POINT_INIT ((float) seen.x, (float) seen.y), &there))
    return;
  gtk_native_get_surface_transform (native, &x, &y);
  region = cairo_region_create_rectangle (&(GdkRectangle) { (int) (x + there.x), (int) (y + there.y), seen.width, seen.height });
  gdk_surface_set_input_region (surface, region);
  cairo_region_destroy (region);
}

static void
banyan_float_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanFloat *self = BANYAN_FLOAT (widget);
  int least_width, least_height;

  if (width != self->room_width || height != self->room_height)
    {
      self->room_width = width;
      self->room_height = height;
      self->allocating = TRUE;
      g_signal_emit (self, signals[ROOM], 0, width, height);
      self->allocating = FALSE;
    }
  if (self->filled)
    self->now = (GdkRectangle) { 0, 0, width, height };
  else
    {
      int wide = MIN (self->width, width), high = MIN (self->height, height);

      self->now = (GdkRectangle) { (width - wide) / 2, (height - high) / 2, wide, high };
      if (self->placed)
        {
          self->now.x = CLAMP (self->x, 0, width - wide);
          self->now.y = CLAMP (self->y, 0, height - high);
        }
    }
  /* It has to be asked before it is given its place. */
  gtk_widget_measure (self->child, GTK_ORIENTATION_HORIZONTAL, -1, &least_width, NULL, NULL, NULL);
  gtk_widget_measure (self->child, GTK_ORIENTATION_VERTICAL, -1, &least_height, NULL, NULL, NULL);
  gtk_widget_size_allocate (self->child, &(GtkAllocation) { self->now.x, self->now.y, MAX (self->now.width, least_width), MAX (self->now.height, least_height) }, -1);
  float_set_region (self);
}

static void
banyan_float_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural, int *minimum_baseline,
                      int *natural_baseline)
{
  BanyanFloat *self = BANYAN_FLOAT (widget);

  gtk_widget_measure (self->child, orientation, -1, minimum, natural, NULL, NULL);
  *minimum = MAX (*minimum, orientation == GTK_ORIENTATION_HORIZONTAL ? self->least_width : self->least_height);
  *natural = MAX (*minimum, *natural);
}

/* The edges */

static int
edge_at (double at, int begins, int length, int reach)
{
  if (at >= begins - GRIP && at < begins + reach)
    return -1;
  return at >= begins + length - reach && at < begins + length + GRIP ? 1 : 0;
}

/* Which edge is at that point; FALSE: none. */
static gboolean
float_find_edge (BanyanFloat *self, double x, double y)
{
  const GdkRectangle *now = &self->now;

  self->across = self->down = 0;
  if (self->filled || x < now->x - GRIP || y < now->y - GRIP || x >= now->x + now->width + GRIP || y >= now->y + now->height + GRIP)
    return FALSE;
  self->across = edge_at (x, now->x, now->width, 2);
  self->down = edge_at (y, now->y, now->height, 2);
  if (self->across != 0 && self->down == 0)
    self->down = edge_at (y, now->y, now->height, CORNER);
  else if (self->down != 0 && self->across == 0)
    self->across = edge_at (x, now->x, now->width, CORNER);
  return self->across != 0 || self->down != 0;
}

static void
pointer_moved (BanyanFloat *self, double x, double y, GtkEventController *controller)
{
  static const char *const cursors[3][3] = { { "nw-resize", "n-resize", "ne-resize" }, { "w-resize", NULL, "e-resize" }, { "sw-resize", "s-resize", "se-resize" } };

  if ((gtk_event_controller_get_current_event_state (controller) & GDK_BUTTON1_MASK) != 0)
    return;
  float_find_edge (self, x, y);
  gtk_widget_set_cursor_from_name (GTK_WIDGET (self), cursors[self->down + 1][self->across + 1]);
}

static void
drag_begin (BanyanFloat *self, double x, double y, GtkGesture *gesture)
{
  self->from = self->now;
  gtk_gesture_set_state (gesture, float_find_edge (self, x, y) ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}

/* The other edge stays where it is. */
static void
drag_edge (int which, double by, int least, int begins, int length, int room, int *now_begins, int *now_length)
{
  *now_begins = begins;
  *now_length = length;
  if (which > 0)
    *now_length = CLAMP (length + (int) by, MIN (least, length), room - begins);
  else if (which < 0)
    {
      *now_begins = CLAMP (begins + (int) by, 0, begins + length - MIN (least, length));
      *now_length = begins + length - *now_begins;
    }
}

static void
drag_update (BanyanFloat *self, double x, double y)
{
  drag_edge (self->across, x, self->least_width, self->from.x, self->from.width, gtk_widget_get_width (GTK_WIDGET (self)), &self->x, &self->width);
  drag_edge (self->down, y, self->least_height, self->from.y, self->from.height, gtk_widget_get_height (GTK_WIDGET (self)), &self->y, &self->height);
  self->placed = TRUE;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
  g_signal_emit (self, signals[DRAGGED], 0);
}

/* Of what is seen. */
int
banyan_float_get_width (BanyanFloat *self)
{
  g_return_val_if_fail (BANYAN_IS_FLOAT (self), 0);

  return self->filled ? self->room_width : self->width;
}

/* So large, with its middle where that is. */
void
banyan_float_set_size (BanyanFloat *self, int width, int height)
{
  g_return_if_fail (BANYAN_IS_FLOAT (self));

  self->width = width;
  self->height = height;
  self->placed = FALSE;
  if (!self->allocating)
    gtk_widget_queue_allocate (GTK_WIDGET (self));
}

void
banyan_float_set_filled (BanyanFloat *self, gboolean filled)
{
  g_return_if_fail (BANYAN_IS_FLOAT (self));

  self->filled = filled;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
banyan_float_dispose (GObject *object)
{
  g_clear_pointer (&BANYAN_FLOAT (object)->child, gtk_widget_unparent);
  G_OBJECT_CLASS (banyan_float_parent_class)->dispose (object);
}

static void
banyan_float_class_init (BanyanFloatClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_float_dispose;
  widget_class->measure = banyan_float_measure;
  widget_class->size_allocate = banyan_float_size_allocate;

  signals[DRAGGED] = g_signal_new ("dragged", BANYAN_TYPE_FLOAT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[ROOM] = g_signal_new ("room", BANYAN_TYPE_FLOAT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
}

static void
banyan_float_init (BanyanFloat *self)
{
  GtkEventController *motion = gtk_event_controller_motion_new ();
  GtkGesture *drag = gtk_gesture_drag_new ();

  gtk_event_controller_set_propagation_phase (motion, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (motion, "motion", G_CALLBACK (pointer_moved), self);
  gtk_widget_add_controller (GTK_WIDGET (self), motion);
  /* Before the bar, which would move the window. */
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (drag), GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (drag, "drag-begin", G_CALLBACK (drag_begin), self);
  g_signal_connect_swapped (drag, "drag-update", G_CALLBACK (drag_update), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (drag));
}

/* CHILD is what is seen, of that size at least. */
GtkWidget *
banyan_float_new (GtkWidget *child, int least_width, int least_height)
{
  BanyanFloat *self = g_object_new (BANYAN_TYPE_FLOAT, NULL);

  self->child = child;
  self->least_width = self->width = least_width;
  self->least_height = self->height = least_height;
  gtk_widget_set_parent (child, GTK_WIDGET (self));
  return GTK_WIDGET (self);
}
