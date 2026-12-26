/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The place of the picture in the preview pane. How high it is follows from the width of the pane, whatever is on it, so
 * that the name below stays where it is: the first lines of a text, the thumbnail of a file, those of the first files in a folder, a stack of several, or, until one of these is there
 * and when none is, an icon. It draws all of it itself and keeps the thumbnails while it is in sight.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-stage.h"
#include "banyan-icons.h"
#include "banyan-thumbs.h"

#define HEIGHT_MIN 156
#define HEIGHT_MAX 400
/* As most photos are, and no higher. */
#define HEIGHT_PER_WIDTH 0.67
#define ICON 96
#define MOST 4
/* Between the pictures of a folder. */
#define GAP 6
/* Of the pictures in a stack at the least height, with which they grow: how large they are, and how far each lies from the
 * one below it. */
#define STACK_WIDTH 132
#define STACK_HEIGHT 100
#define STACK_STEP 22
/* Around the lines of a text, and how large they are beside other words. */
#define SHEET_PAD 9
#define SHEET_SCALE 0.82

struct _BanyanStage
{
  GtkWidget parent_instance;

  GIcon *icon; /* NULL: nothing */
  char *text;  /* the first lines of one, on a sheet; NULL: something else is here */
  BanyanStageKind kind;
  BanyanThumb *thumbs[MOST];
  GdkTexture *meanwhile[MOST]; /* drawn until the thumbnail there has come; NULL: nothing is */
  guint n_thumbs;
  GPtrArray *files; /* that the thumbnails are of, and when they were changed: asked for anew in a wider pane */
  GArray *modified;
};

G_DEFINE_FINAL_TYPE (BanyanStage, banyan_stage, GTK_TYPE_WIDGET)

static void
stage_clear (BanyanStage *self)
{
  while (self->n_thumbs > 0)
    {
      banyan_thumb_let_go (self->thumbs[--self->n_thumbs]);
      g_clear_object (&self->meanwhile[self->n_thumbs]);
    }
  g_clear_pointer (&self->files, g_ptr_array_unref);
  g_clear_pointer (&self->modified, g_array_unref);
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
  g_clear_pointer (&self->text, g_free);
  gtk_widget_remove_css_class (GTK_WIDGET (self), "sheet");
  g_set_object (&self->icon, icon);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* Instead of the icon: TEXT, each line as far as there is room. */
void
banyan_stage_set_text (BanyanStage *self, const char *text)
{
  g_return_if_fail (BANYAN_IS_STAGE (self) && text != NULL);

  stage_clear (self);
  g_free (self->text);
  self->text = g_strdup (text);
  gtk_widget_add_css_class (GTK_WIDGET (self), "sheet");
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

gboolean
banyan_stage_has_text (BanyanStage *self)
{
  return self->text != NULL;
}

static void
draw_text (BanyanStage *self, GtkSnapshot *snapshot, int width, int height)
{
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (GTK_WIDGET (self), self->text);
  g_autoptr (PangoAttrList) attributes = pango_attr_list_new ();
  GdkRGBA color;

  pango_attr_list_insert (attributes, pango_attr_family_new ("Monospace"));
  pango_attr_list_insert (attributes, pango_attr_scale_new (SHEET_SCALE));
  pango_layout_set_attributes (layout, attributes);
  pango_layout_set_width (layout, (width - 2 * SHEET_PAD) * PANGO_SCALE);
  /* One line for each of the text. */
  pango_layout_set_height (layout, -1);
  pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_END);
  gtk_widget_get_color (GTK_WIDGET (self), &color);
  gtk_snapshot_push_clip (snapshot, &GRAPHENE_RECT_INIT (0, 0, (float) width, (float) (height - SHEET_PAD / 2)));
  gtk_snapshot_save (snapshot);
  gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT (SHEET_PAD, SHEET_PAD));
  gtk_snapshot_append_layout (snapshot, layout, &color);
  gtk_snapshot_restore (snapshot);
  gtk_snapshot_pop (snapshot);
}

/* How much larger than at the least height the pictures of a stack are. */
static float
stack_scale (int height)
{
  return (float) MAX (1, (double) height / HEIGHT_MIN);
}

/* How long the longer side of a picture may be here, in pixels of the screen. */
static int
stage_pixels (BanyanStage *self, BanyanStageKind kind)
{
  GtkNative *native = gtk_widget_get_native (GTK_WIDGET (self));
  GdkSurface *surface = native != NULL ? gtk_native_get_surface (native) : NULL;
  double scale = surface != NULL ? gdk_surface_get_scale (surface) : 1;
  /* Before the first layout, as in a pane of the usual width. */
  int width = gtk_widget_get_width (GTK_WIDGET (self)), height = gtk_widget_get_height (GTK_WIDGET (self));
  double side = kind == BANYAN_STAGE_ONE    ? (width > 0 ? width : 231)
                : kind == BANYAN_STAGE_FOUR ? (width > 0 ? (width - GAP) / 2 : 112)
                                            : STACK_WIDTH * stack_scale (height);

  return (int) (side * scale + 0.5);
}

static guint
stage_most (BanyanStageKind kind)
{
  return kind == BANYAN_STAGE_ONE ? 1 : kind == BANYAN_STAGE_STACK ? 3 : MOST;
}

/* The thumbnails of FILES, each changed at the time MODIFIED has of it, instead of the icon as they come. */
void
banyan_stage_set_pictures (BanyanStage *self, BanyanStageKind kind, GPtrArray *files, GArray *modified)
{
  BanyanThumb *before[MOST];
  guint n_before = self->n_thumbs, most = stage_most (kind);

  g_return_if_fail (BANYAN_IS_STAGE (self));

  /* The same ones are not to flicker: the new hold comes before the old one goes. */
  for (guint i = 0; i < n_before; i++)
    {
      before[i] = self->thumbs[i];
      g_clear_object (&self->meanwhile[i]);
    }
  self->n_thumbs = 0;
  self->kind = kind;
  g_ptr_array_ref (files);
  g_array_ref (modified);
  g_clear_pointer (&self->files, g_ptr_array_unref);
  g_clear_pointer (&self->modified, g_array_unref);
  self->files = files;
  self->modified = modified;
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

/* The pane has another width: pictures of another size may be wanted, and those that are there stay until these come. */
static void
stage_fit_pictures (BanyanStage *self)
{
  int pixels = stage_pixels (self, self->kind);

  /* Where one of the files has no thumbnail, which of them has which is not known any more. */
  if (self->files == NULL || self->n_thumbs != MIN (self->files->len, stage_most (self->kind)))
    return;
  for (guint i = 0; i < self->n_thumbs; i++)
    {
      gint64 modified = g_array_index (self->modified, gint64, i);
      BanyanThumb *before = self->thumbs[i], *thumb;

      if (banyan_thumb_is_of (before, modified, pixels))
        continue;
      thumb = banyan_thumb_hold (self->files->pdata[i], modified, pixels, FALSE, thumb_came, self);
      if (thumb == NULL)
        continue;
      if (banyan_thumb_get_texture (before) != NULL)
        g_set_object (&self->meanwhile[i], banyan_thumb_get_texture (before));
      self->thumbs[i] = thumb;
      banyan_thumb_let_go (before);
      g_debug ("preview wants a picture of %d", pixels);
    }
}

static GdkTexture *
stage_get_picture (BanyanStage *self, guint i)
{
  GdkTexture *texture = banyan_thumb_get_texture (self->thumbs[i]);

  if (texture != NULL)
    g_clear_object (&self->meanwhile[i]);
  return texture != NULL ? texture : self->meanwhile[i];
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

  if (self->text != NULL)
    {
      draw_text (self, snapshot, gtk_widget_get_width (widget), gtk_widget_get_height (widget));
      return;
    }
  for (guint i = 0; i < self->n_thumbs; i++)
    if ((there[n] = stage_get_picture (self, i)) != NULL)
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
      float scaled = stack_scale (gtk_widget_get_height (widget)), step = STACK_STEP * scaled;
      float wide = STACK_WIDTH * scaled, high = STACK_HEIGHT * scaled, rest = step * (float) (n - 1);

      for (guint i = 0; i < n; i++)
        {
          float x = (width - wide - rest) / 2 + step * (float) i, y = (height - high - rest) / 2 + step * (float) i;

          graphene_rect_t box = GRAPHENE_RECT_INIT (x, y, wide, high);
          float width_there = (float) gdk_texture_get_width (there[i]), height_there = (float) gdk_texture_get_height (there[i]);
          float scale = MIN (1, MIN (box.size.width / width_there, box.size.height / height_there));
          GskRoundedRect edge;

          /* Each is told from the one below it by its shadow. */
          gsk_rounded_rect_init_from_rect (&edge, &GRAPHENE_RECT_INIT (x + (wide - width_there * scale) / 2,
                                                                       y + (high - height_there * scale) / 2,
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
  *minimum = *natural = orientation == GTK_ORIENTATION_VERTICAL ? CLAMP ((int) (for_size * HEIGHT_PER_WIDTH), HEIGHT_MIN, HEIGHT_MAX)
                                                                 : ICON;
}

static GtkSizeRequestMode
banyan_stage_get_request_mode (GtkWidget *widget)
{
  return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH;
}

static void
banyan_stage_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  stage_fit_pictures (BANYAN_STAGE (widget));
}

static void
banyan_stage_dispose (GObject *object)
{
  stage_clear (BANYAN_STAGE (object));
  g_clear_object (&BANYAN_STAGE (object)->icon);
  g_clear_pointer (&BANYAN_STAGE (object)->text, g_free);
  G_OBJECT_CLASS (banyan_stage_parent_class)->dispose (object);
}

static void
banyan_stage_class_init (BanyanStageClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_stage_dispose;
  GTK_WIDGET_CLASS (klass)->snapshot = banyan_stage_snapshot;
  GTK_WIDGET_CLASS (klass)->measure = banyan_stage_measure;
  GTK_WIDGET_CLASS (klass)->get_request_mode = banyan_stage_get_request_mode;
  GTK_WIDGET_CLASS (klass)->size_allocate = banyan_stage_size_allocate;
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
