/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
#pragma once

#include "banyan-places.h"

G_BEGIN_DECLS

/* A row of the sidebar as it stands there. */
typedef struct
{
  int y, height;
  BanyanSection section;
  gboolean heading;
  const char *id; /* NULL: a heading or a hint */
} BanyanSideLine;

/* What is being dragged. */
typedef enum
{
  BANYAN_DRAG_FOLDER,  /* a folder of any kind; ID: its row, when it is one of the sidebar */
  BANYAN_DRAG_DEVICE,  /* a disk that is no folder now */
  BANYAN_DRAG_SECTION,
} BanyanDragKind;

/* Where it would go. */
typedef struct
{
  gboolean fits;
  gboolean moves;        /* a row within its section, or a section; else a folder is added */
  BanyanSection section; /* that it goes to, or that is moved */
  const char *before;    /* a row there; NULL: to the end */
  int before_section;    /* of a section that is moved; -1: to the end */
  int y;                 /* where the mark is drawn; -1: nowhere, INTO tells */
  int into;              /* the line that takes it as a whole; -1: none */
} BanyanSideDrop;

void banyan_side_drop (const BanyanSideLine *lines, guint n, int y, BanyanDragKind kind, BanyanSection from, const char *id,
                       BanyanSideDrop *drop);

G_END_DECLS
