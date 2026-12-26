/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * What Banyan remembers by itself from one time to the next, the size of a window, the widths of the sidebar,
 * of the preview pane and of the fields of the list: no setting, but a file under $XDG_STATE_HOME, in a form promised to nobody (docs/interface.md, "Settings and state"). One for all
 * windows. It is read once; without it, or with one that makes no sense, everything is as at first, and when it
 * cannot be written the windows that are open go by it all the same.
 *
 * Signals: "changed", the sidebar or the pane; "fields", those of the list.
 */
#include "banyan-state.h"
#include "banyan-room.h"

#define GROUP "window"
#define WIDTH "width"
#define HEIGHT "height"
#define MAXIMIZED "maximized"
#define SIDEBAR "sidebar-width"
#define PREVIEW "preview-width"
#define LIST "list"

/* Of the first window: the sidebar with its names, three columns and the preview pane stand side by side. */
#define FIRST_WIDTH 1140
#define FIRST_HEIGHT 720
/* No window can be smaller, and no screen is larger. */
#define WINDOW_MIN 200
#define WINDOW_MAX 32767

static const char *const field_keys[BANYAN_N_FIELDS] = {
  [BANYAN_FIELD_MODIFIED] = "modified-width",
  [BANYAN_FIELD_SIZE] = "size-width",
  [BANYAN_FIELD_TYPE] = "type-width",
};

struct _BanyanState
{
  GObject parent_instance;

  char *path;
  GKeyFile *file;
  int width; /* of the window that was given one last, when it is not maximized */
  int height;
  gboolean maximized;
  int sidebar;
  int preview;
  int fields[BANYAN_N_FIELDS];
};

enum
{
  CHANGED,
  FIELDS,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (BanyanState, banyan_state, G_TYPE_OBJECT)

/* How large the next window is to be. */
void
banyan_state_get_window (BanyanState *self, int *width, int *height, gboolean *maximized)
{
  g_return_if_fail (BANYAN_IS_STATE (self));

  *width = self->width;
  *height = self->height;
  *maximized = self->maximized;
}

/* A window is so large now. Not written yet: that would be at every step of its edge. */
void
banyan_state_set_window (BanyanState *self, int width, int height, gboolean maximized)
{
  g_return_if_fail (BANYAN_IS_STATE (self));

  if (width == self->width && height == self->height && maximized == self->maximized)
    return;
  self->width = width;
  self->height = height;
  self->maximized = maximized;
  g_debug ("window is %d by %d%s", width, height, maximized ? ", maximized" : "");
}

/* The width the user gave the sidebar, for BanyanPanels. */
int
banyan_state_get_sidebar (BanyanState *self)
{
  g_return_val_if_fail (BANYAN_IS_STATE (self), BANYAN_SIDEBAR_WIDTH);

  return self->sidebar;
}

static void
state_write (BanyanState *self)
{
  g_autofree char *dir = g_path_get_dirname (self->path);
  g_autoptr (GError) error = NULL;

  g_mkdir_with_parents (dir, 0700);
  if (!g_key_file_save_to_file (self->file, self->path, &error))
    g_debug ("state not written: %s", error->message);
}

static void
state_set_width (BanyanState *self, int *now, const char *key, int width)
{
  if (width == *now)
    return;
  *now = width;
  g_key_file_set_integer (self->file, GROUP, key, width);
  state_write (self);
  g_signal_emit (self, signals[CHANGED], 0);
}

/* The window is closed. */
void
banyan_state_keep_window (BanyanState *self)
{
  g_return_if_fail (BANYAN_IS_STATE (self));

  if (g_key_file_get_integer (self->file, GROUP, WIDTH, NULL) == self->width
      && g_key_file_get_integer (self->file, GROUP, HEIGHT, NULL) == self->height
      && g_key_file_get_boolean (self->file, GROUP, MAXIMIZED, NULL) == self->maximized)
    return;
  g_key_file_set_integer (self->file, GROUP, WIDTH, self->width);
  g_key_file_set_integer (self->file, GROUP, HEIGHT, self->height);
  g_key_file_set_boolean (self->file, GROUP, MAXIMIZED, self->maximized);
  state_write (self);
}

void
banyan_state_set_sidebar (BanyanState *self, int width)
{
  g_return_if_fail (BANYAN_IS_STATE (self));

  state_set_width (self, &self->sidebar, SIDEBAR, width);
}

/* The same of the preview pane. */
int
banyan_state_get_preview (BanyanState *self)
{
  g_return_val_if_fail (BANYAN_IS_STATE (self), BANYAN_PREVIEW_WIDTH);

  return self->preview;
}

void
banyan_state_set_preview (BanyanState *self, int width)
{
  g_return_if_fail (BANYAN_IS_STATE (self));

  state_set_width (self, &self->preview, PREVIEW, width);
}

/* How wide the fields of the list are to be, for banyan_fields_fill(). */
const int *
banyan_state_get_fields (BanyanState *self)
{
  return self->fields;
}

void
banyan_state_set_field (BanyanState *self, BanyanField field, int width)
{
  g_return_if_fail (BANYAN_IS_STATE (self) && field > BANYAN_FIELD_NAME && field < BANYAN_N_FIELDS);

  if (width == self->fields[field])
    return;
  self->fields[field] = width;
  g_key_file_set_integer (self->file, LIST, field_keys[field], width);
  state_write (self);
  g_signal_emit (self, signals[FIELDS], 0);
}

static void
banyan_state_finalize (GObject *object)
{
  g_free (BANYAN_STATE (object)->path);
  g_key_file_unref (BANYAN_STATE (object)->file);
  G_OBJECT_CLASS (banyan_state_parent_class)->finalize (object);
}

static void
banyan_state_class_init (BanyanStateClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = banyan_state_finalize;
  signals[FIELDS] = g_signal_new ("fields", BANYAN_TYPE_STATE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[CHANGED] = g_signal_new ("changed", BANYAN_TYPE_STATE, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
banyan_state_init (BanyanState *self)
{
  self->path = g_build_filename (g_get_user_state_dir (), "dodo", "banyan", "state", NULL);
  self->file = g_key_file_new ();
  g_key_file_load_from_file (self->file, self->path, G_KEY_FILE_KEEP_COMMENTS, NULL);
  self->width = g_key_file_get_integer (self->file, GROUP, WIDTH, NULL);
  self->height = g_key_file_get_integer (self->file, GROUP, HEIGHT, NULL);
  self->maximized = g_key_file_get_boolean (self->file, GROUP, MAXIMIZED, NULL);
  if (self->width < WINDOW_MIN || self->width > WINDOW_MAX || self->height < WINDOW_MIN || self->height > WINDOW_MAX)
    {
      self->width = FIRST_WIDTH;
      self->height = FIRST_HEIGHT;
    }
  self->sidebar = g_key_file_get_integer (self->file, GROUP, SIDEBAR, NULL);
  if (self->sidebar < BANYAN_SIDEBAR_ICONS || self->sidebar > BANYAN_SIDEBAR_MAX)
    self->sidebar = BANYAN_SIDEBAR_WIDTH;
  self->preview = g_key_file_get_integer (self->file, GROUP, PREVIEW, NULL);
  if (self->preview < BANYAN_PREVIEW_MIN || self->preview > BANYAN_PREVIEW_MAX)
    self->preview = BANYAN_PREVIEW_WIDTH;
  for (int i = BANYAN_FIELD_NAME + 1; i < BANYAN_N_FIELDS; i++)
    {
      self->fields[i] = g_key_file_get_integer (self->file, LIST, field_keys[i], NULL);
      if (self->fields[i] < BANYAN_FIELD_MIN || self->fields[i] > BANYAN_FIELD_MAX)
        self->fields[i] = banyan_field_width (i);
    }
}

BanyanState *
banyan_state_new (void)
{
  return g_object_new (BANYAN_TYPE_STATE, NULL);
}
