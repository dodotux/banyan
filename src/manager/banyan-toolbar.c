/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The bar at the top of the window, in place of a title bar: its empty parts move the window, a double
 * click there maximizes it, and the buttons of the window stand where GTK's settings put them. What is
 * between those is built from `toolbar-items` and `toolbar-style`, and again whenever they change.
 *
 * Signal: "closed", what was opened from a button was closed again, and the keys have to go somewhere.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-toolbar.h"
#include "banyan-items.h"
#include "banyan-options.h"
#include "banyan-path.h"
#include "banyan-view.h"

struct _BanyanToolbar
{
  GtkWidget parent_instance;

  GSettings *settings;
  BanyanViewKind view; /* that is shown */
  GtkWidget *handle;
  GtkWidget *items;
  GtkWidget *path; /* stays the same, with what is being typed into it */
  gboolean with_path;
};

enum
{
  CLOSED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanToolbar, banyan_toolbar, GTK_TYPE_WIDGET)

/* In a toolbar without the path its text is still there when it is asked for. */
static void
toolbar_show_path (BanyanToolbar *self)
{
  gtk_widget_set_visible (self->path, self->with_path || banyan_path_is_edited (BANYAN_PATH (self->path)));
}

static void
options_closed (BanyanToolbar *self)
{
  g_signal_emit (self, signals[CLOSED], 0);
}

/* Made when it is first opened: most windows never need it. */
static void
options_popup (GtkMenuButton *button, gpointer data)
{
  BanyanToolbar *self = data;
  GtkWidget *popover;

  if (gtk_menu_button_get_popover (button) != NULL)
    return;
  popover = banyan_options_new (self->settings, self->view);
  g_signal_connect_object (popover, "closed", G_CALLBACK (options_closed), self, G_CONNECT_SWAPPED);
  gtk_menu_button_set_popover (button, popover);
}

/* What a button shows: its icon, its name or both. */
static GtkWidget *
face_new (const BanyanItem *item, const char *style)
{
  gboolean icon = !g_str_equal (style, "text"), text = !g_str_equal (style, "icons");
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);

  if (icon)
    gtk_box_append (GTK_BOX (box), gtk_image_new_from_icon_name (item->icon));
  if (text)
    gtk_box_append (GTK_BOX (box), gtk_label_new (item->label));
  gtk_widget_set_halign (box, GTK_ALIGN_CENTER);
  return box;
}

/* What every button has, whatever it does. */
static void
button_finish (GtkWidget *button, const BanyanItem *item)
{
  g_autofree char *tooltip = banyan_items_dup_tooltip (item);

  gtk_widget_set_tooltip_text (button, tooltip);
  gtk_accessible_update_property (GTK_ACCESSIBLE (button), GTK_ACCESSIBLE_PROPERTY_LABEL, item->tooltip, -1);
  /* A click leaves the keys with the files. */
  gtk_widget_set_focus_on_click (button, FALSE);
  gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
}

/* One choice, so one thing to look at: a button for each view, on a common ground. */
static GtkWidget *
views_new (const char *style)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  const BanyanItem *view;

  gtk_widget_add_css_class (box, "views");
  gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
  for (guint i = 0; (view = banyan_items_get_view (i)) != NULL; i++)
    {
      GtkWidget *button = gtk_toggle_button_new ();

      gtk_button_set_child (GTK_BUTTON (button), face_new (view, style));
      gtk_actionable_set_action_target (GTK_ACTIONABLE (button), "s", view->name);
      gtk_actionable_set_action_name (GTK_ACTIONABLE (button), view->action);
      button_finish (button, view);
      gtk_box_append (GTK_BOX (box), button);
    }
  return box;
}

static GtkWidget *
item_new (BanyanToolbar *self, const BanyanItem *item, const char *style)
{
  GtkWidget *widget;

  switch (item->kind)
    {
    case BANYAN_ITEM_PATH:
      return self->path;
    case BANYAN_ITEM_SPACE:
    case BANYAN_ITEM_FLEXIBLE_SPACE:
      widget = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
      gtk_widget_add_css_class (widget, "space");
      gtk_widget_set_hexpand (widget, item->kind == BANYAN_ITEM_FLEXIBLE_SPACE);
      return widget;
    case BANYAN_ITEM_VIEWS:
      return views_new (style);
    case BANYAN_ITEM_OPTIONS:
      widget = gtk_menu_button_new ();
      gtk_menu_button_set_child (GTK_MENU_BUTTON (widget), face_new (item, style));
      gtk_menu_button_set_create_popup_func (GTK_MENU_BUTTON (widget), options_popup, self, NULL);
      break;
    case BANYAN_ITEM_TOGGLE:
    case BANYAN_ITEM_BUTTON:
    default:
      widget = item->kind == BANYAN_ITEM_TOGGLE ? gtk_toggle_button_new () : gtk_button_new ();
      gtk_button_set_child (GTK_BUTTON (widget), face_new (item, style));
      gtk_actionable_set_action_name (GTK_ACTIONABLE (widget), item->action);
      break;
    }
  button_finish (widget, item);
  return widget;
}

/* A name this Banyan does not know is passed over: a later one may have written it. So is a second one of
 * the same thing, but for spaces. */
static void
toolbar_build (BanyanToolbar *self)
{
  g_auto (GStrv) names = g_settings_get_strv (self->settings, "toolbar-items");
  g_autofree char *style = g_settings_get_string (self->settings, "toolbar-style");
  g_autoptr (GHashTable) seen = g_hash_table_new (g_str_hash, g_str_equal);
  g_autoptr (GString) text = g_string_new (style);
  GtkWidget *child = gtk_widget_get_first_child (self->items), *last = NULL;

  while (child != NULL)
    {
      GtkWidget *next = gtk_widget_get_next_sibling (child);

      if (child != self->path)
        gtk_box_remove (GTK_BOX (self->items), child);
      child = next;
    }
  for (char **name = names; *name != NULL; name++)
    {
      const BanyanItem *item = banyan_items_find (*name);
      GtkWidget *widget;

      if (item == NULL
          || (item->kind != BANYAN_ITEM_SPACE && item->kind != BANYAN_ITEM_FLEXIBLE_SPACE && !g_hash_table_add (seen, *name)))
        continue;
      widget = item_new (self, item, style);
      if (widget == self->path)
        gtk_box_reorder_child_after (GTK_BOX (self->items), widget, last);
      else
        gtk_box_insert_child_after (GTK_BOX (self->items), widget, last);
      last = widget;
      g_string_append_printf (text, " %s", item->name);
    }
  self->with_path = g_hash_table_contains (seen, "path");
  if (!self->with_path)
    gtk_box_reorder_child_after (GTK_BOX (self->items), self->path, last);
  toolbar_show_path (self);
  g_debug ("toolbar %s", text->str);
}

static void
banyan_toolbar_dispose (GObject *object)
{
  BanyanToolbar *self = BANYAN_TOOLBAR (object);

  g_clear_pointer (&self->handle, gtk_widget_unparent);
  g_clear_object (&self->settings);
  G_OBJECT_CLASS (banyan_toolbar_parent_class)->dispose (object);
}

static void
banyan_toolbar_class_init (BanyanToolbarClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_toolbar_dispose;
  gtk_widget_class_set_layout_manager_type (GTK_WIDGET_CLASS (klass), GTK_TYPE_BIN_LAYOUT);
  gtk_widget_class_set_css_name (GTK_WIDGET_CLASS (klass), "bar");

  signals[CLOSED] = g_signal_new ("closed", BANYAN_TYPE_TOOLBAR, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                  G_TYPE_NONE, 0);
}

static GtkWidget *
controls_new (GtkPackType side)
{
  GtkWidget *controls = gtk_window_controls_new (side);

  gtk_widget_set_valign (controls, GTK_ALIGN_CENTER);
  g_object_bind_property (controls, "empty", controls, "visible", G_BINDING_SYNC_CREATE | G_BINDING_INVERT_BOOLEAN);
  return controls;
}

static void
banyan_toolbar_init (BanyanToolbar *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);

  self->items = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (self->items, "items");
  gtk_widget_set_hexpand (self->items, TRUE);
  gtk_box_append (GTK_BOX (box), controls_new (GTK_PACK_START));
  gtk_box_append (GTK_BOX (box), self->items);
  gtk_box_append (GTK_BOX (box), controls_new (GTK_PACK_END));
  self->handle = gtk_window_handle_new ();
  gtk_window_handle_set_child (GTK_WINDOW_HANDLE (self->handle), box);
  gtk_widget_set_parent (self->handle, GTK_WIDGET (self));
}

/* PATH is the window's BanyanPath; SETTINGS are Banyan's, VIEW is the one that is shown. */
GtkWidget *
banyan_toolbar_new (GtkWidget *path, GSettings *settings, BanyanViewKind view)
{
  BanyanToolbar *self = g_object_new (BANYAN_TYPE_TOOLBAR, NULL);

  self->settings = g_object_ref (settings);
  self->view = view;
  self->path = path;
  gtk_widget_set_hexpand (path, TRUE);
  gtk_widget_set_valign (path, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (self->items), path);
  g_signal_connect_object (path, "notify::edited", G_CALLBACK (toolbar_show_path), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (settings, "changed::toolbar-items", G_CALLBACK (toolbar_build), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (settings, "changed::toolbar-style", G_CALLBACK (toolbar_build), self, G_CONNECT_SWAPPED);
  toolbar_build (self);
  return GTK_WIDGET (self);
}

/* Another view is shown: the view options are those of that one, when they are opened again. */
void
banyan_toolbar_set_view (BanyanToolbar *self, BanyanViewKind view)
{
  g_return_if_fail (BANYAN_IS_TOOLBAR (self));

  self->view = view;
  for (GtkWidget *item = gtk_widget_get_first_child (self->items); item != NULL; item = gtk_widget_get_next_sibling (item))
    if (GTK_IS_MENU_BUTTON (item) && gtk_menu_button_get_popover (GTK_MENU_BUTTON (item)) != NULL)
      {
        gtk_menu_button_popdown (GTK_MENU_BUTTON (item));
        gtk_menu_button_set_popover (GTK_MENU_BUTTON (item), NULL);
      }
}
