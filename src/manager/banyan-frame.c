/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Where the parts of the window stand: the sidebar over the whole height, right of it the toolbar, the
 * middle with the preview pane, and the status line. How the width is shared: banyan-room.c.
 *
 * A panel that comes, goes or changes its width does so in 200 ms, slower towards the end. Nothing runs
 * after that, and with GTK's animations off it happens at once.
 *
 * Signal: "slide", with the width of the middle when a panel set out, the width it will have in the end,
 * and how much of the way is done, 0 to 1. The columns share the last one from the start: shared out of
 * the room of each frame, their number would jump on the way.
 */
#include "banyan-frame.h"

#define BAR_HEIGHT 33
#define STATUS_HEIGHT 26
#define WIDTH_MIN 480
#define HEIGHT_MIN 320
#define SLIDE_USEC (200 * 1000)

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
};

enum
{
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
    *minimum = *natural = MAX (WIDTH_MIN, MAX (bar, MAX (middle, status)) + self->to.sidebar);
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

  self->from = self->now;
  self->to = *to;
  self->middle_from = gtk_widget_get_width (self->middle);
  /* Before the first layout there is nothing to move from. */
  if (self->middle_from > 0 && gtk_widget_get_mapped (widget))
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
  int body = height - bar - status, side, shown;
  BanyanRoom to;

  banyan_room_share (width, &self->panels, &to);
  if (to.sidebar != self->to.sidebar || to.preview != self->to.preview || to.preview_over != self->to.preview_over)
    frame_set_out (self, &to);
  self->to = to;
  self->now.sidebar = side = on_the_way (self->from.sidebar, to.sidebar, self->done);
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

  signals[SLIDE] = g_signal_new ("slide", BANYAN_TYPE_FRAME, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                 G_TYPE_NONE, 3, G_TYPE_INT, G_TYPE_INT, G_TYPE_DOUBLE);
}

static void
banyan_frame_init (BanyanFrame *self)
{
  self->done = 1;
  gtk_widget_set_overflow (GTK_WIDGET (self), GTK_OVERFLOW_HIDDEN);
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
  gtk_widget_insert_before (preview, GTK_WIDGET (self), NULL);
}

void
banyan_frame_show_panels (BanyanFrame *self, const BanyanPanels *panels)
{
  g_return_if_fail (BANYAN_IS_FRAME (self));

  self->panels = *panels;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}
