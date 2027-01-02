/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

#include "banyan-folder.h"
#include "banyan-look.h"
#include "banyan-state.h"

G_BEGIN_DECLS

#define BANYAN_TYPE_LISTING (banyan_listing_get_type ())
G_DECLARE_FINAL_TYPE (BanyanListing, banyan_listing, BANYAN, LISTING, GtkWidget)

GtkWidget *banyan_listing_new (GFile *dir, BanyanLookKind kind, GSettings *settings, GSettings *view_settings,
                               BanyanState *state);

/* FILE of SELF is to be called NAME: banyan_listing_name_given() is the answer. */
typedef void (*BanyanNameFunc) (BanyanListing *self, GFile *file, const char *name, gpointer data);

GFile *banyan_listing_get_dir (BanyanListing *self);
void banyan_listing_update_title (BanyanListing *self);
void banyan_listing_set_room (BanyanListing *self, int width);
void banyan_listing_look_again (BanyanListing *self, const char *name);
void banyan_listing_move (BanyanListing *self, GFile *dir);
gboolean banyan_listing_is_ready (BanyanListing *self);
gboolean banyan_listing_is_settled (BanyanListing *self);
gboolean banyan_listing_is_gone (BanyanListing *self);
gboolean banyan_listing_is_disk_gone (BanyanListing *self);
void banyan_listing_set_disk_gone (BanyanListing *self, const char *name);
gboolean banyan_listing_failed (BanyanListing *self);
gboolean banyan_listing_lists (BanyanListing *self, const char *name);
void banyan_listing_await_instead (BanyanListing *self, const char *old_name, const char *new_name);

GtkSelectionModel *banyan_listing_get_selection (BanyanListing *self);
BanyanFile *banyan_listing_get_selected (BanyanListing *self);
char *banyan_listing_dup_selected_name (BanyanListing *self);
void banyan_listing_select (BanyanListing *self, const char *name);
void banyan_listing_expect (BanyanListing *self, const char *name);
void banyan_listing_unselect (BanyanListing *self);
GPtrArray *banyan_listing_dup_meant (BanyanListing *self, BanyanFile *file);
gboolean banyan_listing_has_selected (BanyanListing *self, BanyanFile *file);
char *banyan_listing_dup_name_beside (BanyanListing *self, GPtrArray *files);
void banyan_listing_mark (BanyanListing *self, BanyanFile *file);
void banyan_listing_rename (BanyanListing *self, BanyanFile *file, BanyanNameFunc func, gpointer data);
gboolean banyan_listing_name_given (BanyanListing *self, const char *name, const char *problem);
gboolean banyan_listing_shows_note (BanyanListing *self);
void banyan_listing_bring_to_middle (BanyanListing *self, gboolean at_once);
void banyan_listing_step (BanyanListing *self, int by);
int banyan_listing_get_in_a_row (BanyanListing *self);
gboolean banyan_listing_select_one (BanyanListing *self, gboolean first);
gboolean banyan_listing_await_end (BanyanListing *self, gboolean last);
gboolean banyan_listing_type (BanyanListing *self, guint keyval);
void banyan_listing_end_name (BanyanListing *self);
double banyan_listing_get_offset (BanyanListing *self);
void banyan_listing_set_offset (BanyanListing *self, double offset);
void banyan_listing_take_focus (BanyanListing *self, gboolean select_first);
void banyan_listing_take_focus_back (BanyanListing *self);

G_END_DECLS
