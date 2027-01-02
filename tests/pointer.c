/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A mouse that can hold its button and has a wheel, for the tests that drag something (wlrctl clicks and no more). By
 * zwlr_virtual_pointer_v1, of which only what is used here is described.
 *
 * Usage: pointer WIDTH HEIGHT STEP...   WIDTH, HEIGHT: of the screen
 *        STEP: to X Y | down | up | menu (a click of the right button) | wheel CLICKS (less than 0: up) | wait MSEC; between two "to" it goes little by little, as a hand does
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <wayland-client.h>

#define LEFT 0x110
#define RIGHT 0x111

static const struct wl_interface pointer_interface;
static const struct wl_interface *types[] = { NULL, NULL, NULL, NULL, NULL, &wl_seat_interface, &pointer_interface };
static const struct wl_message pointer_requests[] = {
  { "motion", "uff", types }, { "motion_absolute", "uuuuu", types }, { "button", "uuu", types }, { "axis", "uuf", types },
  { "frame", "", types }, { "axis_source", "u", types }, { "axis_stop", "uu", types }, { "axis_discrete", "uufi", types },
};
static const struct wl_interface pointer_interface = { "zwlr_virtual_pointer_v1", 1, 8, pointer_requests, 0, NULL };
static const struct wl_message manager_requests[] = { { "create_virtual_pointer", "?on", types + 5 } };
static const struct wl_interface manager_interface = { "zwlr_virtual_pointer_manager_v1", 1, 1, manager_requests, 0, NULL };

static struct wl_display *display;
static struct wl_proxy *manager, *pointer;
static struct wl_seat *seat;
static unsigned int width, height;

static void
announced (void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
  if (strcmp (interface, manager_interface.name) == 0)
    manager = wl_registry_bind (registry, name, &manager_interface, 1);
  else if (strcmp (interface, wl_seat_interface.name) == 0)
    seat = wl_registry_bind (registry, name, &wl_seat_interface, 1);
}

static void
withdrawn (void *data, struct wl_registry *registry, uint32_t name)
{
}

static uint32_t
now (void)
{
  struct timespec t;

  clock_gettime (CLOCK_MONOTONIC, &t);
  return (uint32_t) (t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static void
done (void)
{
  wl_proxy_marshal_flags (pointer, 4, NULL, 1, 0);
  wl_display_roundtrip (display);
  usleep (15000);
}

static void
go (int x, int y)
{
  wl_proxy_marshal_flags (pointer, 1, NULL, 1, 0, now (), (uint32_t) x, (uint32_t) y, width, height);
  done ();
}

static void
press (uint32_t button, uint32_t state)
{
  wl_proxy_marshal_flags (pointer, 2, NULL, 1, 0, now (), button, state);
  done ();
}

/* Turned by one click, 15 degrees as most do. */
static void
turn (int by)
{
  wl_proxy_marshal_flags (pointer, 5, NULL, 1, 0, 0);
  wl_proxy_marshal_flags (pointer, 7, NULL, 1, 0, now (), 0, wl_fixed_from_int (15 * by), by);
  done ();
}

int
main (int argc, char **argv)
{
  static const struct wl_registry_listener listener = { announced, withdrawn };
  struct wl_registry *registry;
  int x = -1, y = -1;

  display = wl_display_connect (NULL);
  if (argc < 3 || display == NULL)
    return 2;
  width = (unsigned int) atoi (argv[1]);
  height = (unsigned int) atoi (argv[2]);
  registry = wl_display_get_registry (display);
  wl_registry_add_listener (registry, &listener, NULL);
  wl_display_roundtrip (display);
  if (manager == NULL)
    {
      fprintf (stderr, "pointer: the compositor has no virtual pointers\n");
      return 2;
    }
  pointer = wl_proxy_marshal_flags (manager, 0, &pointer_interface, 1, 0, seat, NULL);
  wl_display_roundtrip (display);
  usleep (80000);
  for (int i = 3; i < argc; i++)
    if (strcmp (argv[i], "down") == 0)
      press (LEFT, 1);
    else if (strcmp (argv[i], "up") == 0)
      press (LEFT, 0);
    else if (strcmp (argv[i], "menu") == 0)
      {
        press (RIGHT, 1);
        press (RIGHT, 0);
      }
    else if (strcmp (argv[i], "wheel") == 0 && i + 1 < argc)
      for (int by = atoi (argv[++i]); by != 0; by += by < 0 ? 1 : -1)
        turn (by < 0 ? -1 : 1);
    else if (strcmp (argv[i], "wait") == 0 && i + 1 < argc)
      usleep ((useconds_t) atoi (argv[++i]) * 1000);
    else if (strcmp (argv[i], "to") == 0 && i + 2 < argc)
      {
        int to_x = atoi (argv[i + 1]), to_y = atoi (argv[i + 2]);

        for (int k = x < 0 ? 8 : 1; k <= 8; k++)
          go (x < 0 ? to_x : x + (to_x - x) * k / 8, y < 0 ? to_y : y + (to_y - y) * k / 8);
        x = to_x;
        y = to_y;
        i += 2;
      }
    else
      return 2;
  usleep (80000);
  return 0;
}
