/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef enum
{
  BANYAN_ITEM_BUTTON,
  BANYAN_ITEM_TOGGLE, /* its action has a state, on or off */
  BANYAN_ITEM_PATH,
  BANYAN_ITEM_VIEWS,   /* a button for each view: banyan_items_get_view() */
  BANYAN_ITEM_OPTIONS, /* opens the view options */
  BANYAN_ITEM_SPACE,
  BANYAN_ITEM_FLEXIBLE_SPACE, /* takes the room that is left */
} BanyanItemKind;

/* One thing the window can do or show, under the name `toolbar-items` gives it. */
typedef struct
{
  const char *name;
  BanyanItemKind kind;
  const char *action; /* of the window; NULL: none */
  const char *accel;  /* the key of that action; NULL: none */
  const char *icon;
  const char *label;   /* where the toolbar shows text */
  const char *tooltip; /* what it does; the key is added to it */
  const char *key;     /* one the views see to, and not the window: banyan_view_take_key(); NULL: none */
} BanyanItem;

const BanyanItem *banyan_items_find (const char *name);
const BanyanItem *banyan_items_get_view (guint i);
char *banyan_items_dup_tooltip (const BanyanItem *item);
void banyan_items_dress (const BanyanItem *item, GtkWidget *button);
void banyan_items_add_accels (GtkApplication *application);

G_END_DECLS
