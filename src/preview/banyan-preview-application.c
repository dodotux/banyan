/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The preview as a service of the session bus (docs/interface.md, org.dodotux.Preview1): one window, for whoever asked last. An
 * arrow in it, and Enter on a folder, are told to that one alone; when it goes the window goes too. IDLE_MSEC after the window is closed
 * the process ends.
 *
 * A file on the command line is shown as well, by the same process.
 */
#include "banyan-preview-application.h"
#include "banyan-preview-window.h"
#include "banyan-style.h"

#ifdef __GLIBC__
#include <malloc.h>
#endif

#define IDLE_MSEC 10000
#define INTERFACE "org.dodotux.Preview1"

struct _BanyanPreviewApplication
{
  GtkApplication parent_instance;

  GDBusNodeInfo *node;
  guint object_id;
  GDBusConnection *connection;
  char *path;
  char *caller;   /* its name on the bus; NULL: the file came from the command line */
  guint watch_id; /* whether the caller is still there */
  char *handle;   /* of the window the preview was put over */
  BanyanPreviewWindow *window; /* NULL: nothing is shown */
};

G_DEFINE_FINAL_TYPE (BanyanPreviewApplication, banyan_preview_application, GTK_TYPE_APPLICATION)

static void
application_say_visible (BanyanPreviewApplication *self)
{
  GVariantBuilder changed;

  if (self->connection == NULL)
    return;
  g_variant_builder_init (&changed, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add (&changed, "{sv}", "Visible", g_variant_new_boolean (self->window != NULL));
  g_dbus_connection_emit_signal (self->connection, NULL, self->path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                 g_variant_new ("(sa{sv}as)", INTERFACE, &changed, NULL), NULL);
}

static void
application_forget_caller (BanyanPreviewApplication *self)
{
  if (self->watch_id != 0)
    g_bus_unwatch_name (self->watch_id);
  self->watch_id = 0;
  g_clear_pointer (&self->caller, g_free);
}

static void
application_tell_caller (BanyanPreviewApplication *self, const char *signal, GVariant *parameters)
{
  g_autoptr (GVariant) what = g_variant_ref_sink (parameters);

  if (self->caller != NULL)
    g_dbus_connection_emit_signal (self->connection, self->caller, self->path, INTERFACE, signal, what, NULL);
}

static void
window_step (BanyanPreviewApplication *self, GtkDirectionType direction)
{
  application_tell_caller (self, "SelectionEvent", g_variant_new ("(u)", (guint32) direction));
}

static void
window_enter (BanyanPreviewApplication *self)
{
  g_autofree char *uri = g_file_get_uri (banyan_preview_window_get_file (self->window));

  application_tell_caller (self, "NavigateTo", g_variant_new ("(s)", uri));
}

static void
window_gone (BanyanPreviewApplication *self)
{
  self->window = NULL;
  application_forget_caller (self);
  application_say_visible (self);
#ifdef __GLIBC__
  malloc_trim (0);
#endif
}

static void
application_close (BanyanPreviewApplication *self)
{
  if (self->window != NULL)
    gtk_window_close (GTK_WINDOW (self->window));
}

static void
caller_gone (GDBusConnection *connection, const char *name, gpointer data)
{
  application_close (data);
}

/* The preview is over a window, and HANDLE is of another one. The compositor puts it over a window, and on the screen of that, when it comes:
 * for another one it has to come anew. */
static gboolean
application_is_elsewhere (BanyanPreviewApplication *self, const char *handle)
{
  return self->window != NULL && *handle != '\0' && g_strcmp0 (handle, self->handle) != 0;
}

/* CALLER: its name on the bus; HANDLE: of its window; TOKEN: with which the compositor lets this one have the keys. */
static void
application_show (BanyanPreviewApplication *self, GFile *file, const char *caller, const char *handle, const char *token)
{
  if (application_is_elsewhere (self, handle))
    {
      g_debug ("another window asks");
      gtk_window_destroy (GTK_WINDOW (self->window));
    }
  if (g_strcmp0 (caller, self->caller) != 0)
    {
      application_forget_caller (self);
      self->caller = g_strdup (caller);
      if (caller != NULL)
        self->watch_id = g_bus_watch_name_on_connection (self->connection, caller, G_BUS_NAME_WATCHER_FLAGS_NONE, NULL, caller_gone, self, NULL);
    }
  if (self->window == NULL)
    {
      self->window = banyan_preview_window_new (GTK_APPLICATION (self));
      g_signal_connect_object (self->window, "step", G_CALLBACK (window_step), self, G_CONNECT_SWAPPED);
      g_signal_connect_object (self->window, "enter", G_CALLBACK (window_enter), self, G_CONNECT_SWAPPED);
      g_signal_connect_object (self->window, "destroy", G_CALLBACK (window_gone), self, G_CONNECT_SWAPPED);
      if (*handle != '\0')
        banyan_preview_window_set_parent_handle (self->window, handle);
      g_free (self->handle);
      self->handle = g_strdup (handle);
      application_say_visible (self);
    }
  if (*token != '\0')
    gtk_window_set_startup_id (GTK_WINDOW (self->window), token);
  banyan_preview_window_show (self->window, file);
}

static void
method_called (GDBusConnection *connection, const char *sender, const char *path, const char *interface, const char *method,
               GVariant *parameters, GDBusMethodInvocation *invocation, gpointer data)
{
  BanyanPreviewApplication *self = data;

  if (g_str_equal (method, "ShowFile"))
    {
      const char *uri, *handle, *token;
      gboolean close;
      g_autoptr (GFile) file = NULL;

      g_variant_get (parameters, "(&s&sb&s)", &uri, &handle, &close, &token);
      file = g_file_new_for_uri (uri);
      if (close && self->window != NULL && g_file_equal (file, banyan_preview_window_get_file (self->window))
          && !application_is_elsewhere (self, handle))
        application_close (self);
      else
        application_show (self, file, sender, handle, token);
    }
  else if (g_str_equal (method, "Prepare"))
    {
      const char *uri;
      g_autoptr (GFile) file = NULL;

      g_variant_get (parameters, "(&s)", &uri);
      file = *uri != '\0' ? g_file_new_for_uri (uri) : NULL;
      if (self->window != NULL)
        banyan_preview_window_prepare (self->window, file);
    }
  else
    application_close (self);
  g_dbus_method_invocation_return_value (invocation, NULL);
}

/* The one property there is. */
static GVariant *
property_asked (GDBusConnection *connection, const char *sender, const char *path, const char *interface, const char *property,
                GError **error, gpointer data)
{
  return g_variant_new_boolean (BANYAN_PREVIEW_APPLICATION (data)->window != NULL);
}

static gboolean
banyan_preview_application_dbus_register (GApplication *application, GDBusConnection *connection, const char *path, GError **error)
{
  static const GDBusInterfaceVTable functions = { method_called, property_asked, NULL, { NULL } };
  BanyanPreviewApplication *self = BANYAN_PREVIEW_APPLICATION (application);

  if (!G_APPLICATION_CLASS (banyan_preview_application_parent_class)->dbus_register (application, connection, path, error))
    return FALSE;
  self->connection = g_object_ref (connection);
  self->path = g_strdup (path);
  self->object_id = g_dbus_connection_register_object (connection, path, g_dbus_node_info_lookup_interface (self->node, INTERFACE),
                                                       &functions, self, NULL, error);
  return self->object_id != 0;
}

static void
banyan_preview_application_dbus_unregister (GApplication *application, GDBusConnection *connection, const char *path)
{
  BanyanPreviewApplication *self = BANYAN_PREVIEW_APPLICATION (application);

  if (self->object_id != 0)
    g_dbus_connection_unregister_object (connection, self->object_id);
  self->object_id = 0;
  G_APPLICATION_CLASS (banyan_preview_application_parent_class)->dbus_unregister (application, connection, path);
}

static void
banyan_preview_application_startup (GApplication *application)
{
  G_APPLICATION_CLASS (banyan_preview_application_parent_class)->startup (application);
  g_application_set_inactivity_timeout (application, IDLE_MSEC);
  banyan_style_add (gdk_display_get_default ());
}

/* Nothing was named to be shown. */
static void
banyan_preview_application_activate (GApplication *application)
{
}

static void
banyan_preview_application_open (GApplication *application, GFile **files, int n_files, const char *hint)
{
  application_show (BANYAN_PREVIEW_APPLICATION (application), files[0], NULL, "", "");
}

static void
banyan_preview_application_dispose (GObject *object)
{
  BanyanPreviewApplication *self = BANYAN_PREVIEW_APPLICATION (object);

  application_forget_caller (self);
  g_clear_object (&self->connection);
  g_clear_pointer (&self->path, g_free);
  g_clear_pointer (&self->handle, g_free);
  g_clear_pointer (&self->node, g_dbus_node_info_unref);
  G_OBJECT_CLASS (banyan_preview_application_parent_class)->dispose (object);
}

static void
banyan_preview_application_class_init (BanyanPreviewApplicationClass *klass)
{
  GApplicationClass *app_class = G_APPLICATION_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = banyan_preview_application_dispose;
  app_class->dbus_register = banyan_preview_application_dbus_register;
  app_class->dbus_unregister = banyan_preview_application_dbus_unregister;
  app_class->startup = banyan_preview_application_startup;
  app_class->activate = banyan_preview_application_activate;
  app_class->open = banyan_preview_application_open;
}

static void
banyan_preview_application_init (BanyanPreviewApplication *self)
{
  g_autoptr (GBytes) xml = g_resources_lookup_data ("/org/dodotux/Preview/org.dodotux.Preview1.xml", G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);

  self->node = g_dbus_node_info_new_for_xml (g_bytes_get_data (xml, NULL), NULL);
}

BanyanPreviewApplication *
banyan_preview_application_new (void)
{
  return g_object_new (BANYAN_TYPE_PREVIEW_APPLICATION, "application-id", "org.dodotux.Preview", "flags", G_APPLICATION_HANDLES_OPEN, NULL);
}
