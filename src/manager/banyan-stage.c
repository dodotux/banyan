/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The place of the picture in the preview pane, of one height whatever is on it, so that the name below stays where it
 * is: the thumbnail of a file, those of the first files in a folder, a stack of several, or, until one of these is there
 * and when none is, an icon. It draws all of it itself and keeps the thumbnails while it is in sight.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-stage.h"
#include "banyan-icons.h"
#include "banyan-thumbs.h"

#define HEIGHT 156
#define ICON 96
#define MOST 4
/* Between the pictures of a folder. */
#define GAP 6
/* Of the pictures in a stack: how large they are, and how far each lies from the one below it. */
#define STACK_WIDTH 132
#define STACK_HEIGHT 100
#define STACK_STEP 22

struct _BanyanStage
{
  GtkWidget parent_instance;

  GIcon *icon; /* NULL: nothing */
  BanyanStageKind kind;
  BanyanThumb *thumbs[MOST];
  guint n_thumbs;
};

G_DEFINE_FINAL_TYPE (BanyanStage, banyan_stage, GTK_TYPE_WIDGET)

static void
stage_clear (BanyanStage *self)
{
  while (self->n_thumbs > 0)
    banyan_thumb_let_go (self->thumbs[--self->n_thumbs]);
}

static void
thumb_came (gpointer data)
{
  g_debug ("preview has a picture");
  gtk_widget_queue_draw (GTK_WIDGET (data));
}

/* The icon of what is selected; the pictures of what was before are gone with it. */
void
banyan_stage_set_icon (BanyanStage *self, GIcon *icon)
{
  g_return_if_fail (BANYAN_IS_STAGE (self));

  stage_clear (self);
  g_set_object (&self->icon, icon);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* How long the longer side of a picture may be here, in pixels of the screen. */
static int
stage_pixels (BanyanStage *self, BanyanStageKind kind)
{
  GtkNative *native = gtk_widget_get_native (GTK_WIDGET (self));
  GdkSurface *surface = native != NULL ? gtk_native_get_surface (native) : NULL;
  double scale = surface != NULL ? gdk_surface_get_scale (surface) : 1;
  int side = kind == BANYAN_STAGE_ONE ? 232 : kind == BANYAN_STAGE_FOUR ? 110 : STACK_WIDTH;

  return (int) (side * scale + 0.5);
}

/* The thumbnails of FILES, each changed at the time MODIFIED has of it, instead of the icon as they come. */
void
banyan_stage_set_pictures (BanyanStage *self, BanyanStageKind kind, GPtrArray *files, GArray *modified)
{
  BanyanThumb *before[MOST];
  guint n_before = self->n_thumbs, most = kind == BANYAN_STAGE_ONE ? 1 : kind == BANYAN_STAGE_STACK ? 3 : MOST;

  g_return_if_fail (BANYAN_IS_STAGE (self));

  /* The same ones are not to flicker: the new hold comes before the old one goes. */
  for (guint i = 0; i < n_before; i++)
    before[i] = self->thumbs[i];
  self->n_thumbs = 0;
  self->kind = kind;
  for (guint i = 0; i < files->len && self->n_thumbs < most; i++)
    {
      BanyanThumb *thumb = banyan_thumb_hold (files->pdata[i], g_array_index (modified, gint64, i), stage_pixels (self, kind), TRUE,
                                              thumb_came, self);

      if (thumb == NULL)
        continue;
      if (banyan_thumb_get_texture (thumb) != NULL)
        g_debug ("preview has a picture");
      self->thumbs[self->n_thumbs++] = thumb;
    }
  for (guint i = 0; i < n_before; i++)
    banyan_thumb_let_go (before[i]);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
banyan_stage_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanStage *self = BANYAN_STAGE (widget);
  float width = (float) gtk_widget_get_width (widget), height = (float) gtk_widget_get_height (widget);
  GdkTexture *there[MOST];
  graphene_rect_t drawn;
  GdkRGBA color;
  guint n = 0;

  for (guint i = 0; i < self->n_thumbs; i++)
    if ((there[n] = banyan_thumb_get_texture (self->thumbs[i])) != NULL)
      n++;
  if (n == 0)
    {
      if (self->icon != NULL)
        banyan_icons_draw (widget, snapshot, self->icon, ICON, (int) (width - ICON) / 2, (int) (height - ICON) / 2);
      return;
    }
  gtk_widget_get_color (widget, &color);
  if (self->kind == BANYAN_STAGE_ONE || (self->kind == BANYAN_STAGE_FOUR && n == 1))
    banyan_thumb_draw (there[0], snapshot, &color, &GRAPHENE_RECT_INIT (0, 0, width, height), &drawn);
  else if (self->kind == BANYAN_STAGE_FOUR)
    {
      float wide = (width - GAP) / 2, high = n > 2 ? (height - GAP) / 2 : height;

      for (guint i = 0; i < n; i++)
        banyan_thumb_draw (there[i], snapshot, &color,
                           &GRAPHENE_RECT_INIT ((float) (i % 2) * (wide + GAP), (float) (i / 2) * (high + GAP), wide, high), &drawn);
    }
  else
    {
      float step = STACK_STEP * (float) (n - 1);

      for (guint i = 0; i < n; i++)
        {
          float x = (width - STACK_WIDTH - step) / 2 + STACK_STEP * (float) i, y = (height - STACK_HEIGHT - step) / 2 + STACK_STEP * (float) i;

          graphene_rect_t box = GRAPHENE_RECT_INIT (x, y, STACK_WIDTH, STACK_HEIGHT);
          float width_there = (float) gdk_texture_get_width (there[i]), height_there = (float) gdk_texture_get_height (there[i]);
          float scale = MIN (1, MIN (box.size.width / width_there, box.size.height / height_there));
          GskRoundedRect edge;

          /* Each is told from the one below it by its shadow. */
          gsk_rounded_rect_init_from_rect (&edge, &GRAPHENE_RECT_INIT (x + (STACK_WIDTH - width_there * scale) / 2,
                                                                       y + (STACK_HEIGHT - height_there * scale) / 2,
                                                                       width_there * scale, height_there * scale), 3);
          gtk_snapshot_append_outset_shadow (snapshot, &edge, &(GdkRGBA) { 0, 0, 0, 0.4F }, 0, 2, 0, 7);
          banyan_thumb_draw (there[i], snapshot, &color, &box, &drawn);
        }
    }
}

static void
banyan_stage_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                      int *minimum_baseline, int *natural_baseline)
{
  *minimum = *natural = orientation == GTK_ORIENTATION_VERTICAL ? HEIGHT : ICON;
}

static void
banyan_stage_dispose (GObject *object)
{
  stage_clear (BANYAN_STAGE (object));
  g_clear_object (&BANYAN_STAGE (object)->icon);
  G_OBJECT_CLASS (banyan_stage_parent_class)->dispose (object);
}

static void
banyan_stage_class_init (BanyanStageClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_stage_dispose;
  GTK_WIDGET_CLASS (klass)->snapshot = banyan_stage_snapshot;
  GTK_WIDGET_CLASS (klass)->measure = banyan_stage_measure;
  gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "stage");
}

static void
banyan_stage_init (BanyanStage *self)
{
}

GtkWidget *
banyan_stage_new (void)
{
  return g_object_new (BANYAN_TYPE_STAGE, NULL);
}
