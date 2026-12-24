/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include <gio/gio.h>

GVolumeMonitor *fake_disks_new (void);
void fake_disks_set (GVolumeMonitor *monitor, const char *text);
