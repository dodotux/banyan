/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Opens a file in a program: the one that is the default for its type. GtkFileLauncher leaves that to the desktop portal, which asks the user
 * for a program though there is a default; it is for the files that have none.
 *
 * The source of the result is the file. The g_debug() line is what tests read (G_MESSAGES_DEBUG=banyan); it is no interface.
 */
#include "banyan-open.h"

static void
program_started (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GTask) task = data;
  GError *error = NULL;

  if (g_app_info_launch_uris_finish (G_APP_INFO (source), result, &error))
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_error (task, error);
}

static void
open_with (GdkDisplay *display, GAppInfo *program, GTask *task)
{
  GFile *file = g_task_get_source_object (task);
  /* With it the compositor lets the window of the program have the keys. */
  g_autoptr (GdkAppLaunchContext) context = gdk_display_get_app_launch_context (display);
  g_autofree char *uri = g_file_get_uri (file), *name = g_file_get_basename (file);
  g_autoptr (GList) uris = g_list_prepend (NULL, uri);

  g_debug ("opens '%s' with '%s'", name, g_app_info_get_id (program));
  g_app_info_launch_uris_async (program, uris, G_APP_LAUNCH_CONTEXT (context), NULL, program_started, task);
}

/* It is started before this returns, so WIDGET may go then. */
void
banyan_open_with (GtkWidget *widget, GFile *file, GAppInfo *program, GAsyncReadyCallback ready, gpointer data)
{
  g_return_if_fail (GTK_IS_WIDGET (widget) && G_IS_FILE (file) && G_IS_APP_INFO (program));

  open_with (gtk_widget_get_display (widget), program, g_task_new (file, NULL, ready, data));
}

static void
launcher_done (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (GTask) task = data;
  GError *error = NULL;

  if (gtk_file_launcher_launch_finish (GTK_FILE_LAUNCHER (source), result, &error))
    g_task_return_boolean (task, TRUE);
  else
    g_task_return_error (task, error);
}

static void
default_came (GObject *source, GAsyncResult *result, gpointer data)
{
  GTask *task = data;
  g_autoptr (GAppInfo) program = g_file_query_default_handler_finish (G_FILE (source), result, NULL);
  g_autoptr (GtkFileLauncher) launcher = NULL;

  if (program != NULL)
    {
      open_with (g_task_get_task_data (task), program, task);
      return;
    }
  launcher = gtk_file_launcher_new (G_FILE (source));
  /* Without the window as its parent: GTK asks the compositor for a handle of that, and crashes when the
   * window is closed before the answer. */
  gtk_file_launcher_launch (launcher, NULL, NULL, launcher_done, task);
}

void
banyan_open_file (GtkWidget *widget, GFile *file, GAsyncReadyCallback ready, gpointer data)
{
  GTask *task;

  g_return_if_fail (GTK_IS_WIDGET (widget) && G_IS_FILE (file));

  task = g_task_new (file, NULL, ready, data);
  g_task_set_task_data (task, g_object_ref (gtk_widget_get_display (widget)), g_object_unref);
  g_file_query_default_handler_async (file, G_PRIORITY_DEFAULT, NULL, default_came, task);
}

gboolean
banyan_open_finish (GAsyncResult *result, GError **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}
