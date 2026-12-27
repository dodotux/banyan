/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The place of the picture in the preview window: the picture in its middle, as large as there is room, and never larger than
 * one point of the desktop for each of its own.
 *
 * Signal: "resized", it has another size, or the screen another scale.
 */
#include "banyan-canvas.h"

struct _BanyanCanvas
{
  GtkWidget parent_instance;

  GdkTexture *texture; /* NULL: nothing is here */
  int width;           /* of the picture itself: the texture may have less */
  int height;
};

enum
{
  RESIZED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanCanvas, banyan_canvas, GTK_TYPE_WIDGET)

/* What a picture of WIDTH by HEIGHT is drawn with, where it has so much room at most. */
void
banyan_canvas_fit (int width, int height, int most_width, int most_height, int *fits_width, int *fits_height)
{
  double scale = MIN (1, MIN ((double) most_width / MAX (1, width), (double) most_height / MAX (1, height)));

  *fits_width = MAX (1, (int) (width * scale + 0.5));
  *fits_height = MAX (1, (int) (height * scale + 0.5));
}

/* How many pixels of the screen a point has. */
double
banyan_canvas_get_scale (BanyanCanvas *self)
{
  GtkNative *native = gtk_widget_get_native (GTK_WIDGET (self));
  GdkSurface *surface = native != NULL ? gtk_native_get_surface (native) : NULL;

  return surface != NULL ? gdk_surface_get_scale (surface) : 1;
}

/* TEXTURE is of a picture of WIDTH by HEIGHT; NULL: nothing. */
void
banyan_canvas_set (BanyanCanvas *self, GdkTexture *texture, int width, int height)
{
  g_return_if_fail (BANYAN_IS_CANVAS (self));

  g_set_object (&self->texture, texture);
  self->width = width;
  self->height = height;
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
banyan_canvas_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanCanvas *self = BANYAN_CANVAS (widget);
  int width = gtk_widget_get_width (widget), height = gtk_widget_get_height (widget), wide, high;

  if (self->texture == NULL || width < 1 || height < 1)
    return;
  banyan_canvas_fit (self->width, self->height, width, height, &wide, &high);
  gtk_snapshot_append_scaled_texture (snapshot, self->texture, GSK_SCALING_FILTER_TRILINEAR,
                                      &GRAPHENE_RECT_INIT ((float) ((width - wide) / 2), (float) ((height - high) / 2), (float) wide, (float) high));
}

static void
canvas_say_resized (BanyanCanvas *self)
{
  g_signal_emit (self, signals[RESIZED], 0);
}

static void
banyan_canvas_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  canvas_say_resized (BANYAN_CANVAS (widget));
}

static void
banyan_canvas_realize (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_canvas_parent_class)->realize (widget);
  g_signal_connect_object (gtk_native_get_surface (gtk_widget_get_native (widget)), "notify::scale", G_CALLBACK (canvas_say_resized), widget,
                           G_CONNECT_SWAPPED);
}

static void
banyan_canvas_unrealize (GtkWidget *widget)
{
  g_signal_handlers_disconnect_by_data (gtk_native_get_surface (gtk_widget_get_native (widget)), widget);
  GTK_WIDGET_CLASS (banyan_canvas_parent_class)->unrealize (widget);
}

static void
banyan_canvas_dispose (GObject *object)
{
  g_clear_object (&BANYAN_CANVAS (object)->texture);
  G_OBJECT_CLASS (banyan_canvas_parent_class)->dispose (object);
}

static void
banyan_canvas_class_init (BanyanCanvasClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_canvas_dispose;
  widget_class->snapshot = banyan_canvas_snapshot;
  widget_class->size_allocate = banyan_canvas_size_allocate;
  widget_class->realize = banyan_canvas_realize;
  widget_class->unrealize = banyan_canvas_unrealize;
  gtk_widget_class_set_css_name (widget_class, "canvas");

  signals[RESIZED] = g_signal_new ("resized", BANYAN_TYPE_CANVAS, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
banyan_canvas_init (BanyanCanvas *self)
{
}

GtkWidget *
banyan_canvas_new (void)
{
  return g_object_new (BANYAN_TYPE_CANVAS, NULL);
}
