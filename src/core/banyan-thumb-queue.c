/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Who wants the thumbnail of a file asks here. One that is there and up to date is handed out; any other is made
 * by a program of its own for that file, a thumbnailer as ".thumbnailer" files name them, and kept for all programs
 * (banyan-thumb-file.c). Banyan does not look into the file itself.
 *
 * A file goes through these steps, each when its turn comes:
 *   look    a thread asks the disk for the file, for its thumbnail and for who makes one: AT_ONCE_LOOK at a time;
 *   make    the thumbnailer runs, in a sandbox (banyan-box.c): no net, nothing of the user but that one file, to read, and
 *           nothing to write to but some memory, which goes with it. What it has made comes out through a pipe. So many
 *           at a time as half the processors, AT_ONCE_MAKE at most, each for MAKE_SEC;
 *   take    a thread checks what was made, keeps it and hands it out.
 * A file that was changed a moment ago may still be written: it is looked at again once it has rested. One that no
 * thumbnail could be made of is remembered and not tried again until it is changed, or for FAILED_SEC: it may have been
 * no fault of the file, but of a disk that was full.
 *
 * A picture for one place on the screen (banyan_thumb_queue_ask_once()) goes the same way, but is made in just the size asked
 * for, larger than any thumbnail if need be, and not kept: when nobody waits for it any more its program is stopped.
 *
 * Asking twice for the same costs nothing more. What nobody waits for any more is taken out of the queue; a program
 * that runs by then comes to its end, for its work is kept. None outlives this object. Nothing runs when nothing is
 * asked for.
 *
 * Everything but the threads' own work is done in the main thread, and it asks no disk. The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-thumb-queue.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "banyan-box.h"
#include "banyan-mounts.h"
#include "banyan-reader.h"

#define AT_ONCE_LOOK 4
#define AT_ONCE_MAKE 4
#ifndef MAKE_SEC /* tests have no time for that */
#define MAKE_SEC 20
#endif
/* And so much more to be heard: where Banyan itself has stood still, what is there already is not read yet. */
#define HEAR_SEC 1
#ifndef FAILED_SEC
#define FAILED_SEC (10 * 60)
#endif
/* A file has rested when it was not changed for so long. */
#define REST_MSEC 2000
#define MOST_FAILED 512
/* What it has made is read in parts of so many bytes. */
#define PART (64 * 1024)

typedef enum
{
  LOOK,  /* waits to be looked at */
  LOOKS, /* a thread is at it */
  RESTS, /* until the file has not been changed for a while */
  MAKE,  /* waits for its thumbnailer */
  MAKES, /* that runs */
  TAKES, /* a thread is at what it made */
} Step;

typedef struct
{
  BanyanThumbQueue *queue; /* NULL: gone, and the job with it */
  int ref_count;           /* of the main thread alone */
  GFile *file;
  int side; /* in pixels, of what is handed out; the thumbnail may be larger */
  gboolean once; /* it is made in just that size and not kept */
  char *key;
  GPtrArray *asks; /* BanyanThumbAsk; empty: nobody waits */
  Step step;
  gboolean first;  /* somebody wants it before all others */
  BanyanStamp stamp; /* of the file, when it was looked at */
  guint wait_id;   /* RESTS: for that; MAKES: for the end of its time */
  char **program;  /* the words of its command */
  GSubprocess *process;
  GCancellable *reading; /* what it gives out */
  GByteArray *made;      /* that, as far as it has come */
  guint n_awaited;       /* its end, and that of what it gives out */
  gboolean late;         /* its time is over, but for HEAR_SEC */
  gboolean good;         /* it said that it has made it, and nobody stopped it */
  gboolean dropped;      /* it was stopped since nobody waited any more */
} Job;

struct _BanyanThumbAsk
{
  Job *job;
  BanyanThumbFunc func;
  gpointer data;
};

struct _BanyanThumbQueue
{
  GObject parent_instance;

  BanyanThumbDecode decode;
  BanyanThumbsWhere where;
  GHashTable *jobs; /* its key -> Job, owned */
  GQueue look;      /* those that wait, in the order of their turns */
  GQueue make;
  guint n_looking;
  guint n_making;
  guint most_making;
  GHashTable *failed; /* address -> Failed; of pictures for one place job_failed_key() */
};

/* No thumbnail could be made of a file. */
typedef struct
{
  BanyanStamp stamp; /* as it was then */
  gint64 until;      /* so long it is not tried again, by the clock of the machine */
} Failed;

G_DEFINE_FINAL_TYPE (BanyanThumbQueue, banyan_thumb_queue, G_TYPE_OBJECT)

static void queue_go_on (BanyanThumbQueue *self);

/* The thumbnailers */

/* What takes a type of files. Read once in the life of the process, by the first who needs it. */
static GHashTable *programs;

/* The command for files of that TYPE; NULL: nobody makes thumbnails of them. In any thread. */
static char **
programs_find (const char *type)
{
  static gsize read;

  if (g_once_init_enter (&read))
    {
      programs = banyan_box_read_programs ("thumbnailers", ".thumbnailer", "Thumbnailer Entry");
      g_once_init_leave (&read, 1);
    }
  return g_hash_table_lookup (programs, type);
}

/* The jobs */

/* Its program has ended, or never begun. */
static void
job_tidy (Job *job)
{
  g_clear_object (&job->process);
  g_clear_object (&job->reading);
  g_clear_pointer (&job->made, g_byte_array_unref);
}

/* The program is killed, and what it still gives out nobody reads. */
static void
job_stop (Job *job)
{
  job->good = FALSE;
  banyan_box_stop (job->process);
  g_cancellable_cancel (job->reading);
}

static void
job_unref (Job *job)
{
  if (--job->ref_count > 0)
    return;
  g_clear_handle_id (&job->wait_id, g_source_remove);
  job_tidy (job);
  g_object_unref (job->file);
  g_ptr_array_unref (job->asks);
  g_strfreev (job->program);
  g_free (job->key);
  g_free (job);
}

static Job *
job_ref (Job *job)
{
  job->ref_count++;
  return job;
}

/* The queue goes, or nobody wants the job any more: threads and programs find it without a queue. */
static void
job_leave (gpointer data)
{
  Job *job = data;

  for (guint i = 0; i < job->asks->len; i++)
    g_free (job->asks->pdata[i]);
  g_ptr_array_set_size (job->asks, 0);
  /* A program that runs is killed, and gone at once: Banyan may be on its way out and hear of nothing later. */
  if (job->process != NULL)
    {
      job_stop (job);
      g_subprocess_wait (job->process, NULL, NULL);
    }
  job_tidy (job);
  g_clear_handle_id (&job->wait_id, g_source_remove);
  job->queue = NULL;
  job_unref (job);
}

/* The last thing done for JOB: whoever waits is told of THUMB. */
static void
job_end (Job *job, GObject *thumb)
{
  BanyanThumbQueue *self = job->queue;
  g_autoptr (GPtrArray) asks = g_steal_pointer (&job->asks);

  job->asks = g_ptr_array_new ();
  g_hash_table_remove (self->jobs, job->key);
  for (guint i = 0; i < asks->len; i++)
    ((BanyanThumbAsk *) asks->pdata[i])->job = NULL;
  g_object_ref (self);
  for (guint i = 0; i < asks->len; i++)
    {
      g_autofree BanyanThumbAsk *ask = asks->pdata[i];

      if (ask->func != NULL)
        ask->func (thumb, ask->data);
    }
  queue_go_on (self);
  g_object_unref (self);
}

/* A picture for one place may be too much for the program that makes the thumbnail of the same file, and one of more pixels than
 * any thumbnail has for a program that makes a smaller one. */
static char *
job_failed_key (Job *job)
{
  g_autofree char *uri = g_file_get_uri (job->file);

  if (!job->once)
    return g_steal_pointer (&uri);
  return g_strconcat (job->side > banyan_thumb_pixels (BANYAN_THUMB_XX_LARGE) ? "large " : "once ", uri, NULL);
}

/* It was tried a while ago, and nothing has changed since. */
static gboolean
job_has_failed (Job *job, const char *key)
{
  const Failed *failed = g_hash_table_lookup (job->queue->failed, key);

  return failed != NULL && banyan_stamp_equal (failed->stamp, job->stamp) && g_get_monotonic_time () < failed->until;
}

static void
job_fail (Job *job)
{
  BanyanThumbQueue *self = job->queue;
  Failed *failed = g_new (Failed, 1);

  if (g_hash_table_size (self->failed) >= MOST_FAILED)
    g_hash_table_remove_all (self->failed);
  *failed = (Failed) { job->stamp, g_get_monotonic_time () + (gint64) FAILED_SEC * G_USEC_PER_SEC };
  g_hash_table_replace (self->failed, job_failed_key (job), failed);
  job_end (job, NULL);
}

/* What a thread is given and what it found: it looks into no job. */
typedef struct
{
  Job *job; /* owned; of the main thread */
  GFile *file;
  int side;
  gboolean once;
  BanyanThumbsWhere where;
  BanyanThumbDecode decode;
  GBytes *made;    /* by the thumbnailer; NULL: nothing, or none has run */
  BanyanStamp expected; /* the file when that was begun */

  GObject *thumb;
  BanyanStamp stamp; /* not known: the file cannot be looked at */
  guint rest_msec; /* it was changed a moment ago */
  char **program;
} Errand;

static void
errand_free (Errand *errand)
{
  g_clear_object (&errand->thumb);
  job_unref (errand->job);
  g_object_unref (errand->file);
  g_strfreev (errand->program);
  g_clear_pointer (&errand->made, g_bytes_unref);
  g_free (errand);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Errand, errand_free)

static void
errand_give_back (gpointer data)
{
  /* The main thread frees it, when it has looked at it. */
}

static void
errand_start (Job *job, GTaskThreadFunc func, GAsyncReadyCallback done)
{
  Errand *errand = g_new0 (Errand, 1);
  g_autoptr (GTask) task = g_task_new (NULL, NULL, done, errand);

  errand->job = job_ref (job);
  errand->file = g_object_ref (job->file);
  errand->side = job->side;
  errand->once = job->once;
  errand->where = job->queue->where;
  errand->decode = job->queue->decode;
  if (job->good)
    errand->made = g_byte_array_free_to_bytes (g_steal_pointer (&job->made));
  job->good = FALSE;
  errand->expected = job->stamp;
  g_task_set_priority (task, G_PRIORITY_DEFAULT_IDLE);
  g_task_set_task_data (task, errand, errand_give_back);
  g_task_run_in_thread (task, func);
}

/* What may be known of the file; NULL: it is no file with something in it, or not one whose thumbnail is wanted. */
static GFileInfo *
file_look (Errand *errand)
{
  g_autoptr (GFileInfo) info
      = g_file_query_info (errand->file,
                           G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE
                           "," G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC,
                           G_FILE_QUERY_INFO_NONE, NULL, NULL);

  errand->stamp.modified = -1;
  if (errand->where == BANYAN_THUMBS_NEVER || info == NULL || g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_STANDARD_TYPE) != G_FILE_TYPE_REGULAR
      || g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_STANDARD_SIZE) == 0)
    return NULL;
  if (errand->where == BANYAN_THUMBS_LOCAL)
    {
      g_autofree char *path = g_file_is_native (errand->file) ? g_file_get_path (errand->file) : NULL;
      BanyanMounts *mounts = NULL;
      struct stat status;
      gboolean here = FALSE;

      if (path != NULL && stat (path, &status) == 0)
        {
          mounts = banyan_mounts_read ();
          here = !banyan_mounts_is_remote (mounts, status.st_dev);
          banyan_mounts_unref (mounts);
        }
      if (!here)
        return NULL;
    }
  errand->stamp.bytes = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_STANDARD_SIZE);
  errand->stamp.modified = banyan_modified_from_info (info);
  return errand->stamp.modified >= 0 ? g_steal_pointer (&info) : NULL;
}

/* Whether PATH leads into the folder of the thumbnails, by whatever way. */
static gboolean
is_thumbnail (const char *path)
{
  g_autofree char *cache = g_build_filename (g_get_user_cache_dir (), "thumbnails", NULL);
  char *there = realpath (path, NULL), *folder = realpath (cache, NULL);
  gsize length = folder != NULL ? strlen (folder) : 0;
  gboolean is = there != NULL && folder != NULL && strncmp (there, folder, length) == 0 && there[length] == '/';

  free (there);
  free (folder);
  return is;
}

static void
look_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Errand *errand = data;
  g_autoptr (GFileInfo) info = file_look (errand);
  g_autofree char *uri = g_file_get_uri (errand->file);
  g_autofree char *path = g_file_get_path (errand->file);
  g_autoptr (GBytes) png = NULL;
  const char *type;

  /* The largest thumbnail has too few pixels for a larger place. */
  if (info != NULL && (!errand->once || errand->side <= banyan_thumb_pixels (BANYAN_THUMB_XX_LARGE)))
    png = banyan_thumb_read (uri, errand->stamp, banyan_thumb_size_for (errand->side));
  if (png != NULL)
    errand->thumb = errand->decode (png, errand->side, errand->once);
  type = info != NULL ? g_file_info_get_attribute_string (info, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE) : NULL;
  /* Thumbnails of thumbnails would have no end. */
  if (type != NULL && errand->thumb == NULL && path != NULL && !is_thumbnail (path))
    {
      g_autofree char *mime = g_content_type_get_mime_type (type);
      gint64 age = (g_get_real_time () - errand->stamp.modified) / 1000;

      errand->program = g_strdupv (mime != NULL ? programs_find (mime) : NULL);
      if (errand->program != NULL && age >= 0 && age < REST_MSEC)
        errand->rest_msec = (guint) (REST_MSEC - age);
    }
  /* Nobody makes a better one: another program has left this. */
  for (int size = BANYAN_N_THUMB_SIZES - 1; size >= 0 && info != NULL && errand->thumb == NULL && errand->program == NULL; size--)
    if ((png = banyan_thumb_read (uri, errand->stamp, (BanyanThumbSize) size)) != NULL)
      {
        errand->thumb = errand->decode (png, errand->side, errand->once);
        break;
      }
  g_task_return_boolean (task, TRUE);
}

/* What the program made becomes the thumbnail of the file as it was before, if it still is that. */
static void
take_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
  Errand *errand = data;
  g_autoptr (GFileInfo) info = file_look (errand);
  g_autofree char *uri = g_file_get_uri (errand->file);
  g_autoptr (GBytes) png = NULL;
  g_autoptr (GError) error = NULL;

  if (errand->made != NULL && info != NULL && banyan_stamp_equal (errand->stamp, errand->expected))
    png = errand->once ? banyan_picture_take (errand->made) : banyan_thumb_take (errand->made);
  if (png != NULL)
    errand->thumb = errand->decode (png, errand->side, errand->once);
  if (errand->thumb != NULL && !errand->once && !banyan_thumb_write (uri, errand->stamp, banyan_thumb_size_for (errand->side), png, &error))
    g_debug ("thumbnail not kept: %s", error->message);
  g_task_return_boolean (task, TRUE);
}

/* Takes its place among those that wait for the same. */
static void
job_wait (Job *job, Step step)
{
  GQueue *queue = step == LOOK ? &job->queue->look : &job->queue->make;

  job->step = step;
  if (job->first)
    g_queue_push_head (queue, job);
  else
    g_queue_push_tail (queue, job);
}

static gboolean
job_rested (gpointer data)
{
  Job *job = data;

  job->wait_id = 0;
  job_wait (job, LOOK);
  queue_go_on (job->queue);
  return G_SOURCE_REMOVE;
}

static void
looked (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Errand) errand = data;
  Job *job = errand->job;
  BanyanThumbQueue *self = job->queue;
  g_autofree char *uri = NULL, *key = NULL;

  if (self == NULL)
    return;
  self->n_looking--;
  job->stamp = errand->stamp;
  uri = g_file_get_uri (job->file);
  key = job_failed_key (job);
  if (job->asks->len == 0 || errand->thumb != NULL || errand->program == NULL || job_has_failed (job, uri) || job_has_failed (job, key))
    {
      job_end (job, errand->thumb);
      return;
    }
  if (errand->rest_msec > 0)
    {
      job->step = RESTS;
      job->wait_id = g_timeout_add (errand->rest_msec, job_rested, job);
    }
  else
    {
      job->program = g_steal_pointer (&errand->program);
      job_wait (job, MAKE);
    }
  queue_go_on (self);
}

static void
taken (GObject *source, GAsyncResult *result, gpointer data)
{
  g_autoptr (Errand) errand = data;
  Job *job = errand->job;

  if (job->queue == NULL)
    return;
  job->queue->n_looking--;
  /* Written meanwhile: what it was made of is no more. */
  if (errand->stamp.modified >= 0 && !banyan_stamp_equal (errand->stamp, errand->expected) && job->asks->len > 0)
    {
      g_clear_pointer (&job->program, g_strfreev);
      job_wait (job, LOOK);
      queue_go_on (job->queue);
    }
  else if (errand->thumb != NULL || errand->stamp.modified < 0)
    job_end (job, errand->thumb);
  else
    job_fail (job);
}

static gboolean
job_took_too_long (gpointer data)
{
  Job *job = data;

  if (!job->late)
    {
      job->late = TRUE;
      job->wait_id = g_timeout_add_seconds (HEAR_SEC, job_took_too_long, job);
      return G_SOURCE_REMOVE;
    }
  job->wait_id = 0;
  g_debug ("thumbnailer stopped");
  job_stop (job);
  return G_SOURCE_REMOVE;
}

/* The program that was stopped since nobody waited is gone. Somebody may want the same again by now. */
static void
job_gone (Job *job)
{
  job->dropped = FALSE;
  job_tidy (job);
  if (job->asks->len == 0)
    {
      job_end (job, NULL);
      return;
    }
  g_clear_pointer (&job->program, g_strfreev);
  job_wait (job, LOOK);
  queue_go_on (job->queue);
}

/* One of the two that were awaited is there; JOB is let go of. */
static void
job_heard (Job *job)
{
  if (--job->n_awaited == 0 && job->queue != NULL)
    {
      job->queue->n_making--;
      g_clear_handle_id (&job->wait_id, g_source_remove);
      if (job->dropped)
        job_gone (job);
      else
        {
          job->step = TAKES;
          job->queue->n_looking++;
          errand_start (job, take_thread, taken);
        }
    }
  job_unref (job);
}

static void
ended (GObject *source, GAsyncResult *result, gpointer data)
{
  Job *job = data;

  if (!g_subprocess_wait_check_finish (G_SUBPROCESS (source), result, NULL))
    job->good = FALSE;
  job_heard (job);
}

static void
got_part (GObject *source, GAsyncResult *result, gpointer data)
{
  Job *job = data;
  g_autoptr (GBytes) part = g_input_stream_read_bytes_finish (G_INPUT_STREAM (source), result, NULL);
  gsize length = part != NULL ? g_bytes_get_size (part) : 0;

  if (part == NULL)
    job->good = FALSE;
  if (length == 0 || job->queue == NULL)
    {
      job_heard (job);
      return;
    }
  if (job->made->len + length > (job->once ? BANYAN_PICTURE_MOST_BYTES : BANYAN_THUMB_MOST_BYTES))
    {
      g_debug ("thumbnailer stopped");
      job_stop (job);
    }
  else
    g_byte_array_append (job->made, g_bytes_get_data (part, NULL), (guint) length);
  g_input_stream_read_bytes_async (G_INPUT_STREAM (source), PART, G_PRIORITY_DEFAULT_IDLE, job->reading, got_part, job);
}

/* FALSE: it did not even begin. */
static gboolean
job_make (Job *job)
{
  g_autoptr (GError) error = NULL;

  job->process = banyan_box_start (job->program, job->file, job->once ? job->side : banyan_thumb_pixels (banyan_thumb_size_for (job->side)), -1,
                                   &error);
  if (job->process == NULL)
    {
      g_debug ("no thumbnailer: %s", error->message);
      return FALSE;
    }
  job->step = MAKES;
  job->queue->n_making++;
  job->wait_id = g_timeout_add_seconds (MAKE_SEC, job_took_too_long, job);
  job->good = TRUE;
  job->late = FALSE;
  job->made = g_byte_array_new ();
  job->reading = g_cancellable_new ();
  job->n_awaited = 2;
  g_subprocess_wait_check_async (job->process, NULL, ended, job_ref (job));
  g_input_stream_read_bytes_async (g_subprocess_get_stdout_pipe (job->process), PART, G_PRIORITY_DEFAULT_IDLE, job->reading, got_part,
                                   job_ref (job));
  return TRUE;
}

/* Those whose turn it is by now set out. */
static void
queue_go_on (BanyanThumbQueue *self)
{
  Job *job;

  g_object_ref (self);
  while (self->n_looking < AT_ONCE_LOOK && (job = g_queue_pop_head (&self->look)) != NULL)
    {
      job->step = LOOKS;
      self->n_looking++;
      errand_start (job, look_thread, looked);
    }
  while (self->n_making < self->most_making && (job = g_queue_pop_head (&self->make)) != NULL)
    {
      job_tidy (job);
      if (!job_make (job))
        {
          job_end (job, NULL);
          break;
        }
    }
  g_object_unref (self);
}

static BanyanThumbAsk *
queue_ask (BanyanThumbQueue *self, GFile *file, int side, gboolean once, gboolean first, BanyanThumbFunc func, gpointer data)
{
  g_autofree char *uri = g_file_get_uri (file);
  g_autofree char *key = g_strdup_printf ("%s%d %s", once ? "once " : "", side, uri);
  BanyanThumbAsk *ask;
  Job *job;

  job = g_hash_table_lookup (self->jobs, key);
  if (job == NULL)
    {
      job = g_new0 (Job, 1);
      job->queue = self;
      job->ref_count = 1;
      job->file = g_object_ref (file);
      job->side = side;
      job->once = once;
      job->key = g_steal_pointer (&key);
      job->asks = g_ptr_array_new ();
      g_hash_table_insert (self->jobs, job->key, job);
      job->first = first;
      job_wait (job, LOOK);
    }
  else if (first && !job->first)
    {
      job->first = TRUE;
      if (g_queue_remove (&self->look, job) || g_queue_remove (&self->make, job))
        job_wait (job, job->step);
    }
  ask = g_new0 (BanyanThumbAsk, 1);
  ask->job = job;
  ask->func = func;
  ask->data = data;
  g_ptr_array_add (job->asks, ask);
  queue_go_on (self);
  return ask;
}

/* The thumbnail of FILE, with a longer side of SIDE pixels at most. FUNC is told once, later, with DATA, and the ask is gone then, as it is after banyan_thumb_ask_drop() and when SELF
 * goes. FIRST: before all others that wait. */
BanyanThumbAsk *
banyan_thumb_queue_ask (BanyanThumbQueue *self, GFile *file, int side, gboolean first, BanyanThumbFunc func,
                        gpointer data)
{
  g_return_val_if_fail (BANYAN_IS_THUMB_QUEUE (self) && func != NULL, NULL);

  return queue_ask (self, file, side, FALSE, first, func, data);
}

/* The same of a picture for one place on the screen, with a longer side of just SIDE pixels, BANYAN_PICTURE_SIDE at most, unless
 * that of the file has less or there is a thumbnail that does. The user looks at that place: it is made before all others. */
BanyanThumbAsk *
banyan_thumb_queue_ask_once (BanyanThumbQueue *self, GFile *file, int side, BanyanThumbFunc func, gpointer data)
{
  g_return_val_if_fail (BANYAN_IS_THUMB_QUEUE (self) && func != NULL, NULL);

  return queue_ask (self, file, MIN (side, BANYAN_PICTURE_SIDE), TRUE, TRUE, func, data);
}

/* Nobody waits for it any more. */
void
banyan_thumb_ask_drop (BanyanThumbAsk *ask)
{
  Job *job = ask->job;

  /* The others are told just now: this one is not. */
  if (job == NULL)
    {
      ask->func = NULL;
      return;
    }
  g_ptr_array_remove (job->asks, ask);
  g_free (ask);
  if (job->asks->len == 0 && job->once && job->step == MAKES && !job->dropped)
    {
      job->dropped = TRUE;
      job_stop (job);
    }
  if (job->asks->len > 0 || !(job->step == LOOK || job->step == RESTS || job->step == MAKE))
    return;
  g_queue_remove (&job->queue->look, job);
  g_queue_remove (&job->queue->make, job);
  g_hash_table_remove (job->queue->jobs, job->key);
}

/* What is under way ends as it began. */
void
banyan_thumb_queue_set_where (BanyanThumbQueue *self, BanyanThumbsWhere where)
{
  g_return_if_fail (BANYAN_IS_THUMB_QUEUE (self));

  self->where = where;
}

static void
banyan_thumb_queue_finalize (GObject *object)
{
  BanyanThumbQueue *self = BANYAN_THUMB_QUEUE (object);

  g_queue_clear (&self->look);
  g_queue_clear (&self->make);
  g_hash_table_unref (self->jobs);
  g_hash_table_unref (self->failed);
  G_OBJECT_CLASS (banyan_thumb_queue_parent_class)->finalize (object);
}

static void
banyan_thumb_queue_class_init (BanyanThumbQueueClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = banyan_thumb_queue_finalize;
}

static void
banyan_thumb_queue_init (BanyanThumbQueue *self)
{
  self->where = BANYAN_THUMBS_LOCAL;
  self->most_making = CLAMP (g_get_num_processors () / 2, 1, AT_ONCE_MAKE);
  self->jobs = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, job_leave);
  self->failed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
}

BanyanThumbQueue *
banyan_thumb_queue_new (BanyanThumbDecode decode)
{
  BanyanThumbQueue *self = g_object_new (BANYAN_TYPE_THUMB_QUEUE, NULL);

  self->decode = decode;
  return self;
}
