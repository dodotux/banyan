/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Asks for the preview window (docs/interface.md, org.dodotux.Preview1), which is another process, that the session bus starts. One
 * call at a time is on its way: of the files that are asked for meanwhile only the last one is told, so an arrow that is held down
 * piles up nothing, however long the other side takes. The window that asks is named to the compositor first, so that the
 * preview lies over it.
 *
 * Whether it is there: from the first call on, until it says that it is closed, or its process is gone, whatever ended that.
 *
 * Signals, for the window that asked last: "step", with a GtkDirectionType: the user wants another file; "enter", with a folder: the
 * user goes into it.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-preview-client.h"

#include <gdk/wayland/gdkwayland.h>

#include <string.h>

#define NAME "org.dodotux.Preview"
#define PATH "/org/dodotux/Preview"
#define INTERFACE "org.dodotux.Preview1"

struct _BanyanPreviewClient
{
  GObject parent_instance;

  GDBusConnection *connection;
  guint told_id;
  guint closed_id;
  guint watch_id;

  GtkWindow *window; /* weak; that asked last */
  char *handle;      /* by which the compositor knows it; NULL: not known yet */
  gboolean asks_handle;
  gboolean visible;
  gboolean busy;     /* a call is on its way */

  GFile *last;       /* that was asked for last */
  GFile *file;       /* to be shown next; NULL: all is told */
  GFile *next;       /* that is likely to come after it; NULL: nobody knows */
  gboolean flip;     /* it is to be closed when it shows that file already */
};

enum
{
  STEP,
  ENTER,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanPreviewClient, banyan_preview_client, G_TYPE_OBJECT)

static void client_go_on (BanyanPreviewClient *self);

static void
client_closed (BanyanPreviewClient *self)
{
  if (self->visible)
    g_debug ("preview window gone");
  self->visible = FALSE;
}

static void
called (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (BanyanPreviewClient) self = data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) answer = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, &error);

  self->busy = FALSE;
  if (answer == NULL)
    {
      g_debug ("no preview window: %s", error->message);
      g_clear_object (&self->next);
      client_closed (self);
    }
  client_go_on (self);
}

static void
client_call (BanyanPreviewClient *self, const char *method, GVariant *parameters, gboolean start)
{
  self->busy = TRUE;
  g_dbus_connection_call (self->connection, NAME, PATH, INTERFACE, method, parameters, NULL,
                          start ? G_DBUS_CALL_FLAGS_NONE : G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, called, g_object_ref (self));
}

static void
handle_came (GdkToplevel *toplevel, const char *handle, gpointer data)
{
  BanyanPreviewClient *self = data;

  self->asks_handle = FALSE;
  /* It may be that of a window that is gone by now, or of another one than asks. */
  if (self->window != NULL && gtk_native_get_surface (GTK_NATIVE (self->window)) == GDK_SURFACE (toplevel))
    self->handle = handle != NULL ? g_strconcat ("wayland:", handle, NULL) : g_strdup ("");
  client_go_on (self);
}

/* TRUE: it is known, or there is none to be had. */
static gboolean
client_has_handle (BanyanPreviewClient *self)
{
  GdkSurface *surface = self->window != NULL ? gtk_native_get_surface (GTK_NATIVE (self->window)) : NULL;

  if (self->handle != NULL)
    return TRUE;
  if (self->asks_handle)
    return FALSE;
  if (surface != NULL && GDK_IS_WAYLAND_TOPLEVEL (surface))
    {
      self->asks_handle = TRUE;
      gdk_wayland_toplevel_export_handle (GDK_TOPLEVEL (surface), handle_came, g_object_ref (self), g_object_unref);
      return FALSE;
    }
  self->handle = g_strdup ("");
  return TRUE;
}

/* What is to be told next, if nothing is on its way. */
static void
client_go_on (BanyanPreviewClient *self)
{
  if (self->busy)
    return;
  if (self->file != NULL)
    {
      g_autofree char *uri = NULL, *token = NULL;
      g_autoptr (GFile) file = NULL;

      if (!client_has_handle (self))
        return;
      file = g_steal_pointer (&self->file);
      uri = g_file_get_uri (file);
      /* With that the compositor lets the new window have the keys. */
      if (self->flip && self->window != NULL)
        {
          g_autoptr (GdkAppLaunchContext) context = gdk_display_get_app_launch_context (gtk_widget_get_display (GTK_WIDGET (self->window)));

          token = g_app_launch_context_get_startup_notify_id (G_APP_LAUNCH_CONTEXT (context), NULL, NULL);
        }
      g_debug ("preview window for '%s'", g_file_peek_path (file));
      client_call (self, "ShowFile", g_variant_new ("(ssbs)", uri, self->handle, self->flip, token != NULL ? token : ""), TRUE);
      self->flip = FALSE;
      return;
    }
  if (self->next != NULL && self->visible)
    {
      g_autofree char *uri = g_file_get_uri (self->next);

      g_clear_object (&self->next);
      client_call (self, "Prepare", g_variant_new ("(s)", uri), FALSE);
    }
}

static void
client_forget_handle (BanyanPreviewClient *self)
{
  GdkSurface *surface = self->window != NULL ? gtk_native_get_surface (GTK_NATIVE (self->window)) : NULL;

  if (surface != NULL && GDK_IS_WAYLAND_TOPLEVEL (surface) && self->handle != NULL && g_str_has_prefix (self->handle, "wayland:"))
    gdk_wayland_toplevel_drop_exported_handle (GDK_TOPLEVEL (surface), self->handle + strlen ("wayland:"));
  g_clear_pointer (&self->handle, g_free);
}

/* FILE is shown, for WINDOW; NEXT is likely to be shown after it, a picture, or NULL. FLIP: when it is shown already the preview is closed. */
void
banyan_preview_client_show (BanyanPreviewClient *self, GtkWindow *window, GFile *file, GFile *next, gboolean flip)
{
  g_return_if_fail (BANYAN_IS_PREVIEW_CLIENT (self) && GTK_IS_WINDOW (window) && G_IS_FILE (file));

  /* Something else has changed where it is. */
  if (!flip && self->visible && window == self->window && self->last != NULL && g_file_equal (file, self->last))
    return;
  if (window != self->window)
    {
      client_forget_handle (self);
      g_set_weak_pointer (&self->window, window);
    }
  g_set_object (&self->last, file);
  g_set_object (&self->file, file);
  g_set_object (&self->next, next);
  self->flip = flip;
  self->visible = TRUE;
  client_go_on (self);
}

/* The preview is there, for WINDOW. */
gboolean
banyan_preview_client_is_of (BanyanPreviewClient *self, GtkWindow *window)
{
  g_return_val_if_fail (BANYAN_IS_PREVIEW_CLIENT (self), FALSE);

  return self->visible && self->window == window;
}

void
banyan_preview_client_close (BanyanPreviewClient *self)
{
  g_return_if_fail (BANYAN_IS_PREVIEW_CLIENT (self));

  g_clear_object (&self->file);
  g_clear_object (&self->next);
  if (self->visible)
    g_dbus_connection_call (self->connection, NAME, PATH, INTERFACE, "Close", NULL, NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, NULL, NULL);
  self->visible = FALSE;
}

/* What it says */

static void
client_told (GDBusConnection *connection, const char *sender, const char *path, const char *interface, const char *signal,
             GVariant *parameters, gpointer data)
{
  BanyanPreviewClient *self = data;

  if (g_str_equal (signal, "SelectionEvent") && g_variant_is_of_type (parameters, G_VARIANT_TYPE ("(u)")))
    {
      guint32 direction;

      g_variant_get (parameters, "(u)", &direction);
      if (direction >= GTK_DIR_UP && direction <= GTK_DIR_RIGHT)
        g_signal_emit (self, signals[STEP], 0, direction);
    }
  else if (g_str_equal (signal, "NavigateTo") && g_variant_is_of_type (parameters, G_VARIANT_TYPE ("(s)")))
    {
      const char *uri;
      g_autoptr (GFile) folder = NULL;

      g_variant_get (parameters, "(&s)", &uri);
      folder = g_file_new_for_uri (uri);
      g_signal_emit (self, signals[ENTER], 0, folder);
    }
}

static void
properties_changed (GDBusConnection *connection, const char *sender, const char *path, const char *interface, const char *signal,
                    GVariant *parameters, gpointer data)
{
  BanyanPreviewClient *self = data;
  g_autoptr (GVariant) changed = NULL;
  gboolean visible;

  if (!g_variant_is_of_type (parameters, G_VARIANT_TYPE ("(sa{sv}as)")))
    return;
  changed = g_variant_get_child_value (parameters, 1);
  if (!g_variant_lookup (changed, "Visible", "b", &visible))
    return;
  /* Somebody else may have asked for it. One that is closed and asked for again at once says both, one after the other. */
  if (visible)
    self->visible = self->visible || (self->busy && self->window != NULL);
  else
    client_closed (self);
}

static void
process_gone (GDBusConnection *connection, const char *name, gpointer data)
{
  BanyanPreviewClient *self = data;

  /* Before the first call there is none either. */
  if (!self->busy)
    client_closed (self);
}

static void
banyan_preview_client_dispose (GObject *object)
{
  BanyanPreviewClient *self = BANYAN_PREVIEW_CLIENT (object);

  if (self->connection != NULL)
    {
      g_dbus_connection_signal_unsubscribe (self->connection, self->told_id);
      g_dbus_connection_signal_unsubscribe (self->connection, self->closed_id);
      g_bus_unwatch_name (self->watch_id);
    }
  g_clear_weak_pointer (&self->window);
  g_clear_object (&self->last);
  g_clear_object (&self->file);
  g_clear_object (&self->next);
  g_clear_object (&self->connection);
  G_OBJECT_CLASS (banyan_preview_client_parent_class)->dispose (object);
}

static void
banyan_preview_client_finalize (GObject *object)
{
  g_free (BANYAN_PREVIEW_CLIENT (object)->handle);
  G_OBJECT_CLASS (banyan_preview_client_parent_class)->finalize (object);
}

static void
banyan_preview_client_class_init (BanyanPreviewClientClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = banyan_preview_client_dispose;
  G_OBJECT_CLASS (klass)->finalize = banyan_preview_client_finalize;

  signals[STEP] = g_signal_new ("step", BANYAN_TYPE_PREVIEW_CLIENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, GTK_TYPE_DIRECTION_TYPE);
  signals[ENTER] = g_signal_new ("enter", BANYAN_TYPE_PREVIEW_CLIENT, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FILE);
}

static void
banyan_preview_client_init (BanyanPreviewClient *self)
{
}

/* A hold on the one of this process, which goes with the last. CONNECTION: to the session bus. Nothing is started by this. */
BanyanPreviewClient *
banyan_preview_client_get (GDBusConnection *connection)
{
  static BanyanPreviewClient *shared;
  BanyanPreviewClient *self;

  if (shared != NULL)
    return g_object_ref (shared);
  self = g_object_new (BANYAN_TYPE_PREVIEW_CLIENT, NULL);
  g_set_weak_pointer (&shared, self);
  self->connection = g_object_ref (connection);
  self->told_id = g_dbus_connection_signal_subscribe (connection, NAME, INTERFACE, NULL, PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, client_told, self, NULL);
  self->closed_id = g_dbus_connection_signal_subscribe (connection, NAME, "org.freedesktop.DBus.Properties", "PropertiesChanged", PATH, INTERFACE,
                                                        G_DBUS_SIGNAL_FLAGS_NONE, properties_changed, self, NULL);
  self->watch_id = g_bus_watch_name_on_connection (connection, NAME, G_BUS_NAME_WATCHER_FLAGS_NONE, NULL, process_gone, self, NULL);
  return self;
}
