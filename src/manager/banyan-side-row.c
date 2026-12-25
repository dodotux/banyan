/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One row of the sidebar: the heading of a section, a place, or a line that says what to do with an empty
 * section. The first row is the name of the whole, with the sign of Banyan: it is the heading of the places when
 * they come first, as the folders below it need no other, and else a row for itself. It draws itself for the whole width it is told and cut by its own: while the sidebar goes from its
 * names to its icons alone and back, the names fade and nothing moves.
 */
#include "banyan-side-row.h"
#include "banyan-icons.h"
#include "banyan-logo.h"
#include "banyan-style.h"

#define ICON 16
#define ICON_X 8
#define NAME_X 32
#define NAME_END 8
#define HEADING_HEIGHT 28
#define SPOT_HEIGHT_MIN 26
#define ARROW 12
/* What all of it is called, places, favorites and devices, and the size of the sign beside that. */
#define WHOLE_NAME "My Island"
#define LOGO 20
#define LOGO_X 6
/* How full a disk is. */
#define USED_WIDTH 44
#define USED_HEIGHT 3
/* In a narrower row the name needs the room more. */
#define USED_ROW_MIN 157
/* A disk that is not connected, a folder that is not there. */
#define AWAY_OPACITY 0.5

struct _BanyanSideRow
{
  GtkWidget parent_instance;

  BanyanSection section;
  BanyanSpot *spot; /* NULL: a heading or a hint */
  char *text;
  gboolean heading;
  gboolean top;   /* it says the name of the whole */
  gboolean first; /* the heading nothing stands above */
  gboolean folded;
  int height; /* of a list's row */
  int whole;  /* the width it is drawn for */
};

G_DEFINE_FINAL_TYPE (BanyanSideRow, banyan_side_row, GTK_TYPE_WIDGET)

static void
banyan_side_row_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                         int *minimum_baseline, int *natural_baseline)
{
  BanyanSideRow *self = BANYAN_SIDE_ROW (widget);

  if (orientation == GTK_ORIENTATION_HORIZONTAL)
    *minimum = *natural = BANYAN_SIDE_ROW_ICONS;
  else
    *minimum = *natural = self->heading || self->top ? HEADING_HEIGHT : MAX (SPOT_HEIGHT_MIN, self->height);
}

/* How much of the names is seen: 0 with the icons alone. */
static double
names_seen (BanyanSideRow *self)
{
  int all = self->whole - BANYAN_SIDE_ROW_ICONS, now = gtk_widget_get_width (GTK_WIDGET (self)) - BANYAN_SIDE_ROW_ICONS;

  return all > 0 ? CLAMP ((double) now / all, 0, 1) : 0;
}

static gboolean
shows_used (BanyanSideRow *self)
{
  return self->spot != NULL && self->spot->used >= 0 && self->whole >= USED_ROW_MIN;
}

static void
fill (GtkSnapshot *snapshot, const GdkRGBA *color, double x, double y, double width, double height)
{
  gtk_snapshot_append_color (snapshot, color, &GRAPHENE_RECT_INIT ((float) x, (float) y, (float) width, (float) height));
}

static void
draw_used (BanyanSideRow *self, GtkSnapshot *snapshot, int height, const GdkRGBA *color, double names)
{
  GdkRGBA back = *color, full;
  double x = self->whole - NAME_END - USED_WIDTH, y = (height - USED_HEIGHT) / 2;

  back.alpha *= 0.18F;
  banyan_style_get_mark (GTK_WIDGET (self), &full);
  full.alpha *= (float) names;
  fill (snapshot, &back, x, y, USED_WIDTH, USED_HEIGHT);
  fill (snapshot, &full, x, y, MAX (1, USED_WIDTH * self->spot->used), USED_HEIGHT);
}

static void
banyan_side_row_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanSideRow *self = BANYAN_SIDE_ROW (widget);
  int width = gtk_widget_get_width (widget), height = gtk_widget_get_height (widget), text_height;
  /* The heading of a section stands close to its rows, the name of the whole in the middle. */
  gboolean low = self->heading && !self->top;
  int name_x = self->spot != NULL || self->top ? NAME_X : ICON_X, name_width = self->whole - name_x - NAME_END;
  double names = names_seen (self);
  gboolean used = shows_used (self);
  gboolean over = (gtk_widget_get_state_flags (widget) & GTK_STATE_FLAG_PRELIGHT) != 0;
  g_autoptr (PangoLayout) layout = NULL;
  GdkRGBA color;

  gtk_widget_get_color (widget, &color);
  if (self->spot != NULL && !self->spot->here)
    color.alpha *= (float) AWAY_OPACITY;
  gtk_snapshot_push_clip (snapshot, &GRAPHENE_RECT_INIT (0, 0, (float) width, (float) height));
  if (self->top)
    {
      GdkRGBA mark;

      banyan_style_get_mark (widget, &mark);
      gtk_snapshot_save (snapshot);
      gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT (LOGO_X, (float) ((height - LOGO) / 2)));
      banyan_logo_draw (snapshot, LOGO, &mark);
      gtk_snapshot_restore (snapshot);
    }
  else if (self->heading && names < 1 && !self->first)
    {
      GdkRGBA line = color;

      line.alpha *= (float) (0.25 * (1 - names));
      fill (snapshot, &line, 4, height / 2, width - 8, 1);
    }
  if (self->spot != NULL)
    {
      g_autoptr (GdkPaintable) picture = banyan_icons_get (widget, self->spot->icon, ICON);

      if (picture != NULL)
        {
          gtk_snapshot_save (snapshot);
          gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) ICON_X, (float) ((height - ICON) / 2)));
          /* An icon theme without the one-colour kind gives its own colours. */
          if (GTK_IS_SYMBOLIC_PAINTABLE (picture))
            gtk_symbolic_paintable_snapshot_symbolic (GTK_SYMBOLIC_PAINTABLE (picture), snapshot, ICON, ICON, &color, 1);
          else
            gdk_paintable_snapshot (picture, snapshot, ICON, ICON);
          gtk_snapshot_restore (snapshot);
        }
    }
  if (names > 0)
    {
      color.alpha *= (float) names;
      if (used)
        name_width -= USED_WIDTH + NAME_END;
      if (self->heading)
        name_width -= ARROW + NAME_END;
      layout = gtk_widget_create_pango_layout (widget, self->spot != NULL ? self->spot->name : self->top ? WHOLE_NAME : self->text);
      pango_layout_set_single_paragraph_mode (layout, TRUE);
      pango_layout_set_ellipsize (layout, self->spot != NULL ? PANGO_ELLIPSIZE_MIDDLE : PANGO_ELLIPSIZE_END);
      pango_layout_set_width (layout, name_width * PANGO_SCALE);
      pango_layout_get_pixel_size (layout, NULL, &text_height);
      gtk_snapshot_save (snapshot);
      gtk_snapshot_translate (snapshot, &GRAPHENE_POINT_INIT ((float) name_x, (float) (low ? height - text_height - 4
                                                                                          : (height - text_height) / 2)));
      gtk_snapshot_append_layout (snapshot, layout, &color);
      gtk_snapshot_restore (snapshot);
      if (used)
        draw_used (self, snapshot, height, &color, names);
      if (self->heading && (self->folded || over || gtk_widget_has_visible_focus (widget)))
        banyan_icons_draw_symbolic (widget, snapshot, self->folded ? "pan-end-symbolic" : "pan-down-symbolic", ARROW,
                                    self->whole - NAME_END - ARROW, low ? height - ARROW - 6 : (height - ARROW) / 2, &color);
    }
  gtk_snapshot_pop (snapshot);
}

/* The name, where it is not seen or not whole. */
static gboolean
side_row_tooltip (BanyanSideRow *self, int x, int y, gboolean keyboard, GtkTooltip *tooltip)
{
  g_autoptr (PangoLayout) layout = NULL;
  int text_width, room = self->whole - NAME_X - NAME_END;

  if (self->spot == NULL)
    return FALSE;
  layout = gtk_widget_create_pango_layout (GTK_WIDGET (self), self->spot->name);
  pango_layout_get_pixel_size (layout, &text_width, NULL);
  if (shows_used (self))
    room -= USED_WIDTH + NAME_END;
  if (names_seen (self) >= 1 && text_width <= room)
    return FALSE;
  gtk_tooltip_set_text (tooltip, self->spot->name);
  return TRUE;
}

static void
state_flags_changed (GtkWidget *widget, GtkStateFlags before)
{
  /* The arrow of a heading comes with the pointer. */
  if (BANYAN_SIDE_ROW (widget)->heading)
    gtk_widget_queue_draw (widget);
  GTK_WIDGET_CLASS (banyan_side_row_parent_class)->state_flags_changed (widget, before);
}

static void
banyan_side_row_finalize (GObject *object)
{
  BanyanSideRow *self = BANYAN_SIDE_ROW (object);

  g_clear_pointer (&self->spot, banyan_spot_free);
  g_free (self->text);
  G_OBJECT_CLASS (banyan_side_row_parent_class)->finalize (object);
}

static void
banyan_side_row_class_init (BanyanSideRowClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->finalize = banyan_side_row_finalize;
  widget_class->measure = banyan_side_row_measure;
  widget_class->snapshot = banyan_side_row_snapshot;
  widget_class->state_flags_changed = state_flags_changed;
  gtk_widget_class_set_css_name (widget_class, "place");
}

static void
banyan_side_row_init (BanyanSideRow *self)
{
}

static BanyanSideRow *
row_new (BanyanSection section, GtkAccessibleRole role, const char *css_class)
{
  BanyanSideRow *self = g_object_new (BANYAN_TYPE_SIDE_ROW, "accessible-role", role, NULL);

  self->section = section;
  if (css_class != NULL)
    gtk_widget_add_css_class (GTK_WIDGET (self), css_class);
  return self;
}

GtkWidget *
banyan_side_row_new_heading (BanyanSection section)
{
  BanyanSideRow *self = row_new (section, GTK_ACCESSIBLE_ROLE_BUTTON, "heading");

  self->heading = TRUE;
  self->text = g_strdup (banyan_section_name (section));
  gtk_widget_set_focusable (GTK_WIDGET (self), TRUE);
  gtk_accessible_update_property (GTK_ACCESSIBLE (self), GTK_ACCESSIBLE_PROPERTY_LABEL, self->text, -1);
  return GTK_WIDGET (self);
}

/* The name of the whole where no section has it for its heading: there is nothing to do with it. */
GtkWidget *
banyan_side_row_new_top (void)
{
  BanyanSideRow *self = row_new (BANYAN_SECTION_PLACES, GTK_ACCESSIBLE_ROLE_LABEL, "heading");

  self->top = TRUE;
  gtk_widget_add_css_class (GTK_WIDGET (self), "top");
  gtk_accessible_update_property (GTK_ACCESSIBLE (self), GTK_ACCESSIBLE_PROPERTY_LABEL, WHOLE_NAME, -1);
  return GTK_WIDGET (self);
}

GtkWidget *
banyan_side_row_new_hint (BanyanSection section, const char *text)
{
  BanyanSideRow *self = row_new (section, GTK_ACCESSIBLE_ROLE_LABEL, "hint");

  self->text = g_strdup (text);
  gtk_accessible_update_property (GTK_ACCESSIBLE (self), GTK_ACCESSIBLE_PROPERTY_LABEL, text, -1);
  return GTK_WIDGET (self);
}

GtkWidget *
banyan_side_row_new_spot (const BanyanSpot *spot)
{
  BanyanSideRow *self = row_new (spot->section, GTK_ACCESSIBLE_ROLE_LINK, NULL);

  gtk_widget_set_focusable (GTK_WIDGET (self), TRUE);
  gtk_widget_set_has_tooltip (GTK_WIDGET (self), TRUE);
  g_signal_connect (self, "query-tooltip", G_CALLBACK (side_row_tooltip), NULL);
  banyan_side_row_set_spot (self, spot);
  return GTK_WIDGET (self);
}

BanyanSection
banyan_side_row_get_section (BanyanSideRow *self)
{
  return self->section;
}

gboolean
banyan_side_row_is_heading (BanyanSideRow *self)
{
  return self->heading;
}

/* It is the one of banyan_side_row_new_top(), of no section. */
gboolean
banyan_side_row_is_top (BanyanSideRow *self)
{
  return self->top && !self->heading;
}

/* NULL: a heading or a hint. It belongs to SELF. */
const BanyanSpot *
banyan_side_row_get_spot (BanyanSideRow *self)
{
  return self->spot;
}

void
banyan_side_row_set_spot (BanyanSideRow *self, const BanyanSpot *spot)
{
  g_clear_pointer (&self->spot, banyan_spot_free);
  self->spot = banyan_spot_copy (spot);
  gtk_accessible_update_property (GTK_ACCESSIBLE (self), GTK_ACCESSIBLE_PROPERTY_LABEL, spot->name, -1);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* FIRST: nothing stands above it. The places have the name of the whole for their heading then. */
void
banyan_side_row_set_heading (BanyanSideRow *self, gboolean first, gboolean folded)
{
  self->first = first;
  self->folded = folded;
  self->top = first && self->section == BANYAN_SECTION_PLACES;
  if (self->top)
    gtk_widget_add_css_class (GTK_WIDGET (self), "top");
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), "top");
  gtk_accessible_update_property (GTK_ACCESSIBLE (self), GTK_ACCESSIBLE_PROPERTY_LABEL, self->top ? WHOLE_NAME : self->text, -1);
  gtk_accessible_update_state (GTK_ACCESSIBLE (self), GTK_ACCESSIBLE_STATE_EXPANDED, !folded, -1);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

/* HEIGHT is that of the rows of the folders: a place is as high, but for the lowest of them. */
void
banyan_side_row_set_height (BanyanSideRow *self, int height)
{
  if (self->height == height)
    return;
  self->height = height;
  gtk_widget_queue_resize (GTK_WIDGET (self));
}

/* WHOLE is the width of a row with all of its name: it has less of it while the sidebar goes to its icons. */
void
banyan_side_row_set_whole (BanyanSideRow *self, int whole)
{
  if (self->whole == whole)
    return;
  self->whole = whole;
  gtk_widget_queue_draw (GTK_WIDGET (self));
}
