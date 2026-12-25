/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The way to the open folder, a button for each folder from the first column on. What does not fit goes
 * from its beginning into a list behind "…". A click on the empty part, or banyan_path_edit(), turns it into
 * a line of text to copy or to type another path into.
 *
 * Signals: "go", with a folder that was clicked or a file whose path was typed, which is there; "closed",
 * when the text or that list was given up and the keys have to go somewhere. Property: "edited", there is text.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-path.h"
#include "banyan-icons.h"
#include "banyan-view.h"

#include <string.h>

/* Between two folders, with the chevron in it. */
#define GAP 12
#define CHEVRON 10
#define HEIGHT 22
#define WIDTH_MIN 60
/* A second click in this time makes it a double one, which is the window's. */
#define ALONE_MSEC 250

struct _BanyanPath
{
  GtkWidget parent_instance;

  GFile *root;
  GFile *dir;
  GPtrArray *crumbs; /* children, the first folder first */
  GtkWidget *more;
  int n_behind; /* so many of them are behind "…" */

  GtkWidget *entry; /* made when it is asked for */
  gboolean edited;
  GCancellable *cancellable;
  GtkGesture *beside; /* on the window, from the first text on; it listens while there is one */
  guint alone_id;
};

enum
{
  GO,
  CLOSED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

enum
{
  PROP_EDITED = 1,
  N_PROPS
};

static GParamSpec *props[N_PROPS];

G_DEFINE_FINAL_TYPE (BanyanPath, banyan_path, GTK_TYPE_WIDGET)

/* The crumbs */

static int
wide (GtkWidget *widget)
{
  int natural;

  gtk_widget_measure (widget, GTK_ORIENTATION_HORIZONTAL, -1, NULL, &natural, NULL, NULL);
  return natural;
}

static GFile *
crumb_file (GtkWidget *crumb)
{
  return g_object_get_data (G_OBJECT (crumb), "file");
}

static GtkLabel *
crumb_label (GtkWidget *crumb)
{
  return GTK_LABEL (gtk_button_get_child (GTK_BUTTON (crumb)));
}

/* It stands for FILE already, by the name that has now. */
static gboolean
crumb_fits (GtkWidget *crumb, GFile *file)
{
  g_autofree char *title = banyan_dir_title (file);

  return g_file_equal (file, crumb_file (crumb)) && g_str_equal (title, gtk_label_get_label (crumb_label (crumb)));
}

static void
crumb_clicked (GtkWidget *crumb, BanyanPath *self)
{
  g_autoptr (GFile) file = g_object_ref (crumb_file (crumb));

  gtk_menu_button_popdown (GTK_MENU_BUTTON (self->more));
  g_signal_emit (self, signals[GO], 0, file);
}

static GtkWidget *
crumb_new (BanyanPath *self, GFile *file)
{
  g_autofree char *title = banyan_dir_title (file);
  GtkWidget *crumb = gtk_button_new (), *label = gtk_label_new (title);

  gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
  gtk_button_set_child (GTK_BUTTON (crumb), label);
  gtk_widget_add_css_class (crumb, "crumb");
  gtk_widget_set_focus_on_click (crumb, FALSE);
  g_object_set_data_full (G_OBJECT (crumb), "file", g_object_ref (file), g_object_unref);
  g_signal_connect (crumb, "clicked", G_CALLBACK (crumb_clicked), self);
  return crumb;
}

static void
more_closed (BanyanPath *self)
{
  g_signal_emit (self, signals[CLOSED], 0);
}

/* The folders behind "…", the nearest first. */
static void
more_popup (GtkMenuButton *button, gpointer data)
{
  BanyanPath *self = data;
  GtkWidget *popover = gtk_popover_new (), *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  /* The path may be shorter than when it was last laid out. */
  for (int i = MIN (self->n_behind, (int) self->crumbs->len) - 1; i >= 0; i--)
    {
      GtkWidget *crumb = crumb_new (self, crumb_file (self->crumbs->pdata[i]));

      gtk_label_set_max_width_chars (crumb_label (crumb), 40);
      gtk_widget_set_halign (GTK_WIDGET (crumb_label (crumb)), GTK_ALIGN_START);
      gtk_box_append (GTK_BOX (box), crumb);
    }
  gtk_popover_set_child (GTK_POPOVER (popover), box);
  g_signal_connect_object (popover, "closed", G_CALLBACK (more_closed), self, G_CONNECT_SWAPPED);
  gtk_menu_button_set_popover (button, popover);
}

/* The way from ROOT to DIR, which is in it or is it. */
void
banyan_path_set (BanyanPath *self, GFile *root, GFile *dir)
{
  g_autoptr (GPtrArray) way = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GString) text = g_string_new (NULL);
  guint keep = 0;

  g_return_if_fail (BANYAN_IS_PATH (self));

  g_set_object (&self->root, root);
  g_set_object (&self->dir, dir);
  for (GFile *at = g_object_ref (dir); at != NULL;)
    {
      GFile *up = g_file_equal (at, root) ? NULL : g_file_get_parent (at);

      g_ptr_array_insert (way, 0, at);
      at = up;
    }
  while (keep < way->len && keep < self->crumbs->len && crumb_fits (self->crumbs->pdata[keep], way->pdata[keep]))
    keep++;
  if (keep == way->len && keep == self->crumbs->len)
    return;
  g_ptr_array_set_size (self->crumbs, (int) keep);
  for (guint i = keep; i < way->len; i++)
    {
      GtkWidget *crumb = crumb_new (self, way->pdata[i]);

      gtk_widget_insert_before (crumb, GTK_WIDGET (self), self->entry);
      g_ptr_array_add (self->crumbs, crumb);
    }
  for (guint i = 0; i < way->len; i++)
    {
      if (i + 1 == way->len)
        gtk_widget_add_css_class (self->crumbs->pdata[i], "last");
      else
        gtk_widget_remove_css_class (self->crumbs->pdata[i], "last");
      g_string_append_printf (text, "%s%s", i > 0 ? "/" : "",
                              gtk_label_get_label (crumb_label (self->crumbs->pdata[i])));
    }
  g_debug ("path '%s'", text->str);
  gtk_menu_button_popdown (GTK_MENU_BUTTON (self->more));
  gtk_widget_queue_resize (GTK_WIDGET (self));
}

/* The text */

static void
path_forget (BanyanPath *self)
{
  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
}

static void
path_close (BanyanPath *self)
{
  if (!self->edited)
    return;
  self->edited = FALSE;
  path_forget (self);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (self->beside), GTK_PHASE_NONE);
  gtk_widget_set_visible (self->entry, FALSE);
  g_debug ("path as crumbs");
  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_EDITED]);
  gtk_widget_queue_resize (GTK_WIDGET (self));
}

/* Closed by the user, whose keys go back to the files. */
static void
path_give_up (BanyanPath *self)
{
  path_close (self);
  g_signal_emit (self, signals[CLOSED], 0);
}

static void
entry_changed (BanyanPath *self)
{
  path_forget (self);
  if (!gtk_widget_has_css_class (self->entry, "error"))
    return;
  gtk_widget_remove_css_class (self->entry, "error");
  gtk_widget_set_tooltip_text (self->entry, NULL);
  gtk_accessible_reset_state (GTK_ACCESSIBLE (self->entry), GTK_ACCESSIBLE_STATE_INVALID);
  g_debug ("path no longer refused");
}

static void
typed_known (GObject *source, GAsyncResult *result, gpointer data)
{
  GFile *file = G_FILE (source);
  g_autoptr (BanyanPath) self = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GFileInfo) info = g_file_query_info_finish (file, result, &error);

  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED) || !self->edited)
    return;
  if (info == NULL)
    {
      gtk_widget_add_css_class (self->entry, "error");
      gtk_widget_set_tooltip_text (self->entry, error->message);
      gtk_accessible_update_state (GTK_ACCESSIBLE (self->entry), GTK_ACCESSIBLE_STATE_INVALID, GTK_ACCESSIBLE_INVALID_TRUE, -1);
      g_debug ("path refused: %s", error->message);
      return;
    }
  path_give_up (self);
  g_signal_emit (self, signals[GO], 0, file);
}

/* What TEXT names: "~", a full path, an address, or else something in the open folder; before there is one,
 * in the home folder. */
static GFile *
file_of_text (BanyanPath *self, const char *text)
{
  g_autoptr (GFile) home = g_file_new_for_path (g_get_home_dir ());
  g_autofree char *name = NULL;

  if (text[0] == '/' || text[0] == '~' || strstr (text, "://") != NULL)
    return g_file_parse_name (text);
  name = g_filename_from_utf8 (text, -1, NULL, NULL, NULL);
  return g_file_resolve_relative_path (self->dir != NULL ? self->dir : home, name != NULL ? name : text);
}

/* The disk is asked in its own time: it may be one that does not answer. */
static void
entry_activated (BanyanPath *self)
{
  g_autofree char *text = g_strdup (gtk_editable_get_text (GTK_EDITABLE (self->entry)));
  g_autoptr (GFile) file = NULL;

  /* What was copied from a terminal comes with the end of its line and with spaces before it. A space at the
   * end may belong to the name. */
  g_strchug (text);
  while (text[0] != '\0' && strchr ("\r\n", text[strlen (text) - 1]) != NULL)
    text[strlen (text) - 1] = '\0';
  if (text[0] == '\0')
    {
      path_give_up (self);
      return;
    }
  file = file_of_text (self, text);
  path_forget (self);
  self->cancellable = g_cancellable_new ();
  g_file_query_info_async (file, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT,
                           self->cancellable, typed_known, g_object_ref (self));
}

static gboolean
entry_key_pressed (BanyanPath *self, guint keyval, guint keycode, GdkModifierType state)
{
  if (keyval != GDK_KEY_Escape)
    return GDK_EVENT_PROPAGATE;
  path_give_up (self);
  return GDK_EVENT_STOP;
}

static void
entry_copy (BanyanPath *self)
{
  gdk_clipboard_set_text (gtk_widget_get_clipboard (self->entry), gtk_editable_get_text (GTK_EDITABLE (self->entry)));
  path_give_up (self);
}

static gboolean
is_in_entry (BanyanPath *self, GtkWidget *widget)
{
  return widget != NULL && (widget == self->entry || gtk_widget_is_ancestor (widget, self->entry));
}

static void
focus_moved (BanyanPath *self)
{
  if (self->edited && !is_in_entry (self, gtk_root_get_focus (gtk_widget_get_root (GTK_WIDGET (self)))))
    path_close (self);
}

static void
pressed_beside (GtkGestureClick *gesture, int n_press, double x, double y, BanyanPath *self)
{
  GtkWidget *root = gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (gesture));

  if (!is_in_entry (self, gtk_widget_pick (root, x, y, GTK_PICK_DEFAULT)))
    path_give_up (self);
}

static void
path_make_entry (BanyanPath *self)
{
  GtkEventController *keys = gtk_event_controller_key_new ();

  self->entry = gtk_entry_new ();
  gtk_entry_set_icon_from_icon_name (GTK_ENTRY (self->entry), GTK_ENTRY_ICON_SECONDARY, "edit-copy-symbolic");
  gtk_entry_set_icon_tooltip_text (GTK_ENTRY (self->entry), GTK_ENTRY_ICON_SECONDARY, "Copy Path");
  gtk_accessible_update_property (GTK_ACCESSIBLE (self->entry), GTK_ACCESSIBLE_PROPERTY_LABEL, "Path", -1);
  /* It takes the room there is. */
  gtk_editable_set_width_chars (GTK_EDITABLE (self->entry), 1);
  g_signal_connect_swapped (self->entry, "activate", G_CALLBACK (entry_activated), self);
  g_signal_connect_swapped (self->entry, "changed", G_CALLBACK (entry_changed), self);
  g_signal_connect_swapped (self->entry, "icon-press", G_CALLBACK (entry_copy), self);
  gtk_event_controller_set_propagation_phase (keys, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (keys, "key-pressed", G_CALLBACK (entry_key_pressed), self);
  gtk_widget_add_controller (self->entry, keys);
  gtk_widget_set_parent (self->entry, GTK_WIDGET (self));
}

static void
path_listen_beside (BanyanPath *self)
{
  GtkWidget *root = GTK_WIDGET (gtk_widget_get_root (GTK_WIDGET (self)));

  self->beside = gtk_gesture_click_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (self->beside), 0);
  g_signal_connect (self->beside, "pressed", G_CALLBACK (pressed_beside), self);
  gtk_widget_add_controller (root, GTK_EVENT_CONTROLLER (self->beside));
  g_signal_connect_swapped (root, "notify::focus-widget", G_CALLBACK (focus_moved), self);
}

/* The path becomes text, all of it selected. */
void
banyan_path_edit (BanyanPath *self)
{
  g_autofree char *text = NULL;

  g_return_if_fail (BANYAN_IS_PATH (self));

  if (gtk_widget_get_root (GTK_WIDGET (self)) == NULL)
    return;
  g_clear_handle_id (&self->alone_id, g_source_remove);
  if (self->entry == NULL)
    path_make_entry (self);
  text = self->dir != NULL ? g_file_get_parse_name (self->dir) : g_strdup ("");
  gtk_editable_set_text (GTK_EDITABLE (self->entry), text);
  entry_changed (self);
  gtk_widget_set_visible (self->entry, TRUE);
  if (!self->edited)
    {
      self->edited = TRUE;
      if (self->beside == NULL)
        path_listen_beside (self);
      gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (self->beside), GTK_PHASE_CAPTURE);
      g_debug ("path as text '%s'", text);
      gtk_widget_queue_resize (GTK_WIDGET (self));
      /* A toolbar without the path shows it now, or it could not take the focus. */
      g_object_notify_by_pspec (G_OBJECT (self), props[PROP_EDITED]);
    }
  gtk_widget_grab_focus (self->entry);
  gtk_editable_select_region (GTK_EDITABLE (self->entry), 0, -1);
}

gboolean
banyan_path_is_edited (BanyanPath *self)
{
  g_return_val_if_fail (BANYAN_IS_PATH (self), FALSE);

  return self->edited;
}

/* The empty part */

static gboolean
was_alone (gpointer data)
{
  BanyanPath *self = data;

  self->alone_id = 0;
  banyan_path_edit (self);
  return G_SOURCE_REMOVE;
}

static void
path_pressed (GtkGesture *gesture, int n_press, double x, double y, BanyanPath *self)
{
  g_clear_handle_id (&self->alone_id, g_source_remove);
  if (self->edited || gtk_widget_pick (GTK_WIDGET (self), x, y, GTK_PICK_DEFAULT) != GTK_WIDGET (self))
    gtk_gesture_set_state (gesture, GTK_EVENT_SEQUENCE_DENIED);
}

static void
path_released (GtkGesture *gesture, int n_press, double x, double y, BanyanPath *self)
{
  g_clear_handle_id (&self->alone_id, g_source_remove);
  if (n_press == 1)
    self->alone_id = g_timeout_add (ALONE_MSEC, was_alone, self);
}

/* The widget */

static void
banyan_path_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                     int *minimum_baseline, int *natural_baseline)
{
  BanyanPath *self = BANYAN_PATH (widget);

  *minimum = *natural = 0;
  for (GtkWidget *child = gtk_widget_get_first_child (widget); child != NULL; child = gtk_widget_get_next_sibling (child))
    {
      int child_minimum, child_natural;

      gtk_widget_measure (child, orientation, -1, &child_minimum, &child_natural, NULL, NULL);
      if (orientation == GTK_ORIENTATION_VERTICAL)
        *minimum = MAX (*minimum, child_minimum);
      else if (child != self->entry && child != self->more)
        *natural += child_natural + GAP;
    }
  *minimum = MAX (*minimum, orientation == GTK_ORIENTATION_VERTICAL ? HEIGHT : WIDTH_MIN);
  *natural = MAX (*natural, *minimum);
}

static void
stand (GtkWidget *child, int room, int x, int width, int height)
{
  if (gtk_widget_get_direction (child) == GTK_TEXT_DIR_RTL)
    x = room - x - width;
  gtk_widget_size_allocate (child, &(GtkAllocation) { x, 0, width, height }, -1);
}

static void
banyan_path_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanPath *self = BANYAN_PATH (widget);
  int n = (int) self->crumbs->len, first = n - 1, more = wide (self->more), x = 0, used;

  if (self->edited)
    gtk_widget_size_allocate (self->entry, &(GtkAllocation) { 0, 0, width, height }, -1);
  if (n == 0)
    {
      gtk_widget_set_child_visible (self->more, FALSE);
      return;
    }
  /* From the end, as many as there is room for. */
  used = wide (self->crumbs->pdata[first]);
  while (first > 0)
    {
      int next = wide (self->crumbs->pdata[first - 1]) + GAP;

      if (used + next + (first > 1 ? more + GAP : 0) > width)
        break;
      used += next;
      first--;
    }
  self->n_behind = first;
  gtk_widget_set_child_visible (self->more, first > 0 && !self->edited);
  if (first > 0)
    {
      stand (self->more, width, 0, more, height);
      x = more + GAP;
    }
  for (int i = 0; i < n; i++)
    {
      GtkWidget *crumb = self->crumbs->pdata[i];
      int minimum, its = wide (crumb);

      gtk_widget_set_child_visible (crumb, i >= first && !self->edited);
      if (i < first)
        continue;
      gtk_widget_measure (crumb, GTK_ORIENTATION_HORIZONTAL, -1, &minimum, NULL, NULL, NULL);
      its = MAX (minimum, MIN (its, width - x));
      stand (crumb, width, x, its, height);
      x += its + GAP;
    }
}

static void
banyan_path_snapshot (GtkWidget *widget, GtkSnapshot *snapshot)
{
  BanyanPath *self = BANYAN_PATH (widget);
  gboolean from_right = gtk_widget_get_direction (widget) == GTK_TEXT_DIR_RTL;
  GdkRGBA color;

  GTK_WIDGET_CLASS (banyan_path_parent_class)->snapshot (widget, snapshot);
  gtk_widget_get_color (widget, &color);
  color.alpha *= 0.55F;
  for (guint i = MAX (1, (guint) self->n_behind); !self->edited && i < self->crumbs->len; i++)
    {
      graphene_rect_t its;

      if (!gtk_widget_compute_bounds (self->crumbs->pdata[i], widget, &its))
        continue;
      banyan_icons_draw_symbolic (widget, snapshot, "pan-end-symbolic", CHEVRON,
                                  (int) (from_right ? its.origin.x + its.size.width : its.origin.x - GAP) + (GAP - CHEVRON) / 2,
                                  (gtk_widget_get_height (widget) - CHEVRON) / 2, &color);
    }
}

static void
banyan_path_unroot (GtkWidget *widget)
{
  BanyanPath *self = BANYAN_PATH (widget);
  GtkWidget *root = GTK_WIDGET (gtk_widget_get_root (widget));

  g_clear_handle_id (&self->alone_id, g_source_remove);
  path_close (self);
  if (self->beside != NULL)
    {
      g_signal_handlers_disconnect_by_data (root, self);
      gtk_widget_remove_controller (root, GTK_EVENT_CONTROLLER (self->beside));
      self->beside = NULL;
    }
  GTK_WIDGET_CLASS (banyan_path_parent_class)->unroot (widget);
}

static void
banyan_path_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
  if (prop_id == PROP_EDITED)
    g_value_set_boolean (value, BANYAN_PATH (object)->edited);
  else
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
banyan_path_dispose (GObject *object)
{
  BanyanPath *self = BANYAN_PATH (object);

  g_clear_handle_id (&self->alone_id, g_source_remove);
  path_forget (self);
  g_ptr_array_set_size (self->crumbs, 0);
  g_clear_pointer (&self->more, gtk_widget_unparent);
  g_clear_pointer (&self->entry, gtk_widget_unparent);
  g_clear_object (&self->root);
  g_clear_object (&self->dir);
  G_OBJECT_CLASS (banyan_path_parent_class)->dispose (object);
}

static void
banyan_path_finalize (GObject *object)
{
  g_ptr_array_unref (BANYAN_PATH (object)->crumbs);
  G_OBJECT_CLASS (banyan_path_parent_class)->finalize (object);
}

static void
banyan_path_class_init (BanyanPathClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_path_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_path_finalize;
  G_OBJECT_CLASS (klass)->get_property = banyan_path_get_property;
  widget_class->measure = banyan_path_measure;
  widget_class->size_allocate = banyan_path_size_allocate;
  widget_class->snapshot = banyan_path_snapshot;
  widget_class->unroot = banyan_path_unroot;
  gtk_widget_class_set_css_name (widget_class, "path");

  props[PROP_EDITED] = g_param_spec_boolean ("edited", NULL, NULL, FALSE, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
  g_object_class_install_properties (G_OBJECT_CLASS (klass), N_PROPS, props);

  signals[GO] = g_signal_new ("go", BANYAN_TYPE_PATH, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                              G_TYPE_NONE, 1, G_TYPE_FILE);
  signals[CLOSED] = g_signal_new ("closed", BANYAN_TYPE_PATH, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                  G_TYPE_NONE, 0);
}

static void
banyan_path_init (BanyanPath *self)
{
  GtkGesture *click = gtk_gesture_click_new ();

  self->crumbs = g_ptr_array_new_with_free_func ((GDestroyNotify) gtk_widget_unparent);
  self->more = gtk_menu_button_new ();
  gtk_menu_button_set_child (GTK_MENU_BUTTON (self->more), gtk_label_new ("…"));
  gtk_menu_button_set_create_popup_func (GTK_MENU_BUTTON (self->more), more_popup, self, NULL);
  gtk_widget_set_tooltip_text (self->more, "The Folders Before");
  gtk_widget_set_parent (self->more, GTK_WIDGET (self));
  g_signal_connect (click, "pressed", G_CALLBACK (path_pressed), self);
  g_signal_connect (click, "released", G_CALLBACK (path_released), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (click));
}

GtkWidget *
banyan_path_new (void)
{
  return g_object_new (BANYAN_TYPE_PATH, NULL);
}
