/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A preview plugin that does what the first word in its file says, for tests/test-provider.c: "good" has three pages, and every other word is a
 * way to go wrong. What it is asked for goes to the file named by $PLUGIN_LOG, if there is one: "start PID", "child PID", "page N".
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include <gio/gio.h>
#include <gio/gunixfdlist.h>

static char does[64];
static const char *path;
static GDBusConnection *channel;

static void
say (const char *what, int number)
{
  const char *log = getenv ("PLUGIN_LOG");
  int fd = log != NULL ? open (log, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600) : -1;

  if (fd < 0)
    return;
  dprintf (fd, "%s %d\n", what, number);
  close (fd);
}

static gboolean
is (const char *word)
{
  return strcmp (does, word) == 0;
}

static void
hang (void)
{
  for (;;)
    pause ();
}

/* Calls that nobody has asked for, and that want to be answered. */
static gpointer
be_loud (gpointer data)
{
  for (;;)
    {
      g_autoptr (GDBusMessage) call = g_dbus_message_new_method_call (NULL, "/", "org.example.Loud", "Hear");

      if (!g_dbus_connection_send_message (channel, call, G_DBUS_SEND_MESSAGE_FLAGS_NONE, NULL, NULL))
        return NULL;
      usleep (1000);
    }
}

/* So many MiB in memory that is no memory of its own. */
static void
hoard (int most)
{
  static char block[1 << 20];
  int fd = -1;

  memset (block, 1, sizeof block);
  for (int i = 0; i < most; i++)
    {
      if (i % 256 == 0)
        fd = memfd_create ("hoard", MFD_CLOEXEC);
      if (write (fd, block, sizeof block) != sizeof block)
        abort ();
    }
}

/* What a program that has got out of hand would try: a bit for each that it can do. In a sandbox it can do nothing of it. */
static guint
break_out (void)
{
  const char *home = "/home", *config = "/etc/passwd";
  struct sockaddr_in there = { .sin_family = AF_INET, .sin_port = htons (9) };
  char itself[64];
  guint can = 0;
  int fd, net;

  if ((fd = open (path, O_RDWR)) >= 0)
    can |= 1;
  fd = open (path, O_RDONLY);
  snprintf (itself, sizeof itself, "/proc/self/fd/%d", fd);
  if (open (itself, O_RDWR) >= 0)
    can |= 2;
  if (access (home, F_OK) == 0 || access (config, F_OK) == 0)
    can |= 4;
  inet_pton (AF_INET, "192.0.2.1", &there.sin_addr);
  net = socket (AF_INET, SOCK_DGRAM, 0);
  if (net >= 0 && connect (net, (struct sockaddr *) &there, sizeof there) == 0)
    can |= 8;
  if (open ("/usr/banyan-was-here", O_WRONLY | O_CREAT, 0600) >= 0 || open ("/banyan-was-here", O_WRONLY | O_CREAT, 0600) >= 0)
    can |= 16;
  if (access ("/run/user", F_OK) == 0 || access ("/run/dbus", F_OK) == 0)
    can |= 32;
  return can;
}

static void
answer_open (GDBusMethodInvocation *invocation)
{
  GVariantBuilder info;
  guint32 n = 3;

  if (is ("crash-open"))
    abort ();
  if (is ("silent-open"))
    hang ();
  if (is ("refuse-open"))
    {
      g_dbus_method_invocation_return_error_literal (invocation, G_IO_ERROR, G_IO_ERROR_FAILED, "not today");
      return;
    }
  if (is ("no-pages") || is ("locked"))
    n = 0;
  if (is ("many-pages"))
    n = 4000000000U;
  if (is ("long") || is ("long-crash") || is ("long-silent") || is ("cover"))
    n = 600;
  if (is ("crash-first"))
    n = 5;
  if (is ("low"))
    n = 4;
  if (is ("roll"))
    n = 1;
  if (is ("hoard"))
    hoard (1500);
  if (is ("changes"))
    n = 10 + (guint32) getpid () % 50000;
  if (is ("break-out"))
    n = 1 + break_out ();
  g_variant_builder_init (&info, G_VARIANT_TYPE_VARDICT);
  if (is ("locked") || is ("locked-pages"))
    g_variant_builder_add (&info, "{sv}", "locked", g_variant_new_boolean (TRUE));
  g_dbus_method_invocation_return_value (invocation, g_variant_new ("(ua{sv})", n, &info));
}

static void
answer_sizes (GVariant *parameters, GDBusMethodInvocation *invocation)
{
  guint32 first, count, all = g_str_has_prefix (does, "long") || is ("cover") ? 600 : is ("crash-first") ? 5 : is ("low") ? 4 : is ("roll") ? 1 : 3;
  GVariantBuilder sizes;

  g_variant_get (parameters, "(uu)", &first, &count);
  say ("sizes", (int) first);
  if (is ("slow-sizes"))
    usleep (400000);
  g_variant_builder_init (&sizes, G_VARIANT_TYPE ("a(dd)"));
  for (guint32 i = first; i < all && i < first + count && !(is ("few-sizes") && i == 2); i++)
    {
      double width = 200 + i, height = 300;

      if (is ("cover"))
        width = i == 0 ? 400 : 200;
      if (is ("low"))
        width = 3000;
      if (is ("roll"))
        height = 2000;
      if (i == 1 && is ("nan"))
        width = NAN;
      if (i == 1 && is ("no-width"))
        width = 0;
      if (i == 1 && is ("endless"))
        height = INFINITY;
      if (i == 1 && is ("thread"))
        height = 1e300;
      g_variant_builder_add (&sizes, "(dd)", width, height);
    }
  if (is ("more-sizes"))
    g_variant_builder_add (&sizes, "(dd)", 1.0, 1.0);
  g_dbus_method_invocation_return_value (invocation, g_variant_new ("(a(dd))", &sizes));
}

static void
answer_page (GVariant *parameters, GDBusMethodInvocation *invocation)
{
  int seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL;
  g_autoptr (GUnixFDList) fds = NULL;
  guint32 page, width, height, stride;
  g_autofree guint32 *row = NULL;
  gsize bytes;
  int fd, at = 0;

  g_variant_get (parameters, "(uuu)", &page, &width, &height);
  say ("page", (int) page);
  if (page == 1 && (is ("crash-page") || is ("changes") || is ("long-crash")))
    abort ();
  if (page == 0 && is ("crash-first"))
    abort ();
  if (page == 1 && (is ("silent-page") || is ("long-silent")))
    hang ();
  if (page == 1 && is ("refuse-page"))
    {
      g_dbus_method_invocation_return_error_literal (invocation, G_IO_ERROR, G_IO_ERROR_FAILED, "not this one");
      return;
    }
  if (is ("slow"))
    usleep (200000);
  if (is ("brief"))
    usleep (60000);
  /* Larger than it was asked for, and all there. */
  width += is ("wide");
  height += is ("high");
  stride = 4 * width;
  if (is ("long-rows"))
    stride += 128;
  row = g_new0 (guint32, stride / 4);
  for (guint32 x = 0; x < width; x++)
    row[x] = 0xff000000 | page << 16 | 0x1234;
  fd = memfd_create ("page", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  bytes = (gsize) stride * height;
  for (guint32 y = 0; y < height; y++)
    if (write (fd, row, stride) != (ssize_t) stride)
      abort ();
  if (is ("short"))
    bytes -= 1;
  if (is ("more-memory"))
    bytes += 1 << 20;
  if (ftruncate (fd, (off_t) bytes) != 0)
    abort ();
  if (is ("unsealed"))
    seals = 0;
  if (is ("may-shrink"))
    seals = F_SEAL_GROW | F_SEAL_WRITE;
  if (is ("may-write"))
    seals = F_SEAL_SHRINK | F_SEAL_GROW;
  fcntl (fd, F_ADD_SEALS, seals);
  if (is ("pipe"))
    {
      int ends[2];

      if (pipe (ends) != 0)
        abort ();
      fd = ends[0];
    }
  /* One that is large enough, and may be written to by others. */
  if (is ("file"))
    fd = open ("/usr/bin/env", O_RDONLY);
  if (is ("empty"))
    width = 0, stride = 64;
  if (is ("short-rows"))
    stride -= 4;
  if (is ("odd-rows"))
    stride += 1, height -= 1;
  /* So many that 32 bits of the product are what is there. */
  if (is ("wild-rows"))
    stride = 0x80000000U + stride, height = 2;
  fds = g_unix_fd_list_new_from_array (&fd, 1);
  if (is ("no-page"))
    at = 7;
  if (is ("less-page"))
    at = -1;
  if (is ("twice"))
    {
      g_autoptr (GDBusMessage) reply = g_dbus_message_new_method_reply (g_dbus_method_invocation_get_message (invocation));

      g_dbus_message_set_body (reply, g_variant_new ("(huuu)", at, width, height, stride));
      g_dbus_message_set_unix_fd_list (reply, fds);
      g_dbus_connection_send_message (channel, reply, G_DBUS_SEND_MESSAGE_FLAGS_NONE, NULL, NULL);
    }
  g_dbus_method_invocation_return_value_with_unix_fd_list (invocation, g_variant_new ("(huuu)", at, width, height, stride), fds);
  if (is ("loud"))
    g_thread_unref (g_thread_new ("loud", be_loud, NULL));
}

static void
method_called (GDBusConnection *connection, const char *sender, const char *object, const char *interface, const char *method,
               GVariant *parameters, GDBusMethodInvocation *invocation, gpointer data)
{
  if (g_str_equal (method, "Open"))
    answer_open (invocation);
  else if (g_str_equal (method, "Sizes"))
    answer_sizes (parameters, invocation);
  else
    answer_page (parameters, invocation);
}

int
main (int argc, char **argv)
{
  static const GDBusInterfaceVTable functions = { method_called, NULL, NULL, { NULL } };
  g_autoptr (GBytes) xml = g_resources_lookup_data ("/org/dodotux/PreviewProvider/org.dodotux.PreviewProvider1.xml", G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);
  g_autoptr (GDBusNodeInfo) node = g_dbus_node_info_new_for_xml (g_bytes_get_data (xml, NULL), NULL);
  g_autoptr (GSocket) socket = NULL;
  g_autoptr (GSocketConnection) stream = NULL;
  g_autoptr (GDBusConnection) connection = NULL;
  g_autoptr (GMainLoop) loop = g_main_loop_new (NULL, FALSE);
  FILE *file;

  path = argv[1];
  file = argc == 2 ? fopen (path, "r") : NULL;
  if (file == NULL || fscanf (file, "%63s", does) != 1)
    return 2;
  fclose (file);
  say ("start", getpid ());
  if (is ("exit"))
    return 1;
  if (is ("silent"))
    hang ();
  if (is ("noise"))
    {
      while (write (3, "\0NOISE NOISE NOISE\r\n", 21) > 0)
        usleep (1000);
      hang ();
    }
  if (is ("child"))
    {
      pid_t child = fork ();

      if (child == 0)
        hang ();
      say ("child", child);
    }
  socket = g_socket_new_from_fd (3, NULL);
  if (socket == NULL)
    return 2;
  stream = g_socket_connection_factory_create_connection (socket);
  connection = g_dbus_connection_new_sync (G_IO_STREAM (stream), NULL,
                                           G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_DELAY_MESSAGE_PROCESSING, NULL,
                                           NULL, NULL);
  if (connection == NULL)
    return 2;
  channel = connection;
  g_signal_connect_swapped (connection, "closed", G_CALLBACK (g_main_loop_quit), loop);
  g_dbus_connection_register_object (connection, "/org/dodotux/PreviewProvider", node->interfaces[0], &functions, NULL, NULL, NULL);
  g_dbus_connection_start_message_processing (connection);
  g_main_loop_run (loop);
  return 0;
}
