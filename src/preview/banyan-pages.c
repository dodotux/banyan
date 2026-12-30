/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The pages of a document, one below the other, to be scrolled: each as wide as there is room for, or, on the whole screen, as large as it
 * can be seen at once. A page is a sheet of paper from the start and has its picture as soon as the plugin has drawn it
 * (banyan-provider.c).
 *
 * Only those in sight have a picture, and one before and one after them, so that a document of a thousand pages takes what one of ten does. They are
 * asked for one at a time, first those in sight; what passes by while one scrolls fast is not asked for, but for the one that is just drawn.
 * Where there is no room for all of them the one before goes for the one after, and what is still too much waits until it is seen.
 * When the place gets another size they are stretched until it has kept that for FIT_MSEC, and drawn anew then.
 *
 * How large the pages are is known in parts: until then a page is taken to be as large as the first. What one looks at stays where it is when that
 * turns out to be wrong, and who has gone to the end is at the end then.
 *
 * A page that cannot be shown is remembered as long as the document is there: asked for each time it is passed it would soon take all the others with it.
 * When a page takes the plugin longer than PASSED_MSEC and is not near what is seen any more, the plugin is not waited for.
 *
 * Signals: "page", another one is in the middle; "gone", the plugin has fallen too often, and there is no more to come.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-pages.h"

#include <math.h>

#include "banyan-sharp.h"

/* A page is no wider, so that a line can be read, nor so many times as high as wide. */
#define MOST_WIDTH 1280
#define MOST_SHAPE 12
/* One that is so many times as high as wide is a roll, and read a screen at a time. */
#define ROLL_SHAPE 2.5
/* What is left of a screen when it is gone on by one. */
#define SCREEN_PART .9
/* All pictures together, and one alone: a page that would take more has fewer pixels. On a screen of 3840 by 2160 a slide has 31 MiB, and so has the next
 * one. */
#define MOST_BYTES (72 * 1024 * 1024)
#define MOST_OF_PAGE (32 * 1024 * 1024)
#define FIT_MSEC 150
/* A picture is made anew where its place is more pixels wider or narrower. */
#define NEAR_ENOUGH 1
#define PASSED_MSEC 1000

/* A page near what is seen. */
typedef struct
{
  guint number;
  GdkTexture *texture; /* NULL: not there yet */
  int pixels;          /* the width it was asked for with; the texture may have been put there */
} Sheet;

struct _BanyanPages
{
  GtkWidget parent_instance;

  BanyanProvider *provider;
  GCancellable *cancellable;
  guint n;
  GArray *tops;      /* double: where each page begins, in points, and where the last one ends */
  GPtrArray *sheets; /* Sheet; those near what is seen, in no order */
  GHashTable *bad;   /* the numbers of those that cannot be shown */
  guint first, last; /* that are seen */
  guint now;         /* in the middle */
  gboolean asks;     /* a page or sizes are on their way */
  guint asked;       /* which page */
  gint64 asked_at;   /* 0: it is sizes, or not waited for any more */
  guint passed_id;   /* until it is looked whether that one is still wanted */
  gboolean whole;
  gboolean turned;   /* WHOLE became another a moment ago, and the place may still get another size for that: */
  guint kept;        /* the page that is to be seen all the time */
  guint fit_id;      /* the place had another size a moment ago */
  guint tell_id;     /* "page" is to be said */
  gboolean stale;    /* more is known of how large the pages are than TOPS were reckoned with */

  int width;         /* of the place, as TOPS were reckoned with */
  int height;
  double scale;

  GtkAdjustment *across, *down;
  GtkScrollablePolicy across_policy, down_policy;
  gboolean allocates;
};

enum
{
  PROP_0,
  PROP_HADJUSTMENT,
  PROP_VADJUSTMENT,
  PROP_HSCROLL_POLICY,
  PROP_VSCROLL_POLICY,
};

enum
{
  PAGE,
  GONE,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE_WITH_CODE (BanyanPages, banyan_pages, GTK_TYPE_WIDGET, G_IMPLEMENT_INTERFACE (GTK_TYPE_SCROLLABLE, NULL))

static void pages_ask (BanyanPages *self);
static gboolean pages_waited (gpointer data);

static void
sheet_free (gpointer data)
{
  Sheet *sheet = data;

  g_clear_object (&sheet->texture);
  g_free (sheet);
}

/* How large */

/* The picture of a page, SHAPE times as high as wide, for a place of WIDTH by HEIGHT points of the screen, each with SCALE pixels.
 * WHOLE: all of it is to be seen at once, if it is no roll. */
void
banyan_pages_fit (double shape, int width, int height, gboolean whole, double scale, int *pixels_wide, int *pixels_high)
{
  double wide = MIN (MAX (1, width - 2 * BANYAN_PAGES_MARGIN), MOST_WIDTH), high;

  /* A roll could not be read. */
  whole = whole && shape <= ROLL_SHAPE;
  high = whole ? MAX (1, height - 2 * BANYAN_PAGES_GAP) : wide * MOST_SHAPE;

  if (whole)
    wide = MAX (1, width - 2 * BANYAN_PAGES_MARGIN);
  wide = MIN (wide, high / shape) * scale;
  *pixels_wide = MAX (1, (int) (wide + 0.01));
  *pixels_high = MAX (1, (int) (*pixels_wide * shape + 0.5));
}

/* So many times as high as wide. */
static double
pages_get_shape (BanyanPages *self, guint number)
{
  double width, height;

  if (banyan_provider_get_size (self->provider, number, &width, &height) || banyan_provider_get_size (self->provider, 0, &width, &height))
    return height / width;
  return G_SQRT2;
}

/* In points: a page has whole pixels, so that its letters are sharp. */
static void
pages_get_size (BanyanPages *self, guint number, double *width, double *height)
{
  int wide, high;

  banyan_pages_fit (pages_get_shape (self, number), self->width, self->height, self->whole, self->scale, &wide, &high);
  *width = wide / self->scale;
  *height = high / self->scale;
}

static double
pages_get_top (BanyanPages *self, guint number)
{
  return g_array_index (self->tops, double, number);
}

static void
pages_reckon (BanyanPages *self)
{
  double top = BANYAN_PAGES_GAP;

  for (guint i = 0; i <= self->n; i++)
    {
      double width, height;

      g_array_index (self->tops, double, i) = top;
      if (i == self->n)
        break;
      pages_get_size (self, i, &width, &height);
      top += height + BANYAN_PAGES_GAP;
    }
}

/* The page at Y, or the one before the gap that is there. */
static guint
pages_find (BanyanPages *self, double y)
{
  guint from = 0, to = self->n;

  while (to - from > 1)
    {
      guint middle = from + (to - from) / 2;

      if (pages_get_top (self, middle) <= y)
        from = middle;
      else
        to = middle;
    }
  return from;
}

/* What is seen */

static double
pages_get_value (BanyanPages *self)
{
  return self->down != NULL ? gtk_adjustment_get_value (self->down) : 0;
}

static Sheet *
pages_get_sheet (BanyanPages *self, guint number)
{
  for (guint i = 0; i < self->sheets->len; i++)
    if (((Sheet *) self->sheets->pdata[i])->number == number)
      return self->sheets->pdata[i];
  return NULL;
}

static gsize
texture_bytes (GdkTexture *texture)
{
  return texture != NULL ? 4 * (gsize) gdk_texture_get_width (texture) * (gsize) gdk_texture_get_height (texture) : 0;
}

/* How far a page is from those that are seen. */
static guint
pages_get_distance (BanyanPages *self, guint number)
{
  return number < self->first ? self->first - number : number > self->last ? number - self->last : 0;
}

static gsize
pages_get_bytes (BanyanPages *self)
{
  gsize bytes = 0;

  for (guint i = 0; i < self->sheets->len; i++)
    bytes += texture_bytes (((Sheet *) self->sheets->pdata[i])->texture);
  return bytes;
}

/* Those that are neither seen nor next to it go, and, where it is still too much, the others that are not seen. */
static void
pages_tidy (BanyanPages *self)
{
  gsize bytes;

  for (guint i = self->sheets->len; i > 0; i--)
    if (pages_get_distance (self, ((Sheet *) self->sheets->pdata[i - 1])->number) > 1)
      g_ptr_array_remove_index_fast (self->sheets, i - 1);
  bytes = pages_get_bytes (self);
  for (guint i = self->sheets->len; i > 0 && bytes > MOST_BYTES; i--)
    {
      Sheet *sheet = self->sheets->pdata[i - 1];

      if (sheet->texture == NULL || pages_get_distance (self, sheet->number) == 0)
        continue;
      bytes -= texture_bytes (sheet->texture);
      g_ptr_array_remove_index_fast (self->sheets, i - 1);
    }
}

static gboolean
pages_is_bad (BanyanPages *self, guint number)
{
  return g_hash_table_contains (self->bad, GUINT_TO_POINTER (number));
}

/* The page the plugin is at is asked for no more where nobody would see it. */
static void
pages_let_pass (BanyanPages *self)
{
  gint64 left;

  if (!self->asks || self->asked_at == 0 || self->passed_id != 0 || pages_get_distance (self, self->asked) <= 1)
    return;
  left = self->asked_at / 1000 + PASSED_MSEC - g_get_monotonic_time () / 1000;
  if (left > 0)
    self->passed_id = g_timeout_add ((guint) left, pages_waited, self);
  else
    {
      g_debug ("page %u is not waited for", self->asked + 1);
      self->asked_at = 0;
      banyan_provider_pass (self->provider);
    }
}

static gboolean
pages_waited (gpointer data)
{
  BanyanPages *self = data;

  self->passed_id = 0;
  pages_let_pass (self);
  return G_SOURCE_REMOVE;
}

static gboolean
pages_tell (gpointer data)
{
  BanyanPages *self = data;

  self->tell_id = 0;
  g_signal_emit (self, signals[PAGE], 0);
  return G_SOURCE_REMOVE;
}

/* It was scrolled, or laid out. */
static void
pages_look (BanyanPages *self)
{
  double from = pages_get_value (self), middle = from + self->height / 2.0;
  guint now;

  self->first = pages_find (self, from);
  /* Of that one only the gap below it is seen. */
  if (self->first + 1 < self->n && pages_get_top (self, self->first + 1) - BANYAN_PAGES_GAP <= from)
    self->first++;
  self->last = MAX (self->first, pages_find (self, from + self->height - 1));
  now = CLAMP (pages_find (self, middle), self->first, self->last);
  /* The last one may be too short to get there. */
  if (self->n > 1 && self->down != NULL && from > 0 && from + self->height >= gtk_adjustment_get_upper (self->down) - 1)
    now = self->n - 1;
  /* Nor may the first ones, which are all seen at once, be passed by. */
  if (from <= 0)
    now = 0;
  pages_tidy (self);
  pages_let_pass (self);
  if (now != self->now)
    {
      self->now = now;
      g_debug ("at page %u of %u", now + 1, self->n);
      /* This may be in the midst of a layout, where nothing else may ask for one. */
      if (self->tell_id == 0)
        self->tell_id = g_idle_add (pages_tell, self);
    }
  pages_ask (self);
}

/* The pictures */

GdkTexture *
banyan_pages_texture_new (const BanyanPage *page)
{
  return gdk_memory_texture_new (page->width, page->height, GDK_MEMORY_DEFAULT, page->pixels, page->stride);
}

static Sheet *
pages_add_sheet (BanyanPages *self, guint number)
{
  Sheet *sheet = pages_get_sheet (self, number);

  if (sheet != NULL)
    return sheet;
  sheet = g_new0 (Sheet, 1);
  sheet->number = number;
  g_ptr_array_add (self->sheets, sheet);
  return sheet;
}

/* A picture of that page is there already. */
void
banyan_pages_put (BanyanPages *self, guint number, GdkTexture *texture)
{
  Sheet *sheet;

  g_return_if_fail (BANYAN_IS_PAGES (self) && number < self->n);

  sheet = pages_add_sheet (self, number);
  g_set_object (&sheet->texture, texture);
  sheet->pixels = gdk_texture_get_width (texture);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* That page cannot be shown, as is known already. */
void
banyan_pages_put_bad (BanyanPages *self, guint number)
{
  g_return_if_fail (BANYAN_IS_PAGES (self) && number < self->n);

  g_hash_table_add (self->bad, GUINT_TO_POINTER (number));
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* The width in pixels a page is to have; fewer than its place where it would take too much. */
static int
pages_get_pixels (BanyanPages *self, guint number, int *high)
{
  int wide;
  double bytes;

  banyan_pages_fit (pages_get_shape (self, number), self->width, self->height, self->whole, self->scale, &wide, high);
  bytes = 4.0 * wide * *high;
  if (bytes > MOST_OF_PAGE)
    {
      double less = sqrt (MOST_OF_PAGE / bytes);

      wide = MAX (1, (int) (wide * less));
      *high = MAX (1, (int) (*high * less));
    }
  return wide;
}

static void
page_came (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanPages *self = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (BanyanPage) page = banyan_provider_render_finish (BANYAN_PROVIDER (source), result, &error);

  /* The widget may be gone then. */
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  self->asks = FALSE;
  g_clear_handle_id (&self->passed_id, g_source_remove);
  if (page == NULL && !g_error_matches (error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_PASSED))
    {
      g_debug ("page %u cannot be shown: %s", self->asked + 1, error->message);
      banyan_pages_put_bad (self, self->asked);
    }
  if (g_error_matches (error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_GONE) || g_error_matches (error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_NONE))
    {
      g_signal_emit (self, signals[GONE], 0);
      return;
    }
  if (page != NULL && pages_get_distance (self, self->asked) <= 1)
    {
      Sheet *sheet = pages_add_sheet (self, self->asked);

      g_clear_object (&sheet->texture);
      sheet->texture = banyan_pages_texture_new (page);
      g_debug ("page %u has %d by %d", self->asked + 1, page->width, page->height);
      gtk_widget_queue_draw (GTK_WIDGET (self));
      pages_tidy (self);
    }
  pages_ask (self);
}

static void
sizes_came (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanPages *self = data;
  g_autoptr (GError) error = NULL;

  banyan_provider_ask_sizes_finish (BANYAN_PROVIDER (source), result, &error);
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  self->asks = FALSE;
  if (error != NULL)
    {
      /* Its pages can be of no use without that. */
      g_signal_emit (self, signals[GONE], 0);
      return;
    }
  self->stale = TRUE;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

/* The page before those that are seen goes where that makes room for the one after them, and only there: it would be asked for again. */
static void
pages_make_room (BanyanPages *self)
{
  Sheet *before = self->first > 0 ? pages_get_sheet (self, self->first - 1) : NULL;
  gsize all = pages_get_bytes (self), needs;
  int wide, high;

  if (before == NULL || before->texture == NULL || pages_get_sheet (self, self->last + 1) != NULL)
    return;
  wide = pages_get_pixels (self, self->last + 1, &high);
  needs = 4 * (gsize) wide * (gsize) high;
  if (all + needs > MOST_BYTES && all - texture_bytes (before->texture) + needs <= MOST_BYTES)
    g_ptr_array_remove_fast (self->sheets, before);
}

/* Whether something is to be asked about that page; if so it is. */
static gboolean
pages_ask_about (BanyanPages *self, guint number)
{
  Sheet *sheet = pages_get_sheet (self, number);
  double width, height;
  int pixels, high;

  if (!banyan_provider_get_size (self->provider, number, &width, &height))
    {
      self->asks = TRUE;
      self->asked_at = 0;
      banyan_provider_ask_sizes (self->provider, number, self->cancellable, sizes_came, self);
      return TRUE;
    }
  if (pages_is_bad (self, number))
    return FALSE;
  pixels = pages_get_pixels (self, number, &high);
  if (sheet != NULL && (ABS (sheet->pixels - pixels) <= NEAR_ENOUGH || (sheet->texture != NULL && self->fit_id != 0)))
    return FALSE;
  /* One that is not seen would go again at once where there is no room for it, and be asked for again, for ever. */
  if (pages_get_distance (self, number) > 0 && pages_get_bytes (self) + 4 * (gsize) pixels * (gsize) high > MOST_BYTES)
    return FALSE;
  sheet = pages_add_sheet (self, number);
  sheet->pixels = pixels;
  self->asks = TRUE;
  self->asked = number;
  self->asked_at = g_get_monotonic_time ();
  banyan_provider_render (self->provider, number, pixels, high, self->cancellable, page_came, self);
  return TRUE;
}

/* The next thing that is missing. */
static void
pages_ask (BanyanPages *self)
{
  if (self->asks || self->width < 1 || !gtk_widget_get_mapped (GTK_WIDGET (self)))
    return;
  for (guint i = self->first; i <= self->last; i++)
    if (pages_ask_about (self, i))
      return;
  if (self->last + 1 < self->n)
    {
      pages_make_room (self);
      if (pages_ask_about (self, self->last + 1))
        return;
    }
  if (self->first > 0)
    pages_ask_about (self, self->first - 1);
}

static gboolean
pages_has_its_size (gpointer data)
{
  BanyanPages *self = data;

  self->fit_id = 0;
  self->turned = FALSE;
  pages_ask (self);
  return G_SOURCE_REMOVE;
}

/* The widget */

static void
draw_sheet (BanyanPages *self, GtkSnapshot *snapshot, guint number, double top)
{
  Sheet *sheet = pages_get_sheet (self, number);
  double width, height;
  graphene_rect_t place;
  GskRoundedRect edge;

  pages_get_size (self, number, &width, &height);
  place = GRAPHENE_RECT_INIT ((float) ((self->width - width) / 2), (float) top, (float) width, (float) height);
  banyan_sharp_align_in (GTK_WIDGET (self), &place);
  gsk_rounded_rect_init_from_rect (&edge, &place, 0);
  gtk_snapshot_append_outset_shadow (snapshot, &edge, &(GdkRGBA) { 0, 0, 0, .4F }, 0, 1, 0, 5);
  gtk_snapshot_append_color (snapshot, &(GdkRGBA) { 1, 1, 1, 1 }, &place);
  if (sheet != NULL && sheet->texture != NULL)
    {
      banyan_sharp_append (snapshot, sheet->texture, &place, self->scale);
      return;
    }
  if (pages_is_bad (self, number))
    {
      g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (GTK_WIDGET (self), "This page cannot be shown");
      int wide, high;

      pango_layout_get_pixel_size (layout, &wide, &high);
      gtk_snapshot_save (snapshot);
      gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) (place.origin.x + (width - wide) / 2), (float) (place.origin.y + (MIN (height, self->height) - high) / 2)));
      gtk_snapshot_append_layout (snapshot, layout, &(GdkRGBA) { .4F, .4F, .4F, 1 });
      gtk_snapshot_restore (snapshot);
    }
}

static void
banyan_pages_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanPages *self = BANYAN_PAGES (widget);
  double from = pages_get_value (self);

  if (self->width < 1)
    return;
  gtk_snapshot_push_clip (snapshot, &GRAPHENE_RECT_INIT (0, 0, (float) self->width, (float) self->height));
  for (guint i = self->first; i <= self->last; i++)
    draw_sheet (self, snapshot, i, pages_get_top (self, i) - from);
  gtk_snapshot_pop (snapshot);
}

static void
banyan_pages_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanPages *self = BANYAN_PAGES (widget);
  double scale = banyan_sharp_get_scale (widget), value = pages_get_value (self);
  gboolean another = width != self->width || height != self->height || scale != self->scale;

  if (another || self->stale || self->turned)
    {
      /* More is known of the pages, and what was the end is not any more. */
      gboolean at_end = self->stale && value > 0 && self->down != NULL && value + self->height >= gtk_adjustment_get_upper (self->down) - 1;
      /* What is at the upper edge stays there; reckoned from below the gap, so that a page that begins there still does. */
      guint at = self->width > 0 ? pages_find (self, value + BANYAN_PAGES_GAP) : 0;
      double top = pages_get_top (self, at), length = pages_get_top (self, at + 1) - top;
      double part = length > 0 ? (value + BANYAN_PAGES_GAP - top) / length : 0;
      gboolean moved = value > 0 && length > 0;

      if (another && self->sheets->len > 0)
        {
          g_clear_handle_id (&self->fit_id, g_source_remove);
          self->fit_id = g_timeout_add (FIT_MSEC, pages_has_its_size, self);
        }
      self->width = width;
      self->height = height;
      self->scale = scale;
      self->stale = FALSE;
      pages_reckon (self);
      if (self->turned && pages_get_shape (self, self->kept) <= ROLL_SHAPE)
        value = pages_get_top (self, self->kept) - BANYAN_PAGES_GAP;
      else if (at_end)
        value = pages_get_top (self, self->n) - height;
      else if (moved)
        value = pages_get_top (self, at) - BANYAN_PAGES_GAP + part * (pages_get_top (self, at + 1) - pages_get_top (self, at));
      if (moved)
        g_debug ("pages stay at %d", (int) (value + 0.5));
    }
  self->allocates = TRUE;
  if (self->down != NULL)
    {
      double all = MAX (pages_get_top (self, self->n), height);

      gtk_adjustment_configure (self->down, CLAMP (value, 0, all - height), 0, all, height * .1, height * SCREEN_PART, height);
    }
  if (self->across != NULL)
    gtk_adjustment_configure (self->across, 0, 0, width, 1, width, width);
  self->allocates = FALSE;
  pages_look (self);
}

static void
banyan_pages_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural, int *minimum_baseline,
                      int *natural_baseline)
{
  *minimum = *natural = 1;
}

static void
pages_scrolled (BanyanPages *self)
{
  if (self->allocates || self->width < 1)
    return;
  pages_look (self);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
pages_scale_changed (BanyanPages *self)
{
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
banyan_pages_realize (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_pages_parent_class)->realize (widget);
  g_signal_connect_object (gtk_native_get_surface (gtk_widget_get_native (widget)), "notify::scale", G_CALLBACK (pages_scale_changed), widget,
                           G_CONNECT_SWAPPED);
}

static void
banyan_pages_unrealize (GtkWidget *widget)
{
  g_signal_handlers_disconnect_by_data (gtk_native_get_surface (gtk_widget_get_native (widget)), widget);
  GTK_WIDGET_CLASS (banyan_pages_parent_class)->unrealize (widget);
}

static void
banyan_pages_map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_pages_parent_class)->map (widget);
  if (BANYAN_PAGES (widget)->width > 0)
    pages_ask (BANYAN_PAGES (widget));
}

static void
pages_set_adjustment (BanyanPages *self, GtkAdjustment **its, GtkAdjustment *adjustment)
{
  if (*its == adjustment)
    return;
  if (*its != NULL)
    g_signal_handlers_disconnect_by_data (*its, self);
  g_set_object (its, adjustment);
  if (adjustment != NULL)
    g_signal_connect_swapped (adjustment, "value-changed", G_CALLBACK (pages_scrolled), self);
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
banyan_pages_get_property (GObject *object, guint id, GValue *value, GParamSpec *spec)
{
  BanyanPages *self = BANYAN_PAGES (object);

  switch (id)
    {
    case PROP_HADJUSTMENT:
      g_value_set_object (value, self->across);
      break;
    case PROP_VADJUSTMENT:
      g_value_set_object (value, self->down);
      break;
    case PROP_HSCROLL_POLICY:
      g_value_set_enum (value, self->across_policy);
      break;
    case PROP_VSCROLL_POLICY:
      g_value_set_enum (value, self->down_policy);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, spec);
    }
}

static void
banyan_pages_set_property (GObject *object, guint id, const GValue *value, GParamSpec *spec)
{
  BanyanPages *self = BANYAN_PAGES (object);

  switch (id)
    {
    case PROP_HADJUSTMENT:
      pages_set_adjustment (self, &self->across, g_value_get_object (value));
      break;
    case PROP_VADJUSTMENT:
      pages_set_adjustment (self, &self->down, g_value_get_object (value));
      break;
    case PROP_HSCROLL_POLICY:
      self->across_policy = g_value_get_enum (value);
      break;
    case PROP_VSCROLL_POLICY:
      self->down_policy = g_value_get_enum (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, spec);
    }
}

static void
banyan_pages_dispose (GObject *object)
{
  BanyanPages *self = BANYAN_PAGES (object);

  g_cancellable_cancel (self->cancellable);
  g_clear_handle_id (&self->fit_id, g_source_remove);
  g_clear_handle_id (&self->tell_id, g_source_remove);
  g_clear_handle_id (&self->passed_id, g_source_remove);
  if (self->provider != NULL)
    banyan_provider_close (self->provider);
  g_clear_object (&self->provider);
  pages_set_adjustment (self, &self->across, NULL);
  pages_set_adjustment (self, &self->down, NULL);
  g_ptr_array_set_size (self->sheets, 0);
  G_OBJECT_CLASS (banyan_pages_parent_class)->dispose (object);
}

static void
banyan_pages_finalize (GObject *object)
{
  BanyanPages *self = BANYAN_PAGES (object);

  g_object_unref (self->cancellable);
  g_array_unref (self->tops);
  g_ptr_array_unref (self->sheets);
  g_hash_table_unref (self->bad);
  G_OBJECT_CLASS (banyan_pages_parent_class)->finalize (object);
}

static void
banyan_pages_class_init (BanyanPagesClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->get_property = banyan_pages_get_property;
  object_class->set_property = banyan_pages_set_property;
  object_class->dispose = banyan_pages_dispose;
  object_class->finalize = banyan_pages_finalize;
  widget_class->snapshot = banyan_pages_snapshot;
  widget_class->measure = banyan_pages_measure;
  widget_class->size_allocate = banyan_pages_size_allocate;
  widget_class->realize = banyan_pages_realize;
  widget_class->unrealize = banyan_pages_unrealize;
  widget_class->map = banyan_pages_map;
  gtk_widget_class_set_css_name (widget_class, "pages");

  g_object_class_override_property (object_class, PROP_HADJUSTMENT, "hadjustment");
  g_object_class_override_property (object_class, PROP_VADJUSTMENT, "vadjustment");
  g_object_class_override_property (object_class, PROP_HSCROLL_POLICY, "hscroll-policy");
  g_object_class_override_property (object_class, PROP_VSCROLL_POLICY, "vscroll-policy");
  signals[PAGE] = g_signal_new ("page", BANYAN_TYPE_PAGES, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[GONE] = g_signal_new ("gone", BANYAN_TYPE_PAGES, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
banyan_pages_init (BanyanPages *self)
{
  self->scale = 1;
  self->cancellable = g_cancellable_new ();
  self->sheets = g_ptr_array_new_with_free_func (sheet_free);
  self->tops = g_array_new (FALSE, TRUE, sizeof (double));
  self->bad = g_hash_table_new (NULL, NULL);
}

/* PROVIDER has its document open, and is closed with this widget. */
GtkWidget *
banyan_pages_new (BanyanProvider *provider)
{
  BanyanPages *self = g_object_new (BANYAN_TYPE_PAGES, NULL);

  self->provider = g_object_ref (provider);
  self->n = banyan_provider_get_n_pages (provider);
  g_array_set_size (self->tops, self->n + 1);
  return GTK_WIDGET (self);
}

/* Whether a page is to be seen all at once. */
void
banyan_pages_set_whole (BanyanPages *self, gboolean whole)
{
  g_return_if_fail (BANYAN_IS_PAGES (self));

  if (whole == self->whole)
    return;
  self->whole = whole;
  if (self->width < 1)
    return;
  /* The place gets its new size after that, and what is seen is not drawn anew until it has it. It is the page one reads that is seen then, and of a roll what one reads. */
  if (!self->turned)
    self->kept = self->now;
  self->turned = TRUE;
  g_clear_handle_id (&self->fit_id, g_source_remove);
  self->fit_id = g_timeout_add (FIT_MSEC, pages_has_its_size, self);
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

/* That is in the middle, counted from 0. */
guint
banyan_pages_get_page (BanyanPages *self)
{
  g_return_val_if_fail (BANYAN_IS_PAGES (self), 0);

  return self->now;
}

static void
pages_go_to (BanyanPages *self, double value)
{
  if (self->down == NULL)
    return;
  gtk_adjustment_set_value (self->down, value);
  self->kept = self->now;
  g_debug ("pages scrolled to %d", (int) pages_get_value (self));
}

/* To the beginning of the next page (1), or of this one or, when it is there, of the one before (-1). A roll, and what is left of the last page, goes by
 * a screen. */
void
banyan_pages_turn (BanyanPages *self, int by)
{
  double value, screen;
  gboolean roll;
  guint at;

  g_return_if_fail (BANYAN_IS_PAGES (self));

  if (self->width < 1)
    return;
  /* Where a page begins there is a gap above it. */
  value = pages_get_value (self) + BANYAN_PAGES_GAP;
  at = pages_find (self, value + 1);
  roll = pages_get_shape (self, at) > ROLL_SHAPE;
  screen = self->height * SCREEN_PART;
  if (by > 0 && (at + 1 == self->n || (roll && pages_get_top (self, at + 1) - BANYAN_PAGES_GAP > value + screen)))
    {
      pages_go_to (self, value - BANYAN_PAGES_GAP + screen);
      return;
    }
  if (by < 0 && roll && value - screen > pages_get_top (self, at))
    {
      pages_go_to (self, value - BANYAN_PAGES_GAP - screen);
      return;
    }
  if (by > 0)
    at++;
  else if (at > 0 && value - pages_get_top (self, at) < 2)
    at--;
  pages_go_to (self, pages_get_top (self, at) - BANYAN_PAGES_GAP);
}

void
banyan_pages_scroll (BanyanPages *self, double by)
{
  g_return_if_fail (BANYAN_IS_PAGES (self));

  pages_go_to (self, pages_get_value (self) + by);
}

void
banyan_pages_go_to_end (BanyanPages *self, gboolean last)
{
  g_return_if_fail (BANYAN_IS_PAGES (self));

  pages_go_to (self, last ? pages_get_top (self, self->n) : 0);
}
