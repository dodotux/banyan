/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Pictures in all the pixels of a screen on which a point of the desktop is more than one of them.
 *
 * gtk_snapshot_append_scaled_texture() draws a texture with as many pixels as its place has points, and that is stretched to the pixels of the
 * screen (GTK 4.24): at a scale of 1.5 or 2 a picture that has them all is blurred. So the place is given in pixels here, and it is the snapshot
 * that is made smaller.
 */
#include "banyan-sharp.h"

#include <math.h>

/* TEXTURE at PLACE, where a point has SCALE pixels. One that is a pixel off, by rounding, has its own size: it is not worth to be blurred for that. */
void
banyan_sharp_append (GtkSnapshot *snapshot, GdkTexture *texture, const graphene_rect_t *place, double scale)
{
  graphene_rect_t pixels;
  float width = (float) gdk_texture_get_width (texture), height = (float) gdk_texture_get_height (texture);

  graphene_rect_init (&pixels, (float) (place->origin.x * scale), (float) (place->origin.y * scale), (float) (place->size.width * scale),
                      (float) (place->size.height * scale));
  if (fabsf (pixels.size.width - width) <= 1 && fabsf (pixels.size.height - height) <= 1)
    pixels.size = GRAPHENE_SIZE_INIT (width, height);
  gtk_snapshot_save (snapshot);
  gtk_snapshot_scale (snapshot, (float) (1 / scale), (float) (1 / scale));
  gtk_snapshot_append_scaled_texture (snapshot, texture, GSK_SCALING_FILTER_TRILINEAR, &pixels);
  gtk_snapshot_restore (snapshot);
}

/* PLACE, in a widget that is at X, Y of its surface, begins where a pixel does. */
void
banyan_sharp_align (graphene_rect_t *place, double x, double y, double scale)
{
  place->origin.x = (float) (floor ((x + place->origin.x) * scale + 0.5) / scale - x);
  place->origin.y = (float) (floor ((y + place->origin.y) * scale + 0.5) / scale - y);
}

/* The pixels a point has where WIDGET is; 1 where it is nowhere yet. */
double
banyan_sharp_get_scale (GtkWidget *widget)
{
  GtkNative *native = gtk_widget_get_native (widget);
  GdkSurface *surface = native != NULL ? gtk_native_get_surface (native) : NULL;

  return surface != NULL ? gdk_surface_get_scale (surface) : 1;
}

/* The same for a PLACE in WIDGET. */
void
banyan_sharp_align_in (GtkWidget *widget, graphene_rect_t *place)
{
  GtkNative *native = gtk_widget_get_native (widget);
  graphene_point_t at;
  double beside, above;

  if (native == NULL || !gtk_widget_compute_point (widget, GTK_WIDGET (native), &GRAPHENE_POINT_INIT (0, 0), &at))
    return;
  gtk_native_get_surface_transform (native, &beside, &above);
  banyan_sharp_align (place, beside + at.x, above + at.y, banyan_sharp_get_scale (widget));
}
