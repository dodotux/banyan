/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* A document with more pages than this is none. */
#define BANYAN_PROVIDER_MOST_PAGES 100000
/* What the picture of one page may take. */
#define BANYAN_PROVIDER_MOST_BYTES (64 * 1024 * 1024)

/* A page as a picture: four bytes for each pixel, as cairo and GDK have them, with a page that is all there. */
typedef struct
{
  GBytes *pixels;
  int width;
  int height;
  gsize stride;
} BanyanPage;

void banyan_page_free (BanyanPage *page);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (BanyanPage, banyan_page_free)

/* What became of a question, beside the errors of others. */
#define BANYAN_PROVIDER_ERROR (banyan_provider_error_quark ())
GQuark banyan_provider_error_quark (void);
typedef enum
{
  BANYAN_PROVIDER_ERROR_NONE,    /* nobody looks into files of that type, or there is no sandbox to do it in */
  BANYAN_PROVIDER_ERROR_REFUSED, /* the plugin says that it cannot */
  BANYAN_PROVIDER_ERROR_FELL,    /* it crashed, did not answer in time or answered nonsense; it may be asked something else */
  BANYAN_PROVIDER_ERROR_GONE,    /* it did so too often, and is not started again */
  BANYAN_PROVIDER_ERROR_PASSED,  /* nobody waits for the answer any more: banyan_provider_pass() */
} BanyanProviderError;

#define BANYAN_TYPE_PROVIDER (banyan_provider_get_type ())
G_DECLARE_FINAL_TYPE (BanyanProvider, banyan_provider, BANYAN, PROVIDER, GObject)

BanyanProvider *banyan_provider_new (GFile *file, const char *type);
void banyan_provider_close (BanyanProvider *self);

void banyan_provider_open (BanyanProvider *self, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data);
gboolean banyan_provider_open_finish (BanyanProvider *self, GAsyncResult *result, GError **error);
guint banyan_provider_get_n_pages (BanyanProvider *self);
gboolean banyan_provider_is_locked (BanyanProvider *self);
gboolean banyan_provider_get_size (BanyanProvider *self, guint page, double *width, double *height);

void banyan_provider_ask_sizes (BanyanProvider *self, guint page, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data);
gboolean banyan_provider_ask_sizes_finish (BanyanProvider *self, GAsyncResult *result, GError **error);
void banyan_provider_render (BanyanProvider *self, guint page, int width, int height, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data);
void banyan_provider_pass (BanyanProvider *self);
BanyanPage *banyan_provider_render_finish (BanyanProvider *self, GAsyncResult *result, GError **error);

G_END_DECLS
