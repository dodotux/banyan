/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-side-drop.h"

G_BEGIN_DECLS

/* What is dragged from a column to the sidebar, or within it. No other program is offered it: that is not a
 * way to copy files. */
typedef struct
{
  BanyanDragKind kind;
  BanyanSection section; /* of a row or a heading of the sidebar */
  char *id;              /* of a row there; NULL: a folder from a column, or a heading */
  GFile *file;           /* NULL: a disk that is not connected, or a heading */
} BanyanDrag;

#define BANYAN_TYPE_DRAG (banyan_drag_get_type ())
GType banyan_drag_get_type (void);

GdkContentProvider *banyan_drag_provider (BanyanDragKind kind, BanyanSection section, const char *id, GFile *file);

typedef GdkContentProvider *(*BanyanDragFunc) (GtkDragSource *source, double x, double y, gpointer data);
void banyan_drag_add_source (GtkWidget *widget, BanyanDragFunc prepare);
void banyan_drag_set_name (GtkDragSource *source, const char *name, GIcon *icon);

G_END_DECLS
