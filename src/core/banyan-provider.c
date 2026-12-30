/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * A document, asked for its pages (docs/interface.md, org.dodotux.PreviewProvider1). A plugin looks into it, a program of its own in the sandbox
 * of banyan-box.c: one for each document, which ends with it. It is spoken to in the words of D-Bus on a socket that nobody else has.
 *
 * What it says is as foreign as the document, which may have got the better of it: every number is looked at before it is used, and pixels are
 * taken only in memory that is sealed, for what is mapped could be cut short under our hands.
 *
 * One question at a time, in the order they were asked: a plugin does one thing after another, and has its time for each. One that falls, does
 * not answer in ANSWER_SEC or answers nonsense is killed, and only the question it fell over is lost: with the next one it is
 * started again, until it has fallen MOST_FALLS times.
 *
 * It speaks when it is asked, and once for each question. What it says beside that is not kept, and it is cut off for it (heard()): GDBus would
 * answer every call, and keep the answers for one that does not read them, for as long as the document is there.
 *
 * All of it is of the main thread. The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#define _GNU_SOURCE /* the seals */
#include "banyan-provider.h"

#include <fcntl.h>
#include <math.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <gio/gunixfdlist.h>

#include "banyan-box.h"

#ifndef ANSWER_SEC /* tests have no time for that */
#define ANSWER_SEC 10
#endif
/* And so much more to be heard, where the main thread has stood still itself. */
#define HEAR_SEC 1
#define MOST_FALLS 3
/* The sizes of so many pages are asked for at once. */
#define SIZES 256
/* No page is so many times longer than wide, or wider than long. */
#define MOST_SHAPE 100
/* What a row of a page may have beside its pixels, and the memory it is in beside the page: some programs like round numbers. More would be
 * memory that nobody has reckoned with. */
#define MOST_ROW_REST 64
#define MOST_REST 65536
#define PATH "/org/dodotux/PreviewProvider"
#define INTERFACE "org.dodotux.PreviewProvider1"

typedef enum
{
  OPEN,
  ASK_SIZES,
  RENDER,
} Kind;

typedef struct
{
  Kind kind;
  guint page;
  int width;
  int height;
} Question;

typedef struct
{
  double width;
  double height;
} Size;

struct _BanyanProvider
{
  GObject parent_instance;

  GFile *file;
  char *type;
  char **program; /* the words of its command; NULL: not looked for yet, or there is none */
  gboolean closed;

  GQueue questions; /* GTask, with a Question; the first is the one it is at, if it is at one */
  gboolean asks;

  /* The plugin that runs. What comes back of an earlier one has another number. */
  guint number;
  GSubprocess *process;
  GDBusConnection *connection;
  int *owes; /* so many answers; read in the thread of GDBus too */
  GCancellable *life;
  guint late_id;
  gboolean late;
  gboolean is_open; /* that one has the document open */
  guint n_falls;

  gboolean known;   /* what it said when it was opened first: */
  gboolean locked;
  guint n_pages;
  GArray *sizes;    /* Size, for each page; a width of 0: not known */
};

G_DEFINE_FINAL_TYPE (BanyanProvider, banyan_provider, G_TYPE_OBJECT)
G_DEFINE_QUARK (banyan-provider-error, banyan_provider_error)

/* What waits for an answer: for which plugin. */
typedef struct
{
  BanyanProvider *self;
  guint number;
} Awaits;

static void provider_go_on (BanyanProvider *self);
static void provider_ask (BanyanProvider *self);

void
banyan_page_free (BanyanPage *page)
{
  g_bytes_unref (page->pixels);
  g_free (page);
}

/* The plugin */

static Awaits *
awaits_new (BanyanProvider *self)
{
  Awaits *awaits = g_new (Awaits, 1);

  *awaits = (Awaits) { g_object_ref (self), self->number };
  return awaits;
}

static void
awaits_free (Awaits *awaits)
{
  g_object_unref (awaits->self);
  g_free (awaits);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Awaits, awaits_free)

/* Whether the plugin it was is still there. */
static gboolean
awaits_is_of_now (Awaits *awaits)
{
  return !awaits->self->closed && awaits->number == awaits->self->number;
}

static void
provider_stop (BanyanProvider *self)
{
  self->number++;
  g_clear_handle_id (&self->late_id, g_source_remove);
  if (self->life != NULL)
    g_cancellable_cancel (self->life);
  g_clear_object (&self->life);
  if (self->connection != NULL)
    {
      g_signal_handlers_disconnect_by_data (self->connection, self);
      g_dbus_connection_close (self->connection, NULL, NULL, NULL);
    }
  g_clear_object (&self->connection);
  g_clear_pointer (&self->owes, g_atomic_rc_box_release);
  if (self->process != NULL)
    banyan_box_stop (self->process);
  g_clear_object (&self->process);
  self->is_open = FALSE;
}

/* The question it is at has its answer: ERROR, or all is well. */
static void
provider_answered (BanyanProvider *self, gpointer answer, GDestroyNotify free_answer, GError *error)
{
  g_autoptr (GTask) task = g_queue_pop_head (&self->questions);

  self->asks = FALSE;
  g_clear_handle_id (&self->late_id, g_source_remove);
  if (error != NULL)
    g_task_return_error (task, error);
  else
    g_task_return_pointer (task, answer, free_answer);
  provider_go_on (self);
}

/* It crashed, or is of no use any more: WHY. */
static void
provider_fell (BanyanProvider *self, const char *why)
{
  self->n_falls++;
  g_debug ("plugin fell: %s", why);
  provider_stop (self);
  if (self->asks)
    provider_answered (self, NULL, NULL, g_error_new (BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_FELL, "the plugin fell: %s", why));
}

static gboolean
provider_is_late (gpointer data)
{
  BanyanProvider *self = data;

  if (!self->late)
    {
      self->late = TRUE;
      self->late_id = g_timeout_add_seconds (HEAR_SEC, provider_is_late, self);
      return G_SOURCE_REMOVE;
    }
  self->late_id = 0;
  provider_fell (self, "no answer");
  return G_SOURCE_REMOVE;
}

/* From now on it has its time. */
static void
provider_give_time (BanyanProvider *self)
{
  g_clear_handle_id (&self->late_id, g_source_remove);
  self->late = FALSE;
  self->late_id = g_timeout_add_seconds (ANSWER_SEC, provider_is_late, self);
}

static void
connection_closed (BanyanProvider *self)
{
  provider_fell (self, "it is gone");
}

/* All that comes from it, in the thread of GDBus, before anything is done with it. */
static GDBusMessage *
heard (GDBusConnection *connection, GDBusMessage *message, gboolean incoming, gpointer data)
{
  int *owes = data;
  GDBusMessageType type = g_dbus_message_get_message_type (message);

  if (!incoming || ((type == G_DBUS_MESSAGE_TYPE_METHOD_RETURN || type == G_DBUS_MESSAGE_TYPE_ERROR) && g_atomic_int_add (owes, -1) > 0))
    return message;
  g_object_unref (message);
  /* Said once; the main thread hears that it is closed. */
  if (g_atomic_int_exchange (owes, G_MININT / 2) > G_MININT / 4)
    {
      g_debug ("plugin speaks without being asked");
      g_dbus_connection_close (connection, NULL, NULL, NULL);
    }
  return NULL;
}

/* What it answers */

/* NULL: that was no answer, and the question is over; or of a plugin that is gone. */
static GVariant *
awaits_finish (Awaits *awaits, GObject *source, GAsyncResult *result, GUnixFDList **fds)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) answer = g_dbus_connection_call_with_unix_fd_list_finish (G_DBUS_CONNECTION (source), fds, result, &error);

  if (!awaits_is_of_now (awaits))
    return NULL;
  if (answer != NULL)
    return g_steal_pointer (&answer);
  if (g_dbus_error_is_remote_error (error))
    {
      g_dbus_error_strip_remote_error (error);
      provider_answered (awaits->self, NULL, NULL, g_error_new_literal (BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_REFUSED, error->message));
    }
  else
    provider_fell (awaits->self, error->message);
  return NULL;
}

static void
opened (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Awaits) awaits = data;
  BanyanProvider *self = awaits->self;
  g_autoptr (GVariant) answer = awaits_finish (awaits, source, result, NULL), info = NULL;
  gboolean locked = FALSE;
  guint32 n;

  if (answer == NULL)
    return;
  g_variant_get (answer, "(u@a{sv})", &n, &info);
  g_variant_lookup (info, "locked", "b", &locked);
  /* Started again, it has to say the same. */
  if (locked ? n != 0 : (n < 1 || n > BANYAN_PROVIDER_MOST_PAGES))
    {
      provider_fell (self, "a document with a strange number of pages");
      return;
    }
  if (self->known && (locked != self->locked || n != self->n_pages))
    {
      provider_fell (self, "another document than before");
      return;
    }
  self->is_open = TRUE;
  if (!self->known)
    {
      self->known = TRUE;
      self->locked = locked;
      self->n_pages = n;
      self->sizes = g_array_sized_new (FALSE, TRUE, sizeof (Size), n);
      g_array_set_size (self->sizes, n);
    }
  g_debug ("plugin has %u pages open%s", n, locked ? ", with a password" : "");
  provider_ask (self);
}

/* A size nobody would have to say no to; FALSE: there is none in it. */
static gboolean
size_fits (Size *size)
{
  if (!isfinite (size->width) || !isfinite (size->height) || size->width <= 0 || size->height <= 0)
    return FALSE;
  size->width = MAX (size->width, size->height / MOST_SHAPE);
  size->height = MAX (size->height, size->width / MOST_SHAPE);
  return TRUE;
}

static void
sizes_came (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Awaits) awaits = data;
  BanyanProvider *self = awaits->self;
  g_autoptr (GVariant) answer = awaits_finish (awaits, source, result, NULL), all = NULL;
  const Question *question;
  guint first;
  gsize n;

  if (answer == NULL)
    return;
  question = g_task_get_task_data (g_queue_peek_head (&self->questions));
  first = question->page / SIZES * SIZES;
  all = g_variant_get_child_value (answer, 0);
  n = g_variant_n_children (all);
  if (n != MIN (SIZES, self->n_pages - first))
    {
      provider_fell (self, "sizes of other pages");
      return;
    }
  for (gsize i = 0; i < n; i++)
    {
      Size size;

      g_variant_get_child (all, i, "(dd)", &size.width, &size.height);
      if (!size_fits (&size))
        {
          provider_fell (self, "a page without a size");
          return;
        }
      g_array_index (self->sizes, Size, first + i) = size;
    }
  provider_answered (self, GINT_TO_POINTER (TRUE), NULL, NULL);
}

typedef struct
{
  gpointer at;
  gsize length;
} Mapped;

static void
mapped_free (gpointer data)
{
  Mapped *mapped = data;

  munmap (mapped->at, mapped->length);
  g_free (mapped);
}

/* The page in FD, closed by the caller; NULL: WHY it is none. */
static BanyanPage *
page_take (int fd, const Question *question, guint32 width, guint32 height, guint32 stride, const char **why)
{
  /* Nobody can write to it any more, nor make it smaller. */
  const int seals = F_SEAL_SHRINK | F_SEAL_WRITE;
  gsize length = (gsize) stride * height;
  struct stat status;
  Mapped *mapped;
  BanyanPage *page;
  gpointer at;

  *why = "a page of another size than was asked for";
  if (width < 1 || height < 1 || width > (guint32) question->width || height > (guint32) question->height)
    return NULL;
  *why = "a page with rows of a strange length";
  if (stride < 4 * (gsize) width || stride > 4 * (gsize) width + MOST_ROW_REST || stride % 4 != 0 || length > BANYAN_PROVIDER_MOST_BYTES)
    return NULL;
  *why = "a page that is not sealed";
  if (fd < 0 || (fcntl (fd, F_GET_SEALS) & seals) != seals || fcntl (fd, F_GET_SEALS) < 0)
    return NULL;
  *why = "a page that is not all there";
  if (fstat (fd, &status) != 0 || status.st_size < (goffset) length)
    return NULL;
  *why = "a page in more memory than it needs";
  if (status.st_size > (goffset) length + MOST_REST)
    return NULL;
  *why = "a page that cannot be read";
  at = mmap (NULL, length, PROT_READ, MAP_PRIVATE, fd, 0);
  if (at == MAP_FAILED)
    return NULL;
  mapped = g_new (Mapped, 1);
  *mapped = (Mapped) { at, length };
  page = g_new (BanyanPage, 1);
  *page = (BanyanPage) { g_bytes_new_with_free_func (at, length, mapped_free, mapped), (int) width, (int) height, stride };
  return page;
}

static void
page_came (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Awaits) awaits = data;
  BanyanProvider *self = awaits->self;
  g_autoptr (GUnixFDList) fds = NULL;
  g_autoptr (GVariant) answer = awaits_finish (awaits, source, result, &fds);
  guint32 width, height, stride;
  const char *why;
  BanyanPage *page;
  int at, fd = -1;

  if (answer == NULL)
    return;
  g_variant_get (answer, "(huuu)", &at, &width, &height, &stride);
  if (fds != NULL && at >= 0 && at < g_unix_fd_list_get_length (fds))
    fd = g_unix_fd_list_get (fds, at, NULL);
  page = page_take (fd, g_task_get_task_data (g_queue_peek_head (&self->questions)), width, height, stride, &why);
  if (fd >= 0)
    close (fd);
  if (page == NULL)
    provider_fell (self, why);
  else
    provider_answered (self, page, (GDestroyNotify) banyan_page_free, NULL);
}

/* What it is asked */

static void
provider_call (BanyanProvider *self, const char *method, GVariant *parameters, const char *type, GAsyncReadyCallback ready)
{
  provider_give_time (self);
  g_atomic_int_inc (self->owes);
  g_dbus_connection_call_with_unix_fd_list (self->connection, NULL, PATH, INTERFACE, method, parameters, G_VARIANT_TYPE (type),
                                            G_DBUS_CALL_FLAGS_NONE, G_MAXINT, NULL, self->life, ready, awaits_new (self));
}

/* The first question, of the plugin that has the document open. */
static void
provider_ask (BanyanProvider *self)
{
  const Question *question = g_task_get_task_data (g_queue_peek_head (&self->questions));

  switch (question->kind)
    {
    case OPEN:
      provider_answered (self, GINT_TO_POINTER (TRUE), NULL, NULL);
      return;
    case ASK_SIZES:
      provider_call (self, "Sizes", g_variant_new ("(uu)", question->page / SIZES * SIZES, SIZES), "(a(dd))", sizes_came);
      return;
    case RENDER:
    default:
      provider_call (self, "Render", g_variant_new ("(uuu)", question->page, (guint32) question->width, (guint32) question->height), "(huuu)", page_came);
      return;
    }
}

static void
connected (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Awaits) awaits = data;
  BanyanProvider *self = awaits->self;
  g_autoptr (GError) error = NULL;
  g_autoptr (GDBusConnection) connection = g_dbus_connection_new_finish (result, &error);

  if (!awaits_is_of_now (awaits))
    return;
  if (connection == NULL)
    {
      provider_fell (self, error->message);
      return;
    }
  self->connection = g_steal_pointer (&connection);
  g_signal_connect_swapped (self->connection, "closed", G_CALLBACK (connection_closed), self);
  self->owes = g_atomic_rc_box_new0 (int);
  g_dbus_connection_add_filter (self->connection, heard, g_atomic_rc_box_acquire (self->owes), g_atomic_rc_box_release);
  g_dbus_connection_start_message_processing (self->connection);
  provider_call (self, "Open", g_variant_new ("(s)", self->type), "(ua{sv})", opened);
}

static void
provider_start (BanyanProvider *self)
{
  g_autofree char *guid = g_dbus_generate_guid ();
  g_autoptr (GSocket) socket = NULL;
  g_autoptr (GSocketConnection) stream = NULL;
  g_autoptr (GError) error = NULL;
  int ends[2];

  if (socketpair (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0)
    {
      provider_fell (self, "there is no socket for it");
      return;
    }
  self->process = banyan_box_start (self->program, self->file, 0, ends[1], &error);
  if (self->process == NULL)
    {
      close (ends[0]);
      g_debug ("no plugin: %s", error->message);
      provider_answered (self, NULL, NULL, g_error_new_literal (BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_NONE, error->message));
      return;
    }
  self->life = g_cancellable_new ();
  provider_give_time (self);
  socket = g_socket_new_from_fd (ends[0], NULL);
  stream = g_socket_connection_factory_create_connection (socket);
  g_dbus_connection_new (G_IO_STREAM (stream), guid,
                         G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_SERVER | G_DBUS_CONNECTION_FLAGS_DELAY_MESSAGE_PROCESSING, NULL, self->life, connected, awaits_new (self));
}

/* Read once in the life of the process, by the first who needs it. */
static void
find_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  static GHashTable *programs;
  static gsize read;

  if (g_once_init_enter (&read))
    {
      programs = banyan_box_read_programs ("dodo/previewers", ".previewer", "Previewer Entry");
      g_once_init_leave (&read, 1);
    }
  g_task_return_pointer (task, g_strdupv (g_hash_table_lookup (programs, data)), (GDestroyNotify) g_strfreev);
}

static void
found (GObject *source, GAsyncResult *result, gpointer data)
{
  BanyanProvider *self = BANYAN_PROVIDER (source);

  if (self->closed)
    return;
  self->program = g_task_propagate_pointer (G_TASK (result), NULL);
  if (self->program == NULL)
    provider_answered (self, NULL, NULL, g_error_new (BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_NONE, "no plugin takes %s", self->type));
  else
    provider_start (self);
}

/* The next question, if it is at none. */
static void
provider_go_on (BanyanProvider *self)
{
  GTask *task;

  if (self->asks || self->closed)
    return;
  /* What nobody wants any more is not asked. */
  while ((task = g_queue_peek_head (&self->questions)) != NULL && g_cancellable_is_cancelled (g_task_get_cancellable (task)))
    {
      g_queue_pop_head (&self->questions);
      g_task_return_error_if_cancelled (task);
      g_object_unref (task);
    }
  if (task == NULL)
    return;
  self->asks = TRUE;
  if (self->is_open)
    provider_ask (self);
  else if (self->n_falls >= MOST_FALLS)
    provider_answered (self, NULL, NULL, g_error_new_literal (BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_GONE, "the plugin fell too often"));
  else if (self->program != NULL)
    provider_start (self);
  else
    {
      g_autoptr (GTask) find = g_task_new (self, NULL, found, NULL);

      g_task_set_task_data (find, g_strdup (self->type), g_free);
      g_task_run_in_thread (find, find_thread);
    }
}

static gboolean
go_on_later (gpointer data)
{
  provider_go_on (data);
  return G_SOURCE_REMOVE;
}

static void
provider_add (BanyanProvider *self, Question its, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data)
{
  GTask *task = g_task_new (self, cancellable, ready, data);

  g_task_set_task_data (task, g_memdup2 (&its, sizeof its), g_free);
  if (self->closed)
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "the document is closed");
      g_object_unref (task);
      return;
    }
  g_queue_push_tail (&self->questions, task);
  /* No answer comes before this has returned. */
  g_idle_add_full (G_PRIORITY_DEFAULT, go_on_later, g_object_ref (self), g_object_unref);
}

/* The document in FILE, of that TYPE. Nothing is begun yet. */
BanyanProvider *
banyan_provider_new (GFile *file, const char *type)
{
  BanyanProvider *self;

  g_return_val_if_fail (G_IS_FILE (file) && type != NULL, NULL);

  self = g_object_new (BANYAN_TYPE_PROVIDER, NULL);
  self->file = g_object_ref (file);
  self->type = g_strdup (type);
  return self;
}

/* The document is of no interest any more: the plugin goes now, and what was asked is answered with G_IO_ERROR_CANCELLED. To be called
 * before it is let go of: until then it lives as long as there are questions. */
void
banyan_provider_close (BanyanProvider *self)
{
  GTask *task;

  g_return_if_fail (BANYAN_IS_PROVIDER (self));

  if (self->closed)
    return;
  self->closed = TRUE;
  provider_stop (self);
  while ((task = g_queue_pop_head (&self->questions)) != NULL)
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "the document is closed");
      g_object_unref (task);
    }
}

/* First of all; READY is told once the number of pages is known. */
void
banyan_provider_open (BanyanProvider *self, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data)
{
  g_return_if_fail (BANYAN_IS_PROVIDER (self));

  provider_add (self, (Question) { .kind = OPEN }, cancellable, ready, data);
}

gboolean
banyan_provider_open_finish (BanyanProvider *self, GAsyncResult *result, GError **error)
{
  return g_task_propagate_pointer (G_TASK (result), error) != NULL;
}

/* 0: nothing is known of it, or it has a password. */
guint
banyan_provider_get_n_pages (BanyanProvider *self)
{
  g_return_val_if_fail (BANYAN_IS_PROVIDER (self), 0);

  return self->n_pages;
}

gboolean
banyan_provider_is_locked (BanyanProvider *self)
{
  g_return_val_if_fail (BANYAN_IS_PROVIDER (self), FALSE);

  return self->locked;
}

/* How large PAGE is, in points; FALSE: that is not known yet (banyan_provider_ask_sizes()). */
gboolean
banyan_provider_get_size (BanyanProvider *self, guint page, double *width, double *height)
{
  g_return_val_if_fail (BANYAN_IS_PROVIDER (self) && page < self->n_pages, FALSE);

  *width = g_array_index (self->sizes, Size, page).width;
  *height = g_array_index (self->sizes, Size, page).height;
  return *width > 0;
}

/* The size of PAGE, and with it those of the pages around it. */
void
banyan_provider_ask_sizes (BanyanProvider *self, guint page, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data)
{
  g_return_if_fail (BANYAN_IS_PROVIDER (self) && page < self->n_pages);

  provider_add (self, (Question) { .kind = ASK_SIZES, .page = page }, cancellable, ready, data);
}

gboolean
banyan_provider_ask_sizes_finish (BanyanProvider *self, GAsyncResult *result, GError **error)
{
  return g_task_propagate_pointer (G_TASK (result), error) != NULL;
}

/* PAGE as large as it is in WIDTH by HEIGHT pixels. */
void
banyan_provider_render (BanyanProvider *self, guint page, int width, int height, GCancellable *cancellable, GAsyncReadyCallback ready, gpointer data)
{
  g_return_if_fail (BANYAN_IS_PROVIDER (self) && page < self->n_pages && width > 0 && height > 0);

  provider_add (self, (Question) { RENDER, page, width, height }, cancellable, ready, data);
}

/* Nobody waits for the page it is at any more: the plugin is stopped, for it does one thing after another, and started again for the next question. That
 * is no fall. The page is answered with BANYAN_PROVIDER_ERROR_PASSED. */
void
banyan_provider_pass (BanyanProvider *self)
{
  g_return_if_fail (BANYAN_IS_PROVIDER (self));

  if (self->closed || !self->asks || ((const Question *) g_task_get_task_data (g_queue_peek_head (&self->questions)))->kind != RENDER)
    return;
  provider_stop (self);
  provider_answered (self, NULL, NULL, g_error_new_literal (BANYAN_PROVIDER_ERROR, BANYAN_PROVIDER_ERROR_PASSED, "nobody waits for it"));
}

BanyanPage *
banyan_provider_render_finish (BanyanProvider *self, GAsyncResult *result, GError **error)
{
  return g_task_propagate_pointer (G_TASK (result), error);
}

static void
banyan_provider_finalize (GObject *object)
{
  BanyanProvider *self = BANYAN_PROVIDER (object);

  provider_stop (self);
  g_object_unref (self->file);
  g_free (self->type);
  g_strfreev (self->program);
  g_clear_pointer (&self->sizes, g_array_unref);
  G_OBJECT_CLASS (banyan_provider_parent_class)->finalize (object);
}

static void
banyan_provider_class_init (BanyanProviderClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = banyan_provider_finalize;
}

static void
banyan_provider_init (BanyanProvider *self)
{
  g_queue_init (&self->questions);
}
