/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The place of the picture in the preview pane, or a large one above the strip of the gallery. In the pane, how high it is follows from the width of the pane, whatever is on it, so
 * that the name below stays where it is: the first lines of a text, the thumbnail of a file, those of the first files in a folder, a stack of several, or, until one of these is there
 * and when none is, an icon. It draws all of it itself and keeps the thumbnails while it is in sight.
 *
 * A large one takes all the room it is given, and its pictures are made for just that place (banyan_thumb_hold_once()): first
 * there is what is in memory, then that. Our own thumbnailer has it at once; others take a second for a picture of more
 * pixels than a thumbnail has, and are asked for one of so many before it. Once what is on it is as good as it gets, the picture of the
 * file that is likely to be next is made (banyan_stage_set_next()), and kept off the stage until it is wanted.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-stage.h"
#include "banyan-file.h"
#include "banyan-icons.h"
#include "banyan-sharp.h"
#include "banyan-style.h"
#include "banyan-thumbs.h"

#include <string.h>

#define HEIGHT_MIN 156
#define HEIGHT_MAX 400
/* As most photos are, and no higher. */
#define HEIGHT_PER_WIDTH 0.67
#define ICON 96
#define LARGE_ICON 160
/* The lines of a text are no longer than one likes to read. */
#define SHEET_WIDTH 760
/* A thumbnail has no more, and nothing but one large picture is made with more. */
#define HALF_WAY 1024
/* One that has as many pixels as this part of what the place has is not made anew. */
#define NEAR_ENOUGH 0.9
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

/* What was there goes in so long a time. */
#define CHANGE_USEC (150 * 1000)
/* And the same picture with fewer pixels in that long: nobody is to wait for a sharp one. */
#define SHARPEN_USEC (50 * 1000)
/* A file that should have a picture, or a text, has its icon when that did not come within so long. */
#define WAIT_MSEC 120
/* A large one is made anew each time, which takes longer. */
#define LARGE_WAIT_MSEC 300
/* The pane has kept its width for so long: pictures are not asked for at every step of its edge. */
#define FIT_MSEC 150

typedef struct
{
  GFile *file;
  BanyanStamp stamp;
  BanyanThumb *thumb;  /* NULL: only what is in memory is shown */
  int asked;           /* on a large stage: how many pixels THUMB was asked for with */
  gboolean half;       /* and that it was asked for with HALF_WAY of them */
  gboolean failed;     /* there is none with more */
  GdkTexture *picture; /* what is drawn: that of the thumbnail, or until it has come another one of the same file; NULL: none */
} Slot;

struct _BanyanStage
{
  GtkWidget parent_instance;

  gboolean large;
  GIcon *icon; /* NULL: nothing */
  guint wait_id; /* the icon is not shown yet */
  char *text;  /* the first lines of one, on a sheet; NULL: something else is here */
  BanyanStageKind kind;
  Slot slots[MOST];
  guint n_slots;
  Slot next;    /* its picture is not shown yet; no file: none is to be made */
  guint fit_id; /* they may have to be of another size */

  GskRenderNode *before; /* what goes; NULL: nothing was there */
  guint tick_id;         /* 0: nothing is on its way */
  gint64 start;          /* 0: at the next frame */
  double done;
  gint64 lasts;          /* so long is the way */
};

G_DEFINE_FINAL_TYPE (BanyanStage, banyan_stage, GTK_TYPE_WIDGET)

static void stage_draw (BanyanStage *self, GtkSnapshot *snapshot);
static void stage_ask_on (BanyanStage *self);
static void stage_prepare (BanyanStage *self);
static gboolean is_of (const Slot *slot, GFile *file, BanyanStamp stamp);

/* As the g_debug() lines call it. */
static const char *
stage_name (BanyanStage *self)
{
  return self->large ? "gallery" : "preview";
}

/* From one picture to the next */

static void
stage_stop (BanyanStage *self)
{
  if (self->tick_id != 0)
    gtk_widget_remove_tick_callback (GTK_WIDGET (self), self->tick_id);
  self->tick_id = 0;
  g_clear_pointer (&self->before, gsk_render_node_unref);
}

static gboolean
stage_step (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanStage *self = BANYAN_STAGE (widget);
  gint64 now = gdk_frame_clock_get_frame_time (clock);

  if (self->start == 0)
    self->start = now;
  self->done = (double) (now - self->start) / (double) self->lasts;
  gtk_widget_queue_draw (widget);
  if (self->done < 1)
    return G_SOURCE_CONTINUE;
  self->tick_id = 0;
  g_clear_pointer (&self->before, gsk_render_node_unref);
  return G_SOURCE_REMOVE;
}

/* What is seen now is about to be something else: it goes little by little, or AT_ONCE. */
static void
stage_change (BanyanStage *self, gboolean at_once)
{
  GtkWidget *widget = GTK_WIDGET (self);
  GskRenderNode *before = NULL;
  gboolean animate = FALSE;

  gtk_widget_queue_draw (widget);
  if (!at_once && gtk_widget_get_mapped (widget) && gtk_widget_get_width (widget) > 0)
    g_object_get (gtk_widget_get_settings (widget), "gtk-enable-animations", &animate, NULL);
  if (animate)
    {
      GtkSnapshot *snapshot = gtk_snapshot_new ();

      /* That may be on its way itself. */
      stage_draw (self, snapshot);
      before = gtk_snapshot_free_to_node (snapshot);
    }
  stage_stop (self);
  if (!animate)
    return;
  self->before = before;
  self->start = 0;
  self->done = 0;
  self->lasts = CHANGE_USEC;
  self->tick_id = gtk_widget_add_tick_callback (widget, stage_step, NULL, NULL);
}

static void
slot_clear (Slot *slot)
{
  g_clear_pointer (&slot->thumb, banyan_thumb_let_go);
  g_clear_object (&slot->picture);
  g_clear_object (&slot->file);
}

/* Nothing is there, and nothing awaited. */
static void
stage_empty (BanyanStage *self)
{
  while (self->n_slots > 0)
    slot_clear (&self->slots[--self->n_slots]);
  g_clear_handle_id (&self->wait_id, g_source_remove);
  g_clear_handle_id (&self->fit_id, g_source_remove);
  g_clear_pointer (&self->text, g_free);
  gtk_widget_remove_css_class (GTK_WIDGET (self), "sheet");
}

/* The thumbnails that have come are drawn from now on. */
static void
stage_take_pictures (BanyanStage *self)
{
  gboolean changed = FALSE, others = FALSE;

  for (guint i = 0; i < self->n_slots; i++)
    {
      Slot *slot = &self->slots[i];
      GdkTexture *picture = slot->thumb != NULL ? banyan_thumb_get_texture (slot->thumb) : NULL;

      if (picture == NULL || picture == slot->picture)
        continue;
      /* One that is on its way here gets sharp on that way. */
      if (!changed && (slot->picture == NULL || self->tick_id == 0))
        {
          stage_change (self, FALSE);
          self->lasts = SHARPEN_USEC;
        }
      changed = TRUE;
      others = others || slot->picture == NULL;
      g_set_object (&slot->picture, picture);
      g_debug ("%s has a picture of %d by %d", stage_name (self), gdk_texture_get_width (picture), gdk_texture_get_height (picture));
    }
  if (others)
    self->lasts = CHANGE_USEC;
  if (changed)
    {
      g_clear_handle_id (&self->wait_id, g_source_remove);
      gtk_widget_queue_draw (GTK_WIDGET (self));
    }
}

static void
thumb_came (gpointer data)
{
  stage_take_pictures (data);
  stage_ask_on (data);
}

static gboolean
stage_waited (gpointer data)
{
  BanyanStage *self = data;

  stage_change (self, FALSE);
  self->wait_id = 0;
  g_debug ("%s shows an icon", stage_name (self));
  return G_SOURCE_REMOVE;
}

/* Something else is selected: FILE, which has that ICON, and a PICTURE that is in memory (NULL: none is). AWAITS: there
 * should be more to see of it than the icon. PASSING: the user is on the way to another one. */
void
banyan_stage_begin (BanyanStage *self, GFile *file, GIcon *icon, GdkTexture *picture, gboolean awaits, gboolean passing)
{
  g_return_if_fail (BANYAN_IS_STAGE (self));

  stage_change (self, passing);
  /* It may be of a file that is let go of here. */
  if (picture != NULL)
    g_object_ref (picture);
  stage_empty (self);
  if (self->next.file != NULL && (file == NULL || !g_file_equal (file, self->next.file)))
    slot_clear (&self->next);
  g_set_object (&self->icon, icon);
  self->kind = BANYAN_STAGE_ONE;
  if (picture != NULL)
    {
      self->slots[self->n_slots++] = (Slot) { .file = g_object_ref (file), .picture = picture };
      g_debug ("%s has a picture of %d by %d", stage_name (self), gdk_texture_get_width (picture), gdk_texture_get_height (picture));
    }
  else if (awaits && !passing)
    self->wait_id = g_timeout_add (self->large ? LARGE_WAIT_MSEC : WAIT_MSEC, stage_waited, self);
  else
    g_debug ("%s shows an icon", stage_name (self));
}

/* There is no more to see of what is selected than its icon. */
void
banyan_stage_show_icon (BanyanStage *self)
{
  g_return_if_fail (BANYAN_IS_STAGE (self));

  if (self->wait_id == 0 && self->text == NULL && self->n_slots == 0)
    return;
  stage_change (self, FALSE);
  stage_empty (self);
  g_debug ("%s shows an icon", stage_name (self));
}

/* It goes out of sight, and keeps nothing. */
void
banyan_stage_clear (BanyanStage *self)
{
  g_return_if_fail (BANYAN_IS_STAGE (self));

  stage_stop (self);
  stage_empty (self);
  slot_clear (&self->next);
  g_clear_object (&self->icon);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* TEXT, each line as far as there is room. */
void
banyan_stage_set_text (BanyanStage *self, const char *text)
{
  g_return_if_fail (BANYAN_IS_STAGE (self) && text != NULL);

  if (g_strcmp0 (text, self->text) == 0)
    return;
  stage_change (self, FALSE);
  stage_empty (self);
  self->text = g_strdup (text);
  if (!self->large)
    gtk_widget_add_css_class (GTK_WIDGET (self), "sheet");
}

static void
draw_text (BanyanStage *self, GtkSnapshot *snapshot, int width, int height)
{
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (GTK_WIDGET (self), self->text);
  g_autoptr (PangoAttrList) attributes = pango_attr_list_new ();
  GdkRGBA color;

  gtk_widget_get_color (GTK_WIDGET (self), &color);
  gtk_snapshot_save (snapshot);
  if (self->large)
    {
      int wide = MIN (width, SHEET_WIDTH);
      GskRoundedRect edge;
      GdkRGBA back, line;

      gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) ((width - wide) / 2), 0));
      width = wide;
      banyan_style_get_color (GTK_WIDGET (self), "view_bg_color", &back);
      banyan_style_get_color (GTK_WIDGET (self), "view_fg_color", &color);
      banyan_style_get_color (GTK_WIDGET (self), "chamarel_line", &line);
      gsk_rounded_rect_init_from_rect (&edge, &GRAPHENE_RECT_INIT (0, 0, (float) width, (float) height), 6);
      gtk_snapshot_push_rounded_clip (snapshot, &edge);
      gtk_snapshot_append_color (snapshot, &back, &edge.bounds);
      gtk_snapshot_pop (snapshot);
      gtk_snapshot_append_border (snapshot, &edge, (const float[]) { 1, 1, 1, 1 }, (const GdkRGBA[]) { line, line, line, line });
    }
  pango_attr_list_insert (attributes, pango_attr_family_new ("Monospace"));
  pango_attr_list_insert (attributes, pango_attr_scale_new (SHEET_SCALE));
  pango_layout_set_attributes (layout, attributes);
  pango_layout_set_width (layout, (width - 2 * SHEET_PAD) * PANGO_SCALE);
  /* One line for each of the text. */
  pango_layout_set_height (layout, -1);
  pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_END);
  gtk_snapshot_push_clip (snapshot, &GRAPHENE_RECT_INIT (0, 0, (float) width, (float) (height - SHEET_PAD / 2)));
  gtk_snapshot_save (snapshot);
  gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT (SHEET_PAD, SHEET_PAD));
  gtk_snapshot_append_layout (snapshot, layout, &color);
  gtk_snapshot_restore (snapshot);
  gtk_snapshot_pop (snapshot);
  gtk_snapshot_restore (snapshot);
}

/* How much larger than at the least height the pictures of a stack are. */
static float
stack_scale (BanyanStage *self, int width, int height)
{
  /* A large stage may have any shape. */
  if (self->large)
    return (float) MIN ((double) height / HEIGHT_MIN, (double) width / (STACK_WIDTH + 2 * STACK_STEP));
  return (float) MAX (1, (double) height / HEIGHT_MIN);
}

/* The longer side of what fits in a place so WIDE and HIGH: of PICTURE, or with none in memory (NULL) of most photos. */
static double
side_in (double wide, double high, GdkTexture *picture)
{
  double shape = picture != NULL ? (double) gdk_texture_get_width (picture) / gdk_texture_get_height (picture) : 4.0 / 3;

  return MIN (wide, high * shape) * MAX (1, 1 / shape);
}

/* How long the longer side of a picture may be here, in pixels of the screen. PICTURE: another one of the same file; NULL: none is known. */
static int
stage_pixels (BanyanStage *self, BanyanStageKind kind, GdkTexture *picture)
{
  GtkNative *native = gtk_widget_get_native (GTK_WIDGET (self));
  GdkSurface *surface = native != NULL ? gtk_native_get_surface (native) : NULL;
  double scale = surface != NULL ? gdk_surface_get_scale (surface) : 1;
  /* Before the first layout, as in a pane of the usual width. */
  int width = gtk_widget_get_width (GTK_WIDGET (self)), height = gtk_widget_get_height (GTK_WIDGET (self));
  double side = kind == BANYAN_STAGE_ONE    ? (width > 0 ? width : 231)
                : kind == BANYAN_STAGE_FOUR ? (width > 0 ? (width - GAP) / 2 : 112)
                                            : STACK_WIDTH * stack_scale (self, width, height);

  if (self->large)
    side = kind == BANYAN_STAGE_ONE    ? side_in (width, height, picture)
           : kind == BANYAN_STAGE_FOUR ? side_in ((width - GAP) / 2.0, (height - GAP) / 2.0, picture)
                                       : side;
  return (int) (side * scale + 0.5);
}

/* Whether our own thumbnailer makes the pictures of FILE, which has a large one as soon as a small one. */
static gboolean
is_quick (GFile *file)
{
  g_autofree char *name = g_file_get_basename (file);

  return strcmp (banyan_type_of_name (name, BANYAN_KIND_FILE), "image/jpeg") == 0;
}

/* On a large stage: asks for the next picture of SLOT, if a better one than that it has may be had. */
static void
slot_ask_on (BanyanStage *self, Slot *slot)
{
  GdkTexture *has = slot->thumb != NULL ? banyan_thumb_get_texture (slot->thumb) : NULL;
  int most = self->kind == BANYAN_STAGE_ONE ? BANYAN_PICTURE_SIDE : HALF_WAY;
  int side = MIN (stage_pixels (self, self->kind, slot->picture), most);
  BanyanThumb *thumb;

  if (slot->thumb != NULL && !banyan_thumb_is_over (slot->thumb))
    {
      /* It is on its way; for a place of another size it is of no use, but for one half way. */
      if (slot->half || (slot->asked >= side * NEAR_ENOUGH && slot->asked <= side / NEAR_ENOUGH))
        return;
    }
  else if (has != NULL)
    {
      int longer = MAX (gdk_texture_get_width (has), gdk_texture_get_height (has));

      /* A program may make a smaller one than it was asked for. */
      if (banyan_thumb_is_whole (has) || longer >= side * NEAR_ENOUGH || (!slot->half && slot->asked >= side * NEAR_ENOUGH)
          || (slot->failed && slot->half))
        return;
    }
  else if (slot->thumb != NULL)
    {
      /* There is none with so many pixels, for whatever reason: one with less may be had. */
      if (slot->failed || slot->asked <= HALF_WAY)
        return;
      slot->failed = TRUE;
      /* Unless that is here already. */
      if (slot->picture != NULL && MAX (gdk_texture_get_width (slot->picture), gdk_texture_get_height (slot->picture)) >= HALF_WAY * NEAR_ENOUGH)
        return;
    }
  slot->half = side > HALF_WAY && (slot->failed || (!slot->half && !is_quick (slot->file)));
  if (slot->half)
    side = HALF_WAY;
  thumb = banyan_thumb_hold_once (slot->file, slot->stamp, side, thumb_came, self);
  if (thumb == NULL)
    return;
  g_clear_pointer (&slot->thumb, banyan_thumb_let_go);
  slot->thumb = thumb;
  slot->asked = side;
  g_debug ("gallery wants a picture of %d", side);
}

static void
next_came (gpointer data)
{
  BanyanStage *self = data;

  if (banyan_thumb_get_texture (self->next.thumb) != NULL)
    g_debug ("gallery has the next one ready");
}

/* The next picture is made once nothing more is to come of those that are here. */
static void
stage_prepare (BanyanStage *self)
{
  g_autoptr (GdkTexture) small = NULL;
  int side;

  if (!self->large || self->next.file == NULL || self->fit_id != 0)
    return;
  for (guint i = 0; i < self->n_slots; i++)
    if (self->slots[i].thumb != NULL && !banyan_thumb_is_over (self->slots[i].thumb))
      return;
  if (self->next.thumb != NULL && banyan_thumb_get_texture (self->next.thumb) != NULL)
    small = g_object_ref (banyan_thumb_get_texture (self->next.thumb));
  else if ((small = banyan_thumb_peek (self->next.file, self->next.stamp)) != NULL)
    g_object_ref (small);
  side = MIN (stage_pixels (self, BANYAN_STAGE_ONE, small), BANYAN_PICTURE_SIDE);
  /* Whatever came of it, it is not tried again for the same place. */
  if (self->next.asked >= side * NEAR_ENOUGH && self->next.asked <= side / NEAR_ENOUGH)
    return;
  g_clear_pointer (&self->next.thumb, banyan_thumb_let_go);
  self->next.asked = side;
  self->next.thumb = banyan_thumb_hold_once (self->next.file, self->next.stamp, side, next_came, self);
}

/* What has come may not be the best there is, or the place may have changed. */
static void
stage_ask_on (BanyanStage *self)
{
  for (guint i = 0; self->large && i < self->n_slots; i++)
    if (self->slots[i].file != NULL)
      slot_ask_on (self, &self->slots[i]);
  stage_prepare (self);
}

static gboolean
is_of (const Slot *slot, GFile *file, BanyanStamp stamp)
{
  return slot->file != NULL && banyan_stamp_equal (slot->stamp, stamp) && g_file_equal (slot->file, file);
}

/* The picture of FILE as it is by its STAMP that was made before it was wanted, for this place; NULL: there is none. */
GdkTexture *
banyan_stage_get_ready (BanyanStage *self, GFile *file, BanyanStamp stamp)
{
  g_return_val_if_fail (BANYAN_IS_STAGE (self), NULL);

  return is_of (&self->next, file, stamp) && self->next.thumb != NULL ? banyan_thumb_get_texture (self->next.thumb) : NULL;
}

/* On a large stage: FILE as it is by its STAMP is likely to be shown next; NULL: nobody knows. */
void
banyan_stage_set_next (BanyanStage *self, GFile *file, BanyanStamp stamp)
{
  g_return_if_fail (BANYAN_IS_STAGE (self));

  if (file == NULL || !is_of (&self->next, file, stamp))
    slot_clear (&self->next);
  if (file != NULL && self->next.file == NULL)
    self->next = (Slot) { .file = g_object_ref (file), .stamp = stamp };
  stage_prepare (self);
}

/* Whether what BEFORE has is of the file of SLOT too. A single file that is as it was is the same one, though it may be called something
 * else by now: with another one selected banyan_stage_begin() would have been told. */
static gboolean
is_same (BanyanStage *self, guint n_before, const Slot *before, const Slot *slot)
{
  return g_file_equal (before->file, slot->file)
         || (self->kind == BANYAN_STAGE_ONE && n_before == 1 && before->stamp.modified > 0 && banyan_stamp_equal (before->stamp, slot->stamp));
}

/* The thumbnails of FILES, each as it is by its place in STAMPS, as they come. */
void
banyan_stage_set_pictures (BanyanStage *self, BanyanStageKind kind, GPtrArray *files, GArray *stamps)
{
  Slot before[MOST];
  guint n_before = self->n_slots, most = kind == BANYAN_STAGE_ONE ? 1 : kind == BANYAN_STAGE_STACK ? 3 : MOST;

  g_return_if_fail (BANYAN_IS_STAGE (self));

  /* It was a text a moment ago. */
  if (self->text != NULL)
    {
      stage_change (self, FALSE);
      stage_empty (self);
      n_before = 0;
    }
  /* The same ones are not to flicker: the new hold comes before the old one goes. */
  for (guint i = 0; i < n_before; i++)
    before[i] = self->slots[i];
  self->n_slots = 0;
  self->kind = kind;
  for (guint i = 0; i < files->len && self->n_slots < most; i++)
    {
      Slot slot = { .file = files->pdata[i], .stamp = g_array_index (stamps, BanyanStamp, i) };

      if (self->large)
        for (guint k = 0; k < n_before; k++)
          /* The same file as it was: what has come of it stays; and what is on its way, unless it was asked for by another name, by
           * which nobody finds the file any more. */
          if (before[k].thumb != NULL && banyan_stamp_equal (before[k].stamp, slot.stamp) && is_same (self, n_before, &before[k], &slot)
              && (banyan_thumb_get_texture (before[k].thumb) != NULL || g_file_equal (before[k].file, slot.file)))
            {
              slot.thumb = g_steal_pointer (&before[k].thumb);
              slot.asked = before[k].asked;
              slot.half = before[k].half;
              slot.failed = before[k].failed;
            }
      if (self->large && kind == BANYAN_STAGE_ONE && is_of (&self->next, slot.file, slot.stamp))
        {
          /* It is ready, or will be sooner than a new one. One that takes long has another before it, half way. */
          if (slot.thumb == NULL && self->next.thumb != NULL
              && (banyan_thumb_get_texture (self->next.thumb) != NULL || (is_quick (slot.file) && !banyan_thumb_is_over (self->next.thumb))))
            {
              slot.thumb = banyan_thumb_hold_once (slot.file, slot.stamp, self->next.asked, thumb_came, self);
              slot.asked = self->next.asked;
            }
          slot_clear (&self->next);
        }
      if (!self->large)
        slot.thumb = banyan_thumb_hold (slot.file, slot.stamp, stage_pixels (self, kind, NULL), TRUE, thumb_came, self);
      if (slot.thumb == NULL && !self->large)
        continue;
      g_object_ref (slot.file);
      for (guint k = 0; k < n_before; k++)
        if (before[k].picture != NULL && is_same (self, n_before, &before[k], &slot))
          g_set_object (&slot.picture, before[k].picture);
      if (self->large)
        slot_ask_on (self, &slot);
      if (slot.thumb == NULL)
        {
          slot_clear (&slot);
          continue;
        }
      self->slots[self->n_slots++] = slot;
    }
  for (guint i = 0; i < n_before; i++)
    slot_clear (&before[i]);
  /* The settings want none by now. */
  if (n_before > 0 && self->n_slots == 0)
    g_debug ("%s shows an icon", stage_name (self));
  gtk_widget_queue_draw (GTK_WIDGET (self));
  stage_take_pictures (self);
}

/* The pane has another width: pictures of another size may be wanted, and those that are there stay until these come. */
static gboolean
stage_fit_pictures (gpointer data)
{
  BanyanStage *self = data;
  int pixels = stage_pixels (self, self->kind, NULL);

  self->fit_id = 0;
  if (self->large)
    {
      stage_ask_on (self);
      stage_take_pictures (self);
      return G_SOURCE_REMOVE;
    }
  for (guint i = 0; i < self->n_slots; i++)
    {
      Slot *slot = &self->slots[i];
      BanyanThumb *thumb;

      if (slot->thumb == NULL || banyan_thumb_is_of (slot->thumb, slot->file, slot->stamp, pixels))
        continue;
      thumb = banyan_thumb_hold (slot->file, slot->stamp, pixels, FALSE, thumb_came, self);
      if (thumb == NULL)
        continue;
      banyan_thumb_let_go (slot->thumb);
      slot->thumb = thumb;
      g_debug ("preview wants a picture of %d", pixels);
    }
  /* It may be in memory, and nobody is told of that. */
  stage_take_pictures (self);
  return G_SOURCE_REMOVE;
}

/* What is here now, without what goes. */
static void
stage_draw_now (BanyanStage *self, GtkSnapshot *snapshot)
{
  GtkWidget *widget = GTK_WIDGET (self);
  float width = (float) gtk_widget_get_width (widget), height = (float) gtk_widget_get_height (widget);
  double scale = banyan_sharp_get_scale (widget);
  GdkTexture *there[MOST];
  graphene_rect_t drawn;
  GdkRGBA color;
  guint n = 0;

  /* The strip and what is said below it may have left nothing. */
  if (width < 1 || height < 1)
    return;

  if (self->text != NULL)
    {
      draw_text (self, snapshot, gtk_widget_get_width (widget), gtk_widget_get_height (widget));
      return;
    }
  for (guint i = 0; i < self->n_slots; i++)
    if (self->slots[i].picture != NULL)
      there[n++] = self->slots[i].picture;
  if (n == 0)
    {
      if (self->icon != NULL && self->wait_id == 0)
        {
          int icon = self->large ? MIN (LARGE_ICON, (int) MIN (width, height)) : ICON;

          banyan_icons_draw (widget, snapshot, self->icon, icon, (int) (width - (float) icon) / 2, (int) (height - (float) icon) / 2);
        }
      return;
    }
  gtk_widget_get_color (widget, &color);
  if (self->kind == BANYAN_STAGE_ONE || (self->kind == BANYAN_STAGE_FOUR && n == 1))
    banyan_thumb_draw (there[0], snapshot, scale, &color, &GRAPHENE_RECT_INIT (0, 0, width, height), &drawn);
  else if (self->kind == BANYAN_STAGE_FOUR)
    {
      float wide = (width - GAP) / 2, high = n > 2 ? (height - GAP) / 2 : height;

      for (guint i = 0; i < n; i++)
        banyan_thumb_draw (there[i], snapshot, scale, &color,
                           &GRAPHENE_RECT_INIT ((float) (i % 2) * (wide + GAP), (float) (i / 2) * (high + GAP), wide, high), &drawn);
    }
  else
    {
      float scaled = stack_scale (self, gtk_widget_get_width (widget), gtk_widget_get_height (widget)), step = STACK_STEP * scaled;
      float wide = STACK_WIDTH * scaled, high = STACK_HEIGHT * scaled, rest = step * (float) (n - 1);

      for (guint i = 0; i < n; i++)
        {
          float x = (width - wide - rest) / 2 + step * (float) i, y = (height - high - rest) / 2 + step * (float) i;

          graphene_rect_t box = GRAPHENE_RECT_INIT (x, y, wide, high);
          GskRoundedRect edge;

          /* Each is told from the one below it by its shadow. */
          banyan_thumb_place (there[i], &box, &drawn);
          gsk_rounded_rect_init_from_rect (&edge, &drawn, 3);
          gtk_snapshot_append_outset_shadow (snapshot, &edge, &(GdkRGBA) { 0, 0, 0, 0.4F }, 0, 2, 0, 7);
          banyan_thumb_draw (there[i], snapshot, scale, &color, &box, &drawn);
        }
    }
}

static void
stage_draw (BanyanStage *self, GtkSnapshot *snapshot)
{
  if (self->tick_id == 0)
    {
      stage_draw_now (self, snapshot);
      return;
    }
  gtk_snapshot_push_cross_fade (snapshot, CLAMP (self->done, 0, 1));
  if (self->before != NULL)
    gtk_snapshot_append_node (snapshot, self->before);
  gtk_snapshot_pop (snapshot);
  stage_draw_now (self, snapshot);
  gtk_snapshot_pop (snapshot);
}

static void
banyan_stage_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  stage_draw (BANYAN_STAGE (widget), snapshot);
}

static void
banyan_stage_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                      int *minimum_baseline, int *natural_baseline)
{
  if (BANYAN_STAGE (widget)->large)
    *minimum = *natural = 0;
  else
    *minimum = *natural = orientation == GTK_ORIENTATION_VERTICAL ? CLAMP ((int) (for_size * HEIGHT_PER_WIDTH), HEIGHT_MIN, HEIGHT_MAX)
                                                                 : ICON;
}

static GtkSizeRequestMode
banyan_stage_get_request_mode (GtkWidget *widget)
{
  return BANYAN_STAGE (widget)->large ? GTK_SIZE_REQUEST_CONSTANT_SIZE : GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH;
}

static void
stage_fit_later (BanyanStage *self)
{
  g_clear_handle_id (&self->fit_id, g_source_remove);
  /* With a text or an icon here the next one may be a picture. */
  if (self->n_slots > 0 || self->next.file != NULL)
    self->fit_id = g_timeout_add (FIT_MSEC, stage_fit_pictures, self);
}

static void
banyan_stage_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  stage_fit_later (BANYAN_STAGE (widget));
}

/* A screen of another scale has other pixels. */
static void
banyan_stage_realize (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_stage_parent_class)->realize (widget);
  g_signal_connect_object (gtk_native_get_surface (gtk_widget_get_native (widget)), "notify::scale", G_CALLBACK (stage_fit_later), widget,
                           G_CONNECT_SWAPPED);
}

static void
banyan_stage_unrealize (GtkWidget *widget)
{
  g_signal_handlers_disconnect_by_data (gtk_native_get_surface (gtk_widget_get_native (widget)), widget);
  GTK_WIDGET_CLASS (banyan_stage_parent_class)->unrealize (widget);
}

static void
banyan_stage_dispose (GObject *object)
{
  stage_stop (BANYAN_STAGE (object));
  stage_empty (BANYAN_STAGE (object));
  slot_clear (&BANYAN_STAGE (object)->next);
  g_clear_object (&BANYAN_STAGE (object)->icon);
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
  GTK_WIDGET_CLASS (klass)->realize = banyan_stage_realize;
  GTK_WIDGET_CLASS (klass)->unrealize = banyan_stage_unrealize;
  gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "stage");
}

static void
banyan_stage_init (BanyanStage *self)
{
}

gboolean
banyan_stage_is_large (BanyanStage *self)
{
  g_return_val_if_fail (BANYAN_IS_STAGE (self), FALSE);

  return self->large;
}

/* LARGE: it is not in the pane, and takes all the room it is given. */
GtkWidget *
banyan_stage_new (gboolean large)
{
  BanyanStage *self = g_object_new (BANYAN_TYPE_STAGE, NULL);

  self->large = large;
  return GTK_WIDGET (self);
}
