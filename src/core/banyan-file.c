/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * One entry of a folder. A folder may hold a hundred thousand of them, so the record is small: its name,
 * its kind and the facts an order needs. The details, of which the icon costs reading the file, are there only
 * while a row on the screen wants them.
 *
 * Threads: the reader makes records in a thread of its own; once a record is in a BanyanFolder only the
 * main thread changes it.
 */
#include "banyan-file.h"

struct _BanyanFile
{
  GObject parent_instance;

  char *name; /* as the file system has it: bytes, maybe not UTF-8 */
  BanyanDetails *details; /* NULL: not read */
  BanyanFacts facts;
  guint wanted; /* rows that show this file now */
};

G_DEFINE_FINAL_TYPE (BanyanFile, banyan_file, G_TYPE_OBJECT)

enum
{
  CHANGED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
banyan_file_finalize (GObject *object)
{
  BanyanFile *self = BANYAN_FILE (object);

  g_free (self->name);
  banyan_file_take_details (self, NULL);
  G_OBJECT_CLASS (banyan_file_parent_class)->finalize (object);
}

static void
banyan_file_class_init (BanyanFileClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = banyan_file_finalize;

  /* What a row shows of the file is different now: its name, its kind or its icon. */
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_FILE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
                                   G_TYPE_NONE, 0);
}

static void
banyan_file_init (BanyanFile *self)
{
}

BanyanFile *
banyan_file_new (const char *name, const BanyanFacts *facts)
{
  BanyanFile *self = g_object_new (BANYAN_TYPE_FILE, NULL);

  self->name = g_strdup (name);
  self->facts = *facts;
  return self;
}

const char *
banyan_file_get_name (BanyanFile *self)
{
  return self->name;
}

char *
banyan_file_dup_display_name (BanyanFile *self)
{
  return g_filename_display_name (self->name);
}

BanyanKind
banyan_file_get_kind (BanyanFile *self)
{
  return self->facts.kind;
}

const BanyanFacts *
banyan_file_get_facts (BanyanFile *self)
{
  return &self->facts;
}

gboolean
banyan_kind_is_folder (BanyanKind kind)
{
  return kind == BANYAN_KIND_FOLDER || kind == BANYAN_KIND_LINK_FOLDER;
}

gboolean
banyan_kind_is_link (BanyanKind kind)
{
  return kind == BANYAN_KIND_LINK || kind == BANYAN_KIND_LINK_FILE || kind == BANYAN_KIND_LINK_FOLDER
         || kind == BANYAN_KIND_LINK_BROKEN;
}

gboolean
banyan_file_is_folder (BanyanFile *self)
{
  return banyan_kind_is_folder (self->facts.kind);
}

gboolean
banyan_name_is_hidden (const char *name)
{
  return name[0] == '.';
}

gboolean
banyan_file_is_hidden (BanyanFile *self)
{
  return banyan_name_is_hidden (self->name);
}

/* The MIME type the name alone suggests, interned. The file is not opened. */
const char *
banyan_type_of_name (const char *name, BanyanKind kind)
{
  g_autofree char *type = NULL;

  switch (kind)
    {
    case BANYAN_KIND_FOLDER:
    case BANYAN_KIND_LINK_FOLDER:
      return g_intern_static_string ("inode/directory");
    case BANYAN_KIND_LINK_BROKEN:
      return g_intern_static_string ("inode/symlink");
    case BANYAN_KIND_OTHER:
      return g_intern_static_string ("inode/special");
    case BANYAN_KIND_FILE:
    case BANYAN_KIND_LINK:
    case BANYAN_KIND_LINK_FILE:
    default:
      type = g_content_type_guess (name, NULL, 0, NULL);
      return g_intern_string (type);
    }
}

/* The icon read for the row, or until then the one the name suggests. */
GIcon *
banyan_file_dup_icon (BanyanFile *self)
{
  if (self->details != NULL)
    return g_object_ref (self->details->icon);
  return g_content_type_get_icon (banyan_type_of_name (self->name, self->facts.kind));
}

gboolean
banyan_file_has_details (BanyanFile *self)
{
  return self->details != NULL;
}

/* NULL: they are not read yet, or cannot be. */
const BanyanDetails *
banyan_file_get_details (BanyanFile *self)
{
  return self->details;
}

void
banyan_file_set_name (BanyanFile *self, const char *name)
{
  g_free (self->name);
  self->name = g_strdup (name);
}

void
banyan_file_set_facts (BanyanFile *self, const BanyanFacts *facts)
{
  self->facts = *facts;
}

/* The icon of DETAILS is taken out of there; NULL: the file is not on the screen any more. */
void
banyan_file_take_details (BanyanFile *self, BanyanDetails *details)
{
  if (self->details != NULL)
    g_object_unref (self->details->icon);
  if (details == NULL)
    {
      g_clear_pointer (&self->details, g_free);
      return;
    }
  if (self->details == NULL)
    self->details = g_new (BanyanDetails, 1);
  *self->details = *details;
  details->icon = NULL;
}

void
banyan_file_changed (BanyanFile *self)
{
  g_signal_emit (self, signals[CHANGED], 0);
}

guint
banyan_file_want (BanyanFile *self)
{
  return ++self->wanted;
}

guint
banyan_file_unwant (BanyanFile *self)
{
  g_return_val_if_fail (self->wanted > 0, 0);
  return --self->wanted;
}

gboolean
banyan_file_is_wanted (BanyanFile *self)
{
  return self->wanted > 0;
}
