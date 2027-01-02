/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One file in a listing, in the look the listing gives it: its icon, its name, and a chevron after a folder or
 * the other fields of the list, or a large icon and the name below it. While it shows a file it asks the folder for that file's details, and lets them go
 * with the file. While it is in sight it holds the file's thumbnail too, where the look has a place for one: GTK keeps
 * many more rows than are seen, and takes those out of sight from the screen.
 *
 * It draws all of it itself: a widget for each part costs twice the memory of a row, and GTK keeps two
 * hundred rows for a list. Nothing it draws with is kept; the pictures of icons are shared
 * (banyan-icons.c).
 */
#include "banyan-cell.h"
#include "banyan-icons.h"
#include "banyan-sharp.h"
#include "banyan-thumbs.h"
#include "banyan-words.h"

/* Between the icon, the name and the chevron. */
#define GAP 7
#define CHEVRON 12
#define NAME_MIN 40
/* Of a large icon: above it and below its name, between the two, beside the name, and the lines that has. */
#define TILE_PAD 4
#define TILE_GAP 4
#define TILE_SIDE 3
#define TILE_LINES 2
/* Above and below in the strip. */
#define STRIP_PAD 6
/* Icons beyond this size are for looking at pictures. */
#define THUMB_LARGE 128
/* Hidden files stand back. */
#define HIDDEN_OPACITY 0.6
/* And so does what is beside the name. */
#define FIELD_OPACITY 0.72F

struct _BanyanCell
{
  GtkWidget parent_instance;

  GtkListItem *item; /* the owner of this widget */
  BanyanFolder *folder;
  BanyanFile *file;
  gulong changed_id;
  guint name; /* the hash of what it is called: below an icon another name may need another height */
  BanyanThumb *thumb; /* NULL: the file has its icon */
  BanyanLook *look; /* owned with the listing and its other cells */
};

G_DEFINE_FINAL_TYPE (BanyanCell, banyan_cell, GTK_TYPE_WIDGET)

/* One line of TEXT from X on, WIDTH wide and in the middle of the height. */
static void
draw_text (GtkWidget *widget, GtkSnapshot *snapshot, const char *text, PangoEllipsizeMode ellipsize, gboolean at_end,
           int x, int width, const GdkRGBA *color)
{
  g_autoptr (PangoLayout) layout = NULL;
  int height;

  if (*text == '\0' || width <= 0)
    return;
  layout = gtk_widget_create_pango_layout (widget, text);
  pango_layout_set_single_paragraph_mode (layout, TRUE);
  pango_layout_set_ellipsize (layout, ellipsize);
  pango_layout_set_width (layout, width * PANGO_SCALE);
  pango_layout_set_auto_dir (layout, FALSE);
  if (at_end)
    pango_layout_set_alignment (layout, PANGO_ALIGN_RIGHT);
  pango_layout_get_pixel_size (layout, NULL, &height);
  gtk_snapshot_save (snapshot);
  gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) x, (float) ((gtk_widget_get_height (widget) - height) / 2)));
  gtk_snapshot_append_layout (snapshot, layout, color);
  gtk_snapshot_restore (snapshot);
}

/* The picture of the file in the middle of an icon of SIZE at X, Y: its thumbnail, which may be wider than that, or the
 * icon. LINK: how large the sign of a link is, and how far it stands out. */
static void
draw_picture (BanyanCell *self, GtkSnapshot *snapshot, int size, int x, int y, int link, int out)
{
  GtkWidget *widget = GTK_WIDGET (self);
  GdkTexture *texture = self->thumb != NULL ? banyan_thumb_get_shown (self->thumb) : NULL;
  graphene_rect_t there = GRAPHENE_RECT_INIT ((float) x, (float) y, (float) size, (float) size);
  int width, height;

  if (texture != NULL && banyan_look_thumb (self->look, &width, &height))
    {
      GdkRGBA color;

      gtk_widget_get_color (widget, &color);
      banyan_thumb_draw (texture, snapshot, banyan_sharp_get_scale (widget), &color,
                         &GRAPHENE_RECT_INIT ((float) x - (float) (width - size) / 2, (float) y, (float) width, (float) height), &there);
    }
  else
    {
      g_autoptr (GIcon) icon = banyan_file_dup_icon (self->file);

      banyan_icons_draw (widget, snapshot, icon, size, x, y);
    }
  if (banyan_kind_is_link (banyan_file_get_kind (self->file)))
    {
      g_autoptr (GIcon) emblem = g_themed_icon_new ("emblem-symbolic-link");
      gboolean from_right = gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL;
      int left = (int) there.origin.x, right = left + (int) there.size.width, below = (int) (there.origin.y + there.size.height);

      banyan_icons_draw (widget, snapshot, emblem, link, from_right ? left - out : right - link + out, below - link + MAX (0, out - 1));
    }
}

/* The fields beside the name; their place is the same in every row, and in the heading. */
static void
draw_fields (BanyanCell *self, GtkSnapshot *snapshot, const int *widths, const GdkRGBA *color)
{
  GtkWidget *widget = GTK_WIDGET (self);
  gboolean from_right = gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL;
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  GdkRGBA back = *color;
  int x = widths[BANYAN_FIELD_NAME];

  back.alpha *= FIELD_OPACITY;
  for (int i = BANYAN_FIELD_NAME + 1; i < BANYAN_N_FIELDS; x += widths[i++])
    {
      int width = widths[i] - 2 * BANYAN_FIELD_PAD;
      g_autofree char *text = NULL;

      if (width <= 0)
        continue;
      text = i == BANYAN_FIELD_MODIFIED ? banyan_words_for_modified (self->file, now)
             : i == BANYAN_FIELD_SIZE   ? banyan_words_for_size (self->file)
                                        : banyan_words_for_type (self->file);
      /* Numbers are told apart by their ends. */
      draw_text (widget, snapshot, text, PANGO_ELLIPSIZE_END, (i == BANYAN_FIELD_SIZE) != from_right,
                 (from_right ? gtk_widget_get_width (widget) - x - widths[i] : x) + BANYAN_FIELD_PAD, width, &back);
    }
}

/* The name of the file below a large icon, in up to two lines, where the icon and the name have so much WIDTH. */
static PangoLayout *
tile_name (BanyanCell *self, int width)
{
  g_autofree char *name = banyan_file_dup_display_name (self->file);
  PangoLayout *layout = gtk_widget_create_pango_layout (GTK_WIDGET (self), name);

  pango_layout_set_single_paragraph_mode (layout, TRUE);
  pango_layout_set_width (layout, MAX (0, width - 2 * TILE_SIDE) * PANGO_SCALE);
  /* A name may be one long word, and its end tells files apart. */
  pango_layout_set_wrap (layout, PANGO_WRAP_WORD_CHAR);
  pango_layout_set_ellipsize (layout, PANGO_ELLIPSIZE_MIDDLE);
  pango_layout_set_height (layout, -TILE_LINES);
  pango_layout_set_alignment (layout, PANGO_ALIGN_CENTER);
  return layout;
}

static void
draw_tile (BanyanCell *self, GtkSnapshot *snapshot)
{
  GtkWidget *widget = GTK_WIDGET (self);
  int width = gtk_widget_get_width (widget), size = banyan_look_icon (self->look), x = (width - size) / 2;
  int pad = self->look->kind == BANYAN_LOOK_STRIP ? STRIP_PAD : TILE_PAD;
  g_autoptr (PangoLayout) layout = NULL;
  GdkRGBA color;

  draw_picture (self, snapshot, size, x, pad, banyan_look_emblem (self->look), 0);
  if (!self->look->names || self->look->renaming == self->file)
    return;
  layout = tile_name (self, width);
  gtk_widget_get_color (widget, &color);
  gtk_snapshot_save (snapshot);
  gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT (TILE_SIDE, (float) (pad + size + TILE_GAP)));
  gtk_snapshot_append_layout (snapshot, layout, &color);
  gtk_snapshot_restore (snapshot);
}

/* A row of icons is as high as the longest of its names needs: of short ones none keeps room for a second line. The width is
 * that of the look: to ask GTK for a height for every width would cost a KiB for each icon. */
static int
tile_height (BanyanCell *self)
{
  int words = 0;

  if (self->file != NULL)
    {
      g_autoptr (PangoLayout) layout = tile_name (self, MAX (self->look->wide, banyan_look_tile (self->look)));

      pango_layout_get_pixel_size (layout, NULL, &words);
    }
  return TILE_PAD + banyan_look_icon (self->look) + TILE_GAP + words + TILE_PAD;
}

/* The strip is as high whatever the names in it are: what is above it must not move while the user goes through the files. */
static int
strip_height (BanyanCell *self)
{
  int words = 0;

  if (self->look->names)
    {
      PangoContext *context = gtk_widget_get_pango_context (GTK_WIDGET (self));
      PangoFontMetrics *metrics = pango_context_get_metrics (context, NULL, NULL);

      words = TILE_GAP + TILE_LINES * PANGO_PIXELS_CEIL (pango_font_metrics_get_height (metrics));
      pango_font_metrics_unref (metrics);
    }
  return STRIP_PAD + banyan_look_icon (self->look) + words + STRIP_PAD;
}

/* What is left between two large icons lies outside of both. */
static void
cell_space (BanyanCell *self)
{
  GtkWidget *row = gtk_widget_get_parent (GTK_WIDGET (self));
  int before = self->look->spacing / 2, after = self->look->spacing - before;

  if (self->look->kind != BANYAN_LOOK_ICONS || row == NULL
      || (gtk_widget_get_margin_start (row) == before && gtk_widget_get_margin_end (row) == after))
    return;
  gtk_widget_set_margin_start (row, before);
  gtk_widget_set_margin_top (row, before);
  gtk_widget_set_margin_end (row, after);
  gtk_widget_set_margin_bottom (row, after);
}

/* One row of a column or of the list. */
static void
draw_row (BanyanCell *self, GtkSnapshot *snapshot)
{
  GtkWidget *widget = GTK_WIDGET (self);
  gboolean from_right = gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL;
  int width = gtk_widget_get_width (widget), height = gtk_widget_get_height (widget);
  int size = banyan_look_icon (self->look), name_x = size + GAP, name_width, widths[BANYAN_N_FIELDS] = { width };
  gboolean list = self->look->kind == BANYAN_LOOK_LIST, chevron;
  g_autofree char *name = NULL;
  GdkRGBA color;

  chevron = !list && banyan_file_is_folder (self->file);
  name = banyan_file_dup_display_name (self->file);
  gtk_widget_get_color (widget, &color);

  draw_picture (self, snapshot, size, from_right ? width - size : 0, (height - size) / 2, banyan_look_emblem (self->look), 3);

  /* Both ends of a name tell files apart: the number and the extension are at the end. */
  if (list)
    banyan_fields_fill (self->look->own, width, widths);
  name_width = MAX (0, widths[BANYAN_FIELD_NAME] - name_x - (chevron ? CHEVRON + GAP : 0) - (list ? BANYAN_FIELD_PAD : 0));
  if (self->look->renaming != self->file)
    draw_text (widget, snapshot, name, PANGO_ELLIPSIZE_MIDDLE, from_right, from_right ? width - name_x - name_width : name_x,
               name_width, &color);
  if (list)
    draw_fields (self, snapshot, widths, &color);

  if (chevron)
    {
      color.alpha *= 0.7F;
      banyan_icons_draw_symbolic (widget, snapshot, "pan-end-symbolic", CHEVRON, from_right ? 0 : width - CHEVRON,
                                  (height - CHEVRON) / 2, &color);
    }
}

static void
banyan_cell_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanCell *self = BANYAN_CELL (widget);
  gboolean hidden;

  if (self->file == NULL)
    return;
  hidden = banyan_file_is_hidden (self->file);
  if (hidden)
    gtk_snapshot_push_opacity (snapshot, HIDDEN_OPACITY);
  if (banyan_look_is_tile (self->look))
    draw_tile (self, snapshot);
  else
    draw_row (self, snapshot);
  if (hidden)
    gtk_snapshot_pop (snapshot);
}

static void
banyan_cell_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                     int *minimum_baseline, int *natural_baseline)
{
  BanyanCell *self = BANYAN_CELL (widget);

  if (self->look->kind == BANYAN_LOOK_STRIP)
    *minimum = *natural = orientation == GTK_ORIENTATION_VERTICAL ? strip_height (self) : banyan_look_tile (self->look);
  else if (self->look->kind == BANYAN_LOOK_ICONS)
    *minimum = *natural = orientation == GTK_ORIENTATION_VERTICAL ? tile_height (self) : banyan_look_tile (self->look);
  else if (orientation == GTK_ORIENTATION_VERTICAL)
    *minimum = *natural = self->look->row_height;
  else
    *minimum = *natural = banyan_look_icon (self->look) + GAP + NAME_MIN + GAP + CHEVRON;
}

static void
cell_drop_thumb (BanyanCell *self)
{
  g_clear_pointer (&self->thumb, banyan_thumb_let_go);
}

static void
thumb_came (gpointer data)
{
  gtk_widget_queue_draw (GTK_WIDGET (data));
}

/* How many pixels of the screen the longer side of most pictures has in a place so WIDE and HIGH. */
static int
thumb_pixels (GtkWidget *widget, int width, int height)
{
  GtkNative *native = gtk_widget_get_native (widget);
  GdkSurface *surface = native != NULL ? gtk_native_get_surface (native) : NULL;
  double scale = surface != NULL ? gdk_surface_get_scale (surface) : 1;
  int pixels = (int) (MAX (height, MIN (height * 4 / 3, width)) * scale);

  /* A small icon is no better for more than 256 of them, whatever the screen, and there are many small ones. */
  return height > THUMB_LARGE ? pixels : MIN (256, pixels);
}

/* Holds the thumbnail the file has now, if it is in sight and may have one, and no other. What it held before is of the same
 * file, if perhaps by another name: with another file it was let go of. */
static void
cell_follow_thumb (BanyanCell *self)
{
  const BanyanDetails *details = self->file != NULL ? banyan_file_get_details (self->file) : NULL;
  int width, height, pixels = 0;
  g_autoptr (GFile) location = NULL;
  BanyanThumb *before;

  /* Nobody makes one of a text, which has the icon of its kind without a question; nor of nothing. */
  if (details != NULL && details->size > 0 && banyan_look_thumb (self->look, &width, &height)
      && gtk_widget_get_mapped (GTK_WIDGET (self)))
    {
      BanyanKind kind = banyan_file_get_kind (self->file);

      if ((kind == BANYAN_KIND_FILE || kind == BANYAN_KIND_LINK_FILE)
          && !g_str_has_prefix (banyan_type_of_name (banyan_file_get_name (self->file), kind), "text/"))
        /* In the strip they are more than it needs: that is what the large picture above it begins with. */
        pixels = self->look->kind == BANYAN_LOOK_STRIP ? 256 : thumb_pixels (GTK_WIDGET (self), width, height);
    }
  if (pixels == 0)
    {
      cell_drop_thumb (self);
      return;
    }
  location = banyan_cell_dup_location (self);
  if (self->thumb != NULL && banyan_thumb_is_of (self->thumb, location, banyan_details_get_stamp (details), pixels))
    return;
  before = self->thumb;
  self->thumb = banyan_thumb_hold (location, banyan_details_get_stamp (details), pixels, FALSE, thumb_came, self);
  /* No thumbnail is to be shown. */
  if (self->thumb == NULL)
    g_clear_pointer (&before, banyan_thumb_let_go);
  else if (banyan_thumb_stand_in (self->thumb, before))
    g_debug ("'%s' as it was", banyan_file_get_name (self->file));
}

static void
banyan_cell_map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_cell_parent_class)->map (widget);
  cell_follow_thumb (BANYAN_CELL (widget));
}

static void
banyan_cell_unmap (GtkWidget *widget)
{
  cell_drop_thumb (BANYAN_CELL (widget));
  GTK_WIDGET_CLASS (banyan_cell_parent_class)->unmap (widget);
}

static void
banyan_cell_update (BanyanCell *self)
{
  g_autofree char *name = self->file != NULL ? banyan_file_dup_display_name (self->file) : NULL;

  /* A row with no text in it has to tell its name to a screen reader. */
  gtk_list_item_set_accessible_label (self->item, name != NULL ? name : "");
  if (self->look->kind == BANYAN_LOOK_LIST)
    {
      g_autoptr (GDateTime) now = g_date_time_new_now_local ();
      g_autofree char *modified = self->file != NULL ? banyan_words_for_modified (self->file, now) : NULL;
      g_autofree char *size = self->file != NULL ? banyan_words_for_size (self->file) : NULL;
      g_autofree char *type = self->file != NULL ? banyan_words_for_type (self->file) : NULL;
      g_autofree char *fields = self->file != NULL ? g_strjoin (", ", modified, size, type, NULL) : NULL;

      gtk_list_item_set_accessible_description (self->item, fields != NULL ? fields : "");
    }
  if (self->look->kind == BANYAN_LOOK_ICONS && name != NULL && self->name != g_str_hash (name))
    {
      self->name = g_str_hash (name);
      gtk_widget_queue_resize (GTK_WIDGET (self));
    }
  cell_follow_thumb (self);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
cell_let_go (BanyanCell *self)
{
  if (self->file == NULL)
    return;
  cell_drop_thumb (self);
  g_clear_signal_handler (&self->changed_id, self->file);
  banyan_folder_drop_details (self->folder, self->file);
  g_clear_object (&self->file);
  g_clear_object (&self->folder);
}

/* FILE of FOLDER, or NULL and NULL: nothing. */
void
banyan_cell_set_file (BanyanCell *self, BanyanFolder *folder, BanyanFile *file)
{
  g_return_if_fail (BANYAN_IS_CELL (self));

  cell_let_go (self);
  cell_space (self);
  if (file != NULL)
    {
      self->file = g_object_ref (file);
      self->folder = g_object_ref (folder);
      self->changed_id = g_signal_connect_swapped (file, "changed", G_CALLBACK (banyan_cell_update), self);
      banyan_folder_want_details (folder, file);
    }
  banyan_cell_update (self);
}

/* The place in the list of the file it shows. */
guint
banyan_cell_get_position (BanyanCell *self)
{
  return gtk_list_item_get_position (self->item);
}

/* NULL: it shows none now. */
BanyanFile *
banyan_cell_get_file (BanyanCell *self)
{
  return self->file;
}

GFile *
banyan_cell_dup_location (BanyanCell *self)
{
  g_return_val_if_fail (BANYAN_IS_CELL (self) && self->file != NULL, NULL);

  return g_file_get_child (banyan_folder_get_dir (self->folder), banyan_file_get_name (self->file));
}

/* Where the name of the file stands, and has room to be longer; in a row as high as that. */
void
banyan_cell_get_name_place (BanyanCell *self, GdkRectangle *place)
{
  GtkWidget *widget = GTK_WIDGET (self);
  int width = gtk_widget_get_width (widget), height = gtk_widget_get_height (widget);
  int before = banyan_look_icon (self->look) + GAP, widths[BANYAN_N_FIELDS] = { width };

  g_return_if_fail (BANYAN_IS_CELL (self));

  if (banyan_look_is_tile (self->look))
    {
      int top = (self->look->kind == BANYAN_LOOK_STRIP ? STRIP_PAD : TILE_PAD) + banyan_look_icon (self->look) + TILE_GAP;

      /* In a strip without names it lies over the picture. */
      *place = (GdkRectangle) { 0, self->look->names ? top : MAX (0, height - 2 * TILE_GAP - STRIP_PAD * 2), width, 0 };
      place->height = MAX (0, height - place->y);
      return;
    }
  if (self->look->kind == BANYAN_LOOK_LIST)
    banyan_fields_fill (self->look->own, width, widths);
  *place = (GdkRectangle) { before, 0, MAX (0, widths[BANYAN_FIELD_NAME] - before), height };
  if (gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL)
    place->x = width - before - place->width;
}

/* The listing has changed the look of all its cells, or of which files there are thumbnails. */
void
banyan_cell_look_changed (BanyanCell *self)
{
  g_return_if_fail (BANYAN_IS_CELL (self));

  cell_space (self);
  cell_follow_thumb (self);
  gtk_widget_queue_resize (GTK_WIDGET (self));
}

static void
banyan_cell_dispose (GObject *object)
{
  /* The list item may be on its way out as well: only the file is let go. */
  cell_let_go (BANYAN_CELL (object));
  G_OBJECT_CLASS (banyan_cell_parent_class)->dispose (object);
}

static void
banyan_cell_finalize (GObject *object)
{
  banyan_look_unref (BANYAN_CELL (object)->look);
  G_OBJECT_CLASS (banyan_cell_parent_class)->finalize (object);
}

static void
banyan_cell_class_init (BanyanCellClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_cell_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_cell_finalize;
  widget_class->snapshot = banyan_cell_snapshot;
  widget_class->measure = banyan_cell_measure;
  widget_class->map = banyan_cell_map;
  widget_class->unmap = banyan_cell_unmap;
  gtk_widget_class_set_css_name (widget_class, "cell");
}

static void
banyan_cell_init (BanyanCell *self)
{
}

/* The child of ITEM, which it has to be given to. LOOK may change: banyan_cell_look_changed(). */
GtkWidget *
banyan_cell_new (GtkListItem *item, BanyanLook *look)
{
  BanyanCell *self = g_object_new (BANYAN_TYPE_CELL, NULL);

  self->item = item;
  self->look = banyan_look_ref (look);
  return GTK_WIDGET (self);
}
