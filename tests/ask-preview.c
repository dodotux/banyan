/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Asks for the preview window as Banyan does, for tests/space.sh: a caller that stays, since the window goes with whoever asked.
 * It reads lines from its input, "show URI", "toggle URI" (which closes it when that file is shown), "prepare URI" and "close", and writes what
 * it is told: "visible yes", "visible no", "step N", "enter URI", and "refused ..." when a call failed. It ends with its input.
 *
 * Usage: ask-preview [HANDLE]   HANDLE: of the window the preview is to be over
 */
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

#define NAME "org.dodotux.Preview"
#define PATH "/org/dodotux/Preview"
#define INTERFACE "org.dodotux.Preview1"

static const char *handle = "";
static GMainLoop *loop;

static void
told (GDBusConnection *bus, const char *sender, const char *path, const char *interface, const char *signal, GVariant *parameters, gpointer data)
{
  if (strcmp (signal, "PropertiesChanged") == 0)
    {
      g_autoptr (GVariant) changed = g_variant_get_child_value (parameters, 1);
      gboolean visible;

      if (g_variant_lookup (changed, "Visible", "b", &visible))
        printf ("visible %s\n", visible ? "yes" : "no");
    }
  else if (strcmp (signal, "SelectionEvent") == 0)
    {
      guint32 direction;

      g_variant_get (parameters, "(u)", &direction);
      printf ("step %u\n", direction);
    }
  else
    {
      const char *uri;

      g_variant_get (parameters, "(&s)", &uri);
      printf ("enter %s\n", uri);
    }
}

static void
called (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) answer = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, &error);

  if (answer == NULL)
    printf ("refused %s\n", error->message);
}

static gboolean
line_came (GIOChannel *input, GIOCondition condition, gpointer data)
{
  g_autofree char *line = NULL;
  gsize end;
  const char *method = "Close", *uri;
  GVariant *parameters = NULL;

  if (g_io_channel_read_line (input, &line, NULL, &end, NULL) != G_IO_STATUS_NORMAL)
    {
      g_main_loop_quit (loop);
      return G_SOURCE_REMOVE;
    }
  line[end] = '\0';
  uri = strchr (line, ' ') != NULL ? strchr (line, ' ') + 1 : "";
  if (g_str_has_prefix (line, "show") || g_str_has_prefix (line, "toggle"))
    {
      method = "ShowFile";
      parameters = g_variant_new ("(ssbs)", uri, handle, g_str_has_prefix (line, "toggle"), "");
    }
  else if (g_str_has_prefix (line, "prepare"))
    {
      method = "Prepare";
      parameters = g_variant_new ("(s)", uri);
    }
  g_dbus_connection_call (data, NAME, PATH, INTERFACE, method, parameters, NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, called, NULL);
  return G_SOURCE_CONTINUE;
}

int
main (int argc, char **argv)
{
  g_autoptr (GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
  g_autoptr (GIOChannel) input = g_io_channel_unix_new (0);

  if (bus == NULL)
    return 2;
  if (argc > 1)
    handle = argv[1];
  setvbuf (stdout, NULL, _IOLBF, 0);
  loop = g_main_loop_new (NULL, FALSE);
  g_dbus_connection_signal_subscribe (bus, NAME, INTERFACE, NULL, PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, told, NULL, NULL);
  g_dbus_connection_signal_subscribe (bus, NAME, "org.freedesktop.DBus.Properties", "PropertiesChanged", PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE,
                                      told, NULL, NULL);
  g_io_add_watch (input, G_IO_IN | G_IO_HUP, line_came, bus);
  g_main_loop_run (loop);
  g_main_loop_unref (loop);
  return 0;
}
