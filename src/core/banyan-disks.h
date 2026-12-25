/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* A disk, a part of one, or a place on the net that is connected. */
typedef struct
{
  char *id;        /* the same whenever this disk is there: "system", "uuid:…", "label:…", "device:…", "name:…", "mount:…" */
  char *name;
  GIcon *icon;     /* of one colour */
  GFile *root;     /* its top folder; NULL: it is not connected */
  GFile *location; /* where a visit begins; NULL: it is not connected */
  GVolume *volume; /* to connect it with; NULL: it is connected, or not ours to connect */
  char *device;    /* /dev/…; NULL: it has none */
  double used;     /* 0 to 1; less than 0: not known */
} BanyanDisk;

#define BANYAN_TYPE_DISKS (banyan_disks_get_type ())
G_DECLARE_FINAL_TYPE (BanyanDisks, banyan_disks, BANYAN, DISKS, GObject)

BanyanDisks *banyan_disks_new (void);
void banyan_disks_start (BanyanDisks *self, GVolumeMonitor *monitor);
gboolean banyan_disks_started (BanyanDisks *self);
void banyan_disks_refresh (BanyanDisks *self);
GPtrArray *banyan_disks_get (BanyanDisks *self);
const BanyanDisk *banyan_disks_find (BanyanDisks *self, const char *id);
const char *banyan_disks_get_name (BanyanDisks *self, GFile *root);

G_END_DECLS
