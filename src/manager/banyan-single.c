/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The views that show one folder at a time, the open one: the list, the icons and the gallery, which has a large picture of
 * what is selected above its files, that lie in a strip. A click selects, or where no file is
 * selects nothing, a double click or
 * Enter goes into a folder or opens a file, Backspace goes to the folder above. Where the way to the folder begins
 * is kept, for the path and for the view that comes after this one.
 *
 * The files of another folder are another listing. The one before it may be in the middle of telling what was
 * done to it when it has to go, and GTK's list with it: it is taken out of sight at once and away a turn later.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-single.h"
#include "banyan-above.h"
#include "banyan-grip.h"
#include "banyan-rename.h"
#include "banyan-listing.h"
#include "banyan-stage.h"
#include "banyan-subject.h"
#include "banyan-widths.h"

/* Around the large picture. */
#define STAGE_MARGIN 14
/* On a touchpad: so far the fingers go for one file. */
#define WHEEL_PIXELS 40

struct _BanyanSingle
{
  GtkWidget parent_instance;

  BanyanViewKind kind;
  GSettings *settings;
  GSettings *view_settings;
  BanyanState *state;
  GFile *root;
  BanyanListing *listing; /* a child; NULL before the first folder */
  GtkWidget *gone;        /* the one before, still a child; NULL: none is */
  guint gone_id;
  BanyanAbove *above;
  GtkWidget *stage;       /* of the gallery, and who puts something on it; NULL: it is another view */
  BanyanSubject *subject;
  double wheel;           /* how far it was turned over the stage beyond the last step */

  gboolean by_key;
  gboolean opening; /* what gets selected meanwhile is not told */
  gboolean by_disk; /* what is being done now follows from the disk */
  BanyanFile *link; /* owned; the user has opened this one, and what it leads to is not known yet */

  int room_to; /* while a panel beside the view is on its way: what will be there */
  double room_done;
  int hold_width; /* while the edge of a panel is held: the files stand as they did; 0: it is not */
  int hold_x;
};

static void banyan_single_view_init (BanyanViewInterface *iface);
static void single_open (BanyanSingle *self, const BanyanPlace *place, BanyanChange how, gboolean select_first);

G_DEFINE_FINAL_TYPE_WITH_CODE (BanyanSingle, banyan_single, GTK_TYPE_WIDGET,
                               G_IMPLEMENT_INTERFACE (BANYAN_TYPE_VIEW, banyan_single_view_init))

static void
single_say (BanyanSingle *self)
{
  g_autofree char *title = banyan_dir_title (banyan_listing_get_dir (self->listing));

  g_debug ("%s '%s'", banyan_view_kind_name (self->kind), title);
}

static void
single_changed (BanyanSingle *self, BanyanChange how)
{
  banyan_above_set (self->above, banyan_listing_get_dir (self->listing));
  single_say (self);
  banyan_view_changed (BANYAN_VIEW (self), how);
}

/* Going there */

/* The way there begins where it does now, as far as it leads there. */
static void
single_go (BanyanSingle *self, GFile *dir, const char *selected, BanyanChange how)
{
  g_autoptr (BanyanPlace) place = banyan_place_new (NULL, dir, selected);

  single_open (self, place, how, selected == NULL && self->by_key);
}

static void
single_enter (BanyanSingle *self, BanyanFile *file, BanyanChange how)
{
  g_autoptr (GFile) dir = g_file_get_child (banyan_listing_get_dir (self->listing), banyan_file_get_name (file));

  single_go (self, dir, NULL, how);
}

/* To the folder above, where this one is selected. */
static void
single_leave (BanyanSingle *self)
{
  GFile *dir = banyan_listing_get_dir (self->listing);
  g_autoptr (GFile) up = g_file_get_parent (dir);
  g_autofree char *name = NULL;

  if (up == NULL)
    return;
  name = g_file_get_basename (dir);
  if (g_file_equal (dir, self->root))
    g_set_object (&self->root, up);
  single_go (self, up, name, BANYAN_CHANGE_GO);
}

/* The stage shows what is selected from the time on when the files are there: until then what was on it stays. */
static void
single_show_subject (BanyanSingle *self)
{
  if (self->stage != NULL && banyan_listing_is_ready (self->listing))
    banyan_subject_follow (self->subject, banyan_listing_get_selection (self->listing));
}

/* What the listing says */

static void
listing_selected (BanyanSingle *self, gboolean by_user, BanyanListing *listing)
{
  /* After a click the strip stays: the second one would hit another file. */
  if (self->stage != NULL && (self->by_key || !by_user))
    banyan_listing_bring_to_middle (listing, !by_user);
  single_show_subject (self);
  if (self->opening)
    return;
  if (by_user)
    g_clear_object (&self->link);
  banyan_view_changed (BANYAN_VIEW (self), by_user ? BANYAN_CHANGE_GO : self->by_disk ? BANYAN_CHANGE_DISK : BANYAN_CHANGE_ARRIVED);
}

static void
listing_updated (BanyanSingle *self, BanyanListing *listing)
{
  g_autoptr (BanyanFile) link = NULL;

  single_show_subject (self);
  /* It is known by now what the user has opened. */
  if (self->link != NULL && banyan_file_get_kind (self->link) != BANYAN_KIND_LINK)
    {
      link = g_steal_pointer (&self->link);
      if (banyan_file_is_folder (link))
        {
          single_enter (self, link, BANYAN_CHANGE_CAME);
          return;
        }
    }
  if (!self->opening)
    {
      self->by_disk = TRUE;
      banyan_view_changed (BANYAN_VIEW (self), BANYAN_CHANGE_DISK);
      self->by_disk = FALSE;
    }
  if (link != NULL)
    {
      g_autoptr (GFile) location = g_file_get_child (banyan_listing_get_dir (listing), banyan_file_get_name (link));

      banyan_view_activate (BANYAN_VIEW (self), location);
    }
}

static void
listing_renamed (BanyanSingle *self, const char *old_name, const char *new_name, BanyanListing *listing)
{
  g_autoptr (GFile) from = g_file_get_child (banyan_listing_get_dir (listing), old_name);
  g_autoptr (GFile) to = g_file_get_child (banyan_listing_get_dir (listing), new_name);

  banyan_view_moved (BANYAN_VIEW (self), from, to);
  banyan_listing_await_instead (listing, old_name, new_name);
}

static void
listing_activate (BanyanSingle *self, BanyanFile *file, BanyanListing *listing)
{
  g_autoptr (GFile) location = g_file_get_child (banyan_listing_get_dir (listing), banyan_file_get_name (file));

  if (banyan_file_is_folder (file))
    single_enter (self, file, BANYAN_CHANGE_GO);
  else if (banyan_file_get_kind (file) == BANYAN_KIND_LINK)
    g_set_object (&self->link, file);
  else
    banyan_view_activate (BANYAN_VIEW (self), location);
}

/* The open folder, or one above it, got another name. */
static void
above_moved (GFile *from, GFile *to, gpointer data)
{
  BanyanSingle *self = data;
  GFile *dir = self->listing != NULL ? banyan_listing_get_dir (self->listing) : NULL;
  g_autoptr (BanyanPlace) place = NULL;

  if (dir == NULL)
    return;
  banyan_view_moved (BANYAN_VIEW (self), from, to);
  if (!g_file_equal (dir, from) && !g_file_has_prefix (dir, from))
    return;
  place = banyan_place_new (self->root, dir, NULL);
  banyan_place_move (place, from, to);
  g_set_object (&self->root, place->root);
  banyan_listing_move (self->listing, place->dir);
  single_changed (self, BANYAN_CHANGE_DISK);
}

/* The listing */

static gboolean
drop_gone (gpointer data)
{
  BanyanSingle *self = data;

  self->gone_id = 0;
  g_clear_pointer (&self->gone, gtk_widget_unparent);
  return G_SOURCE_REMOVE;
}

/* A new listing of DIR takes the place of the one there is. */
static void
single_replace (BanyanSingle *self, GFile *dir)
{
  BanyanLookKind look = self->kind == BANYAN_VIEW_KIND_ICONS     ? BANYAN_LOOK_ICONS
                        : self->kind == BANYAN_VIEW_KIND_GALLERY ? BANYAN_LOOK_STRIP
                                                                 : BANYAN_LOOK_LIST;
  GtkWidget *before = self->listing != NULL ? GTK_WIDGET (self->listing) : NULL;
  GtkWidget *listing = banyan_listing_new (dir, look, self->settings, self->view_settings, self->state);

  gtk_widget_add_css_class (listing, "active");
  g_signal_connect_swapped (listing, "selected", G_CALLBACK (listing_selected), self);
  g_signal_connect_swapped (listing, "updated", G_CALLBACK (listing_updated), self);
  g_signal_connect_swapped (listing, "renamed", G_CALLBACK (listing_renamed), self);
  g_signal_connect_swapped (listing, "activate", G_CALLBACK (listing_activate), self);
  gtk_widget_set_parent (listing, GTK_WIDGET (self));
  self->listing = BANYAN_LISTING (listing);
  /* It would keep the folder that is left. */
  if (self->subject != NULL)
    banyan_subject_follow (self->subject, NULL);
  if (before == NULL)
    return;
  g_signal_handlers_disconnect_by_data (before, self);
  /* The focus first: from a widget that goes GTK would take it anywhere. */
  banyan_listing_take_focus (self->listing, FALSE);
  gtk_widget_set_child_visible (before, FALSE);
  g_clear_handle_id (&self->gone_id, g_source_remove);
  drop_gone (self);
  self->gone = before;
  /* Before anything else the user does. */
  self->gone_id = g_idle_add_full (G_PRIORITY_HIGH, drop_gone, self, NULL);
}

static void
single_open (BanyanSingle *self, const BanyanPlace *place, BanyanChange how, gboolean select_first)
{
  g_autoptr (GFile) root = banyan_place_dup_top (place, self->root);

  if (self->listing != NULL)
    banyan_view_leaving (BANYAN_VIEW (self));
  g_clear_object (&self->link);
  self->opening = TRUE;
  g_set_object (&self->root, root);
  if (self->listing == NULL || !g_file_equal (banyan_listing_get_dir (self->listing), place->dir))
    single_replace (self, place->dir);
  banyan_listing_select (self->listing, place->selected);
  if (place->n_offsets > 0 && place->seen_in == self->kind)
    banyan_listing_set_offset (self->listing, place->offsets[0]);
  /* The gallery always has something to show. */
  banyan_listing_take_focus (self->listing, select_first || (self->stage != NULL && place->selected == NULL));
  single_show_subject (self);
  self->opening = FALSE;
  single_changed (self, how);
}

static void
banyan_single_open (BanyanView *view, const BanyanPlace *place)
{
  BANYAN_SINGLE (view)->by_key = FALSE;
  single_open (BANYAN_SINGLE (view), place, BANYAN_CHANGE_GO, FALSE);
}

/* Keys */

/* The one folder that is selected, by its record; NULL: none is. */
static BanyanFile *
selected_folder (BanyanSingle *self)
{
  g_autoptr (BanyanFile) file = banyan_listing_get_selected (self->listing);

  return file != NULL && banyan_file_is_folder (file) ? g_steal_pointer (&file) : NULL;
}

/* In the strip the arrows lead to the file before and to the next one, those that point up and down too. */
static gboolean
single_step (BanyanSingle *self, guint keyval)
{
  gboolean from_right = gtk_widget_get_direction (GTK_WIDGET (self)) == GTK_TEXT_DIR_RTL;

  switch (keyval)
    {
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
      banyan_listing_step (self->listing, -1);
      return TRUE;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
      banyan_listing_step (self->listing, 1);
      return TRUE;
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
      banyan_listing_step (self->listing, from_right ? 1 : -1);
      return TRUE;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
      banyan_listing_step (self->listing, from_right ? -1 : 1);
      return TRUE;
    default:
      return FALSE;
    }
}

static gboolean
single_key_pressed (BanyanSingle *self, guint keyval, guint keycode, GdkModifierType state, GtkEventController *controller)
{
  GdkEvent *event = gtk_event_controller_get_current_event (controller);
  g_autoptr (BanyanFile) folder = NULL;

  if (banyan_rename_has_focus (GTK_WIDGET (self)))
    return GDK_EVENT_PROPAGATE;
  self->by_key = TRUE;
  state &= gtk_accelerator_get_default_mod_mask ();
  if (self->listing == NULL || gtk_widget_get_focus_child (GTK_WIDGET (self)) == NULL
      || (event != NULL && gdk_key_event_is_modifier (event)))
    return GDK_EVENT_PROPAGATE;
  if ((state & ~GDK_SHIFT_MASK) == 0 && banyan_listing_type (self->listing, keyval))
    return GDK_EVENT_STOP;
  /* Any other key ends the name. */
  banyan_listing_end_name (self->listing);
  if ((keyval == GDK_KEY_Menu && state == 0) || (keyval == GDK_KEY_F10 && state == GDK_SHIFT_MASK))
    return banyan_grip_menu_key (GTK_WIDGET (self));
  if (banyan_view_take_key (BANYAN_VIEW (self), controller, keyval, state))
    return GDK_EVENT_STOP;
  if (state != 0)
    return GDK_EVENT_PROPAGATE;
  if (keyval == GDK_KEY_space || keyval == GDK_KEY_KP_Space)
    {
      banyan_view_preview (BANYAN_VIEW (self));
      return GDK_EVENT_STOP;
    }
  if (self->stage != NULL && single_step (self, keyval))
    return GDK_EVENT_STOP;
  if ((keyval == GDK_KEY_Home || keyval == GDK_KEY_KP_Home || keyval == GDK_KEY_End || keyval == GDK_KEY_KP_End)
      && banyan_listing_await_end (self->listing, keyval == GDK_KEY_End || keyval == GDK_KEY_KP_End))
    return GDK_EVENT_STOP;
  switch (keyval)
    {
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
      /* Among icons these lead to the one beside. */
      if (self->kind == BANYAN_VIEW_KIND_ICONS)
        return banyan_listing_select_one (self->listing, FALSE);
      single_leave (self);
      return GDK_EVENT_STOP;
    case GDK_KEY_BackSpace:
      single_leave (self);
      return GDK_EVENT_STOP;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
      if (self->kind == BANYAN_VIEW_KIND_ICONS)
        return banyan_listing_select_one (self->listing, FALSE);
      folder = selected_folder (self);
      if (folder != NULL)
        single_enter (self, folder, BANYAN_CHANGE_GO);
      return GDK_EVENT_STOP;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
    case GDK_KEY_Home:
    case GDK_KEY_KP_Home:
      /* The list alone would pass over a file that already has the focus. */
      return banyan_listing_select_one (self->listing, keyval == GDK_KEY_Home || keyval == GDK_KEY_KP_Home);
    default:
      return GDK_EVENT_PROPAGATE;
    }
}

static void
single_pressed (BanyanSingle *self, int n_press, double x, double y, GtkEventController *controller)
{
  BanyanListing *listing;

  self->by_key = FALSE;
  if (self->listing == NULL)
    return;
  banyan_listing_end_name (self->listing);
  if (banyan_grip_is_empty_at (GTK_WIDGET (self), controller, x, y, &listing) && listing == self->listing)
    banyan_listing_unselect (listing);
}

/* A double click on the large picture is one on the file. */
static void
stage_pressed (BanyanSingle *self, int n_press)
{
  g_autoptr (BanyanFile) file = n_press == 2 && self->listing != NULL ? banyan_listing_get_selected (self->listing) : NULL;

  if (file != NULL)
    listing_activate (self, file, self->listing);
}

/* The wheel over it leads from file to file. */
static gboolean
stage_wheel (BanyanSingle *self, double dx, double dy, GtkEventControllerScroll *controller)
{
  int steps;

  if (gtk_event_controller_scroll_get_unit (controller) != GDK_SCROLL_UNIT_WHEEL)
    dy /= WHEEL_PIXELS;
  /* Who turns back does not have to undo what was no step yet. */
  self->wheel = self->wheel * dy < 0 ? dy : self->wheel + dy;
  steps = (int) self->wheel;
  self->wheel -= steps;
  self->by_key = TRUE;
  if (steps != 0 && self->listing != NULL)
    banyan_listing_step (self->listing, steps);
  return GDK_EVENT_STOP;
}

static void
stage_seen (BanyanSingle *self)
{
  banyan_subject_set_seen (self->subject, TRUE);
}

static void
stage_unseen (BanyanSingle *self)
{
  banyan_subject_set_seen (self->subject, FALSE);
  g_debug ("gallery without a picture");
}

/* The view */

static BanyanPlace *
banyan_single_get_place (BanyanView *view)
{
  BanyanSingle *self = BANYAN_SINGLE (view);
  g_autofree char *selected = NULL;
  g_autoptr (BanyanFile) file = NULL;
  BanyanPlace *place;

  if (self->listing == NULL)
    return NULL;
  file = banyan_listing_get_selected (self->listing);
  selected = banyan_listing_dup_selected_name (self->listing);
  place = banyan_place_new (self->root, banyan_listing_get_dir (self->listing), selected);
  place->selected_opens = file != NULL && (banyan_file_is_folder (file) || banyan_file_get_kind (file) == BANYAN_KIND_LINK);
  place->seen_in = self->kind;
  place->gone = banyan_listing_is_gone (self->listing);
  place->disk_gone = banyan_listing_is_disk_gone (self->listing);
  place->offsets[place->n_offsets++] = banyan_listing_get_offset (self->listing);
  return place;
}

static GFile *
banyan_single_get_root (BanyanView *view)
{
  return BANYAN_SINGLE (view)->root;
}

static GFile *
banyan_single_get_dir (BanyanView *view)
{
  BanyanSingle *self = BANYAN_SINGLE (view);

  return self->listing != NULL ? banyan_listing_get_dir (self->listing) : NULL;
}

static GtkSelectionModel *
banyan_single_get_selection (BanyanView *view)
{
  BanyanSingle *self = BANYAN_SINGLE (view);

  return self->listing != NULL ? banyan_listing_get_selection (self->listing) : NULL;
}

static void
banyan_single_take_focus (BanyanView *view)
{
  if (BANYAN_SINGLE (view)->listing != NULL)
    banyan_listing_take_focus_back (BANYAN_SINGLE (view)->listing);
}

/* The files stand at once as they will when the panel is there: they would jump at every step of its way. */
static void
banyan_single_slide (BanyanView *view, int from, int to, double done)
{
  BANYAN_SINGLE (view)->room_to = to;
  BANYAN_SINGLE (view)->room_done = done;
}

static void
banyan_single_hold (BanyanView *view, int width, int x)
{
  BanyanSingle *self = BANYAN_SINGLE (view);

  if (width == self->hold_width && x == self->hold_x)
    return;
  self->hold_width = width;
  self->hold_x = x;
  gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static void
banyan_single_disk (BanyanView *view, GFile *root, const char *gone)
{
  BanyanSingle *self = BANYAN_SINGLE (view);
  GFile *dir = self->listing != NULL ? banyan_listing_get_dir (self->listing) : NULL;

  if (dir == NULL || !(g_file_equal (dir, root) || g_file_has_prefix (dir, root)))
    return;
  g_clear_object (&self->link);
  banyan_listing_set_disk_gone (self->listing, gone);
  if (gone != NULL)
    banyan_view_changed (view, BANYAN_CHANGE_DISK);
}

static void
banyan_single_retitle (BanyanView *view)
{
  if (BANYAN_SINGLE (view)->listing != NULL)
    single_say (BANYAN_SINGLE (view));
}

static void
banyan_single_refresh (BanyanView *view)
{
  if (BANYAN_SINGLE (view)->listing != NULL)
    banyan_listing_look_again (BANYAN_SINGLE (view)->listing, NULL);
}

static void
banyan_single_step (BanyanView *view, GtkDirectionType direction)
{
  BanyanSingle *self = BANYAN_SINGLE (view);
  gboolean back = direction == GTK_DIR_UP || direction == GTK_DIR_LEFT;
  int by = self->kind == BANYAN_VIEW_KIND_ICONS && self->listing != NULL && (direction == GTK_DIR_UP || direction == GTK_DIR_DOWN)
             ? banyan_listing_get_in_a_row (self->listing)
             : 1;

  self->by_key = TRUE;
  if (self->listing != NULL)
    banyan_listing_step (self->listing, back ? -by : by);
}

static void
banyan_single_enter (BanyanView *view)
{
  BanyanSingle *self = BANYAN_SINGLE (view);
  g_autoptr (BanyanFile) folder = self->listing != NULL ? selected_folder (self) : NULL;

  self->by_key = TRUE;
  if (folder != NULL)
    single_enter (self, folder, BANYAN_CHANGE_GO);
}

static BanyanListing *
banyan_single_find_listing (BanyanView *view, GFile *dir)
{
  BanyanSingle *self = BANYAN_SINGLE (view);

  return self->listing != NULL && (dir == NULL || g_file_equal (banyan_listing_get_dir (self->listing), dir)) ? self->listing : NULL;
}

static void
banyan_single_view_init (BanyanViewInterface *iface)
{
  iface->find_listing = banyan_single_find_listing;
  iface->open = banyan_single_open;
  iface->get_place = banyan_single_get_place;
  iface->get_root = banyan_single_get_root;
  iface->get_dir = banyan_single_get_dir;
  iface->get_selection = banyan_single_get_selection;
  iface->take_focus = banyan_single_take_focus;
  iface->slide = banyan_single_slide;
  iface->hold = banyan_single_hold;
  iface->disk = banyan_single_disk;
  iface->retitle = banyan_single_retitle;
  iface->refresh = banyan_single_refresh;
  iface->step = banyan_single_step;
  iface->enter = banyan_single_enter;
}

/* The widget */

static void
banyan_single_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                       int *minimum_baseline, int *natural_baseline)
{
  *minimum = *natural = 0;
  /* Every child has to be asked before it is given its place. */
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
  /* As the columns: which view it is changes nothing for the window. */
  if (orientation == GTK_ORIENTATION_HORIZONTAL)
    {
      *minimum = BANYAN_COLUMN_MIN;
      *natural = 3 * BANYAN_COLUMN_MIN;
    }
}

static void
banyan_single_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanSingle *self = BANYAN_SINGLE (widget);
  int top = 0;

  if (self->room_done < 1)
    width = MAX (self->room_to, BANYAN_COLUMN_MIN);
  if (self->hold_width > 0)
    width = self->hold_width;
  if (self->listing == NULL)
    return;
  banyan_listing_set_room (self->listing, width);
  if (self->stage != NULL)
    {
      /* What is said in the place of the files has all the room. */
      gboolean seen = !banyan_listing_shows_note (self->listing);
      int strip = height;

      if (seen)
        gtk_widget_measure (GTK_WIDGET (self->listing), GTK_ORIENTATION_VERTICAL, -1, NULL, &strip, NULL, NULL);
      top = MAX (0, height - strip);
      gtk_widget_set_child_visible (self->stage, seen);
      if (seen)
        gtk_widget_size_allocate (self->stage, &(GtkAllocation) { self->hold_x + STAGE_MARGIN, STAGE_MARGIN, MAX (0, width - 2 * STAGE_MARGIN),
                                                                  MAX (0, top - 2 * STAGE_MARGIN) }, -1);
    }
  gtk_widget_size_allocate (GTK_WIDGET (self->listing), &(GtkAllocation) { self->hold_x, top, width, height - top }, -1);
}

static void
single_stripes_changed (BanyanSingle *self)
{
  if (g_settings_get_boolean (self->view_settings, "striped-rows"))
    gtk_widget_add_css_class (GTK_WIDGET (self), "striped");
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), "striped");
}

static void
banyan_single_dispose (GObject *object)
{
  BanyanSingle *self = BANYAN_SINGLE (object);

  self->opening = TRUE;
  if (self->stage != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->stage, self);
      g_clear_pointer (&self->subject, banyan_subject_free);
      g_clear_pointer (&self->stage, gtk_widget_unparent);
    }
  g_clear_handle_id (&self->gone_id, g_source_remove);
  g_clear_pointer (&self->gone, gtk_widget_unparent);
  if (self->listing != NULL)
    {
      GtkWidget *listing = GTK_WIDGET (g_steal_pointer (&self->listing));

      g_signal_handlers_disconnect_by_data (listing, self);
      gtk_widget_unparent (listing);
    }
  g_clear_object (&self->link);
  g_clear_object (&self->root);
  g_clear_object (&self->settings);
  g_clear_object (&self->view_settings);
  g_clear_object (&self->state);
  G_OBJECT_CLASS (banyan_single_parent_class)->dispose (object);
}

static void
banyan_single_finalize (GObject *object)
{
  banyan_above_free (BANYAN_SINGLE (object)->above);
  G_OBJECT_CLASS (banyan_single_parent_class)->finalize (object);
}

static void
banyan_single_class_init (BanyanSingleClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_single_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_single_finalize;
  widget_class->measure = banyan_single_measure;
  widget_class->size_allocate = banyan_single_size_allocate;
  gtk_widget_class_set_css_name (widget_class, "files");
}

static void
banyan_single_init (BanyanSingle *self)
{
  GtkWidget *widget = GTK_WIDGET (self);
  GtkEventController *controller;

  self->above = banyan_above_new (above_moved, self);
  self->room_done = 1;
  gtk_widget_set_overflow (widget, GTK_OVERFLOW_HIDDEN);

  /* Both before the list, which has uses of its own for the arrows and the clicks. */
  controller = gtk_event_controller_key_new ();
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "key-pressed", G_CALLBACK (single_key_pressed), self);
  gtk_widget_add_controller (widget, controller);
  controller = GTK_EVENT_CONTROLLER (gtk_gesture_click_new ());
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "pressed", G_CALLBACK (single_pressed), self);
  gtk_widget_add_controller (widget, controller);
  banyan_grip_add (widget, NULL);
}

/* KIND is not that of the columns; SETTINGS are Banyan's. */
GtkWidget *
banyan_single_new (BanyanViewKind kind, GSettings *settings, BanyanState *state)
{
  BanyanSingle *self = g_object_new (BANYAN_TYPE_SINGLE, NULL);

  self->kind = kind;
  self->settings = g_object_ref (settings);
  self->state = g_object_ref (state);
  self->view_settings = banyan_view_settings_new (banyan_view_kind_name (kind));
  g_signal_connect_object (self->view_settings, "changed::striped-rows", G_CALLBACK (single_stripes_changed), self,
                           G_CONNECT_SWAPPED);
  single_stripes_changed (self);
  if (kind == BANYAN_VIEW_KIND_GALLERY)
    {
      static const BanyanSubjectFuncs funcs = { NULL, NULL, NULL };
      GtkGesture *click = gtk_gesture_click_new ();
      GtkEventController *wheel = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);

      gtk_widget_add_css_class (GTK_WIDGET (self), "gallery");
      self->stage = banyan_stage_new (TRUE);
      self->subject = banyan_subject_new ("gallery", settings, BANYAN_STAGE (self->stage), &funcs, self);
      g_signal_connect_swapped (self->stage, "map", G_CALLBACK (stage_seen), self);
      g_signal_connect_swapped (self->stage, "unmap", G_CALLBACK (stage_unseen), self);
      g_signal_connect_swapped (click, "pressed", G_CALLBACK (stage_pressed), self);
      gtk_widget_add_controller (self->stage, GTK_EVENT_CONTROLLER (click));
      g_signal_connect_swapped (wheel, "scroll", G_CALLBACK (stage_wheel), self);
      gtk_widget_add_controller (self->stage, wheel);
      gtk_widget_set_parent (self->stage, GTK_WIDGET (self));
      /* It has no place before there is a folder. */
      gtk_widget_set_child_visible (self->stage, FALSE);
    }
  return GTK_WIDGET (self);
}
