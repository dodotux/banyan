/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

typedef enum
{
  BANYAN_KIND_FILE,
  BANYAN_KIND_FOLDER,
  BANYAN_KIND_LINK, /* a symbolic link whose target is not known yet */
  BANYAN_KIND_LINK_FILE,
  BANYAN_KIND_LINK_FOLDER,
  BANYAN_KIND_LINK_BROKEN,
  BANYAN_KIND_OTHER, /* a device, a socket, a pipe */
} BanyanKind;

/* Which state of a file something was made of. A file may be replaced by another one of the same moment, as those of an
 * archive are: so the time is never compared without the size. */
typedef struct
{
  gint64 modified; /* microseconds since the epoch; less than 0: not known */
  gint64 bytes;
} BanyanStamp;

static inline gboolean
banyan_stamp_equal (BanyanStamp a, BanyanStamp b)
{
  return a.modified == b.modified && a.bytes == b.bytes;
}

/* What an order compares, beside the name. */
typedef struct
{
  const char *type; /* interned; NULL: not read */
  gint64 size;
  gint64 modified; /* microseconds since the epoch */
  BanyanKind kind;
} BanyanFacts;

/* What is read of a file only while a row on the screen shows it. A link is what it leads to. */
typedef struct
{
  GIcon *icon;
  const char *type; /* in words, "PNG image"; interned; NULL: not known */
  gint64 size;
  gint64 modified; /* microseconds since the epoch */
} BanyanDetails;

static inline BanyanStamp
banyan_details_get_stamp (const BanyanDetails *details)
{
  return (BanyanStamp) { details->modified, details->size };
}

#define BANYAN_TYPE_FILE (banyan_file_get_type ())
G_DECLARE_FINAL_TYPE (BanyanFile, banyan_file, BANYAN, FILE, GObject)

BanyanFile *banyan_file_new (const char *name, const BanyanFacts *facts);

const char *banyan_file_get_name (BanyanFile *self);
char *banyan_file_dup_display_name (BanyanFile *self);
BanyanKind banyan_file_get_kind (BanyanFile *self);
const BanyanFacts *banyan_file_get_facts (BanyanFile *self);
gboolean banyan_file_is_folder (BanyanFile *self);
gboolean banyan_file_is_hidden (BanyanFile *self);
GIcon *banyan_file_dup_icon (BanyanFile *self);
gboolean banyan_file_has_details (BanyanFile *self);
const BanyanDetails *banyan_file_get_details (BanyanFile *self);

gboolean banyan_kind_is_folder (BanyanKind kind);
gboolean banyan_kind_is_link (BanyanKind kind);
gboolean banyan_name_is_hidden (const char *name);
const char *banyan_type_of_name (const char *name, BanyanKind kind);

/* For BanyanFolder, which owns the records: no one else changes them. */
void banyan_file_set_name (BanyanFile *self, const char *name);
void banyan_file_set_facts (BanyanFile *self, const BanyanFacts *facts);
void banyan_file_take_details (BanyanFile *self, BanyanDetails *details);
void banyan_file_changed (BanyanFile *self);
guint banyan_file_want (BanyanFile *self);
guint banyan_file_unwant (BanyanFile *self);
gboolean banyan_file_is_wanted (BanyanFile *self);

G_END_DECLS
