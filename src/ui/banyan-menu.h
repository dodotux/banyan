/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

GtkWidget *banyan_menu_new (void);
void banyan_menu_add (GtkWidget *menu, GtkWidget *entry);
GtkWidget *banyan_menu_add_button (GtkWidget *menu, const char *text);
GtkWidget *banyan_menu_add_button_with_key (GtkWidget *menu, const char *text, const char *key);
void banyan_menu_add_line (GtkWidget *menu);
void banyan_menu_open (GtkWidget *menu, GtkWidget *over, double x, double y);

G_END_DECLS
