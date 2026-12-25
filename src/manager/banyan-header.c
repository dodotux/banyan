/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The names of the fields above the list, each where the field stands in the rows below. A click on one sorts by
 * it, a second click turns the order round: it writes the settings, and shows what they say with an arrow. No key
 * leads here, as the view options sort too. The edge before a field is dragged to make it wider or narrower, at the
 * cost of the name; a double click there undoes that. All windows have the same widths.
 *
 * Signal: "resized", the widths in the look are others now, and the rows have to go by them.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-header.h"

/* From the edge of the listing to where the rows begin: their margin and their padding. */
#define SIDE 10
/* So close to an edge the pointer takes hold of it. */
#define EDGE_REACH 4

struct _BanyanHeader
{
  GtkWidget parent_instance;

  GSettings *settings;
  BanyanLook *look;
  GtkWidget *buttons[BANYAN_N_FIELDS];
  GtkWidget *arrows[BANYAN_N_FIELDS];
  BanyanState *state;
  int last_width;
  BanyanField dragged; /* the edge before this field; that of the name: none */
  int drag_width, drag_most;
};

enum
{
  RESIZED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

static const struct
{
  const char *name;
  const char *sort_by; /* the nick of the key of that name */
} fields[BANYAN_N_FIELDS] = {
  [BANYAN_FIELD_NAME] = { "Name", "name" },
  [BANYAN_FIELD_MODIFIED] = { "Modified", "modified" },
  [BANYAN_FIELD_SIZE] = { "Size", "size" },
  [BANYAN_FIELD_TYPE] = { "Type", "type" },
};

G_DEFINE_FINAL_TYPE (BanyanHeader, banyan_header, GTK_TYPE_WIDGET)

static void
header_update (BanyanHeader *self)
{
  g_autofree char *by = g_settings_get_string (self->settings, "sort-by");
  gboolean reversed = g_settings_get_boolean (self->settings, "sort-reversed");

  for (int i = 0; i < BANYAN_N_FIELDS; i++)
    {
      gboolean sorted = g_str_equal (by, fields[i].sort_by);

      if (sorted)
        gtk_widget_add_css_class (self->buttons[i], "sorted");
      else
        gtk_widget_remove_css_class (self->buttons[i], "sorted");
      gtk_image_set_from_icon_name (GTK_IMAGE (self->arrows[i]), reversed ? "pan-down-symbolic" : "pan-up-symbolic");
      gtk_widget_set_visible (self->arrows[i], sorted);
      gtk_accessible_update_state (GTK_ACCESSIBLE (self->buttons[i]), GTK_ACCESSIBLE_STATE_PRESSED,
                                   sorted ? GTK_ACCESSIBLE_TRISTATE_TRUE : GTK_ACCESSIBLE_TRISTATE_FALSE, -1);
    }
}

static void
field_clicked (GtkWidget *button, BanyanHeader *self)
{
  g_autofree char *by = g_settings_get_string (self->settings, "sort-by");
  int i = 0;

  while (self->buttons[i] != button)
    i++;
  if (g_str_equal (by, fields[i].sort_by))
    {
      g_settings_set_boolean (self->settings, "sort-reversed", !g_settings_get_boolean (self->settings, "sort-reversed"));
      return;
    }
  g_settings_set_boolean (self->settings, "sort-reversed", FALSE);
  g_settings_set_string (self->settings, "sort-by", fields[i].sort_by);
}

/* The edges */

/* The field whose edge is at X; that of the name, which has none: there is no edge. */
static BanyanField
edge_at (BanyanHeader *self, double x)
{
  GtkWidget *widget = GTK_WIDGET (self);
  int widths[BANYAN_N_FIELDS], width = gtk_widget_get_width (widget), edge = SIDE;

  if (gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL)
    x = width - x;
  banyan_fields_fill (self->look->own, MAX (0, width - 2 * SIDE), widths);
  for (int i = BANYAN_FIELD_NAME + 1; i < BANYAN_N_FIELDS; i++)
    {
      edge += widths[i - 1];
      if (widths[i] > 0 && ABS (x - edge) <= EDGE_REACH)
        return i;
    }
  return BANYAN_FIELD_NAME;
}

static void
header_set_width (BanyanHeader *self, BanyanField field, int width)
{
  if (width == self->look->own[field])
    return;
  self->look->own[field] = width;
  self->last_width = 0;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
  g_signal_emit (self, signals[RESIZED], 0);
}

/* What another window has made of them, or this one. */
static void
state_changed (BanyanHeader *self)
{
  const int *own = banyan_state_get_fields (self->state);

  for (int i = BANYAN_FIELD_NAME + 1; i < BANYAN_N_FIELDS; i++)
    header_set_width (self, i, own[i]);
}

static void
pointer_moved (BanyanHeader *self, double x, double y)
{
  gboolean edge = self->dragged != BANYAN_FIELD_NAME || edge_at (self, x) != BANYAN_FIELD_NAME;

  gtk_widget_set_cursor_from_name (GTK_WIDGET (self), edge ? "col-resize" : NULL);
}

static void
edge_drag_begin (GtkGestureDrag *gesture, double x, double y, BanyanHeader *self)
{
  int widths[BANYAN_N_FIELDS];

  self->dragged = edge_at (self, x);
  if (self->dragged == BANYAN_FIELD_NAME)
    {
      gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_DENIED);
      return;
    }
  gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  banyan_fields_fill (self->look->own, MAX (0, gtk_widget_get_width (GTK_WIDGET (self)) - 2 * SIDE), widths);
  self->drag_width = self->look->own[self->dragged];
  /* No field goes for the sake of another. */
  self->drag_most = MIN (BANYAN_FIELD_MAX, self->drag_width + MAX (0, widths[BANYAN_FIELD_NAME] - BANYAN_FIELD_NAME_MIN));
}

static void
edge_drag_update (GtkGestureDrag *gesture, double dx, double dy, BanyanHeader *self)
{
  if (self->dragged == BANYAN_FIELD_NAME)
    return;
  if (gtk_widget_get_direction (GTK_WIDGET (self)) == GTK_TEXT_DIR_RTL)
    dx = -dx;
  /* A click on the edge is no drag. */
  if (self->look->own[self->dragged] == self->drag_width && ABS (dx) < 2)
    return;
  header_set_width (self, self->dragged, CLAMP (self->drag_width - (int) dx, BANYAN_FIELD_MIN, self->drag_most));
}

/* Remembered once it is where the user wants it. */
static void
edge_drag_end (GtkGestureDrag *gesture, double dx, double dy, BanyanHeader *self)
{
  BanyanField field = self->dragged;

  self->dragged = BANYAN_FIELD_NAME;
  if (field != BANYAN_FIELD_NAME)
    banyan_state_set_field (self->state, field, self->look->own[field]);
}

static void
edge_pressed (GtkGestureClick *gesture, int n_press, double x, double y, BanyanHeader *self)
{
  BanyanField field = edge_at (self, x);

  if (field == BANYAN_FIELD_NAME || n_press != 2)
    return;
  /* The second press has taken the edge as well: a hand that moves a little would put it back. */
  self->dragged = BANYAN_FIELD_NAME;
  banyan_state_set_field (self->state, field, banyan_field_width (field));
}

static void
banyan_header_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                       int *minimum_baseline, int *natural_baseline)
{
  *minimum = *natural = 0;
  for (GtkWidget *child = gtk_widget_get_first_child (widget); child != NULL; child = gtk_widget_get_next_sibling (child))
    {
      int child_minimum, child_natural;

      gtk_widget_measure (child, orientation, -1, &child_minimum, &child_natural, NULL, NULL);
      if (orientation == GTK_ORIENTATION_VERTICAL)
        {
          *minimum = MAX (*minimum, child_minimum);
          *natural = MAX (*natural, child_natural);
        }
    }
}

static void
banyan_header_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanHeader *self = BANYAN_HEADER (widget);
  gboolean from_right = gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL;
  int widths[BANYAN_N_FIELDS], x = SIDE;

  banyan_fields_fill (self->look->own, MAX (0, width - 2 * SIDE), widths);
  for (int i = 0; i < BANYAN_N_FIELDS; x += widths[i++])
    {
      gtk_widget_set_child_visible (self->buttons[i], widths[i] > 0);
      if (widths[i] > 0)
        gtk_widget_size_allocate (self->buttons[i],
                                  &(GtkAllocation) { from_right ? width - x - widths[i] : x, 0, widths[i], height }, -1);
    }
  if (width != self->last_width)
    g_debug ("fields %d %d %d %d", widths[BANYAN_FIELD_NAME], widths[BANYAN_FIELD_MODIFIED], widths[BANYAN_FIELD_SIZE],
             widths[BANYAN_FIELD_TYPE]);
  self->last_width = width;
}

static void
banyan_header_dispose (GObject *object)
{
  BanyanHeader *self = BANYAN_HEADER (object);

  for (int i = 0; i < BANYAN_N_FIELDS; i++)
    g_clear_pointer (&self->buttons[i], gtk_widget_unparent);
  g_clear_object (&self->settings);
  g_clear_object (&self->state);
  g_clear_pointer (&self->look, banyan_look_unref);
  G_OBJECT_CLASS (banyan_header_parent_class)->dispose (object);
}

static void
banyan_header_class_init (BanyanHeaderClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_header_dispose;
  GTK_WIDGET_CLASS (klass)->measure = banyan_header_measure;
  GTK_WIDGET_CLASS (klass)->size_allocate = banyan_header_size_allocate;
  gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "fields");

  signals[RESIZED] = g_signal_new ("resized", BANYAN_TYPE_HEADER, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
}

static void
banyan_header_init (BanyanHeader *self)
{
  GtkEventController *controllers[] = { gtk_event_controller_motion_new (), GTK_EVENT_CONTROLLER (gtk_gesture_click_new ()),
                                        GTK_EVENT_CONTROLLER (gtk_gesture_drag_new ()) };

  /* Before the buttons, which take a click for themselves. */
  for (guint i = 0; i < G_N_ELEMENTS (controllers); i++)
    {
      gtk_event_controller_set_propagation_phase (controllers[i], GTK_PHASE_CAPTURE);
      gtk_widget_add_controller (GTK_WIDGET (self), controllers[i]);
    }
  g_signal_connect_swapped (controllers[0], "motion", G_CALLBACK (pointer_moved), self);
  g_signal_connect (controllers[1], "pressed", G_CALLBACK (edge_pressed), self);
  g_signal_connect (controllers[2], "drag-begin", G_CALLBACK (edge_drag_begin), self);
  g_signal_connect (controllers[2], "drag-update", G_CALLBACK (edge_drag_update), self);
  g_signal_connect (controllers[2], "drag-end", G_CALLBACK (edge_drag_end), self);
  for (int i = 0; i < BANYAN_N_FIELDS; i++)
    {
      GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0), *label = gtk_label_new (fields[i].name);

      gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
      self->arrows[i] = gtk_image_new ();
      gtk_box_append (GTK_BOX (box), label);
      gtk_box_append (GTK_BOX (box), self->arrows[i]);
      gtk_widget_set_halign (box, i == BANYAN_FIELD_SIZE ? GTK_ALIGN_END : GTK_ALIGN_START);
      self->buttons[i] = gtk_button_new ();
      gtk_button_set_child (GTK_BUTTON (self->buttons[i]), box);
      gtk_widget_set_focusable (self->buttons[i], FALSE);
      if (i == BANYAN_FIELD_NAME)
        gtk_widget_add_css_class (self->buttons[i], "first");
      g_signal_connect (self->buttons[i], "clicked", G_CALLBACK (field_clicked), self);
      gtk_widget_set_parent (self->buttons[i], GTK_WIDGET (self));
    }
}

/* SETTINGS are Banyan's; LOOK is that of the rows below, and gets the widths that STATE remembers. */
GtkWidget *
banyan_header_new (GSettings *settings, BanyanLook *look, BanyanState *state)
{
  BanyanHeader *self = g_object_new (BANYAN_TYPE_HEADER, NULL);

  self->settings = g_object_ref (settings);
  self->look = banyan_look_ref (look);
  g_signal_connect_object (settings, "changed::sort-by", G_CALLBACK (header_update), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (settings, "changed::sort-reversed", G_CALLBACK (header_update), self, G_CONNECT_SWAPPED);
  self->state = g_object_ref (state);
  g_signal_connect_object (state, "fields", G_CALLBACK (state_changed), self, G_CONNECT_SWAPPED);
  state_changed (self);
  header_update (self);
  return GTK_WIDGET (self);
}
