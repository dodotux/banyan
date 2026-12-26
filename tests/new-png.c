/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/* new-png FILE WIDTH HEIGHT: a PNG that can be decoded, for tests/pictures.sh. */
#include <gtk/gtk.h>

int
main (int argc, char **argv)
{
  int width = argc == 4 ? atoi (argv[2]) : 0, height = argc == 4 ? atoi (argv[3]) : 0;
  g_autoptr (GBytes) bytes = NULL;
  g_autoptr (GdkTexture) texture = NULL;
  guint8 *data;

  if (width < 1 || height < 1)
    {
      g_printerr ("new-png: usage: new-png FILE WIDTH HEIGHT\n");
      return 2;
    }
  data = g_malloc ((gsize) width * (gsize) height * 4);
  for (gsize i = 0; i < (gsize) width * (gsize) height * 4; i++)
    data[i] = i % 4 == 3 ? 255 : (guint8) (i / 64);
  bytes = g_bytes_new_take (data, (gsize) width * (gsize) height * 4);
  texture = gdk_memory_texture_new (width, height, GDK_MEMORY_R8G8B8A8, bytes, (gsize) width * 4);
  return gdk_texture_save_to_png (texture, argv[1]) ? 0 : 1;
}
