/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The window that shows one file: a picture, a text, or else its icon and what is known of it. It knows nothing of who asks: of
 * the files beside this one it has only what it is told to prepare, and for another one it asks by a signal.
 *
 * What is seen of the window is as large as what it shows, 85 % of the screen at most, with another size for each file until the user gives it one, and
 * its middle always at one place (banyan-float.c).
 * What it showed before stays until the next is ready, and goes at once then: nothing moves, and nothing is empty in between. When that
 * takes longer than WAIT_MSEC there is the icon.
 *
 * Pictures are read one at a time (banyan-image.c). When the user goes on meanwhile, the one that is on its way is shown all the
 * same, and then the last one that was asked for: an arrow that is held down shows as many as can be read. The next one,
 * if somebody has named it, is read when there is nothing else to do.
 *
 * The picture that was shown last is kept when the window is closed, as long as the process stays: who opens it again does not wait.
 *
 * Sound and films are played by GTK, in this process (banyan-player.c), from the time on when they are there until another file is asked for.
 * What a name says is one of them is looked into first: it may be a text.
 *
 * A file that is none of these is offered to the preview plugins (banyan-provider.c): one that has pages is shown with them (banyan-pages.c), once the
 * first is there. While an arrow is held down documents pass by faster than they are opened: the one that is on its way is let come for PASS_MSEC and
 * shown, as with pictures, and the one that is wanted by then is next.
 *
 * Signals: "step", with a GtkDirectionType: another file is wanted; "enter": the user goes into the folder that is shown.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-preview-window.h"
#include "banyan-about.h"
#include "banyan-canvas.h"
#include "banyan-float.h"
#include "banyan-image.h"
#include "banyan-open.h"
#include "banyan-pages.h"
#include "banyan-player.h"
#include "banyan-provider.h"
#include "banyan-reader.h"
#include "banyan-text.h"
#include "banyan-words.h"

#include <gdk/wayland/gdkwayland.h>

#include <string.h>

/* Of the screen, or of the room its panels leave, of which the compositor tells before the window is there. */
#define MOST_OF_SCREEN 0.85
#define MOST_OF_ROOM 0.88
/* The compositor puts the window over the one that asked, and as far from there as it needs to have all of it on the screen: so much more is the
 * window than what is ever seen of it, on each side, and so far from the edges that stays. */
#define FROM_EDGE 32
#define LEAST_WIDTH 360
#define LEAST_HEIGHT 220
#define CARD_WIDTH 620
#define CARD_HEIGHT 340
#define ICON 128
/* A name has so much of the bar, or all it needs, before the button beside it says with what a file is opened. */
#define NAME_WIDTH 240
/* An arrow scrolls a text by so many lines. */
#define SCROLL_LINES 3
/* Of a document they are so high. */
#define PAGES_LINE 20
/* A text has lines no longer than one likes to read; a short one has a low window. */
#define TEXT_WIDTH 860
#define TEXT_LINES 60
#define TEXT_PAD 16
/* A document is as wide as a text, and one whose pages are wider than high up to as much. */
#define PAGES_WIDTH 860
#define PAGES_MOST_WIDTH 1280
/* So long after it was begun a document may still come that the user has gone past. */
#define PASS_MSEC 200
/* The number of the page is there for so long after it was scrolled. */
#define NUMBER_MSEC 1100
/* The icon is shown when there was nothing better for so long. */
#define WAIT_MSEC 300
/* And for so long before the window is there: it is not to come with one thing and turn to another. */
#define FIRST_WAIT_MSEC 700
/* The window has kept its size for so long: a picture is made anew for it. */
#define FIT_MSEC 150
/* A picture is made anew where it has fewer pixels than its place, or many more. */
#define NEAR_ENOUGH 0.98
#define FAR_TOO_MANY 1.3

/* A picture that is there or on its way. */
typedef struct
{
  BanyanPreviewWindow *window; /* NULL: nobody wants it any more, and it goes when it is there */
  GFile *file;
  GCancellable *cancellable;
  GdkTexture *texture; /* NULL: not yet, or there is none */
  int width;           /* of the picture itself */
  int height;
  gboolean over;       /* there is no more to come */
  BanyanStamp stamp;   /* of the file before it was read; only of one that is read ahead */
} Load;

/* The picture that is or was shown last, of the file as it was then. */
static struct
{
  GFile *file; /* NULL: there is none */
  BanyanStamp stamp;
  GdkTexture *texture;
  int width; /* of the picture itself */
  int height;
} kept;

struct _BanyanPreviewWindow
{
  GtkApplicationWindow parent_instance;

  GtkWidget *seen_part; /* BanyanFloat */
  GtkWidget *names[2]; /* of the bar, and of the one over a whole screen */
  GtkWidget *openers[2];
  GtkWidget *bar;
  GtkWidget *over; /* GtkRevealer */
  GtkWidget *stack;
  GtkWidget *canvas;
  int picture_width; /* of the picture on it, while that is shown */
  int picture_height;
  GtkWidget *icon;
  GtkWidget *words[5]; /* the name, the type, how much, when, and why there is no more to see */
  GtkWidget *text;     /* the page with a text; NULL until there is one */
  GtkWidget *text_view;
  GtkWidget *text_more;
  int text_height;
  GtkWidget *pages_place; /* the page with a document; NULL until there is one */
  GtkWidget *pages;
  GtkWidget *number;      /* GtkRevealer, over that */
  GtkWidget *number_label;
  guint number_id;        /* until that goes */
  double pages_shape;     /* the first page is so many times as high as wide */
  guint n_pages;
  BanyanProvider *provider; /* of a document that is not shown yet; NULL: none */
  GFile *document;          /* that one; it may be one the user has gone past */
  GCancellable *asks;       /* what is asked of it */
  gint64 begun;
  double shape;             /* as pages_shape, of that one */
  guint pass_id;            /* until one that was gone past goes */
  char *awaited;            /* the type of the file, a document whose turn it is after that; NULL: it is none */
  GtkMediaStream *media;  /* that is shown; NULL: none */
  GFile *media_file;      /* and what it is of */
  GtkMediaStream *coming; /* that is opened; NULL: none */
  GtkWidget *video;       /* the page with a film; NULL until there is one */
  GtkWidget *controls;    /* below the icon of a sound */
  GtkWidget *silents[2];  /* in each bar: that it is not heard */

  GFile *file;     /* that was asked for last */
  BanyanStamp stamp; /* of it, once the disk has answered */
  gboolean may_play; /* its name says so: it is a sound or a film, unless it turns out to be a text */
  gboolean known;  /* what it is, and with what it is opened */
  gboolean opens;  /* that is to be done as soon as it is known */
  gboolean is_folder;
  GAppInfo *program; /* the default for it; NULL: there is none */
  gboolean seen;   /* it is what is shown, or as much of it as there is */
  BanyanAsker *asker;
  guint wait_id;
  Load *load;      /* the one that is read or shown */
  Load *next;      /* the one that may be wanted next */
  gboolean awaits; /* the picture of the file is to be read when the one that is on its way is there */
  GFile *prepare;  /* NULL: nobody knows which will be next */
  guint fit_id;

  GCancellable *cancellable; /* of what is asked about the file beside the asker */
  GdkMonitor *monitor; /* weak; whose room this is: */
  int most_width;  /* of what is seen, in points, and so large is the window; 0: nothing is known of the screen */
  int most_height;
  int room_width;  /* of the window as the compositor has made it; 0: it is not there yet */
  int room_height;
  gboolean filled; /* what is seen has all of the window: the whole screen, or a part of it the compositor gave it */
  int bar_height;
  int width;       /* of what is seen */
  int height;
  gboolean by_user; /* the user has given it another one */
  double pointer_x;
  double pointer_y;
  guint still_id;  /* until the bar over the whole screen goes */
};

enum
{
  STEP,
  ENTER,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanPreviewWindow, banyan_preview_window, GTK_TYPE_APPLICATION_WINDOW)

static void window_read_next (BanyanPreviewWindow *self);
static gboolean window_fit_picture (gpointer data);
static void window_say (BanyanPreviewWindow *self, guint line, const char *text);
static void window_begin_document (BanyanPreviewWindow *self, const char *type);

/* The window at its largest, with what goes beside that. */
static void
window_ask_size (BanyanPreviewWindow *self)
{
  gtk_window_set_default_size (GTK_WINDOW (self), self->most_width + 2 * FROM_EDGE, self->most_height + 2 * FROM_EDGE);
}

/* How large it is */

/* How large it may be, in points. */
static void
window_get_most (BanyanPreviewWindow *self, int *width, int *height)
{
  GdkDisplay *display = gtk_widget_get_display (GTK_WIDGET (self));
  GdkSurface *surface = gtk_native_get_surface (GTK_NATIVE (self));
  GdkMonitor *monitor = surface != NULL && gtk_widget_get_mapped (GTK_WIDGET (self)) ? gdk_display_get_monitor_at_surface (display, surface) : NULL;

  /* On the screen it came to it stays as it is; the user may have taken it to another one. */
  if (monitor != NULL && monitor != self->monitor)
    {
      if (self->monitor != NULL || self->most_width == 0)
        {
          GdkRectangle screen;

          gdk_monitor_get_geometry (monitor, &screen);
          self->most_width = (int) (screen.width * MOST_OF_SCREEN);
          self->most_height = (int) (screen.height * MOST_OF_SCREEN);
          if (!gtk_window_is_fullscreen (GTK_WINDOW (self)))
            window_ask_size (self);
        }
      g_set_weak_pointer (&self->monitor, monitor);
    }
  *width = self->most_width > 0 ? self->most_width : 960;
  *height = self->most_height > 0 ? self->most_height : 640;
}

/* Of the bar, which is there unless what is shown has the whole screen. */
static int
bar_height (BanyanPreviewWindow *self)
{
  if (self->bar_height == 0)
    gtk_widget_measure (self->bar, GTK_ORIENTATION_VERTICAL, -1, &self->bar_height, NULL, NULL, NULL);
  return self->bar_height;
}

/* Before it is known which screen it is, that with the most pixels: so many of them. */
static void
window_guess_most_pixels (BanyanPreviewWindow *self, int *width, int *height)
{
  *width = *height = 1;
  for (guint i = 0; i < g_list_model_get_n_items (gdk_display_get_monitors (gtk_widget_get_display (GTK_WIDGET (self)))); i++)
    {
      g_autoptr (GdkMonitor) monitor = g_list_model_get_item (gdk_display_get_monitors (gtk_widget_get_display (GTK_WIDGET (self))), i);
      double scale = gdk_monitor_get_scale (monitor) * MOST_OF_SCREEN;
      GdkRectangle screen;

      gdk_monitor_get_geometry (monitor, &screen);
      *width = MAX (*width, (int) (screen.width * scale + 0.5));
      *height = MAX (*height, (int) (screen.height * scale - bar_height (self) * gdk_monitor_get_scale (monitor) + 0.5));
    }
}

/* The pixels a point has, there or on the screen the window is on. */
static double
window_get_scale (BanyanPreviewWindow *self)
{
  GListModel *monitors = gdk_display_get_monitors (gtk_widget_get_display (GTK_WIDGET (self)));
  double scale = 1;

  if (gtk_widget_get_mapped (GTK_WIDGET (self)))
    return banyan_canvas_get_scale (BANYAN_CANVAS (self->canvas));
  for (guint i = 0; i < g_list_model_get_n_items (monitors); i++)
    {
      g_autoptr (GdkMonitor) monitor = g_list_model_get_item (monitors, i);

      scale = MAX (scale, gdk_monitor_get_scale (monitor));
    }
  return scale;
}

/* The same in pixels of the screen, or, before it is known which screen, of that with the most of them. */
static void
window_get_most_pixels (BanyanPreviewWindow *self, int *width, int *height)
{
  if (gtk_widget_get_mapped (GTK_WIDGET (self)))
    {
      double scale = banyan_canvas_get_scale (BANYAN_CANVAS (self->canvas));

      if (self->filled || self->by_user)
        {
          *width = gtk_widget_get_width (self->stack);
          *height = gtk_widget_get_height (self->stack);
        }
      else
        {
          window_get_most (self, width, height);
          *height -= bar_height (self);
        }
      *width = (int) (*width * scale + 0.5);
      *height = (int) (*height * scale + 0.5);
      return;
    }
  window_guess_most_pixels (self, width, height);
}

/* What the buttons that open the file say: with what, or where there is little room beside the name only what they do. */
static void
window_name_openers (BanyanPreviewWindow *self)
{
  g_autofree char *with = self->program != NULL ? g_strdup_printf ("Open with %s", g_app_info_get_display_name (self->program)) : NULL;

  for (guint i = 0; i < G_N_ELEMENTS (self->openers); i++)
    {
      GtkWidget *opener = self->openers[i], *items = gtk_widget_get_parent (opener);
      const char *label = with != NULL ? with : "Open";
      int all, name;

      if (with != NULL)
        {
          /* What there is for the two of them. */
          gtk_button_set_label (GTK_BUTTON (opener), with);
          gtk_widget_measure (gtk_widget_get_parent (items), GTK_ORIENTATION_HORIZONTAL, -1, NULL, &all, NULL, NULL);
          gtk_widget_measure (self->names[i], GTK_ORIENTATION_HORIZONTAL, -1, NULL, &name, NULL, NULL);
          if (banyan_float_get_width (BANYAN_FLOAT (self->seen_part)) - (all - name) < MIN (name, NAME_WIDTH))
            label = "Open";
        }
      gtk_button_set_label (GTK_BUTTON (opener), label);
      gtk_widget_set_tooltip_text (opener, label != with ? with : NULL);
    }
  g_debug ("opener says '%s'", gtk_button_get_label (GTK_BUTTON (self->openers[0])));
}

/* As large as a document of N pages wants to be, the first of them SHAPE times as high as wide, where there is so much room at most, without the bar. */
static void
window_get_pages_size (BanyanPreviewWindow *self, double shape, guint n, int most_width, int most_height, int *width, int *height)
{
  int most = shape < 1 ? PAGES_MOST_WIDTH : PAGES_WIDTH, wide, high;

  *width = MIN (most, most_width);
  /* A slide is seen as a whole. */
  if (shape < 1)
    *width = MIN (*width, MAX (PAGES_WIDTH, (int) ((most_height - 2 * BANYAN_PAGES_GAP) / shape) + 2 * BANYAN_PAGES_MARGIN));
  banyan_pages_fit (shape, *width, most_height, FALSE, 1, &wide, &high);
  /* All of a short one. */
  *height = (int) MIN (most_height, n * (high + (double) BANYAN_PAGES_GAP) + BANYAN_PAGES_GAP);
}

/* As large as what is shown, where there is so much room at most. */
static void
window_fit_into (BanyanPreviewWindow *self, int most_width, int most_height)
{
  const char *shown = gtk_stack_get_visible_child_name (GTK_STACK (self->stack));
  int width = CARD_WIDTH, height = CARD_HEIGHT, bar = bar_height (self);

  if (self->by_user || shown == NULL || self->filled)
    return;
  /* A window that was taken to a larger screen may not get what it asks for: GTK keeps to the room of the first one. */
  if (self->room_width > 0)
    {
      most_width = MIN (most_width, self->room_width);
      most_height = MIN (most_height, self->room_height);
    }
  most_height -= bar;
  if (strcmp (shown, "picture") == 0)
    banyan_canvas_fit (self->picture_width, self->picture_height, most_width, most_height, &width, &height);
  else if (strcmp (shown, "video") == 0)
    {
      int wide = gdk_paintable_get_intrinsic_width (GDK_PAINTABLE (self->media)), high = gdk_paintable_get_intrinsic_height (GDK_PAINTABLE (self->media));

      if (wide > 0 && high > 0)
        banyan_canvas_fit (wide, high, most_width, most_height, &width, &height);
    }
  else if (strcmp (shown, "text") == 0)
    {
      width = TEXT_WIDTH;
      height = self->text_height;
    }
  else if (strcmp (shown, "pages") == 0)
    window_get_pages_size (self, self->pages_shape, self->n_pages, most_width, most_height, &width, &height);
  width = CLAMP (MIN (width, most_width), LEAST_WIDTH, MAX (LEAST_WIDTH, most_width));
  height = CLAMP (MIN (height, most_height), LEAST_HEIGHT, MAX (LEAST_HEIGHT, most_height)) + bar;
  if (width == self->width && height == self->height)
    return;
  self->width = width;
  self->height = height;
  g_debug ("window of %d by %d", width, height);
  banyan_float_set_size (BANYAN_FLOAT (self->seen_part), width, height);
  window_name_openers (self);
}

static void
window_fit (BanyanPreviewWindow *self)
{
  int width, height;

  window_get_most (self, &width, &height);
  window_fit_into (self, width, height);
}

/* The window gets its size at this moment: nothing may be asked of it, not even another one. */
static void
seen_part_has_room (BanyanPreviewWindow *self, int width, int height)
{
  double beside, above;

  gtk_native_get_surface_transform (GTK_NATIVE (self), &beside, &above);
  g_debug ("has %d by %d, with %d beside it for the shadow", width, height, (int) beside);
  self->room_width = width;
  self->room_height = height;
  if (self->most_width > 0)
    window_fit_into (self, self->most_width, self->most_height);
  /* Now it is known which screen it is, and for how large a place pictures are to be read. */
  if (self->fit_id == 0)
    self->fit_id = g_timeout_add (FIT_MSEC, window_fit_picture, self);
}

static void
seen_part_dragged (BanyanPreviewWindow *self)
{
  if (!self->by_user)
    g_debug ("window sized by the user");
  self->by_user = TRUE;
  window_name_openers (self);
}

/* Before it is there the compositor tells how much room there is on its screen. GTK has reckoned without that by now, and does so once
 * more with the size that follows from it. */
static void
window_compute_size (GdkToplevel *toplevel, GdkToplevelSize *size, gpointer data)
{
  BanyanPreviewWindow *self = data;
  int width, height;

  if (self->most_width > 0)
    return;
  gdk_toplevel_size_get_bounds (size, &width, &height);
  /* One that says nothing gives a number beyond any screen. */
  if (width < 1 || height < 1 || width > G_MAXINT16 || height > G_MAXINT16)
    return;
  self->most_width = (int) (width * MOST_OF_SCREEN);
  self->most_height = (int) (height * MOST_OF_ROOM);
  g_debug ("room for %d by %d", self->most_width, self->most_height);
  window_ask_size (self);
  window_fit (self);
  g_signal_emit_by_name (toplevel, "compute-size", size);
}

/* Pictures */

static void
load_free (Load *load)
{
  g_object_unref (load->file);
  g_object_unref (load->cancellable);
  g_clear_object (&load->texture);
  g_free (load);
}

/* Nobody wants it any more. */
static void
load_drop (Load *load)
{
  if (load->over)
    {
      load_free (load);
      return;
    }
  load->window = NULL;
  g_cancellable_cancel (load->cancellable);
}

static void window_load_over (BanyanPreviewWindow *self, Load *load);

static void
load_came (GObject *source, GAsyncResult *result, gpointer data)
{
  Load *load = data;
  g_autoptr (GError) error = NULL;

  load->texture = banyan_image_load_finish (result, &load->width, &load->height, &error);
  load->over = TRUE;
  if (load->window == NULL)
    {
      load_free (load);
      return;
    }
  if (error != NULL)
    g_debug ("no picture: %s", error->message);
  window_load_over (load->window, load);
}

static void
load_begin (Load *load)
{
  int width, height;
  g_autofree char *name = g_file_get_basename (load->file);

  window_get_most_pixels (load->window, &width, &height);
  g_debug ("reads '%s' for %d by %d", name, width, height);
  banyan_image_load (load->file, width, height, load->cancellable, load_came, load);
}

static Load *
load_new (BanyanPreviewWindow *self, GFile *file)
{
  Load *load = g_new0 (Load, 1);

  load->window = self;
  load->file = g_object_ref (file);
  load->cancellable = g_cancellable_new ();
  load->stamp.modified = -1;
  return load;
}

static Load *
load_now (BanyanPreviewWindow *self, GFile *file)
{
  Load *load = load_new (self, file);

  load_begin (load);
  return load;
}

static void
load_dated (GObject *source, GAsyncResult *result, gpointer data)
{
  Load *load = data;
  g_autoptr (GFileInfo) info = g_file_query_info_finish (G_FILE (source), result, NULL);
  BanyanDetails details = { 0 };

  if (load->window == NULL)
    {
      load_free (load);
      return;
    }
  if (info != NULL && banyan_details_from_info (&details, info))
    {
      load->stamp = banyan_details_get_stamp (&details);
      g_clear_object (&details.icon);
    }
  load_begin (load);
}

/* Before it is wanted: until then the file may be written anew. */
static Load *
load_ahead (BanyanPreviewWindow *self, GFile *file)
{
  Load *load = load_new (self, file);

  g_file_query_info_async (file, BANYAN_DETAILS, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT, load->cancellable, load_dated, load);
  return load;
}

/* What is shown */

static void
window_say_name (BanyanPreviewWindow *self, GFile *file)
{
  g_autofree char *name = g_file_get_basename (file);
  g_autofree char *display_name = name != NULL ? g_filename_display_name (name) : g_file_get_uri (file);
  g_autofree char *words = banyan_words_in_one (display_name);

  gtk_window_set_title (GTK_WINDOW (self), words);
  for (guint i = 0; i < G_N_ELEMENTS (self->names); i++)
    gtk_label_set_label (GTK_LABEL (self->names[i]), words);
  gtk_label_set_label (GTK_LABEL (self->words[0]), words);
}

/* Of what is not seen any more nothing is kept. */
static void
window_forget_text (BanyanPreviewWindow *self)
{
  if (self->text == NULL)
    return;
  gtk_stack_remove (GTK_STACK (self->stack), self->text);
  self->text = self->text_view = self->text_more = NULL;
}

/* GTK may hold them for a while, and what they say then is of no document that is seen. */
static void
window_leave_pages (BanyanPreviewWindow *self)
{
  if (self->pages == NULL)
    return;
  g_signal_handlers_disconnect_by_data (gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (self->pages)), self);
  g_signal_handlers_disconnect_by_data (self->pages, self);
}

static void
window_forget_pages (BanyanPreviewWindow *self)
{
  if (self->pages_place == NULL)
    return;
  window_leave_pages (self);
  g_clear_handle_id (&self->number_id, g_source_remove);
  gtk_stack_remove (GTK_STACK (self->stack), self->pages_place);
  self->pages_place = self->pages = self->number = self->number_label = NULL;
  g_debug ("pages gone");
}

/* The document that was to be shown is not wanted any more. */
static void
window_drop_provider (BanyanPreviewWindow *self)
{
  g_clear_handle_id (&self->pass_id, g_source_remove);
  if (self->asks != NULL)
    g_cancellable_cancel (self->asks);
  g_clear_object (&self->asks);
  if (self->provider != NULL)
    banyan_provider_close (self->provider);
  g_clear_object (&self->provider);
  g_clear_object (&self->document);
}

/* The one that was on its way is there, or is not to come. */
static void
window_next_document (BanyanPreviewWindow *self)
{
  g_autofree char *type = g_steal_pointer (&self->awaited);

  window_drop_provider (self);
  if (type != NULL)
    window_begin_document (self, type);
}

static gboolean
window_has_passed (gpointer data)
{
  BanyanPreviewWindow *self = data;

  self->pass_id = 0;
  window_next_document (self);
  return G_SOURCE_REMOVE;
}

/* The user goes on to FILE. */
static void
window_pass_document (BanyanPreviewWindow *self, GFile *file)
{
  gint64 left = self->begun / 1000 + PASS_MSEC - g_get_monotonic_time () / 1000;

  g_clear_pointer (&self->awaited, g_free);
  if (self->provider == NULL || self->pass_id != 0)
    return;
  if (left <= 0 || g_file_equal (self->document, file))
    window_drop_provider (self);
  else
    self->pass_id = g_timeout_add ((guint) left, window_has_passed, self);
}

static void
media_drop (BanyanPreviewWindow *self, GtkMediaStream **media)
{
  if (*media == NULL)
    return;
  g_signal_handlers_disconnect_by_data (*media, self);
  gtk_media_stream_pause (*media);
  /* It lets go of the file and of all that plays it. */
  gtk_media_file_clear (GTK_MEDIA_FILE (*media));
  g_clear_object (media);
}

/* Whether what plays is heard. */
static void
window_say_silent (gpointer data)
{
  BanyanPreviewWindow *self = data;
  gboolean silent = self->media != NULL && banyan_player_is_silent ();

  if (gtk_widget_get_visible (self->silents[0]) == silent)
    return;
  for (guint i = 0; i < G_N_ELEMENTS (self->silents); i++)
    gtk_widget_set_visible (self->silents[i], silent);
  g_debug ("%s", silent ? "says there is no sound" : "says no more of the sound");
  window_name_openers (self);
}

static void
window_forget_media (BanyanPreviewWindow *self)
{
  if (self->media != NULL)
    g_debug ("plays no more");
  gtk_media_controls_set_media_stream (GTK_MEDIA_CONTROLS (self->controls), NULL);
  gtk_widget_set_visible (self->controls, FALSE);
  if (self->video != NULL)
    gtk_stack_remove (GTK_STACK (self->stack), self->video);
  self->video = NULL;
  media_drop (self, &self->media);
  window_say_silent (self);
}

static void
keep (GFile *file, BanyanStamp stamp, const Load *load)
{
  g_set_object (&kept.file, file);
  kept.stamp = stamp;
  if (load != NULL)
    g_object_ref (load->texture);
  g_clear_object (&kept.texture);
  kept.texture = load != NULL ? load->texture : NULL;
  kept.width = load != NULL ? load->width : 0;
  kept.height = load != NULL ? load->height : 0;
}

/* KIND of what is shown now, all of it at once. */
static void
window_turn_to (BanyanPreviewWindow *self, const char *kind, GFile *file)
{
  window_say_name (self, file);
  gtk_stack_set_visible_child_name (GTK_STACK (self->stack), kind);
  g_debug ("%s of '%s'", kind, gtk_window_get_title (GTK_WINDOW (self)));
  if (strcmp (kind, "picture") != 0)
    {
      banyan_canvas_set (BANYAN_CANVAS (self->canvas), NULL, 0, 0);
      keep (NULL, (BanyanStamp) { 0 }, NULL);
    }
  if (strcmp (kind, "text") != 0)
    window_forget_text (self);
  if (strcmp (kind, "pages") != 0)
    window_forget_pages (self);
  if (self->media != NULL && !g_file_equal (file, self->media_file))
    window_forget_media (self);
  window_fit (self);
  window_name_openers (self);
  if (!gtk_widget_get_visible (GTK_WIDGET (self)))
    gtk_window_present (GTK_WINDOW (self));
}

static gboolean
window_waited (gpointer data)
{
  BanyanPreviewWindow *self = data;

  self->wait_id = 0;
  /* What is on its way takes its place later. */
  window_turn_to (self, "card", self->file);
  return G_SOURCE_REMOVE;
}

/* From now on for WAIT_MSEC. */
static void
window_wait (BanyanPreviewWindow *self)
{
  g_clear_handle_id (&self->wait_id, g_source_remove);
  self->wait_id = g_timeout_add (gtk_widget_get_mapped (GTK_WIDGET (self)) ? WAIT_MSEC : FIRST_WAIT_MSEC, window_waited, self);
}

static void
window_seen (BanyanPreviewWindow *self)
{
  self->seen = TRUE;
  g_clear_handle_id (&self->wait_id, g_source_remove);
}

static void
window_show_card (BanyanPreviewWindow *self)
{
  window_seen (self);
  window_turn_to (self, "card", self->file);
}

static void
window_show_picture (BanyanPreviewWindow *self, Load *load)
{
  if (g_file_equal (load->file, self->file))
    {
      window_seen (self);
      keep (load->file, self->stamp, load);
    }
  else
    window_wait (self);
  banyan_canvas_set (BANYAN_CANVAS (self->canvas), load->texture, load->width, load->height);
  self->picture_width = load->width;
  self->picture_height = load->height;
  g_debug ("picture has %d by %d of %d by %d", gdk_texture_get_width (load->texture), gdk_texture_get_height (load->texture), load->width, load->height);
  window_turn_to (self, "picture", load->file);
}

/* Sound and films */

static void
media_changed (BanyanPreviewWindow *self)
{
  const GError *error = gtk_media_stream_get_error (self->coming);

  if (error != NULL)
    {
      g_debug ("cannot be played: %s", error->message);
      media_drop (self, &self->coming);
      window_forget_media (self);
      window_show_card (self);
      window_read_next (self);
      return;
    }
  if (!gtk_media_stream_is_prepared (self->coming))
    return;
  window_forget_media (self);
  self->media = g_steal_pointer (&self->coming);
  g_set_object (&self->media_file, self->file);
  g_signal_handlers_disconnect_by_data (self->media, self);
  g_debug ("plays %s%s", gtk_media_stream_has_video (self->media) ? "a film" : "a sound", gtk_media_stream_has_audio (self->media) ? "" : " without sound");
  window_seen (self);
  if (gtk_media_stream_has_video (self->media))
    {
      self->video = gtk_video_new_for_media_stream (self->media);
      gtk_stack_add_named (GTK_STACK (self->stack), self->video, "video");
      window_turn_to (self, "video", self->file);
    }
  else
    {
      gtk_media_controls_set_media_stream (GTK_MEDIA_CONTROLS (self->controls), self->media);
      gtk_widget_set_visible (self->controls, TRUE);
      window_turn_to (self, "card", self->file);
    }
  gtk_media_stream_play (self->media);
  window_say_silent (self);
  window_read_next (self);
}

static void
window_play (BanyanPreviewWindow *self)
{
  self->coming = banyan_player_new ();
  g_signal_connect_swapped (self->coming, "notify::prepared", G_CALLBACK (media_changed), self);
  g_signal_connect_swapped (self->coming, "notify::error", G_CALLBACK (media_changed), self);
  gtk_media_file_set_file (GTK_MEDIA_FILE (self->coming), self->file);
}

static gboolean
window_pause (GtkWidget *widget, GVariant *args, gpointer data)
{
  BanyanPreviewWindow *self = BANYAN_PREVIEW_WINDOW (widget);

  if (self->media == NULL)
    return GDK_EVENT_PROPAGATE;
  gtk_media_stream_set_playing (self->media, !gtk_media_stream_get_playing (self->media));
  g_debug ("%s", gtk_media_stream_get_playing (self->media) ? "goes on" : "paused");
  return GDK_EVENT_STOP;
}

/* Texts */

static GtkWidget *
text_new (BanyanPreviewWindow *self)
{
  GtkWidget *page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0), *scrolled = gtk_scrolled_window_new ();
  GtkWidget *view = self->text_view = gtk_text_view_new ();

  gtk_text_view_set_editable (GTK_TEXT_VIEW (view), FALSE);
  gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (view), FALSE);
  gtk_text_view_set_monospace (GTK_TEXT_VIEW (view), TRUE);
  gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (view), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_left_margin (GTK_TEXT_VIEW (view), TEXT_PAD);
  gtk_text_view_set_right_margin (GTK_TEXT_VIEW (view), TEXT_PAD);
  gtk_text_view_set_top_margin (GTK_TEXT_VIEW (view), TEXT_PAD);
  gtk_text_view_set_bottom_margin (GTK_TEXT_VIEW (view), TEXT_PAD);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), view);
  gtk_widget_set_vexpand (scrolled, TRUE);
  self->text_more = gtk_label_new (NULL);
  gtk_widget_add_css_class (self->text_more, "more");
  gtk_box_append (GTK_BOX (page), scrolled);
  gtk_box_append (GTK_BOX (page), self->text_more);
  return page;
}

/* What the page needs for so many LINES, if none of them is longer than it is wide. */
static int
height_of_lines (BanyanPreviewWindow *self, int lines)
{
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (self->text_view, "X");
  int height;

  pango_layout_get_pixel_size (layout, NULL, &height);
  return MIN (lines, TEXT_LINES) * height + 2 * TEXT_PAD;
}

static void
text_came (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanPreviewWindow *self = data;
  g_autoptr (GError) error = NULL;
  gsize length;
  gboolean more, cut;
  g_autofree char *text = banyan_text_load_finish (result, &length, &more, &cut, &error);
  GtkTextBuffer *buffer;
  GtkWidget *before;

  /* The window may be gone then. */
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  before = self->text;
  if (text == NULL && self->may_play)
    {
      window_play (self);
      return;
    }
  if (text == NULL)
    {
      g_debug ("no text: %s", error->message);
      window_show_card (self);
      window_read_next (self);
      return;
    }
  /* One text after another: each has a page of its own, or the new one would be scrolled as far as the old. */
  self->text = text_new (self);
  gtk_stack_add_child (GTK_STACK (self->stack), self->text);
  if (before != NULL)
    gtk_stack_remove (GTK_STACK (self->stack), before);
  gtk_stack_page_set_name (gtk_stack_get_page (GTK_STACK (self->stack), self->text), "text");
  buffer = gtk_text_view_get_buffer (GTK_TEXT_VIEW (self->text_view));
  gtk_text_buffer_set_enable_undo (buffer, FALSE);
  gtk_text_buffer_set_text (buffer, text, (int) length);
  gtk_widget_set_visible (self->text_more, more || cut);
  if (more || cut)
    {
      g_autofree char *most = g_format_size_full (BANYAN_TEXT_MOST_BYTES, G_FORMAT_SIZE_IEC_UNITS);
      g_autofree char *of_line = g_format_size_full (BANYAN_TEXT_MOST_OF_LINE, G_FORMAT_SIZE_IEC_UNITS);
      g_autofree char *words = more && cut ? g_strdup_printf ("The first %s of the text, and of each line the first %s", most, of_line)
                               : more      ? g_strdup_printf ("The first %s of the text", most)
                                           : g_strdup_printf ("The first %s of each line", of_line);

      gtk_label_set_label (GTK_LABEL (self->text_more), words);
    }
  self->text_height = height_of_lines (self, gtk_text_buffer_get_line_count (buffer));
  g_debug ("%d lines%s%s", gtk_text_buffer_get_line_count (buffer), more ? ", and there are more" : "", cut ? ", some of them cut" : "");
  window_seen (self);
  window_turn_to (self, "text", self->file);
  window_read_next (self);
}

/* Documents */

static gboolean
number_rests (gpointer data)
{
  BanyanPreviewWindow *self = data;

  self->number_id = 0;
  gtk_revealer_set_reveal_child (GTK_REVEALER (self->number), FALSE);
  return G_SOURCE_REMOVE;
}

/* Which page it is, for a while. */
static void
window_tell_page (BanyanPreviewWindow *self)
{
  g_autofree char *words = NULL;

  if (self->n_pages < 2)
    return;
  words = g_strdup_printf ("%u / %u", banyan_pages_get_page (BANYAN_PAGES (self->pages)) + 1, self->n_pages);
  gtk_label_set_label (GTK_LABEL (self->number_label), words);
  gtk_revealer_set_reveal_child (GTK_REVEALER (self->number), TRUE);
  g_clear_handle_id (&self->number_id, g_source_remove);
  self->number_id = g_timeout_add (NUMBER_MSEC, number_rests, self);
}

/* The plugin cannot go on. */
static void
pages_gone (BanyanPreviewWindow *self)
{
  g_debug ("no more pages");
  /* The next file may be on its way already, and takes their place. */
  if (self->seen)
    window_show_card (self);
}

/* FIRST: the picture of the first page; NULL: that one cannot be shown. */
static void
window_show_pages (BanyanPreviewWindow *self, GdkTexture *first)
{
  gboolean passes = self->pass_id != 0;
  GtkWidget *scrolled = gtk_scrolled_window_new (), *before = self->pages_place;
  GtkAdjustment *scroll;

  g_clear_handle_id (&self->number_id, g_source_remove);
  window_leave_pages (self);
  self->pages = banyan_pages_new (self->provider);
  self->n_pages = banyan_provider_get_n_pages (self->provider);
  self->pages_shape = self->shape;
  /* It is the pages that close it now. */
  g_clear_object (&self->provider);
  if (first != NULL)
    banyan_pages_put (BANYAN_PAGES (self->pages), 0, first);
  else
    banyan_pages_put_bad (BANYAN_PAGES (self->pages), 0);
  banyan_pages_set_whole (BANYAN_PAGES (self->pages), gtk_window_is_fullscreen (GTK_WINDOW (self)));
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), self->pages);
  self->number_label = gtk_label_new (NULL);
  gtk_widget_add_css_class (self->number_label, "number");
  self->number = gtk_revealer_new ();
  gtk_revealer_set_transition_type (GTK_REVEALER (self->number), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
  gtk_revealer_set_child (GTK_REVEALER (self->number), self->number_label);
  gtk_widget_set_halign (self->number, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (self->number, GTK_ALIGN_END);
  gtk_widget_set_can_target (self->number, FALSE);
  self->pages_place = gtk_overlay_new ();
  gtk_overlay_set_child (GTK_OVERLAY (self->pages_place), scrolled);
  gtk_overlay_add_overlay (GTK_OVERLAY (self->pages_place), self->number);
  scroll = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled));
  g_signal_connect_object (scroll, "value-changed", G_CALLBACK (window_tell_page), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->pages, "page", G_CALLBACK (window_tell_page), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->pages, "gone", G_CALLBACK (pages_gone), self, G_CONNECT_SWAPPED);
  /* One document after another, as with texts. */
  gtk_stack_add_child (GTK_STACK (self->stack), self->pages_place);
  if (before != NULL)
    gtk_stack_remove (GTK_STACK (self->stack), before);
  gtk_stack_page_set_name (gtk_stack_get_page (GTK_STACK (self->stack), self->pages_place), "pages");
  if (passes)
    window_wait (self);
  else
    window_seen (self);
  window_turn_to (self, "pages", self->document);
  window_tell_page (self);
  window_next_document (self);
  if (!passes)
    window_read_next (self);
}

/* It is no document, or none for us; WHY (NULL): what is to be said of it. */
static void
window_no_pages (BanyanPreviewWindow *self, const char *why)
{
  if (self->pass_id != 0)
    {
      window_next_document (self);
      return;
    }
  window_drop_provider (self);
  if (why != NULL)
    g_debug ("says '%s'", why);
  window_say (self, 4, why);
  window_show_card (self);
  window_read_next (self);
}

static void
first_page_came (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanPreviewWindow *self = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (BanyanPage) page = banyan_provider_render_finish (BANYAN_PROVIDER (source), result, &error);
  g_autoptr (GdkTexture) texture = page != NULL ? banyan_pages_texture_new (page) : NULL;

  /* The window may be gone then, or has another file. */
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  if (error != NULL)
    g_debug ("no first page: %s", error->message);
  /* The others may be good. */
  if (g_error_matches (error, BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_GONE) || (error != NULL && banyan_provider_get_n_pages (self->provider) == 1))
    window_no_pages (self, NULL);
  /* What came after it is there already. */
  else if (self->pass_id != 0 && self->seen)
    window_drop_provider (self);
  else
    window_show_pages (self, texture);
}

static void
first_size_came (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanPreviewWindow *self = data;
  g_autoptr (GError) error = NULL;
  double width, height, scale;
  int wide, high;

  banyan_provider_ask_sizes_finish (BANYAN_PROVIDER (source), result, &error);
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  if (error != NULL)
    {
      g_debug ("no pages: %s", error->message);
      window_no_pages (self, NULL);
      return;
    }
  scale = window_get_scale (self);
  banyan_provider_get_size (self->provider, 0, &width, &height);
  self->shape = height / width;
  /* As large as it will be seen, so that it is drawn once. */
  if (gtk_widget_get_mapped (GTK_WIDGET (self)) && (self->filled || self->by_user))
    {
      wide = gtk_widget_get_width (self->stack);
      high = gtk_widget_get_height (self->stack);
    }
  else
    {
      if (gtk_widget_get_mapped (GTK_WIDGET (self)))
        window_get_most (self, &wide, &high);
      else
        {
          window_guess_most_pixels (self, &wide, &high);
          wide = (int) (wide / scale);
          high = (int) (high / scale) + bar_height (self);
        }
      window_get_pages_size (self, self->shape, banyan_provider_get_n_pages (self->provider), wide, high - bar_height (self), &wide, &high);
    }
  banyan_pages_fit (self->shape, wide, high, gtk_window_is_fullscreen (GTK_WINDOW (self)), scale, &wide, &high);
  banyan_provider_render (self->provider, 0, wide, high, self->asks, first_page_came, self);
}

static void
document_opened (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanPreviewWindow *self = data;
  g_autoptr (GError) error = NULL;

  banyan_provider_open_finish (BANYAN_PROVIDER (source), result, &error);
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  if (error != NULL)
    {
      g_debug ("no pages: %s", error->message);
      window_no_pages (self, NULL);
    }
  else if (banyan_provider_is_locked (self->provider))
    window_no_pages (self, "This document has a password");
  else
    banyan_provider_ask_sizes (self->provider, 0, self->asks, first_size_came, self);
}

static void
window_begin_document (BanyanPreviewWindow *self, const char *type)
{
  self->provider = banyan_provider_new (self->file, type);
  self->document = g_object_ref (self->file);
  self->asks = g_cancellable_new ();
  self->begun = g_get_monotonic_time ();
  banyan_provider_open (self->provider, self->asks, document_opened, self);
}

/* The file is of TYPE, which nothing of our own shows. */
static void
window_open_document (BanyanPreviewWindow *self, const char *type)
{
  if (self->provider != NULL)
    self->awaited = g_strdup (type);
  else
    window_begin_document (self, type);
}

/* By a key: PAGES down, or less than 0: up; END: as far as it goes. */
static gboolean
window_scroll (BanyanPreviewWindow *self, int pages, gboolean end)
{
  GtkAdjustment *scroll;
  double page;

  if (self->pages != NULL)
    {
      if (end)
        banyan_pages_go_to_end (BANYAN_PAGES (self->pages), pages > 0);
      else
        banyan_pages_turn (BANYAN_PAGES (self->pages), pages);
      return GDK_EVENT_STOP;
    }
  if (self->text == NULL || gtk_stack_get_visible_child (GTK_STACK (self->stack)) != self->text)
    return GDK_EVENT_PROPAGATE;
  scroll = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (self->text_view));
  /* A line or two are seen again. */
  page = gtk_adjustment_get_page_size (scroll) - 2 * TEXT_PAD;
  gtk_adjustment_set_value (scroll, end ? (pages < 0 ? 0 : gtk_adjustment_get_upper (scroll)) : gtk_adjustment_get_value (scroll) + pages * page);
  g_debug ("scrolled to %d", (int) gtk_adjustment_get_value (scroll));
  return GDK_EVENT_STOP;
}

/* An arrow is for the text, whether there is more of it or not. */
static gboolean
window_scroll_lines (BanyanPreviewWindow *self, int lines)
{
  GtkAdjustment *scroll;

  if (self->pages != NULL)
    {
      banyan_pages_scroll (BANYAN_PAGES (self->pages), lines * PAGES_LINE);
      return GDK_EVENT_STOP;
    }
  if (self->text == NULL || gtk_stack_get_visible_child (GTK_STACK (self->stack)) != self->text)
    return GDK_EVENT_PROPAGATE;
  scroll = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (self->text_view));
  gtk_adjustment_set_value (scroll, gtk_adjustment_get_value (scroll) + lines * (height_of_lines (self, 1) - 2 * TEXT_PAD));
  g_debug ("scrolled to %d", (int) gtk_adjustment_get_value (scroll));
  return GDK_EVENT_STOP;
}

/* The picture of the file is to be read now. */
static void
window_load (BanyanPreviewWindow *self)
{
  self->awaits = FALSE;
  if (self->next != NULL && g_file_equal (self->next->file, self->file) && banyan_stamp_equal (self->next->stamp, self->stamp))
    {
      Load *ready = g_steal_pointer (&self->next);

      g_clear_pointer (&self->load, load_drop);
      self->load = ready;
      if (ready->over)
        window_load_over (self, ready);
      return;
    }
  /* It would only hold up this one. */
  g_clear_pointer (&self->next, load_drop);
  if (kept.file != NULL && g_file_equal (kept.file, self->file) && banyan_stamp_equal (kept.stamp, self->stamp))
    {
      Load *load = load_new (self, self->file);

      load->texture = g_object_ref (kept.texture);
      load->width = kept.width;
      load->height = kept.height;
      load->over = TRUE;
      g_debug ("has it still");
      g_clear_pointer (&self->load, load_drop);
      self->load = load;
      window_load_over (self, load);
      return;
    }
  if (self->load != NULL && !self->load->over)
    {
      self->awaits = TRUE;
      return;
    }
  g_clear_pointer (&self->load, load_drop);
  self->load = load_now (self, self->file);
}

static void
window_load_over (BanyanPreviewWindow *self, Load *load)
{
  if (load == self->next)
    {
      if (load->texture != NULL)
        g_debug ("has the next one ready");
      return;
    }
  if (load->texture != NULL)
    window_show_picture (self, load);
  if (self->awaits)
    {
      window_load (self);
      return;
    }
  if (load->texture == NULL)
    {
      g_clear_pointer (&self->load, load_drop);
      window_show_card (self);
    }
  window_read_next (self);
}

/* The one that is likely to be next, once there is nothing else to be read, and the window has its size. */
static void
window_read_next (BanyanPreviewWindow *self)
{
  if (self->prepare == NULL || !self->seen || self->room_width == 0 || (self->load != NULL && !self->load->over) || g_file_equal (self->prepare, self->file)
      || (self->next != NULL && g_file_equal (self->next->file, self->prepare)))
    return;
  g_clear_pointer (&self->next, load_drop);
  self->next = load_ahead (self, self->prepare);
}

/* FILE will probably be shown next; NULL: nobody knows. */
void
banyan_preview_window_prepare (BanyanPreviewWindow *self, GFile *file)
{
  g_return_if_fail (BANYAN_IS_PREVIEW_WINDOW (self));

  g_set_object (&self->prepare, file);
  if (self->next != NULL && (file == NULL || !g_file_equal (file, self->next->file)))
    g_clear_pointer (&self->next, load_drop);
  window_read_next (self);
}

/* The picture is made anew for a place that has another size. */
static gboolean
window_fit_picture (gpointer data)
{
  BanyanPreviewWindow *self = data;
  Load *load = self->load;
  int width, height;
  double scale = banyan_canvas_get_scale (BANYAN_CANVAS (self->canvas)), has;

  self->fit_id = 0;
  if (load == NULL || !load->over || load->texture == NULL || !self->seen)
    {
      window_read_next (self);
      return G_SOURCE_REMOVE;
    }
  banyan_canvas_fit (load->width, load->height, gtk_widget_get_width (self->canvas), gtk_widget_get_height (self->canvas), &width, &height);
  has = gdk_texture_get_width (load->texture) / (width * scale);
  if ((has < NEAR_ENOUGH && gdk_texture_get_width (load->texture) < load->width) || has > FAR_TOO_MANY)
    {
      /* That one stays on the canvas until this has come. */
      self->load = load_now (self, load->file);
      load_drop (load);
      /* So is the next one. */
      g_clear_pointer (&self->next, load_drop);
    }
  window_read_next (self);
  return G_SOURCE_REMOVE;
}

static void
canvas_resized (BanyanPreviewWindow *self)
{
  if (self->load == NULL)
    return;
  g_clear_handle_id (&self->fit_id, g_source_remove);
  self->fit_id = g_timeout_add (FIT_MSEC, window_fit_picture, self);
}

/* The file */

static void
window_say (BanyanPreviewWindow *self, guint line, const char *text)
{
  gtk_label_set_label (GTK_LABEL (self->words[line]), text != NULL ? text : "");
  gtk_widget_set_visible (self->words[line], text != NULL);
}

static void window_open (BanyanPreviewWindow *self);

static void
window_known (BanyanPreviewWindow *self)
{
  self->known = TRUE;
  if (self->opens)
    window_open (self);
}

static void
opener_came (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GAppInfo) program = g_file_query_default_handler_finish (G_FILE (source), result, &error);
  BanyanPreviewWindow *self = data;

  /* The window may be gone then. */
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  g_set_object (&self->program, program);
  for (guint i = 0; i < G_N_ELEMENTS (self->openers); i++)
    gtk_widget_set_visible (self->openers[i], program != NULL);
  window_name_openers (self);
  window_known (self);
}

/* The disk has answered. */
static void
window_told (const BanyanAbout *about, gpointer data)
{
  BanyanPreviewWindow *self = data;
  gboolean known = about->error == NULL && !about->is_broken;
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autofree char *much = NULL, *when = NULL, *name = g_file_get_basename (self->file);
  const char *type = "";

  self->is_folder = known && about->is_folder;
  self->stamp = banyan_details_get_stamp (&about->details);
  if (known && about->is_folder)
    much = about->more_inside ? g_strdup_printf ("more than %u items", about->n_inside)
                              : g_strdup_printf ("%u item%s", about->n_inside, about->n_inside == 1 ? "" : "s");
  else if (known)
    much = g_format_size ((guint64) about->details.size);
  if (known)
    when = banyan_words_for_time (about->details.modified, now);
  window_say (self, 1, about->error != NULL ? about->error->message : about->is_broken ? "Broken link" : about->details.type);
  window_say (self, 2, much);
  window_say (self, 3, when);
  window_say (self, 4, NULL);
  if (about->details.icon != NULL)
    gtk_image_set_from_gicon (GTK_IMAGE (self->icon), about->details.icon);
  else
    gtk_image_set_from_icon_name (GTK_IMAGE (self->icon), "text-x-generic");
  if (known && about->is_folder)
    {
      for (guint i = 0; i < G_N_ELEMENTS (self->openers); i++)
        gtk_widget_set_visible (self->openers[i], TRUE);
      window_name_openers (self);
    }
  else if (known)
    g_file_query_default_handler_async (self->file, G_PRIORITY_DEFAULT, self->cancellable, opener_came, self);
  else
    for (guint i = 0; i < G_N_ELEMENTS (self->openers); i++)
      gtk_widget_set_visible (self->openers[i], FALSE);

  if (known && !about->is_folder && about->details.size > 0 && name != NULL)
    type = banyan_type_of_name (name, BANYAN_KIND_FILE);
  self->may_play = g_str_has_prefix (type, "video/") || g_str_has_prefix (type, "audio/");
  if (g_str_has_prefix (type, "image/"))
    window_load (self);
  else
    {
      self->awaits = FALSE;
      g_clear_pointer (&self->load, load_drop);
      if (self->may_play || about->text != NULL)
        banyan_text_load (self->file, self->cancellable, text_came, self);
      else if (known && !about->is_folder && about->details.size > 0)
        window_open_document (self, type);
      else
        {
          window_show_card (self);
          window_read_next (self);
        }
    }
  /* The program that opens a file has still to be found. */
  if (!known || about->is_folder)
    window_known (self);
}

GFile *
banyan_preview_window_get_file (BanyanPreviewWindow *self)
{
  g_return_val_if_fail (BANYAN_IS_PREVIEW_WINDOW (self), NULL);

  return self->file;
}

void
banyan_preview_window_show (BanyanPreviewWindow *self, GFile *file)
{
  g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);

  g_return_if_fail (BANYAN_IS_PREVIEW_WINDOW (self) && G_IS_FILE (file));

  if (self->file != NULL && g_file_equal (self->file, file))
    return;
  g_set_object (&self->file, file);
  g_clear_object (&self->program);
  self->seen = self->known = self->opens = FALSE;
  /* Nobody listens to it any more; the film stands still until there is something else. */
  media_drop (self, &self->coming);
  window_pass_document (self, file);
  if (self->media != NULL)
    gtk_media_stream_pause (self->media);
  g_cancellable_cancel (self->cancellable);
  g_object_unref (self->cancellable);
  self->cancellable = g_cancellable_new ();
  g_clear_handle_id (&self->fit_id, g_source_remove);
  /* The one after it is another one now. */
  g_clear_object (&self->prepare);
  g_ptr_array_add (files, g_object_ref (file));
  banyan_asker_ask (self->asker, files, FALSE);
  if (self->wait_id == 0)
    window_wait (self);
}

/* It is over the window of whoever asked, of which HANDLE tells the compositor. */
void
banyan_preview_window_set_parent_handle (BanyanPreviewWindow *self, const char *handle)
{
  GdkSurface *surface;

  g_return_if_fail (BANYAN_IS_PREVIEW_WINDOW (self) && handle != NULL);

  gtk_widget_realize (GTK_WIDGET (self));
  surface = gtk_native_get_surface (GTK_NATIVE (self));
  if (GDK_IS_WAYLAND_TOPLEVEL (surface) && g_str_has_prefix (handle, "wayland:"))
    gdk_wayland_toplevel_set_transient_for_exported (GDK_TOPLEVEL (surface), handle + strlen ("wayland:"));
}

/* What the user does */

static void
file_opened (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GApplication) application = data;
  g_autoptr (GError) error = NULL;

  if (!banyan_open_finish (result, &error))
    g_debug ("not opened: %s", error->message);
  g_application_release (application);
}

static void
window_open (BanyanPreviewWindow *self)
{
  GApplication *application = G_APPLICATION (gtk_window_get_application (GTK_WINDOW (self)));

  if (self->file == NULL)
    return;
  if (!self->known)
    {
      self->opens = TRUE;
      return;
    }
  if (self->is_folder)
    {
      g_signal_emit (self, signals[ENTER], 0);
      gtk_window_close (GTK_WINDOW (self));
      return;
    }
  if (self->program == NULL)
    return;
  g_application_hold (application);
  banyan_open_with (GTK_WIDGET (self), self->file, self->program, file_opened, g_object_ref (application));
  gtk_window_close (GTK_WINDOW (self));
}

static void
window_flip_whole (BanyanPreviewWindow *self)
{
  if (gtk_window_is_fullscreen (GTK_WINDOW (self)))
    gtk_window_unfullscreen (GTK_WINDOW (self));
  else
    gtk_window_fullscreen (GTK_WINDOW (self));
}

static gboolean
window_flip_whole_by_key (GtkWidget *widget, GVariant *args, gpointer data)
{
  window_flip_whole (BANYAN_PREVIEW_WINDOW (widget));
  return GDK_EVENT_STOP;
}

/* The compositor gives the window its place, and all of that is of what is seen: the whole screen, by a double click on the bar all but its panels,
 * or a half of that. */
static void
window_place_changed (BanyanPreviewWindow *self)
{
  GdkSurface *surface = gtk_native_get_surface (GTK_NATIVE (self));
  gboolean tiled = surface != NULL && (gdk_toplevel_get_state (GDK_TOPLEVEL (surface)) & GDK_TOPLEVEL_STATE_TILED) != 0;
  gboolean filled = tiled || gtk_window_is_maximized (GTK_WINDOW (self)) || gtk_window_is_fullscreen (GTK_WINDOW (self));

  if (filled == self->filled)
    return;
  self->filled = filled;
  g_debug ("%s", filled ? "has all of its place" : "has a size of its own");
  if (filled)
    gtk_widget_add_css_class (GTK_WIDGET (self), "filled");
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), "filled");
  banyan_float_set_filled (BANYAN_FLOAT (self->seen_part), filled);
  window_name_openers (self);
  /* It may be another file by now. */
  if (!filled)
    window_fit (self);
}

/* On the whole screen the bar comes when the pointer moves. */
static void
window_whole_changed (BanyanPreviewWindow *self)
{
  gboolean whole = gtk_window_is_fullscreen (GTK_WINDOW (self));

  gtk_widget_set_visible (self->bar, !whole);
  /* It lies over the other one, and would take its clicks though it is not seen. */
  gtk_widget_set_can_target (self->over, whole);
  gtk_revealer_set_reveal_child (GTK_REVEALER (self->over), FALSE);
  if (self->pages != NULL)
    banyan_pages_set_whole (BANYAN_PAGES (self->pages), whole);
  if (whole)
    gtk_widget_add_css_class (GTK_WIDGET (self), "whole");
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), "whole");
  g_debug ("%s", whole ? "on the whole screen" : "in a window");
  window_place_changed (self);
}

static gboolean
pointer_rests (gpointer data)
{
  BanyanPreviewWindow *self = data;

  self->still_id = 0;
  gtk_revealer_set_reveal_child (GTK_REVEALER (self->over), FALSE);
  if (gtk_window_is_fullscreen (GTK_WINDOW (self)))
    gtk_widget_set_cursor_from_name (self->stack, "none");
  return G_SOURCE_REMOVE;
}

static void
pointer_moved (BanyanPreviewWindow *self, double x, double y, GtkEventControllerMotion *controller)
{
  /* GTK says so as well when something changes below it. */
  if (x == self->pointer_x && y == self->pointer_y)
    return;
  self->pointer_x = x;
  self->pointer_y = y;
  gtk_widget_set_cursor (self->stack, NULL);
  if (!gtk_window_is_fullscreen (GTK_WINDOW (self)))
    return;
  gtk_revealer_set_reveal_child (GTK_REVEALER (self->over), TRUE);
  g_clear_handle_id (&self->still_id, g_source_remove);
  self->still_id = g_timeout_add (2000, pointer_rests, self);
}

static void
stack_pressed (BanyanPreviewWindow *self, int n_press)
{
  if (n_press == 2 && g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (self->stack)), "picture") == 0)
    window_flip_whole (self);
}

static gboolean
window_key_pressed (BanyanPreviewWindow *self, guint keyval, guint keycode, GdkModifierType state)
{
  if ((state & gtk_accelerator_get_default_mod_mask ()) != 0)
    return GDK_EVENT_PROPAGATE;
  switch (keyval)
    {
    case GDK_KEY_space:
    case GDK_KEY_KP_Space:
      gtk_window_close (GTK_WINDOW (self));
      return GDK_EVENT_STOP;
    case GDK_KEY_Escape:
      if (gtk_window_is_fullscreen (GTK_WINDOW (self)))
        gtk_window_unfullscreen (GTK_WINDOW (self));
      else
        gtk_window_close (GTK_WINDOW (self));
      return GDK_EVENT_STOP;
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
      if (window_scroll_lines (self, -SCROLL_LINES) == GDK_EVENT_PROPAGATE)
        g_signal_emit (self, signals[STEP], 0, GTK_DIR_UP);
      return GDK_EVENT_STOP;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
      if (window_scroll_lines (self, SCROLL_LINES) == GDK_EVENT_PROPAGATE)
        g_signal_emit (self, signals[STEP], 0, GTK_DIR_DOWN);
      return GDK_EVENT_STOP;
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
      g_signal_emit (self, signals[STEP], 0, GTK_DIR_LEFT);
      return GDK_EVENT_STOP;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
      g_signal_emit (self, signals[STEP], 0, GTK_DIR_RIGHT);
      return GDK_EVENT_STOP;
    case GDK_KEY_Page_Up:
    case GDK_KEY_KP_Page_Up:
      return window_scroll (self, -1, FALSE);
    case GDK_KEY_Page_Down:
    case GDK_KEY_KP_Page_Down:
      return window_scroll (self, 1, FALSE);
    case GDK_KEY_Home:
    case GDK_KEY_KP_Home:
      return window_scroll (self, -1, TRUE);
    case GDK_KEY_End:
    case GDK_KEY_KP_End:
      return window_scroll (self, 1, TRUE);
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
      window_open (self);
      return GDK_EVENT_STOP;
    default:
      return GDK_EVENT_PROPAGATE;
    }
}

/* The window */

static void
banyan_preview_window_realize (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_preview_window_parent_class)->realize (widget);
  /* After GTK's own. */
  g_signal_connect (gtk_native_get_surface (GTK_NATIVE (widget)), "compute-size", G_CALLBACK (window_compute_size), widget);
  g_signal_connect_swapped (gtk_native_get_surface (GTK_NATIVE (widget)), "notify::state", G_CALLBACK (window_place_changed), widget);
}

static void
banyan_preview_window_unrealize (GtkWidget *widget)
{
  g_signal_handlers_disconnect_by_func (gtk_native_get_surface (GTK_NATIVE (widget)), window_place_changed, widget);
  g_signal_handlers_disconnect_by_func (gtk_native_get_surface (GTK_NATIVE (widget)), window_compute_size, widget);
  GTK_WIDGET_CLASS (banyan_preview_window_parent_class)->unrealize (widget);
}

static void
banyan_preview_window_map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_preview_window_parent_class)->map (widget);
  g_debug ("preview mapped");
}

static void
banyan_preview_window_dispose (GObject *object)
{
  BanyanPreviewWindow *self = BANYAN_PREVIEW_WINDOW (object);

  g_clear_handle_id (&self->wait_id, g_source_remove);
  g_clear_handle_id (&self->fit_id, g_source_remove);
  g_clear_handle_id (&self->still_id, g_source_remove);
  g_clear_handle_id (&self->number_id, g_source_remove);
  window_drop_provider (self);
  g_clear_pointer (&self->awaited, g_free);
  g_clear_weak_pointer (&self->monitor);
  g_clear_pointer (&self->asker, banyan_asker_free);
  banyan_player_unwatch (self);
  media_drop (self, &self->coming);
  media_drop (self, &self->media);
  g_clear_pointer (&self->load, load_drop);
  g_clear_pointer (&self->next, load_drop);
  if (self->cancellable != NULL)
    g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
  g_clear_object (&self->prepare);
  g_clear_object (&self->media_file);
  g_clear_object (&self->file);
  g_clear_object (&self->program);
  G_OBJECT_CLASS (banyan_preview_window_parent_class)->dispose (object);
}

static void
banyan_preview_window_class_init (BanyanPreviewWindowClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_preview_window_dispose;
  widget_class->realize = banyan_preview_window_realize;
  widget_class->unrealize = banyan_preview_window_unrealize;
  widget_class->map = banyan_preview_window_map;

  signals[STEP] = g_signal_new ("step", BANYAN_TYPE_PREVIEW_WINDOW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, GTK_TYPE_DIRECTION_TYPE);
  signals[ENTER] = g_signal_new ("enter", BANYAN_TYPE_PREVIEW_WINDOW, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

/* Words alone: icon themes draw a sound that is off as a pale loudspeaker, which looks like one that is on. */
static GtkWidget *
silent_new (void)
{
  GtkWidget *label = gtk_label_new ("No sound");

  gtk_widget_add_css_class (label, "silent");
  gtk_widget_set_tooltip_text (label, "The sound output does not respond");
  gtk_widget_set_visible (label, FALSE);
  return label;
}

/* The bar at the top, or with I the one over the whole screen. */
static GtkWidget *
bar_new (BanyanPreviewWindow *self, guint i)
{
  GtkWidget *bar = g_object_new (GTK_TYPE_BOX, "css-name", "bar", NULL);
  GtkWidget *handle = gtk_window_handle_new (), *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *items = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0), *name = gtk_label_new (NULL);
  GtkWidget *opener = gtk_button_new (), *whole = gtk_button_new_from_icon_name (i == 0 ? "view-fullscreen-symbolic" : "view-restore-symbolic");
  const char *layout = NULL;
  g_autofree char *buttons = NULL;
  const char *colon, *close;
  GtkWidget *controls;

  /* Of the buttons of a window it has the one that closes it, on the side where that is in any other window. */
  g_object_get (gtk_settings_get_default (), "gtk-decoration-layout", &buttons, NULL);
  colon = buttons != NULL ? strchr (buttons, ':') : NULL;
  close = buttons != NULL ? strstr (buttons, "close") : NULL;
  layout = close != NULL && colon != NULL && close < colon ? "close:" : ":close";
  controls = gtk_window_controls_new (layout[0] == ':' ? GTK_PACK_END : GTK_PACK_START);
  gtk_window_controls_set_decoration_layout (GTK_WINDOW_CONTROLS (controls), layout);
  gtk_widget_set_valign (controls, GTK_ALIGN_CENTER);

  gtk_label_set_ellipsize (GTK_LABEL (name), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_xalign (GTK_LABEL (name), 0);
  gtk_label_set_single_line_mode (GTK_LABEL (name), TRUE);
  gtk_widget_set_hexpand (name, TRUE);
  gtk_widget_add_css_class (name, "name");
  self->names[i] = name;
  self->openers[i] = opener;
  gtk_widget_add_css_class (opener, "opener");
  gtk_widget_set_visible (opener, FALSE);
  gtk_widget_set_focus_on_click (opener, FALSE);
  gtk_widget_set_focusable (opener, FALSE);
  g_signal_connect_swapped (opener, "clicked", G_CALLBACK (window_open), self);
  gtk_widget_set_tooltip_text (whole, i == 0 ? "Full Screen (F)" : "Window (F)");
  gtk_widget_set_focusable (whole, FALSE);
  g_signal_connect_swapped (whole, "clicked", G_CALLBACK (window_flip_whole), self);
  gtk_widget_add_css_class (items, "items");
  gtk_widget_set_hexpand (items, TRUE);
  gtk_widget_set_valign (items, GTK_ALIGN_CENTER);
  self->silents[i] = silent_new ();
  gtk_box_append (GTK_BOX (items), name);
  gtk_box_append (GTK_BOX (items), self->silents[i]);
  gtk_box_append (GTK_BOX (items), opener);
  gtk_box_append (GTK_BOX (items), whole);
  if (layout[0] != ':')
    gtk_box_append (GTK_BOX (box), controls);
  gtk_box_append (GTK_BOX (box), items);
  if (layout[0] == ':')
    gtk_box_append (GTK_BOX (box), controls);
  gtk_window_handle_set_child (GTK_WINDOW_HANDLE (handle), box);
  gtk_widget_set_hexpand (handle, TRUE);
  gtk_box_append (GTK_BOX (bar), handle);
  return bar;
}

/* Letters are found by where they are on the keyboard, whatever is written with them now; and whatever has the focus. */
static void
window_add_shortcut (GtkEventController *shortcuts, guint keyval, GtkShortcutFunc func)
{
  gtk_shortcut_controller_add_shortcut (GTK_SHORTCUT_CONTROLLER (shortcuts),
                                        gtk_shortcut_new (gtk_keyval_trigger_new (keyval, 0), gtk_callback_action_new (func, NULL, NULL)));
}

static GtkWidget *
card_new (BanyanPreviewWindow *self)
{
  GtkWidget *card = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0), *words = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  self->icon = gtk_image_new ();
  gtk_image_set_pixel_size (GTK_IMAGE (self->icon), ICON);
  gtk_box_append (GTK_BOX (card), self->icon);
  for (guint i = 0; i < G_N_ELEMENTS (self->words); i++)
    {
      GtkWidget *label = self->words[i] = gtk_label_new (NULL);

      gtk_label_set_xalign (GTK_LABEL (label), 0);
      gtk_label_set_wrap (GTK_LABEL (label), TRUE);
      gtk_label_set_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
      gtk_label_set_max_width_chars (GTK_LABEL (label), 36);
      gtk_label_set_lines (GTK_LABEL (label), 4);
      gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
      gtk_widget_add_css_class (label, i == 0 ? "name" : "of");
      gtk_box_append (GTK_BOX (words), label);
    }
  gtk_widget_set_valign (words, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (card), words);
  gtk_widget_add_css_class (card, "told");
  self->controls = gtk_media_controls_new (NULL);
  gtk_widget_set_visible (self->controls, FALSE);
  gtk_box_append (GTK_BOX (page), card);
  gtk_box_append (GTK_BOX (page), self->controls);
  gtk_widget_set_halign (page, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (page, GTK_ALIGN_CENTER);
  return page;
}

static void
banyan_preview_window_init (BanyanPreviewWindow *self)
{
  GtkWidget *none = gtk_header_bar_new (), *overlay = gtk_overlay_new (), *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkEventController *controller;

  self->cancellable = g_cancellable_new ();
  self->asker = banyan_asker_new (window_told, self);
  banyan_player_watch (window_say_silent, self);
  /* It has a frame of its own, as the window of Banyan. */
  gtk_widget_set_visible (none, FALSE);
  gtk_window_set_titlebar (GTK_WINDOW (self), none);
  gtk_widget_add_css_class (GTK_WIDGET (self), "banyan");
  gtk_widget_add_css_class (GTK_WIDGET (self), "preview");
  /* The shadow of what is seen goes beyond the window. */
  gtk_widget_set_overflow (GTK_WIDGET (self), GTK_OVERFLOW_VISIBLE);

  self->bar = bar_new (self, 0);
  self->over = gtk_revealer_new ();
  gtk_revealer_set_transition_type (GTK_REVEALER (self->over), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
  gtk_revealer_set_child (GTK_REVEALER (self->over), bar_new (self, 1));
  gtk_widget_set_valign (self->over, GTK_ALIGN_START);
  gtk_widget_set_can_target (self->over, FALSE);
  self->stack = gtk_stack_new ();
  gtk_stack_set_hhomogeneous (GTK_STACK (self->stack), FALSE);
  gtk_stack_set_vhomogeneous (GTK_STACK (self->stack), FALSE);
  gtk_widget_set_vexpand (self->stack, TRUE);
  self->canvas = banyan_canvas_new ();
  g_signal_connect_object (self->canvas, "resized", G_CALLBACK (canvas_resized), self, G_CONNECT_SWAPPED);
  gtk_stack_add_named (GTK_STACK (self->stack), card_new (self), "card");
  gtk_stack_add_named (GTK_STACK (self->stack), self->canvas, "picture");
  gtk_box_append (GTK_BOX (box), self->bar);
  gtk_box_append (GTK_BOX (box), self->stack);
  gtk_overlay_set_child (GTK_OVERLAY (overlay), box);
  gtk_overlay_add_overlay (GTK_OVERLAY (overlay), self->over);
  gtk_widget_add_css_class (overlay, "seen");
  gtk_widget_set_overflow (overlay, GTK_OVERFLOW_HIDDEN);
  self->seen_part = banyan_float_new (overlay, LEAST_WIDTH, LEAST_HEIGHT);
  g_signal_connect_object (self->seen_part, "dragged", G_CALLBACK (seen_part_dragged), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (self->seen_part, "room", G_CALLBACK (seen_part_has_room), self, G_CONNECT_SWAPPED);
  gtk_window_set_child (GTK_WINDOW (self), self->seen_part);

  controller = gtk_event_controller_key_new ();
  /* Before a button that has the focus. */
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "key-pressed", G_CALLBACK (window_key_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);
  controller = gtk_shortcut_controller_new ();
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  window_add_shortcut (controller, GDK_KEY_F11, window_flip_whole_by_key);
  window_add_shortcut (controller, GDK_KEY_f, window_flip_whole_by_key);
  window_add_shortcut (controller, GDK_KEY_p, window_pause);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);
  controller = gtk_event_controller_motion_new ();
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "motion", G_CALLBACK (pointer_moved), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);
  controller = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
  g_signal_connect_swapped (controller, "pressed", G_CALLBACK (stack_pressed), self);
  gtk_widget_add_controller (self->stack, controller);
  g_signal_connect (self, "notify::fullscreened", G_CALLBACK (window_whole_changed), NULL);
  g_signal_connect (self, "notify::maximized", G_CALLBACK (window_place_changed), NULL);
}

BanyanPreviewWindow *
banyan_preview_window_new (GtkApplication *application)
{
  return g_object_new (BANYAN_TYPE_PREVIEW_WINDOW, "application", application, NULL);
}
