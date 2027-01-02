/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-disks.h"
#include "banyan-listing.h"
#include "banyan-place.h"

G_BEGIN_DECLS

/* A way to look at folders: the columns, the list, the icons. */
#define BANYAN_TYPE_VIEW (banyan_view_get_type ())
G_DECLARE_INTERFACE (BanyanView, banyan_view, BANYAN, VIEW, GtkWidget)

struct _BanyanViewInterface
{
  GTypeInterface parent_iface;

  void (*open) (BanyanView *self, const BanyanPlace *place);
  BanyanPlace *(*get_place) (BanyanView *self);
  GFile *(*get_root) (BanyanView *self);
  GFile *(*get_dir) (BanyanView *self);
  GtkSelectionModel *(*get_selection) (BanyanView *self);
  void (*take_focus) (BanyanView *self);
  void (*slide) (BanyanView *self, int from, int to, double done);
  void (*hold) (BanyanView *self, int width, int x);
  void (*disk) (BanyanView *self, GFile *root, const char *gone);
  void (*retitle) (BanyanView *self);
  void (*refresh) (BanyanView *self);
  void (*step) (BanyanView *self, GtkDirectionType direction);
  void (*enter) (BanyanView *self);
  BanyanListing *(*find_listing) (BanyanView *self, GFile *dir);
};

void banyan_view_open (BanyanView *self, const BanyanPlace *place);
BanyanPlace *banyan_view_get_place (BanyanView *self);
GFile *banyan_view_get_root (BanyanView *self);
GFile *banyan_view_get_dir (BanyanView *self);
GtkSelectionModel *banyan_view_get_selection (BanyanView *self);
void banyan_view_take_focus (BanyanView *self);
void banyan_view_slide (BanyanView *self, int from, int to, double done);
void banyan_view_hold (BanyanView *self, int width, int x);
void banyan_view_disk (BanyanView *self, GFile *root, const char *gone);
void banyan_view_retitle (BanyanView *self);
void banyan_view_refresh (BanyanView *self);
void banyan_view_step (BanyanView *self, GtkDirectionType direction);
void banyan_view_enter (BanyanView *self);
BanyanListing *banyan_view_find_listing (BanyanView *self, GFile *dir);

/* For the views. */
void banyan_view_changed (BanyanView *self, BanyanChange how);
void banyan_view_leaving (BanyanView *self);
void banyan_view_moved (BanyanView *self, GFile *from, GFile *to);
void banyan_view_activate (BanyanView *self, GFile *file);
void banyan_view_preview (BanyanView *self);
void banyan_view_menu (BanyanView *self, BanyanListing *listing, BanyanFile *file, double x, double y);
gboolean banyan_view_take_key (BanyanView *self, GtkEventController *controller, guint keyval, GdkModifierType state);

const char *banyan_view_kind_name (BanyanViewKind kind);
BanyanViewKind banyan_view_kind_from_name (const char *name);
GSettings *banyan_view_settings_new (const char *view);
void banyan_dir_title_use (BanyanDisks *disks);
char *banyan_dir_title (GFile *dir);

G_END_DECLS
