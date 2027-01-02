/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * The look of Banyan, in the colours of the theme by their names. Chamarel gives all of them; for any
 * other theme those it lacks are made here from the few every theme has, weaker than the theme, so that
 * one that does name them is always followed.
 */
#include "banyan-style.h"

static const char colors[] =
  "@define-color window_bg_color @theme_bg_color;"
  "@define-color window_fg_color @theme_fg_color;"
  "@define-color view_bg_color @theme_base_color;"
  "@define-color view_fg_color @theme_text_color;"
  "@define-color headerbar_bg_color @theme_bg_color;"
  "@define-color headerbar_fg_color @theme_fg_color;"
  "@define-color headerbar_backdrop_color @theme_unfocused_bg_color;"
  "@define-color headerbar_border_color @borders;"
  "@define-color sidebar_bg_color mix(@theme_bg_color, @theme_fg_color, 0.04);"
  "@define-color sidebar_backdrop_color @theme_unfocused_bg_color;"
  "@define-color accent_bg_color @theme_selected_bg_color;"
  "@define-color chamarel_hover mix(@theme_base_color, @theme_fg_color, 0.1);"
  "@define-color chamarel_line mix(@theme_base_color, @theme_fg_color, 0.16);"
  "@define-color chamarel_muted mix(@theme_fg_color, @theme_base_color, 0.3);"
  "@define-color chamarel_sel_mark mix(@theme_selected_bg_color, @theme_fg_color, 0.4);";

/* A row is as high as its cell. Its stripes go by its number: the list uses the same rows again and again,
 * so :nth-child() would change as it scrolls. */
static const char rules[] =
  "window.banyan { background: @window_bg_color; color: @window_fg_color; }"
  "bar { background: @headerbar_bg_color; color: @headerbar_fg_color; }"
  "bar > windowhandle > box { padding: 0 4px 0 8px; border-spacing: 4px; }"
  "bar .items { border-spacing: 4px; }"
  "bar .items > button, bar .items > .views > button, bar .items > menubutton > button { min-width: 16px; min-height: 16px; padding: 3px 5px;"
  " margin: 0; border: none; border-radius: 6px; background: none; box-shadow: none; font-weight: 400;"
  " color: inherit; outline-offset: -2px; }"
  "bar .items > button:hover, bar .items > .views > button:hover, bar .items > menubutton > button:hover { background: @chamarel_hover; }"
  "bar .items > button:checked, bar .items > .views > button:checked, bar .items > menubutton > button:checked"
  " { background: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
  "bar .items > button:disabled { opacity: .4; }"
  "bar .items > button > box, bar .items > .views > button > box, bar .items > menubutton > button box { border-spacing: 5px; }"
  "bar .items > .space { min-width: 12px; }"
  "bar .items > .views { background: @chamarel_hover; border-radius: 6px; margin: 0 8px 0 12px; border-spacing: 0; }"
  /* A place to take the window by, and no button of ours right beside those that close it or put it away. */
  "window.banyan:not(.preview) bar windowcontrols.end { margin-left: 28px; }"
  "window.banyan:not(.preview) bar windowcontrols.start { margin-right: 28px; }"
  "popover.options > contents > box { padding: 6px; border-spacing: 10px; }"
  "popover.options .heading { font-size: 9pt; font-weight: 600; color: @chamarel_muted; }"
  "popover.options box > box { border-spacing: 10px; }"
  "popover.options > contents > box > button { min-height: 24px; margin: -4px; padding: 0 4px; border: none; border-radius: 6px; font-weight: 400; }"
  "popover.options > contents > box > button:hover { background: @chamarel_hover; }"
  "popover.options separator { min-height: 1px; background: @chamarel_line; }"
  "popover.options .choice { background: @chamarel_hover; border-radius: 6px; border-spacing: 0; }"
  "popover.options .choice button { min-height: 22px; padding: 0 9px; border: none; border-radius: 6px;"
  " font-weight: 400; background: none; box-shadow: none; color: inherit; }"
  "popover.options .choice button:checked { background: @theme_selected_bg_color; color: @theme_selected_fg_color;"
  " font-weight: 600; }"
  "path button { min-width: 0; min-height: 22px; padding: 0 6px; border: none; border-radius: 5px; background: none;"
  " box-shadow: none; font-weight: 400; color: inherit; }"
  "path button:hover, path button:checked { background: @chamarel_hover; }"
  "path button:focus-visible { outline: 1px solid @chamarel_sel_mark; outline-offset: -1px; }"
  "path > button.last { font-weight: 600; }"
  "path > entry { min-height: 24px; padding: 0 8px; border: none; border-radius: 6px; background: @view_bg_color;"
  " color: @view_fg_color; box-shadow: inset 0 0 0 1px @headerbar_border_color; outline: none; }"
  "path > entry:focus-within { box-shadow: inset 0 0 0 2px @accent_bg_color; }"
  "path > entry.error { box-shadow: inset 0 0 0 2px @error_color; }"
  "pane > .message { padding: 6px 10px 6px 12px; border-spacing: 12px; border-top: 1px solid @chamarel_line;"
  " background: @window_bg_color; color: @window_fg_color; }"
  "pane > .message button { min-height: 26px; padding: 0 9px; border-radius: 7px; font-weight: 400; }"
  "status { background: @window_bg_color; border-top: 1px solid @chamarel_line; color: @chamarel_muted; }"
  "status > box { padding: 0 6px; border-spacing: 10px; }"
  "status box > box { border-spacing: 8px; }"
  "status button { min-width: 16px; min-height: 16px; padding: 3px 5px; margin: 0; border: none; border-radius: 6px;"
  " background: none; box-shadow: none; color: @window_fg_color; outline-offset: -2px; }"
  "status button:hover { background: @chamarel_hover; }"
  "status button:checked { background: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
  "window.banyan:backdrop bar, window.banyan:backdrop status { background: @headerbar_backdrop_color; }"
  "sidebar { background: @sidebar_bg_color; color: @window_fg_color; border-right: 1px solid @headerbar_border_color; }"
  "sidebar:drop(active) { box-shadow: none; outline: none; border-color: @headerbar_border_color; }"
  ".banyan-drag { padding: 3px 9px; border: 1px solid @chamarel_line; border-radius: 6px;"
  " background: @window_bg_color; color: @window_fg_color; }"
  "window.banyan:backdrop sidebar { background: @sidebar_backdrop_color; }"
  "sidebar > scrolledwindow > viewport > box { padding: 4px 6px 8px 6px; }"
  "place { border-radius: 6px; }"
  "place:hover { background: @chamarel_hover; }"
  "place.heading { font-size: 9pt; font-weight: 600; color: @chamarel_muted; }"
  "place.heading:hover { background: none; color: @window_fg_color; }"
  "place.top, place.top:hover { font-size: 11pt; color: @window_fg_color; }"
  "place.hint { font-size: 9pt; color: @chamarel_muted; }"
  "place.hint:hover { background: none; }"
  "place.here, place.here:hover { background: @theme_selected_bg_color; color: @theme_selected_fg_color;"
  " box-shadow: inset 3px 0 @chamarel_sel_mark; border-radius: 0 6px 6px 0; }"
  "place.drop, place.drop:hover { background: @chamarel_hover; outline: 1px solid @chamarel_sel_mark; outline-offset: -1px; }"
  "place:focus-visible { outline: 1px solid @chamarel_sel_mark; outline-offset: -1px; }"
  "popover.menu-of-row > contents { padding: 5px; }"
  "popover.menu-of-row button { min-height: 24px; padding: 0 9px; border: none; border-radius: 6px; font-weight: 400; }"
  "popover.menu-of-row checkbutton { min-height: 24px; padding: 0 9px 0 5px; border-radius: 6px; }"
  "popover.menu-of-row button:hover, popover.menu-of-row checkbutton:hover { background: @chamarel_hover; }"
  "popover.menu-of-row button > box { border-spacing: 28px; }"
  "popover.menu-of-row button .key { color: @chamarel_muted; }"
  "popover.menu-of-row separator { margin: 4px 5px; min-height: 1px; background: @chamarel_line; }"
  "preview { background: @window_bg_color; color: @window_fg_color; border-left: 1px solid @chamarel_line; }"
  "preview.over { box-shadow: -8px 0 24px alpha(black, .28); }"
  "preview > scrolledwindow > viewport > box { padding: 14px; border-spacing: 12px; }"
  "preview .name { font-size: 11pt; font-weight: 600; }"
  "preview grid { border-spacing: 10px 3px; }"
  "preview stage.sheet { background: @view_bg_color; color: @view_fg_color; border-radius: 6px; box-shadow: 0 0 0 1px @chamarel_line; }"
  "preview .acts { border-spacing: 6px; }"
  "preview .acts button { min-width: 16px; min-height: 16px; padding: 5px 9px; margin: 0; border: none; border-radius: 6px;"
  " background: @chamarel_hover; box-shadow: none; color: inherit; }"
  "preview .acts button:hover { background: @chamarel_line; }"
  "preview .acts button:disabled { opacity: .4; }"
  "preview .of { color: @chamarel_muted; }"
  /* The window itself is not seen, only a part of it (banyan-float.c). */
  /* Its own shadow is not seen either, but it leaves room around the window for that of the part. */
  "window.preview, window.preview.csd { background: none; box-shadow: 0 12px 32px 2px transparent; border: none; outline: none; margin: 0; }"
  "window.preview .seen { background: @window_bg_color; color: @window_fg_color; border-radius: 10px;"
  " box-shadow: 0 0 0 1px @headerbar_border_color, 0 12px 32px 2px rgba(0, 0, 0, .32); }"
  "window.preview.filled .seen { border-radius: 0; box-shadow: none; }"
  "window.preview .name { font-weight: 600; }"
  "window.preview bar { min-height: 36px; }"
  "window.preview bar .items { padding: 0 4px; border-spacing: 6px; }"
  "window.preview bar .items > .opener { padding: 3px 10px; background: @chamarel_hover; }"
  "window.preview bar .silent { color: @chamarel_muted; margin: 0 4px; }"
  "window.preview .told { padding: 20px 28px; border-spacing: 28px; }"
  "window.preview .told .name { font-size: 13pt; margin-bottom: 6px; }"
  "window.preview .told .of { color: @chamarel_muted; }"
  "window.preview textview, window.preview textview > text { background: @view_bg_color; color: @view_fg_color; }"
  "window.preview .more { padding: 5px 10px; border-top: 1px solid @chamarel_line; color: @chamarel_muted; }"
  "window.preview pages { background: mix(@sidebar_bg_color, black, .1); }"
  "window.preview.whole pages { background: black; }"
  "window.preview .number { margin-bottom: 16px; padding: 4px 13px; border-radius: 14px; background: rgba(0, 0, 0, .7); color: white;"
  " font-weight: 600; font-feature-settings: \"tnum\"; }"
  "window.preview.whole .seen { background: black; color: #e8ecec; }"
  "window.preview.whole .told .of, window.preview revealer > bar .silent { color: #aab5b5; }"
  "window.preview revealer > bar { background: rgba(0, 0, 0, .6); color: #f2f5f5; }"
  "window.preview revealer > bar .items > .opener, window.preview revealer > bar .items > button:hover { background: rgba(255, 255, 255, .16); }"
  "columns, files { background: @view_bg_color; color: @view_fg_color; }"
  "columns > listing { border-right: 1px solid @chamarel_line; }"
  "listing.stale { opacity: .45; }"
  "listing > .heading { min-height: 27px; padding: 0 12px; border-spacing: 6px;"
  " border-bottom: 1px solid @chamarel_line; color: @chamarel_muted; }"
  "listing > .heading label { font-size: 9pt; font-weight: 600; }"
  "listing > .heading label.count { font-weight: 400; }"
  "listing.active > .heading { color: @view_fg_color; box-shadow: inset 0 -2px @chamarel_sel_mark; }"
  "fields { min-height: 27px; border-bottom: 1px solid @chamarel_line; color: @chamarel_muted; }"
  "fields > button { min-width: 0; min-height: 0; padding: 0 10px; border: none; border-radius: 0;"
  " background: linear-gradient(@chamarel_line, @chamarel_line) 0 50% / 1px 15px no-repeat; box-shadow: none; font-size: 9pt; font-weight: 600; color: inherit; }"
  "fields > button.first { padding-left: 0; background: none; }"
  "fields > button:hover, fields > button.sorted { color: @view_fg_color; }"
  "fields > button > box { border-spacing: 4px; }"
  "fields image { -gtk-icon-size: 12px; }"
  "listing listview { background: none; padding: 4px; }"
  "listing listview > row { padding: 0 6px; margin: 0; min-height: 0; border-radius: 6px; transition: none; }"
  "listing listview > row:hover { background: @chamarel_hover; }"
  "columns.striped listview > row.odd:not(:selected):not(:hover), files.striped listview > row.odd:not(:selected):not(:hover)"
  " { background: alpha(@sidebar_bg_color, .62); }"
  "listing listview > row:selected { background: @chamarel_hover; color: @view_fg_color; }"
  "listing.active listview > row:selected { background: @theme_selected_bg_color; color: @theme_selected_fg_color;"
  " box-shadow: inset 3px 0 @chamarel_sel_mark; border-radius: 0 6px 6px 0; }"
  "listing listview > row:focus-visible { outline: none; }"
  "listing.active listview > row:focus-visible:not(:selected)"
  " { outline: 1px solid @chamarel_sel_mark; outline-offset: -1px; }"
  "files.gallery { background: @window_bg_color; color: @window_fg_color; }"
  "files.gallery > listing.strip { background: @view_bg_color; color: @view_fg_color; border-top: 1px solid @chamarel_line; }"
  "listing.strip listview { padding: 5px 8px; border-spacing: 4px; }"
  "listing.strip listview > row { padding: 0; border-radius: 7px; font-size: 9pt; }"
  "listing.strip.active listview > row:selected { box-shadow: none; border-radius: 7px; }"
  "listing gridview { background: none; padding: 6px; }"
  "listing gridview > child { padding: 0; border-radius: 7px; transition: none; font-size: 9pt; }"
  "listing gridview > child:hover { background: @chamarel_hover; }"
  "listing gridview > child:selected { background: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
  "listing gridview > child:focus-visible { outline: none; }"
  "listing gridview > child:focus-visible:not(:selected) { outline: 1px solid @chamarel_sel_mark; outline-offset: -1px; }"
  /* What the menu is about that is not selected. */
  "listing listview > row.meant, listing gridview > child.meant { box-shadow: inset 0 0 0 2px @chamarel_sel_mark; border-radius: 6px; }"
  "rename > text { min-height: 18px; padding: 2px 4px; border-radius: 5px; background: @view_bg_color; color: @view_fg_color;"
  " caret-color: @view_fg_color; box-shadow: inset 0 0 0 2px @chamarel_sel_mark; }"
  "rename > text > selection { background: @theme_selected_bg_color; color: @theme_selected_fg_color; }"
  "rename.error > text { box-shadow: inset 0 0 0 2px @error_color; }"
  "rename > label { margin: 4px 0; padding: 3px 9px; border-radius: 6px; background: @window_bg_color; color: @window_fg_color;"
  " box-shadow: 0 0 0 1px @error_color; }"
  "listing .note { padding: 0 16px; border-spacing: 10px; color: @chamarel_muted; }";

static void
add (GdkDisplay *display, const char *css, guint priority)
{
  g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();

  gtk_css_provider_load_from_string (provider, css);
  gtk_style_context_add_provider_for_display (display, GTK_STYLE_PROVIDER (provider), priority);
}

/* A colour by its name, for a widget that draws with it itself; its own when the theme lost it. */
void
banyan_style_get_color (GtkWidget *widget, const char *name, GdkRGBA *color)
{
  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  if (!gtk_style_context_lookup_color (gtk_widget_get_style_context (widget), name, color))
    gtk_widget_get_color (widget, color);
  G_GNUC_END_IGNORE_DEPRECATIONS
}

/* That which marks what is chosen. */
void
banyan_style_get_mark (GtkWidget *widget, GdkRGBA *color)
{
  banyan_style_get_color (widget, "chamarel_sel_mark", color);
}

/* Once for a display. */
void
banyan_style_add (GdkDisplay *display)
{
  add (display, colors, GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
  add (display, rules, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}
