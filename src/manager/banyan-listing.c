/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The files of one folder on the screen, or a line that says why there are none: in a column, under the name of
 * the folder and how many files it shows, in the list, under the names of its fields, in a grid of icons, or in a strip below a large picture. The folder is read when the listing first comes on the screen: of the
 * folders above the one that was asked for only those in sight cost anything. The others are watched, for they
 * may get another name.
 *
 * Signals: "selected", another selection, with whether the user made it; "updated" and "renamed", as the
 * folder says them; "activate", with a file (Enter, a double click).
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-listing.h"
#include "banyan-cell.h"
#include "banyan-deed.h"
#include "banyan-header.h"
#include "banyan-rename.h"
#include "banyan-thumbs.h"
#include "banyan-view.h"

#include <math.h>
#include <string.h>

/* Letters typed closer together than this are of one name. */
#define TYPED_USEC (1000 * 1000)
/* Around the grid of icons: banyan-style.c. */
#define GRID_PAD 6
/* Between two files in the strip: there too. */
#define STRIP_GAP 4
/* "Reading…" is said only when the reading takes longer than this. */
#define READING_MSEC 300
/* A longer name is scrolled in its field, where that may be wider than the file. */
#define NAME_WIDTH_MAX 280
/* So long the field stays for the list to have the new name: the old one would be seen for a moment. */
#define NAMED_MSEC 1000
/* The strip takes so long to bring the file that was selected to its middle. */
#define MIDDLE_USEC (200 * 1000)

struct _BanyanListing
{
  GtkWidget parent_instance;

  GSettings *view_settings;
  GFile *dir;
  BanyanFolder *folder;
  GtkSelectionModel *selection;

  GtkWidget *heading; /* NULL: icons have none */
  GtkWidget *title; /* of a column; NULL in any other look */
  GtkWidget *count;
  GtkWidget *stack;
  GtkWidget *view;
  GtkWidget *note; /* made when there is something to say; NULL until then */
  GtkWidget *note_icon;
  GtkWidget *note_text;
  GtkWidget *note_button;

  GString *typed; /* the beginning of a name; NULL until there is one */
  gint64 typed_time;

  char *disk_gone;       /* the name of the disk the folder was on, which is not there; NULL: it is */
  char *select;          /* a name to select once it is listed */
  gboolean select_first; /* or whatever comes first */
  gboolean from_end;     /* or last */
  gboolean placing;      /* what is selected now was not selected by the user */
  gboolean touched;      /* the user has scrolled or selected since the folder was opened */
  gboolean loaded;
  guint load_id;
  guint reading_id;
  BanyanLook *look;
  int room; /* 0: not known */

  double offset;         /* where the list is to stand, until the user moves it; less than 0: wherever it does */
  gboolean offset_given; /* it is where the user left it once, and no top of a list never seen */
  double offset_put;     /* where it was put for that: when it is elsewhere by now, the user has moved it */
  guint offset_id;       /* it is on its way there */
  int offset_frames;

  GtkWidget *rename; /* the name of a file is being typed; NULL: none is */
  BanyanNameFunc rename_func;
  gpointer rename_data;
  gboolean rename_left; /* the user has gone on elsewhere by then */
  guint rename_id;      /* it is about to begin */
  int rename_frames;
  guint named_id;       /* it is about to end */

  guint keep_id; /* what is selected is to be in sight again, in files of another size */
  guint keep;    /* its place */
  int keep_frames;

  guint middle_id; /* the file at this place is on its way to the middle of the strip */
  guint middle;
  gboolean middle_at_once;
  int middle_frames;
  gint64 middle_start;
  double middle_from;
};

enum
{
  SELECTED,
  UPDATED,
  RENAMED,
  ACTIVATE,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanListing, banyan_listing, GTK_TYPE_WIDGET)

static guint
listing_n_files (BanyanListing *self)
{
  return g_list_model_get_n_items (G_LIST_MODEL (self->folder));
}

static void listing_follow_rename (BanyanListing *self);

static void
listing_scroll_to (BanyanListing *self, guint position, GtkListScrollFlags flags)
{
  if (GTK_IS_GRID_VIEW (self->view))
    gtk_grid_view_scroll_to (GTK_GRID_VIEW (self->view), position, flags, NULL);
  else
    gtk_list_view_scroll_to (GTK_LIST_VIEW (self->view), position, flags, NULL);
}

static gboolean
listing_has_focus (BanyanListing *self)
{
  return gtk_widget_get_focus_child (GTK_WIDGET (self)) != NULL || gtk_widget_is_focus (GTK_WIDGET (self));
}

/* A line of text is in the place of the files. */
gboolean
banyan_listing_shows_note (BanyanListing *self)
{
  return self->note != NULL && gtk_stack_get_visible_child (GTK_STACK (self->stack)) == self->note;
}

/* What the listing shows */

static gboolean listing_reading_long (gpointer data);
static void listing_read (BanyanListing *self);

static void
listing_expect_reading (BanyanListing *self)
{
  if (self->reading_id == 0)
    self->reading_id = g_timeout_add (READING_MSEC, listing_reading_long, self);
}

static void
listing_try_again (BanyanListing *self)
{
  gtk_widget_set_visible (self->note_button, FALSE);
  g_clear_pointer (&self->disk_gone, g_free);
  listing_read (self);
}

static void
listing_say (BanyanListing *self, const char *icon, const char *text, gboolean again)
{
  if (self->note == NULL)
    {
      self->note = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
      gtk_widget_set_valign (self->note, GTK_ALIGN_CENTER);
      gtk_widget_add_css_class (self->note, "note");
      self->note_icon = gtk_image_new ();
      gtk_image_set_pixel_size (GTK_IMAGE (self->note_icon), 24);
      self->note_text = gtk_label_new (NULL);
      gtk_label_set_wrap (GTK_LABEL (self->note_text), TRUE);
      gtk_label_set_wrap_mode (GTK_LABEL (self->note_text), PANGO_WRAP_WORD_CHAR);
      gtk_label_set_justify (GTK_LABEL (self->note_text), GTK_JUSTIFY_CENTER);
      self->note_button = gtk_button_new_with_label ("Try Again");
      gtk_widget_set_halign (self->note_button, GTK_ALIGN_CENTER);
      g_signal_connect_swapped (self->note_button, "clicked", G_CALLBACK (listing_try_again), self);
      gtk_box_append (GTK_BOX (self->note), self->note_icon);
      gtk_box_append (GTK_BOX (self->note), self->note_text);
      gtk_box_append (GTK_BOX (self->note), self->note_button);
      gtk_stack_add_child (GTK_STACK (self->stack), self->note);
    }
  if (!banyan_listing_shows_note (self) || strcmp (gtk_label_get_label (GTK_LABEL (self->note_text)), text) != 0)
    g_debug ("says '%s'", text);
  gtk_image_set_from_icon_name (GTK_IMAGE (self->note_icon), icon);
  gtk_widget_set_visible (self->note_icon, icon != NULL);
  gtk_label_set_label (GTK_LABEL (self->note_text), text);
  gtk_widget_set_visible (self->note_button, again);
  gtk_stack_set_visible_child (GTK_STACK (self->stack), self->note);
}

/* The files, or a line of text in their place. The focus stays in the listing when what had it goes. */
static void
listing_update_page (BanyanListing *self)
{
  const GError *error = banyan_folder_get_error (self->folder);
  gboolean had_focus = listing_has_focus (self), had_note = banyan_listing_shows_note (self);
  guint n = listing_n_files (self);
  g_autofree char *count = error == NULL && self->loaded && self->disk_gone == NULL ? g_strdup_printf ("%u", n) : NULL;

  if (self->count != NULL)
    gtk_label_set_label (GTK_LABEL (self->count), count != NULL ? count : "");

  if (self->disk_gone != NULL)
    {
      g_autofree char *text = g_strdup_printf ("“%s” is not connected", self->disk_gone);

      /* Whatever is found in its place now is another folder. */
      listing_say (self, "drive-harddisk-symbolic", text, TRUE);
      if (had_focus && !had_note)
        banyan_listing_take_focus (self, FALSE);
      return;
    }
  if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED))
    listing_say (self, "changes-prevent-symbolic", "You are not allowed to look into this folder", TRUE);
  else if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
    listing_say (self, "dialog-warning-symbolic", "This folder is no longer here", TRUE);
  else if (error != NULL)
    listing_say (self, "dialog-warning-symbolic", error->message, TRUE);
  else if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY && n == 0)
    listing_say (self, NULL, banyan_folder_get_n_hidden (self->folder) > 0 ? "Only hidden files here" : "Folder is empty",
                FALSE);
  else
    gtk_stack_set_visible_child (GTK_STACK (self->stack), gtk_widget_get_parent (self->view));
  if (had_focus && had_note != banyan_listing_shows_note (self))
    banyan_listing_take_focus (self, FALSE);
}

static gboolean
listing_reading_long (gpointer data)
{
  BanyanListing *self = data;

  self->reading_id = 0;
  if (listing_n_files (self) == 0)
    listing_say (self, NULL, "Reading…", FALSE);
  return G_SOURCE_REMOVE;
}

/* How far it is scrolled */

static GtkAdjustment *
listing_scroll (BanyanListing *self)
{
  GtkScrolledWindow *scrolled = GTK_SCROLLED_WINDOW (gtk_widget_get_parent (self->view));

  return self->look->kind == BANYAN_LOOK_STRIP ? gtk_scrolled_window_get_hadjustment (scrolled) : gtk_scrolled_window_get_vadjustment (scrolled);
}

/* The user goes on from where the list is. */
static void
listing_forget_offset (BanyanListing *self)
{
  if (self->offset_id != 0)
    gtk_widget_remove_tick_callback (GTK_WIDGET (self), self->offset_id);
  self->offset_id = 0;
  self->offset = -1;
}

static gboolean
listing_scroll_back (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanListing *self = BANYAN_LISTING (widget);

  /* How long the list is it knows only after it was laid out with the files, at the end of a frame. */
  if (++self->offset_frames < 2)
    {
      gtk_widget_queue_allocate (widget);
      return G_SOURCE_CONTINUE;
    }
  gtk_adjustment_set_value (listing_scroll (self), self->offset);
  self->offset_put = gtk_adjustment_get_value (listing_scroll (self));
  g_debug ("scrolled back to %d", (int) self->offset_put);
  self->offset_id = 0;
  /* What the links lead to moves them to the folders, above what is seen. */
  if (!banyan_folder_awaits_links (self->folder))
    self->offset = -1;
  return G_SOURCE_REMOVE;
}

static void
listing_stand_again (BanyanListing *self)
{
  if (self->offset_id != 0)
    return;
  self->offset_frames = 0;
  self->offset_id = gtk_widget_add_tick_callback (GTK_WIDGET (self), listing_scroll_back, NULL, NULL);
}

static void
listing_start_scrolling_back (BanyanListing *self)
{
  if (self->offset < 0 || self->offset_id != 0 || !banyan_listing_is_ready (self))
    return;
  /* A new list is at its top, and stays there for as long as its links are not known. */
  if (!self->offset_given && gtk_adjustment_get_value (listing_scroll (self)) == 0)
    {
      self->offset_put = 0;
      if (!banyan_folder_awaits_links (self->folder))
        self->offset = -1;
      return;
    }
  listing_stand_again (self);
}

/* A scrollbar that is dragged says nothing but this. */
static void
listing_look_where_it_is (BanyanListing *self)
{
  if (self->offset >= 0 && self->offset_id == 0 && banyan_listing_is_ready (self)
      && gtk_adjustment_get_value (listing_scroll (self)) != self->offset_put)
    listing_forget_offset (self);
}

double
banyan_listing_get_offset (BanyanListing *self)
{
  listing_look_where_it_is (self);
  return self->offset >= 0 ? self->offset : gtk_adjustment_get_value (listing_scroll (self));
}

/* Scrolls to OFFSET, at once or when the files are there, unless the user scrolls or selects before that. */
void
banyan_listing_set_offset (BanyanListing *self, double offset)
{
  listing_forget_offset (self);
  self->offset = offset;
  self->offset_given = TRUE;
  listing_start_scrolling_back (self);
}

/* What is selected */

static void
listing_place_at (BanyanListing *self, guint position)
{
  self->placing = TRUE;
  self->touched = TRUE;
  listing_scroll_to (self, position, GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT);
  self->placing = FALSE;
}

/* Selects what is awaited once it is there; until the user touches the list it stays at its top while
 * files are still being added above the ones shown first. */
static void
listing_place (BanyanListing *self)
{
  gboolean ready = banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY;
  guint position;

  if (self->select != NULL && banyan_folder_find (self->folder, self->select, &position))
    {
      g_clear_pointer (&self->select, g_free);
      self->select_first = FALSE;
      /* It may be anywhere in the list, and is to be seen. */
      if (!self->offset_given)
        listing_forget_offset (self);
      listing_place_at (self, position);
    }
  else if (self->select_first && ready && listing_n_files (self) > 0)
    {
      self->select_first = FALSE;
      listing_place_at (self, self->from_end ? listing_n_files (self) - 1 : 0);
    }
  else if (!self->touched && listing_n_files (self) > 0)
    listing_scroll_to (self, 0, GTK_LIST_SCROLL_FOCUS);
}

static void
listing_selection_changed (BanyanListing *self)
{
  g_autoptr (BanyanFile) file = banyan_listing_get_selected (self);
  gboolean by_user = !self->placing;

  self->touched = TRUE;
  if (by_user)
    {
      g_clear_pointer (&self->select, g_free);
      self->select_first = FALSE;
      listing_forget_offset (self);
    }
  if (file != NULL)
    g_debug ("selected '%s'", banyan_file_get_name (file));
  g_signal_emit (self, signals[SELECTED], 0, by_user);
}

static void
listing_items_changed (BanyanListing *self)
{
  if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READING || self->select != NULL || self->select_first)
    listing_place (self);
  /* The list would keep what it shows in its place, and hide what has come above it. */
  listing_look_where_it_is (self);
  if (self->offset >= 0 && banyan_listing_is_ready (self))
    listing_stand_again (self);
  listing_update_page (self);
}

static void
listing_updated (BanyanListing *self)
{
  /* A file that only got another name is in the same place, and no list tells of that. */
  if (self->select != NULL && banyan_listing_is_ready (self))
    listing_place (self);
  listing_follow_rename (self);
  /* A folder that was read already is ready all the while it is read again: this is the end of that. */
  if (banyan_folder_is_settled (self->folder))
    {
      g_clear_handle_id (&self->reading_id, g_source_remove);
      listing_update_page (self);
    }
  g_signal_emit (self, signals[UPDATED], 0);
}

static void
listing_renamed (BanyanListing *self, const char *from, const char *to)
{
  g_signal_emit (self, signals[RENAMED], 0, from, to);
}

static void
listing_state_changed (BanyanListing *self)
{
  g_autofree char *name = g_file_get_basename (self->dir);
  const GError *error = banyan_folder_get_error (self->folder);

  if (banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READING)
    return;
  g_clear_handle_id (&self->reading_id, g_source_remove);
  listing_place (self);
  self->touched = TRUE;
  /* A name that was not in the folder is not waited for any longer. */
  g_clear_pointer (&self->select, g_free);
  self->select_first = FALSE;
  listing_start_scrolling_back (self);
  listing_update_page (self);
  if (listing_has_focus (self))
    banyan_listing_take_focus (self, FALSE);
  if (error != NULL)
    g_debug ("folder '%s' failed: %s", name, error->message);
  else
    g_debug ("folder '%s' ready: %u files", name, listing_n_files (self));
}

static void
listing_activated (BanyanListing *self, guint position)
{
  g_autoptr (BanyanFile) file = g_list_model_get_item (G_LIST_MODEL (self->selection), position);

  if (file != NULL)
    g_signal_emit (self, signals[ACTIVATE], 0, file);
}

/* The user moves the strip: it goes nowhere by itself any more. */
static void
listing_leave_middle (BanyanListing *self)
{
  if (self->middle_id != 0)
    gtk_widget_remove_tick_callback (GTK_WIDGET (self), self->middle_id);
  self->middle_id = 0;
}

static gboolean
listing_scrolled (BanyanListing *self, double dx, double dy, GtkEventControllerScroll *controller)
{
  GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (controller));
  GtkAdjustment *scroll;

  self->touched = TRUE;
  listing_forget_offset (self);
  listing_leave_middle (self);
  if (self->look->kind != BANYAN_LOOK_STRIP || dy == 0 || (state & GDK_SHIFT_MASK) != 0 || banyan_listing_shows_note (self))
    return GDK_EVENT_PROPAGATE;
  /* GTK moves a list that lies along the window with Shift alone. A click of the wheel goes as far as GTK's own would. */
  scroll = listing_scroll (self);
  if (gtk_event_controller_scroll_get_unit (controller) == GDK_SCROLL_UNIT_WHEEL)
    dy *= pow (gtk_adjustment_get_page_size (scroll), 2.0 / 3);
  gtk_adjustment_set_value (scroll, gtk_adjustment_get_value (scroll) + dy);
  return GDK_EVENT_STOP;
}

/* To the middle of the strip */

static gboolean
listing_go_to_middle (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanListing *self = BANYAN_LISTING (widget);
  GtkAdjustment *scroll = listing_scroll (self);
  gint64 now = gdk_frame_clock_get_frame_time (clock);
  int wide = banyan_look_tile (self->look);
  double t, to;

  /* GTK brings it into sight at the end of a frame, and knows only then how long the strip is. */
  if (++self->middle_frames < 2)
    {
      gtk_widget_queue_allocate (widget);
      return G_SOURCE_CONTINUE;
    }
  if (self->middle_frames == 2)
    {
      self->middle_start = now;
      self->middle_from = gtk_adjustment_get_value (scroll);
    }
  /* What is around the files is not counted by GTK. */
  to = (double) self->middle * (wide + STRIP_GAP) + wide / 2.0 - gtk_adjustment_get_page_size (scroll) / 2;
  to = CLAMP (to, 0, MAX (0, gtk_adjustment_get_upper (scroll) - gtk_adjustment_get_page_size (scroll)));
  t = self->middle_at_once ? 1 : MIN (1, (double) (now - self->middle_start) / MIDDLE_USEC);
  gtk_adjustment_set_value (scroll, self->middle_from + (to - self->middle_from) * (1 - pow (1 - t, 3)));
  if (t < 1)
    return G_SOURCE_CONTINUE;
  self->middle_id = 0;
  g_debug ("strip at %d", (int) gtk_adjustment_get_value (scroll));
  return G_SOURCE_REMOVE;
}

/* The one file that is selected comes to the middle of the strip, as far as there are files on both sides of it: little by
 * little, or AT_ONCE. */
void
banyan_listing_bring_to_middle (BanyanListing *self, gboolean at_once)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  gboolean animate = TRUE;

  g_return_if_fail (self->look->kind == BANYAN_LOOK_STRIP);

  /* Where it was left is where it is to be. */
  if (gtk_bitset_get_size (selected) != 1 || (self->offset_given && self->offset >= 0))
    return;
  g_object_get (gtk_widget_get_settings (GTK_WIDGET (self)), "gtk-enable-animations", &animate, NULL);
  self->middle = gtk_bitset_get_minimum (selected);
  self->middle_at_once = at_once || !animate;
  /* On its way already it only gets another end. */
  self->middle_frames = self->middle_id != 0 ? MIN (self->middle_frames, 1) : 0;
  if (self->middle_id == 0)
    self->middle_id = gtk_widget_add_tick_callback (GTK_WIDGET (self), listing_go_to_middle, NULL, NULL);
}

/* The rows */

static void
row_numbered (GtkListItem *item)
{
  GtkWidget *cell = gtk_list_item_get_child (item);
  GtkWidget *row = cell != NULL ? gtk_widget_get_parent (cell) : NULL;

  if (row == NULL)
    return;
  if (gtk_list_item_get_position (item) % 2 == 1)
    gtk_widget_add_css_class (row, "odd");
  else
    gtk_widget_remove_css_class (row, "odd");
}

static void
cell_setup (GtkSignalListItemFactory *factory, GtkListItem *item, BanyanListing *self)
{
  gtk_list_item_set_child (item, banyan_cell_new (item, self->look));
  g_signal_connect (item, "notify::position", G_CALLBACK (row_numbered), NULL);
}

static void
cell_bind (GtkSignalListItemFactory *factory, GtkListItem *item, BanyanListing *self)
{
  banyan_cell_set_file (BANYAN_CELL (gtk_list_item_get_child (item)), self->folder, gtk_list_item_get_item (item));
  row_numbered (item);
}

static void
cell_unbind (GtkSignalListItemFactory *factory, GtkListItem *item)
{
  banyan_cell_set_file (BANYAN_CELL (gtk_list_item_get_child (item)), NULL, NULL);
}

static void
listing_look_changed (BanyanListing *self)
{
  for (GtkWidget *row = gtk_widget_get_first_child (self->view); row != NULL; row = gtk_widget_get_next_sibling (row))
    {
      GtkWidget *cell = gtk_widget_get_first_child (row);

      if (cell != NULL && BANYAN_IS_CELL (cell))
        banyan_cell_look_changed (BANYAN_CELL (cell));
    }
}

static void
listing_take_sizes (BanyanListing *self)
{
  self->look->row_height = MIN (g_settings_get_int (self->view_settings, "row-height"),
                                self->look->kind == BANYAN_LOOK_LIST ? BANYAN_LIST_ROW_HEIGHT_MAX : BANYAN_ROW_HEIGHT_MAX);
  self->look->icon_size = MIN (g_settings_get_int (self->view_settings, "icon-size"),
                               self->look->kind == BANYAN_LOOK_STRIP ? BANYAN_STRIP_ICON_MAX : BANYAN_ICON_MAX);
  self->look->names = self->look->kind != BANYAN_LOOK_STRIP || g_settings_get_boolean (self->view_settings, "file-names");
  self->look->spacing = g_settings_get_int (self->view_settings, "grid-spacing");
}

/* The first file that is selected and seen; FALSE: there is none. */
static gboolean
listing_find_seen (BanyanListing *self, guint *position)
{
  GtkWidget *scrolled = gtk_widget_get_parent (self->view);
  graphene_rect_t place;

  for (GtkWidget *row = gtk_widget_get_first_child (self->view); row != NULL; row = gtk_widget_get_next_sibling (row))
    {
      GtkWidget *cell = gtk_widget_get_first_child (row);

      if (!BANYAN_IS_CELL (cell) || banyan_cell_get_file (BANYAN_CELL (cell)) == NULL || !gtk_widget_get_mapped (cell))
        continue;
      *position = banyan_cell_get_position (BANYAN_CELL (cell));
      if (gtk_selection_model_is_selected (self->selection, *position) && gtk_widget_compute_bounds (cell, scrolled, &place)
          && place.origin.y + place.size.height > 0 && place.origin.y < (float) gtk_widget_get_height (scrolled)
          && place.origin.x + place.size.width > 0 && place.origin.x < (float) gtk_widget_get_width (scrolled))
        return TRUE;
    }
  return FALSE;
}

static gboolean
listing_keep_in_sight (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanListing *self = BANYAN_LISTING (widget);

  /* Where the files are in their new size the list knows at the end of a frame. */
  if (++self->keep_frames < 2)
    {
      gtk_widget_queue_allocate (widget);
      return G_SOURCE_CONTINUE;
    }
  self->keep_id = 0;
  if (self->keep < listing_n_files (self) && gtk_selection_model_is_selected (self->selection, self->keep))
    listing_scroll_to (self, self->keep, GTK_LIST_SCROLL_NONE);
  return G_SOURCE_REMOVE;
}

static void
listing_keep_selected (BanyanListing *self)
{
  /* One size after another may come faster than the list is laid out. */
  if (self->keep_id == 0 && gtk_widget_get_mapped (GTK_WIDGET (self)) && listing_find_seen (self, &self->keep))
    self->keep_id = gtk_widget_add_tick_callback (GTK_WIDGET (self), listing_keep_in_sight, NULL, NULL);
  self->keep_frames = 0;
}

static void
listing_sizes_changed (BanyanListing *self)
{
  listing_keep_selected (self);
  listing_take_sizes (self);
  if (self->room > 0)
    banyan_listing_set_room (self, self->room);
  listing_look_changed (self);
}

/* A file gets another name */

/* NULL: it is not in sight, nor near. */
static BanyanCell *
listing_find_cell (BanyanListing *self, BanyanFile *file)
{
  for (GtkWidget *row = gtk_widget_get_first_child (self->view); row != NULL; row = gtk_widget_get_next_sibling (row))
    {
      GtkWidget *cell = gtk_widget_get_first_child (row);

      if (BANYAN_IS_CELL (cell) && banyan_cell_get_file (BANYAN_CELL (cell)) == file && gtk_widget_get_mapped (cell))
        return BANYAN_CELL (cell);
    }
  return NULL;
}

/* One of them has its name drawn again, or not any more. */
static void
listing_draw_cells (BanyanListing *self)
{
  for (GtkWidget *row = gtk_widget_get_first_child (self->view); row != NULL; row = gtk_widget_get_next_sibling (row))
    if (gtk_widget_get_first_child (row) != NULL)
      gtk_widget_queue_draw (gtk_widget_get_first_child (row));
}

static void
listing_end_rename (BanyanListing *self)
{
  GtkWidget *rename = self->rename;

  if (rename == NULL)
    return;
  g_debug ("name of '%s' let go", banyan_rename_get_old_name (BANYAN_RENAME (rename)));
  g_clear_handle_id (&self->named_id, g_source_remove);
  if (self->rename_id != 0)
    gtk_widget_remove_tick_callback (GTK_WIDGET (self), self->rename_id);
  self->rename_id = 0;
  /* What it says while it goes is for nobody. */
  g_signal_handlers_disconnect_by_data (rename, self);
  if (banyan_rename_has_focus (GTK_WIDGET (self)))
    banyan_listing_take_focus_back (self);
  self->rename = NULL;
  self->look->renaming = NULL;
  gtk_widget_unparent (rename);
  listing_draw_cells (self);
}

/* Why FILE cannot be called NAME, as far as is known here; NULL: it can. The disk may know better. */
static char *
listing_refuse_name (BanyanListing *self, BanyanFile *file, const char *name)
{
  const char *refusal = banyan_deed_refuse_name (name);
  guint position;

  if (refusal != NULL)
    return g_strdup (refusal);
  if (banyan_folder_find (self->folder, name, &position))
    {
      g_autoptr (BanyanFile) other = g_list_model_get_item (G_LIST_MODEL (self->folder), position);

      if (other != file)
        return g_strdup_printf ("“%s” is there already", name);
    }
  return NULL;
}

static void
rename_changed (BanyanListing *self)
{
  BanyanRename *rename = BANYAN_RENAME (self->rename);
  g_autofree char *problem = listing_refuse_name (self, banyan_rename_get_file (rename), banyan_rename_get_text (rename));

  banyan_rename_set_problem (rename, problem);
  gtk_widget_queue_resize (GTK_WIDGET (self));
}

/* ELSEWHERE: the user has gone on, and nobody is there to put a name right: the old one stays then. */
static void
rename_accepted (BanyanListing *self, gboolean elsewhere)
{
  BanyanRename *rename = BANYAN_RENAME (self->rename);
  BanyanFile *file = banyan_rename_get_file (rename);
  g_autofree char *name = g_strdup (banyan_rename_get_text (rename));
  g_autofree char *now = banyan_file_dup_display_name (file);
  g_autofree char *problem = listing_refuse_name (self, file, name);
  g_autoptr (GFile) location = NULL;

  if (strcmp (name, now) == 0 || (problem != NULL && elsewhere))
    {
      listing_end_rename (self);
      return;
    }
  banyan_rename_set_problem (rename, problem);
  if (problem != NULL)
    return;
  self->rename_left = elsewhere;
  banyan_rename_set_busy (rename, TRUE);
  location = g_file_get_child (self->dir, banyan_file_get_name (file));
  self->rename_func (self, location, name, self->rename_data);
}

static gboolean
rename_out_of_sight (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanListing *self = BANYAN_LISTING (widget);

  self->rename_id = 0;
  if (self->rename != NULL && !banyan_rename_is_busy (BANYAN_RENAME (self->rename)))
    rename_accepted (self, TRUE);
  return G_SOURCE_REMOVE;
}

/* Over the name of the file, where that is by now. Among icons it is as wide as the name needs, beyond the icon too. */
static void
listing_allocate_rename (BanyanListing *self, int width, int top, int height)
{
  BanyanRename *rename = self->rename != NULL ? BANYAN_RENAME (self->rename) : NULL;
  BanyanCell *cell = rename != NULL ? listing_find_cell (self, banyan_rename_get_file (rename)) : NULL;
  GdkRectangle place;
  graphene_point_t at;
  int field, wide, x, y;

  if (rename == NULL)
    return;
  if (cell != NULL)
    banyan_cell_get_name_place (cell, &place);
  if (cell == NULL
      || !gtk_widget_compute_point (GTK_WIDGET (cell), GTK_WIDGET (self), &GRAPHENE_POINT_INIT ((float) place.x, (float) place.y), &at)
      || at.y + (float) MIN (place.height, 24) / 2 < (float) top || at.y > (float) height - 8 || at.x > (float) width - 8
      || at.x + (float) place.width < 8)
    {
      /* At first it may take a frame until the file is there. */
      gtk_widget_set_child_visible (self->rename, FALSE);
      if (self->rename_id == 0)
        self->rename_id = gtk_widget_add_tick_callback (GTK_WIDGET (self), rename_out_of_sight, NULL, NULL);
      return;
    }
  field = banyan_rename_get_field_height (rename);
  wide = place.width + 4;
  x = (int) at.x - 4;
  y = (int) at.y;
  if (banyan_look_is_tile (self->look))
    {
      wide = MAX (place.width, MIN (banyan_rename_get_wide (rename), NAME_WIDTH_MAX));
      x = (int) at.x + (place.width - wide) / 2;
      y -= 2;
    }
  else
    y += (place.height - field) / 2;
  wide = MIN (wide, width - 4);
  x = CLAMP (x, 2, MAX (2, width - 2 - wide));
  y = CLAMP (y, top, MAX (top, height - field));
  gtk_widget_set_child_visible (self->rename, TRUE);
  banyan_rename_place (rename, &(GdkRectangle) { x, y, wide, field }, banyan_look_is_tile (self->look), width, height);
}

static void
listing_rename_moved (BanyanListing *self)
{
  if (self->rename != NULL)
    gtk_widget_queue_allocate (GTK_WIDGET (self));
}

static gboolean
listing_begin_rename (GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
  BanyanListing *self = BANYAN_LISTING (widget);

  /* The list knows where the file is at the end of a frame. */
  if (++self->rename_frames < 2)
    {
      gtk_widget_queue_allocate (widget);
      return G_SOURCE_CONTINUE;
    }
  self->rename_id = 0;
  if (!gtk_widget_get_mapped (self->rename))
    {
      listing_end_rename (self);
      return G_SOURCE_REMOVE;
    }
  banyan_rename_begin (BANYAN_RENAME (self->rename));
  g_debug ("name of '%s' to be typed", banyan_rename_get_old_name (BANYAN_RENAME (self->rename)));
  return G_SOURCE_REMOVE;
}

/* The user types another name for FILE; FUNC is called with it once it is one. */
void
banyan_listing_rename (BanyanListing *self, BanyanFile *file, BanyanNameFunc func, gpointer data)
{
  guint position;

  listing_end_rename (self);
  if (!banyan_listing_is_ready (self) || !banyan_folder_find (self->folder, banyan_file_get_name (file), &position))
    return;
  listing_forget_offset (self);
  listing_scroll_to (self, position, GTK_LIST_SCROLL_NONE);
  self->rename_func = func;
  self->rename_data = data;
  self->rename_left = FALSE;
  self->rename = banyan_rename_new (file);
  self->look->renaming = file;
  g_signal_connect_swapped (self->rename, "changed", G_CALLBACK (rename_changed), self);
  g_signal_connect_swapped (self->rename, "accept", G_CALLBACK (rename_accepted), self);
  g_signal_connect_swapped (self->rename, "cancel", G_CALLBACK (listing_end_rename), self);
  gtk_widget_set_parent (self->rename, GTK_WIDGET (self));
  self->rename_frames = 0;
  self->rename_id = gtk_widget_add_tick_callback (GTK_WIDGET (self), listing_begin_rename, NULL, NULL);
  listing_draw_cells (self);
}

static gboolean
listing_named (gpointer data)
{
  BANYAN_LISTING (data)->named_id = 0;
  listing_end_rename (data);
  return G_SOURCE_REMOVE;
}

/* The file is called NAME now, or NULL, and PROBLEM says why it is not. FALSE: the user does not see that here. */
gboolean
banyan_listing_name_given (BanyanListing *self, const char *name, const char *problem)
{
  BanyanRename *rename = self->rename != NULL ? BANYAN_RENAME (self->rename) : NULL;

  if (name != NULL)
    {
      if (rename != NULL && self->named_id == 0)
        self->named_id = g_timeout_add (NAMED_MSEC, listing_named, self);
      /* Who has gone on elsewhere has something else selected by now, or nothing. */
      if (rename == NULL || !self->rename_left)
        banyan_listing_expect (self, name);
      listing_follow_rename (self);
      return TRUE;
    }
  if (rename == NULL)
    return FALSE;
  banyan_rename_set_busy (rename, FALSE);
  if (self->rename_left)
    {
      listing_end_rename (self);
      return FALSE;
    }
  banyan_rename_set_problem (rename, problem);
  gtk_widget_queue_resize (GTK_WIDGET (self));
  return TRUE;
}

/* The disk has said something. The name that was typed is in the list by now, or the file has another one, or is gone: nothing
 * is left to be typed. */
static void
listing_follow_rename (BanyanListing *self)
{
  BanyanRename *rename = self->rename != NULL ? BANYAN_RENAME (self->rename) : NULL;
  BanyanFile *file = rename != NULL ? banyan_rename_get_file (rename) : NULL;
  guint position;

  if (rename == NULL)
    return;
  if (strcmp (banyan_file_get_name (file), banyan_rename_get_old_name (rename)) != 0
      || !banyan_folder_find (self->folder, banyan_file_get_name (file), &position))
    listing_end_rename (self);
  else
    gtk_widget_queue_allocate (GTK_WIDGET (self));
}

/* The listing */

static gboolean
listing_load (gpointer data)
{
  BanyanListing *self = data;

  self->load_id = 0;
  /* What is found in the place of its disk is not read for it. */
  if (self->disk_gone == NULL)
    listing_read (self);
  return G_SOURCE_REMOVE;
}

/* For the first time or once more. */
static void
listing_read (BanyanListing *self)
{
  gboolean again = self->loaded;

  g_clear_handle_id (&self->load_id, g_source_remove);
  self->loaded = TRUE;
  listing_expect_reading (self);
  if (again)
    banyan_folder_reload (self->folder);
  else
    banyan_folder_load (self->folder);
}

static void
banyan_listing_map (GtkWidget *widget)
{
  BanyanListing *self = BANYAN_LISTING (widget);

  GTK_WIDGET_CLASS (banyan_listing_parent_class)->map (widget);
  /* Not here: a column comes on the screen while the columns are being laid out. */
  if (!self->loaded && self->load_id == 0)
    self->load_id = g_idle_add_full (G_PRIORITY_DEFAULT, listing_load, self, NULL);
}

/* On a screen of another scale the thumbnails are to be of another size. */
static void
banyan_listing_realize (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (banyan_listing_parent_class)->realize (widget);
  g_signal_connect_object (gtk_native_get_surface (gtk_widget_get_native (widget)), "notify::scale", G_CALLBACK (listing_look_changed),
                           widget, G_CONNECT_SWAPPED);
}

static void
banyan_listing_unrealize (GtkWidget *widget)
{
  g_signal_handlers_disconnect_by_data (gtk_native_get_surface (gtk_widget_get_native (widget)), widget);
  GTK_WIDGET_CLASS (banyan_listing_parent_class)->unrealize (widget);
}

/* The layout: the heading, the files below it, and over them the name that is being typed. */

static void
banyan_listing_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural,
                        int *minimum_baseline, int *natural_baseline)
{
  BanyanListing *self = BANYAN_LISTING (widget);
  GtkWidget *parts[] = { self->heading, self->stack };

  *minimum = *natural = 0;
  for (guint i = 0; i < G_N_ELEMENTS (parts); i++)
    {
      int its_minimum, its_natural;

      if (parts[i] == NULL || !gtk_widget_should_layout (parts[i]))
        continue;
      gtk_widget_measure (parts[i], orientation, for_size, &its_minimum, &its_natural, NULL, NULL);
      *minimum = orientation == GTK_ORIENTATION_VERTICAL ? *minimum + its_minimum : MAX (*minimum, its_minimum);
      *natural = orientation == GTK_ORIENTATION_VERTICAL ? *natural + its_natural : MAX (*natural, its_natural);
    }
  /* Every child has to be asked before it is given its place. */
  if (self->rename != NULL)
    gtk_widget_measure (self->rename, orientation, -1, NULL, NULL, NULL, NULL);
}

static void
banyan_listing_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
  BanyanListing *self = BANYAN_LISTING (widget);
  int top = 0;

  if (self->heading != NULL && gtk_widget_should_layout (self->heading))
    {
      gtk_widget_measure (self->heading, GTK_ORIENTATION_VERTICAL, width, &top, NULL, NULL, NULL);
      gtk_widget_size_allocate (self->heading, &(GtkAllocation) { 0, 0, width, top }, -1);
    }
  if (self->stack != NULL)
    gtk_widget_size_allocate (self->stack, &(GtkAllocation) { 0, top, width, MAX (0, height - top) }, -1);
  listing_allocate_rename (self, width, top, height);
}

/* The heading says what banyan_dir_title() calls the folder by now. */
void
banyan_listing_update_title (BanyanListing *self)
{
  g_autofree char *title = banyan_dir_title (self->dir);

  if (self->title != NULL)
    gtk_label_set_label (GTK_LABEL (self->title), title);
}

static void
banyan_listing_dispose (GObject *object)
{
  BanyanListing *self = BANYAN_LISTING (object);

  g_clear_handle_id (&self->load_id, g_source_remove);
  g_clear_handle_id (&self->reading_id, g_source_remove);
  g_clear_handle_id (&self->named_id, g_source_remove);
  if (self->rename != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->rename, self);
      g_clear_pointer (&self->rename, gtk_widget_unparent);
    }
  if (self->selection != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->selection, self);
      g_signal_handlers_disconnect_by_data (self->folder, self);
      if (GTK_IS_GRID_VIEW (self->view))
        gtk_grid_view_set_model (GTK_GRID_VIEW (self->view), NULL);
      else
        gtk_list_view_set_model (GTK_LIST_VIEW (self->view), NULL);
      g_clear_object (&self->selection);
      g_clear_object (&self->folder);
      banyan_thumbs_forget ();
    }
  g_clear_pointer (&self->heading, gtk_widget_unparent);
  g_clear_pointer (&self->stack, gtk_widget_unparent);
  g_clear_pointer (&self->select, g_free);
  g_clear_pointer (&self->disk_gone, g_free);
  g_clear_object (&self->view_settings);
  g_clear_object (&self->dir);
  G_OBJECT_CLASS (banyan_listing_parent_class)->dispose (object);
}

static void
banyan_listing_finalize (GObject *object)
{
  banyan_look_unref (BANYAN_LISTING (object)->look);
  if (BANYAN_LISTING (object)->typed != NULL)
    g_string_free (BANYAN_LISTING (object)->typed, TRUE);
  G_OBJECT_CLASS (banyan_listing_parent_class)->finalize (object);
}

static void
banyan_listing_class_init (BanyanListingClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_listing_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_listing_finalize;
  widget_class->map = banyan_listing_map;
  widget_class->realize = banyan_listing_realize;
  widget_class->unrealize = banyan_listing_unrealize;
  widget_class->measure = banyan_listing_measure;
  widget_class->size_allocate = banyan_listing_size_allocate;
  gtk_widget_class_set_css_name (widget_class, "listing");

  signals[SELECTED] = g_signal_new ("selected", BANYAN_TYPE_LISTING, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
  signals[UPDATED] = g_signal_new ("updated", BANYAN_TYPE_LISTING, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
  signals[RENAMED] = g_signal_new ("renamed", BANYAN_TYPE_LISTING, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
  signals[ACTIVATE] = g_signal_new ("activate", BANYAN_TYPE_LISTING, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                    G_TYPE_NONE, 1, BANYAN_TYPE_FILE);
}

static void
banyan_listing_init (BanyanListing *self)
{
  GtkEventController *controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);

  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect_swapped (controller, "scroll", G_CALLBACK (listing_scrolled), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);
}

/* The name of the folder and the number of its files. */
static void
listing_add_title (BanyanListing *self)
{
  self->heading = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (self->heading, "heading");
  self->title = gtk_label_new (NULL);
  gtk_label_set_ellipsize (GTK_LABEL (self->title), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_xalign (GTK_LABEL (self->title), 0);
  gtk_widget_set_hexpand (self->title, TRUE);
  self->count = gtk_label_new (NULL);
  gtk_widget_add_css_class (self->count, "count");
  gtk_box_append (GTK_BOX (self->heading), self->title);
  gtk_box_append (GTK_BOX (self->heading), self->count);
  g_settings_bind (self->view_settings, "column-headings", self->heading, "visible", G_SETTINGS_BIND_GET);
}

static void
listing_add_files (BanyanListing *self)
{
  GtkListItemFactory *factory = gtk_signal_list_item_factory_new ();
  GtkWidget *scrolled = gtk_scrolled_window_new ();

  g_signal_connect (factory, "setup", G_CALLBACK (cell_setup), self);
  g_signal_connect (factory, "bind", G_CALLBACK (cell_bind), self);
  g_signal_connect (factory, "unbind", G_CALLBACK (cell_unbind), NULL);
  /* Tab goes on to the next part of the window, not through every file. */
  if (self->look->kind == BANYAN_LOOK_ICONS)
    {
      self->view = gtk_grid_view_new (NULL, factory);
      gtk_grid_view_set_tab_behavior (GTK_GRID_VIEW (self->view), GTK_LIST_TAB_ITEM);
      gtk_grid_view_set_model (GTK_GRID_VIEW (self->view), self->selection);
    }
  else
    {
      self->view = gtk_list_view_new (NULL, factory);
      gtk_list_view_set_tab_behavior (GTK_LIST_VIEW (self->view), GTK_LIST_TAB_ITEM);
      gtk_list_view_set_model (GTK_LIST_VIEW (self->view), self->selection);
    }
  g_signal_connect_swapped (self->view, "activate", G_CALLBACK (listing_activated), self);
  if (self->look->kind == BANYAN_LOOK_STRIP)
    {
      gtk_orientable_set_orientation (GTK_ORIENTABLE (self->view), GTK_ORIENTATION_HORIZONTAL);
      gtk_widget_add_css_class (GTK_WIDGET (self), "strip");
      gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    }
  else
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), self->view);
  self->stack = gtk_stack_new ();
  /* What is said in the place of the files does not make the strip higher. */
  gtk_stack_set_vhomogeneous (GTK_STACK (self->stack), self->look->kind != BANYAN_LOOK_STRIP);
  gtk_stack_add_child (GTK_STACK (self->stack), scrolled);
  g_signal_connect_object (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled)), "value-changed",
                           G_CALLBACK (listing_rename_moved), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (scrolled)), "value-changed",
                           G_CALLBACK (listing_rename_moved), self, G_CONNECT_SWAPPED);
}

/* SETTINGS are Banyan's, VIEW_SETTINGS those of the view it is for; STATE has the widths of the fields of the list (NULL: it
 * is no list). */
GtkWidget *
banyan_listing_new (GFile *dir, BanyanLookKind kind, GSettings *settings, GSettings *view_settings,
                    BanyanState *state)
{
  static const char *const keys[] = { "show-hidden", "sort-by", "sort-reversed", "folders-first" };
  static const char *const sizes[] = { "changed::row-height", "changed::icon-size", "changed::grid-spacing", "changed::file-names" };
  BanyanListing *self = g_object_new (BANYAN_TYPE_LISTING, NULL);

  self->dir = g_object_ref (dir);
  self->view_settings = g_object_ref (view_settings);
  self->look = banyan_look_new (kind);
  listing_take_sizes (self);
  for (guint i = 0; i < G_N_ELEMENTS (sizes); i++)
    g_signal_connect_object (view_settings, sizes[i], G_CALLBACK (listing_sizes_changed), self, G_CONNECT_SWAPPED);

  self->folder = banyan_folder_new (dir);
  banyan_folder_set_show_times (self->folder, kind == BANYAN_LOOK_LIST);
  for (guint i = 0; i < G_N_ELEMENTS (keys); i++)
    g_settings_bind (settings, keys[i], self->folder, keys[i], G_SETTINGS_BIND_GET);
  self->selection = GTK_SELECTION_MODEL (gtk_multi_selection_new (g_object_ref (G_LIST_MODEL (self->folder))));

  if (kind == BANYAN_LOOK_COLUMN)
    listing_add_title (self);
  else if (kind == BANYAN_LOOK_LIST)
    {
      self->heading = banyan_header_new (settings, self->look, state);
      g_signal_connect_object (self->heading, "resized", G_CALLBACK (listing_look_changed), self, G_CONNECT_SWAPPED);
    }
  if (kind != BANYAN_LOOK_COLUMN)
    g_signal_connect_object (settings, "changed::thumbnails", G_CALLBACK (listing_look_changed), self, G_CONNECT_SWAPPED);
  if (self->heading != NULL)
    gtk_widget_set_parent (self->heading, GTK_WIDGET (self));
  listing_add_files (self);
  gtk_widget_set_parent (self->stack, GTK_WIDGET (self));
  banyan_listing_update_title (self);

  /* After the view's own handlers: by then it knows the new files. */
  g_signal_connect_swapped (self->selection, "selection-changed", G_CALLBACK (listing_selection_changed), self);
  g_signal_connect_data (self->selection, "items-changed", G_CALLBACK (listing_items_changed), self, NULL,
                         G_CONNECT_SWAPPED | G_CONNECT_AFTER);
  g_signal_connect_swapped (self->folder, "notify::state", G_CALLBACK (listing_state_changed), self);
  g_signal_connect_swapped (self->folder, "updated", G_CALLBACK (listing_updated), self);
  g_signal_connect_swapped (self->folder, "renamed", G_CALLBACK (listing_renamed), self);
  banyan_folder_watch (self->folder);
  return GTK_WIDGET (self);
}

GFile *
banyan_listing_get_dir (BanyanListing *self)
{
  return self->dir;
}

/* The folder has another name or place now; what is selected in it stays. */
void
banyan_listing_move (BanyanListing *self, GFile *dir)
{
  g_set_object (&self->dir, dir);
  banyan_folder_move (self->folder, dir);
  banyan_listing_update_title (self);
}

/* The files are all there. */
gboolean
banyan_listing_is_ready (BanyanListing *self)
{
  return self->loaded && self->disk_gone == NULL && banyan_folder_get_state (self->folder) == BANYAN_FOLDER_READY;
}

/* The files are what the disk was last heard to hold. */
gboolean
banyan_listing_is_settled (BanyanListing *self)
{
  return banyan_folder_is_settled (self->folder);
}

gboolean
banyan_listing_failed (BanyanListing *self)
{
  return self->disk_gone != NULL || banyan_folder_get_error (self->folder) != NULL;
}

/* There is no such folder: moved or deleted. */
gboolean
banyan_listing_is_gone (BanyanListing *self)
{
  return self->disk_gone == NULL
         && g_error_matches (banyan_folder_get_error (self->folder), G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
}

/* The disk of the folder is not connected, and that is what the listing says. */
gboolean
banyan_listing_is_disk_gone (BanyanListing *self)
{
  return self->disk_gone != NULL;
}

/* The disk of the folder, NAME, is not connected any more; NULL: it is again, and the folder is read, whatever
 * was found in its place meanwhile. */
void
banyan_listing_set_disk_gone (BanyanListing *self, const char *name)
{
  g_free (self->disk_gone);
  self->disk_gone = g_strdup (name);
  /* One that was to be read when the disk went is read now, if it is in sight. */
  if (name == NULL && (self->loaded || gtk_widget_get_mapped (GTK_WIDGET (self))))
    listing_read (self);
  if (name != NULL || self->loaded)
    listing_update_page (self);
}

gboolean
banyan_listing_lists (BanyanListing *self, const char *name)
{
  return banyan_folder_find (self->folder, name, NULL);
}

/* The listing is to be so wide. GTK makes thirty rows of a grid, each as long as it may ever be: that is as many
 * icons as there is room for, and no more. */
void
banyan_listing_set_room (BanyanListing *self, int width)
{
  guint seen;
  int wide;

  /* A narrower strip must not hide the file that is selected. */
  if (self->look->kind == BANYAN_LOOK_STRIP && self->room > 0 && width != self->room)
    listing_keep_selected (self);
  self->room = width;
  if (self->look->kind != BANYAN_LOOK_ICONS)
    return;
  seen = banyan_look_seen (self->look, width - 2 * GRID_PAD);
  wide = (width - 2 * GRID_PAD) / (int) seen - self->look->spacing;
  if (wide != self->look->wide)
    {
      self->look->wide = wide;
      /* Their names may need more lines, or less. */
      for (GtkWidget *row = gtk_widget_get_first_child (self->view); row != NULL; row = gtk_widget_get_next_sibling (row))
        if (BANYAN_IS_CELL (gtk_widget_get_first_child (row)))
          gtk_widget_queue_resize (gtk_widget_get_first_child (row));
    }
  if (gtk_grid_view_get_max_columns (GTK_GRID_VIEW (self->view)) == seen)
    return;
  gtk_grid_view_set_max_columns (GTK_GRID_VIEW (self->view), seen);
  g_debug ("%u in a row", seen);
}

/* banyan_folder_look_again(). */
void
banyan_listing_look_again (BanyanListing *self, const char *name)
{
  if (banyan_listing_is_ready (self))
    banyan_folder_look_again (self->folder, name);
}

/* The file waited for has another name now. */
void
banyan_listing_await_instead (BanyanListing *self, const char *old_name, const char *new_name)
{
  if (g_strcmp0 (self->select, old_name) != 0)
    return;
  g_free (self->select);
  self->select = g_strdup (new_name);
}

GtkSelectionModel *
banyan_listing_get_selection (BanyanListing *self)
{
  return self->selection;
}

static BanyanFile *
listing_dup_selected (BanyanListing *self)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);

  if (gtk_bitset_get_size (selected) != 1)
    return NULL;
  return g_list_model_get_item (G_LIST_MODEL (self->selection), gtk_bitset_get_minimum (selected));
}

/* The one file that is selected; NULL when there is none or more. The caller owns a reference. */
BanyanFile *
banyan_listing_get_selected (BanyanListing *self)
{
  /* What was selected on a disk that is gone waits for it to come back. */
  return self->disk_gone == NULL ? listing_dup_selected (self) : NULL;
}

/* The name of that file, on a disk that is gone too, or of the one that is waited for. */
char *
banyan_listing_dup_selected_name (BanyanListing *self)
{
  g_autoptr (BanyanFile) file = listing_dup_selected (self);

  return g_strdup (self->select != NULL || file == NULL ? self->select : banyan_file_get_name (file));
}

/* Selects NAME, at once or when it is listed, and until then nothing; NULL: nothing. */
void
banyan_listing_select (BanyanListing *self, const char *name)
{
  g_free (self->select);
  self->select = g_strdup (name);
  self->select_first = FALSE;
  if (name != NULL)
    {
      listing_place (self);
      if (self->select == NULL)
        return;
      /* Nothing more is going to come. */
      if (banyan_listing_is_ready (self))
        g_clear_pointer (&self->select, g_free);
    }
  self->placing = TRUE;
  gtk_selection_model_unselect_all (self->selection);
  self->placing = FALSE;
}

/* NAME is to come, and is selected then. Until that all stays as it is. */
void
banyan_listing_expect (BanyanListing *self, const char *name)
{
  g_free (self->select);
  self->select = g_strdup (name);
  self->select_first = FALSE;
  listing_forget_offset (self);
  listing_place (self);
}

gboolean
banyan_listing_has_selected (BanyanListing *self, BanyanFile *file)
{
  guint position;

  return banyan_folder_find (self->folder, banyan_file_get_name (file), &position)
         && gtk_selection_model_is_selected (self->selection, position);
}

/* The files the user means, BanyanFile: with FILE that one, or all that are selected if it is one of them; with NULL those that
 * are. */
GPtrArray *
banyan_listing_dup_meant (BanyanListing *self, BanyanFile *file)
{
  GPtrArray *files = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  GtkBitsetIter iter;
  guint position;

  if (self->disk_gone != NULL || banyan_listing_shows_note (self))
    return files;
  if (file != NULL && !banyan_listing_has_selected (self, file))
    g_ptr_array_add (files, g_object_ref (file));
  else if (gtk_bitset_iter_init_first (&iter, selected, &position))
    do
      g_ptr_array_add (files, g_list_model_get_item (G_LIST_MODEL (self->selection), position));
    while (gtk_bitset_iter_next (&iter, &position));
  return files;
}

/* What is to be selected when FILES are gone: the file after the last of them, or else the one before the first; NULL: none is
 * left. */
char *
banyan_listing_dup_name_beside (BanyanListing *self, GPtrArray *files)
{
  g_autoptr (GHashTable) gone = g_hash_table_new (NULL, NULL);
  g_autoptr (BanyanFile) before = NULL;

  for (guint i = 0; i < files->len; i++)
    g_hash_table_add (gone, files->pdata[i]);
  for (guint i = listing_n_files (self), passed = 0; i > 0; i--)
    {
      g_autoptr (BanyanFile) file = g_list_model_get_item (G_LIST_MODEL (self->folder), i - 1);

      if (g_hash_table_contains (gone, file))
        {
          /* That after the last one is the one that was looked at before it. */
          if (passed++ == 0 && before != NULL)
            break;
          continue;
        }
      g_set_object (&before, file);
      if (passed > 0)
        break;
    }
  return before != NULL ? g_strdup (banyan_file_get_name (before)) : NULL;
}

/* FILE, which is not selected, is what a menu is about; NULL: none is any more. */
void
banyan_listing_mark (BanyanListing *self, BanyanFile *file)
{
  for (GtkWidget *row = gtk_widget_get_first_child (self->view); row != NULL; row = gtk_widget_get_next_sibling (row))
    {
      GtkWidget *cell = gtk_widget_get_first_child (row);

      if (file != NULL && BANYAN_IS_CELL (cell) && banyan_cell_get_file (BANYAN_CELL (cell)) == file)
        gtk_widget_add_css_class (row, "meant");
      else
        gtk_widget_remove_css_class (row, "meant");
    }
}

/* The user wants nothing to be selected, and the keys to come here; the list stays where it is. */
void
banyan_listing_unselect (BanyanListing *self)
{
  banyan_listing_take_focus_back (self);
  /* Nor what is still awaited. */
  g_clear_pointer (&self->select, g_free);
  self->select_first = FALSE;
  g_debug ("selected nothing");
  gtk_selection_model_unselect_all (self->selection);
}

/* When nothing is selected, selects the FIRST file or the one with the focus: that is the first at the
 * start, and the next one after what was selected is gone. FALSE: something is selected, or there is no file. */
gboolean
banyan_listing_select_one (BanyanListing *self, gboolean first)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  GtkWidget *row = gtk_widget_get_focus_child (self->view);
  GtkWidget *cell = row != NULL ? gtk_widget_get_first_child (row) : NULL;
  guint position = !first && cell != NULL && BANYAN_IS_CELL (cell) ? banyan_cell_get_position (BANYAN_CELL (cell)) : 0;

  if (!gtk_bitset_is_empty (selected) || listing_n_files (self) == 0)
    return FALSE;
  listing_scroll_to (self, position < listing_n_files (self) ? position : 0,
                     GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT);
  return TRUE;
}

/* The first file is asked for, or with LAST the last one: which that is is known when the folder is read, and until then it is
 * waited for. FALSE: it is read already. */
gboolean
banyan_listing_await_end (BanyanListing *self, gboolean last)
{
  if (!self->loaded || self->disk_gone != NULL || banyan_folder_get_state (self->folder) != BANYAN_FOLDER_READING)
    return FALSE;
  g_clear_pointer (&self->select, g_free);
  self->select_first = TRUE;
  self->from_end = last;
  return TRUE;
}

/* From the file that is selected, or the last of them, so many files on; less than 0: back from the first. */
void
banyan_listing_step (BanyanListing *self, int by)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  gint64 to;

  if (banyan_listing_select_one (self, FALSE) || gtk_bitset_is_empty (selected))
    return;
  to = (gint64) (by > 0 ? gtk_bitset_get_maximum (selected) : gtk_bitset_get_minimum (selected)) + by;
  listing_scroll_to (self, (guint) CLAMP (to, 0, (gint64) listing_n_files (self) - 1), GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT);
}

/* How many icons lie beside each other. */
int
banyan_listing_get_in_a_row (BanyanListing *self)
{
  return self->look->kind == BANYAN_LOOK_ICONS ? (int) gtk_grid_view_get_max_columns (GTK_GRID_VIEW (self->view)) : 1;
}

/* Selects the first file whose name begins with PREFIX; when that is a single letter and the name of the
 * selected file begins with it, the next one. FALSE: there is none. */
static gboolean
listing_select_prefix (BanyanListing *self, const char *prefix)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  guint start = 0, position;

  if (!gtk_bitset_is_empty (selected) && g_utf8_strlen (prefix, -1) == 1)
    {
      guint now = gtk_bitset_get_minimum (selected);

      if (banyan_folder_find_prefix (self->folder, prefix, now, &position) && position == now)
        start = now + 1;
    }
  if (!banyan_folder_find_prefix (self->folder, prefix, start, &position))
    return FALSE;
  listing_scroll_to (self, position, GTK_LIST_SCROLL_FOCUS | GTK_LIST_SCROLL_SELECT);
  return TRUE;
}

/* There is a name that begins with what is typed, and a space after it. */
static gboolean
listing_goes_on (BanyanListing *self)
{
  g_autofree char *with_space = g_strconcat (self->typed->str, " ", NULL);
  guint position;

  return self->typed->len > 0 && banyan_folder_find_prefix (self->folder, with_space, 0, &position);
}

/* The first letters of a name lead to it; one letter again and again goes through the names that begin with it.
 * FALSE: the key is no letter. */
gboolean
banyan_listing_type (BanyanListing *self, guint keyval)
{
  gunichar letter = gdk_keyval_to_unicode (keyval);
  gint64 now = g_get_monotonic_time ();
  gboolean same = TRUE;

  if (self->typed == NULL)
    self->typed = g_string_new (NULL);
  if (now - self->typed_time > TYPED_USEC)
    g_string_truncate (self->typed, 0);
  /* A space begins no name, and ends one that goes on with none: it has a use of its own. */
  if (!g_unichar_isprint (letter) || (letter == ' ' && !listing_goes_on (self)))
    return FALSE;
  g_string_append_unichar (self->typed, letter);
  self->typed_time = now;
  for (const char *p = self->typed->str; *p != '\0'; p = g_utf8_next_char (p))
    same = same && g_unichar_tolower (g_utf8_get_char (p)) == g_unichar_tolower (letter);
  if (!listing_select_prefix (self, self->typed->str) && same)
    {
      char one[7] = "";

      g_unichar_to_utf8 (letter, one);
      listing_select_prefix (self, one);
    }
  return TRUE;
}

/* What is typed from now on is another name. */
void
banyan_listing_end_name (BanyanListing *self)
{
  if (self->typed != NULL)
    g_string_truncate (self->typed, 0);
}

/* The focus goes to the file selected here, or with SELECT_FIRST to the first one, which is then selected,
 * as soon as there is one. Without files the listing itself has it, so that the way back works there too. */
void
banyan_listing_take_focus (BanyanListing *self, gboolean select_first)
{
  g_autoptr (GtkBitset) selected = gtk_selection_model_get_selection (self->selection);
  gboolean files = listing_n_files (self) > 0 && !banyan_listing_shows_note (self);

  gtk_widget_set_focusable (GTK_WIDGET (self), !files);
  if (select_first && gtk_bitset_is_empty (selected) && self->select == NULL && !banyan_listing_is_ready (self) && !self->select_first)
    {
      self->select_first = TRUE;
      self->from_end = FALSE;
    }
  if (!files)
    {
      gtk_widget_grab_focus (GTK_WIDGET (self));
      return;
    }
  /* Scrolling moves the focus only within a list that has it. */
  if (gtk_widget_get_focus_child (self->view) == NULL)
    gtk_widget_grab_focus (self->view);
  if (!gtk_bitset_is_empty (selected))
    listing_scroll_to (self, gtk_bitset_get_minimum (selected), GTK_LIST_SCROLL_FOCUS);
  else if (select_first && banyan_listing_is_ready (self))
    listing_place_at (self, 0);
}

/* The focus comes back from another part of the window, and the list stays where the user has scrolled it:
 * GTK would show the file with the focus. */
void
banyan_listing_take_focus_back (BanyanListing *self)
{
  GtkAdjustment *scroll = listing_scroll (self);
  double offset = gtk_adjustment_get_value (scroll);

  banyan_listing_take_focus (self, FALSE);
  if (self->offset >= 0 && (self->offset_id != 0 || !banyan_listing_is_ready (self)))
    return;
  /* The list takes a value as the place to stay at only when it is another one. */
  gtk_adjustment_set_value (scroll, offset > 0 ? offset - 1 : 1);
  gtk_adjustment_set_value (scroll, offset);
}
