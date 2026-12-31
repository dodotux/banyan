/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 The Dodotux authors */
/*
 * Where the sound of a film goes: to a thread of its own, so that the film never waits for it.
 *
 * What GStreamer plays sound with waits for the sound server without an end, and nobody can call it back (pulsesink,
 * pa_threaded_mainloop_wait()). When headphones are there but take nothing, a film did not begin, or stood still, and the window
 * that closed it hung. So the film goes by the clock of the system, and its sound, LEAD ahead of its time, is handed over to
 * a thread that has a pipeline of its own, on the same clock. What that one has not taken in time is dropped; once it is taken again the
 * output is opened anew: pulsesink would go on by a time that has passed, and be silent for as long once more. One that was only slow
 * to begin is not: it would be as slow again. The film never waits for the thread but once: START_USEC at most, before it begins, so that its
 * first sound is not lost.
 *
 *   the film:    ... -> [ queue -> volume -> fakesink ]     the place of the output GTK would find; the volume is only asked for its numbers
 *                          |
 *   the thread:            '-> audioconvert -> audioresample -> volume -> the output GStreamer finds
 *
 * One sound at a time has the output: that of the next film waits for its turn, and a film that stands still lets it go for that. So of
 * threads that never come back there is one at most, however many films are looked at meanwhile.
 *
 * The thread is the only one that moves its pipeline, so nothing may be given to that which waits for a move: while the film stands still
 * only what tells of the sound is, and when the output breaks (the server is gone) another thread frees this one. An output that is
 * broken, or none, is looked for again every RETRY_USEC.
 *
 * The g_debug() lines are what tests read (G_MESSAGES_DEBUG=banyan); they are no interface.
 */
#include "banyan-sound.h"

#include <gst/gst.h>

#define LEAD (400 * GST_MSECOND)
#define MOST_WAITING (2 * GST_SECOND)         /* of sound nobody takes */
#define HEARD_BEFORE GST_SECOND               /* in time, or it is not opened anew */
#define MOST_PIECES 500                      /* the same, for sound that does not say how long it lasts */
#define RETRY_USEC (1 * G_TIME_SPAN_SECOND)
#define START_USEC (300 * G_TIME_SPAN_MILLISECOND)
#define DRIFT_USEC ((gint64) 300 * G_TIME_SPAN_MILLISECOND)
#define LATE (300 * GST_MSECOND)              /* a piece of sound was taken so long after its end: the output did not go on for a while */
#define SILENT_USEC (2 * G_TIME_SPAN_SECOND)  /* headphones may take more than one to wake up */

/* What the film and the thread share. All of it, and what is static here, is under the lock. Nothing is called with that held that may wait. */
typedef struct
{
  GQueue items;          /* GstBuffer and GstEvent, in their order */
  GstClockTime waiting;  /* so much sound is in there */
  GstClock *clock;       /* of the film, */
  GstClockTime base;     /* and when it began by that */
  gboolean playing;
  gboolean moved;        /* it plays or stands still now, and the thread has not heard of it */
  gboolean flush;        /* what was handed over before is not wanted any more */
  gboolean ready;        /* the output has said what it takes, or that there is none */
  gboolean over;
  gboolean broken;       /* the output has said so */
  gint64 since;          /* when the thread began what it does, or lost the output; 0: it waits for the film */
  gboolean silent;       /* as it was told last */
  GstElement *volume;    /* of the thread; NULL: not made yet */
  double level;
  gboolean mute;
} Sound;

static GMutex lock;
static GCond changed;
static gboolean taken; /* the output, by a thread */
static guint n_waiting; /* threads that want it */

static GstElementFactory *output; /* what finds the output */
static BanyanSoundFunc told;
static gpointer told_data;

static void
sound_clear (gpointer data)
{
  Sound *sound = data;

  g_queue_clear_full (&sound->items, (GDestroyNotify) gst_mini_object_unref);
  g_clear_pointer (&sound->clock, gst_object_unref);
  g_clear_pointer (&sound->volume, gst_object_unref);
}

static void
sound_unref (gpointer sound)
{
  g_atomic_rc_box_release_full (sound, sound_clear);
}

/* The thread */

enum
{
  STREAM_START,
  CAPS,
  SEGMENT,
  N_KEPT
};

/* The pipeline of the thread, that nobody else knows. */
typedef struct
{
  GstElement *pipeline; /* NULL: there is none to be had */
  GstPad *from;
  GstEvent *kept[N_KEPT]; /* what it was told of the sound that comes */
  GstClockTime heard;     /* so much of it was taken in time */
  GstClock *clock;        /* of the film, */
  GstClockTime base;      /* and when it began by that */
  gboolean none;          /* what was found is no output */
  gboolean late;          /* the last piece was taken so late that the output has lost its place */
} Output;

typedef struct
{
  Sound *sound;
  GstPad *from;
} Listener;

static void
listener_free (gpointer data)
{
  Listener *self = data;

  sound_unref (self->sound);
  gst_object_unref (self->from);
  g_free (self);
}

static gpointer
free_thread (gpointer from)
{
  gst_pad_push_event (from, gst_event_new_flush_start ());
  gst_object_unref (from);
  return NULL;
}

/* An output that breaks says so here alone: what it was given last waits in it for somebody to move it (gst_audio_base_sink_render()). */
static GstBusSyncReply
output_says (GstBus *bus, GstMessage *message, gpointer data)
{
  Listener *self = data;

  if (GST_MESSAGE_TYPE (message) == GST_MESSAGE_ERROR)
    {
      gboolean known;

      g_mutex_lock (&lock);
      known = self->sound->broken;
      self->sound->broken = TRUE;
      g_cond_broadcast (&changed);
      g_mutex_unlock (&lock);
      if (!known)
        g_thread_unref (g_thread_new ("sound-free", free_thread, gst_object_ref (self->from)));
    }
  gst_message_unref (message);
  return GST_BUS_DROP;
}

/* The output that was found. It goes by the clock of the film, and is put right when it seems to be half of DRIFT_USEC away from that: after
 * headphones that took nothing for a moment. For its first quarter of a minute pulsesink is wrong by up to 0.1 s about where it is; with the 40 ms
 * it allows by itself it was put right again and again for nothing, and each time is heard as a click. */
static void
output_found (GstBin *bin, GstElement *sink, gpointer data)
{
  Output *self = data;
  GstElementFactory *factory = gst_element_get_factory (sink);

  /* That is what there is when there is nothing. */
  self->none = factory != NULL && g_strcmp0 (GST_OBJECT_NAME (factory), "fakesink") == 0;
  if (g_object_class_find_property (G_OBJECT_GET_CLASS (sink), "drift-tolerance") != NULL)
    g_object_set (sink, "drift-tolerance", DRIFT_USEC, NULL);
}

static gboolean
output_link (Output *self, GstElement **volume)
{
  GstElement *parts[] = { gst_element_factory_make ("audioconvert", NULL), gst_element_factory_make ("audioresample", NULL),
                          gst_element_factory_make ("volume", NULL), gst_element_factory_create (output, NULL) };
  gboolean good = TRUE;
  g_autoptr (GstPad) to = NULL;

  for (guint i = 0; i < G_N_ELEMENTS (parts); i++)
    if (parts[i] != NULL)
      gst_bin_add (GST_BIN (self->pipeline), parts[i]);
    else
      good = FALSE;
  if (good && GST_IS_BIN (parts[3]))
    g_signal_connect (parts[3], "element-added", G_CALLBACK (output_found), self);
  if (!good || !gst_element_link_many (parts[0], parts[1], parts[2], parts[3], NULL))
    return FALSE;
  to = gst_element_get_static_pad (parts[0], "sink");
  *volume = parts[2];
  return gst_pad_link_full (self->from, to, GST_PAD_LINK_CHECK_NOTHING) == GST_PAD_LINK_OK;
}

static void
output_close (Output *self)
{
  if (self->pipeline != NULL)
    gst_element_set_state (self->pipeline, GST_STATE_NULL);
  g_clear_pointer (&self->pipeline, gst_object_unref);
  if (self->from != NULL)
    gst_pad_set_active (self->from, FALSE);
  g_clear_pointer (&self->from, gst_object_unref);
}

/* FALSE: there is none. */
static gboolean
output_open (Output *self, Sound *sound)
{
  GstElement *volume = NULL;
  g_autoptr (GstBus) bus = NULL;
  Listener *listener;

  self->heard = 0;
  self->late = self->none = FALSE;
  self->from = gst_object_ref_sink (gst_pad_new ("src", GST_PAD_SRC));
  self->pipeline = gst_object_ref_sink (gst_pipeline_new (NULL));
  if (!output_link (self, &volume))
    return FALSE;
  bus = gst_pipeline_get_bus (GST_PIPELINE (self->pipeline));
  listener = g_new0 (Listener, 1);
  listener->sound = g_atomic_rc_box_acquire (sound);
  listener->from = gst_object_ref (self->from);
  gst_bus_set_sync_handler (bus, output_says, listener, listener_free);
  /* When it began is what the film says. */
  gst_element_set_start_time (self->pipeline, GST_CLOCK_TIME_NONE);
  g_mutex_lock (&lock);
  sound->broken = FALSE;
  gst_object_replace ((GstObject **) &sound->volume, GST_OBJECT (volume));
  g_object_set (volume, "volume", sound->level, "mute", sound->mute, NULL);
  g_mutex_unlock (&lock);
  gst_pad_set_active (self->from, TRUE);
  if (gst_element_set_state (self->pipeline, GST_STATE_PAUSED) == GST_STATE_CHANGE_FAILURE || self->none)
    return FALSE;
  for (guint i = 0; i < N_KEPT; i++)
    if (self->kept[i] != NULL)
      gst_pad_push_event (self->from, gst_event_ref (self->kept[i]));
  return TRUE;
}

static void
output_keep (Output *self, GstEvent *event)
{
  switch (GST_EVENT_TYPE (event))
    {
    case GST_EVENT_STREAM_START:
      gst_event_replace (&self->kept[STREAM_START], event);
      break;
    case GST_EVENT_CAPS:
      gst_event_replace (&self->kept[CAPS], event);
      break;
    case GST_EVENT_SEGMENT:
      gst_event_replace (&self->kept[SEGMENT], event);
      break;
    default:
      break;
    }
}

/* With the lock: what the thread does next may never end. */
static void
begin (Sound *sound)
{
  sound->since = g_get_monotonic_time ();
  g_mutex_unlock (&lock);
}

/* With the lock. */
static gboolean
is_stuck (Sound *sound)
{
  return sound->since != 0 && g_get_monotonic_time () - sound->since > SILENT_USEC;
}

/* With the lock: no more sound than MOST stays, the oldest goes first; what tells of it stays. */
static void
sound_forget_buffers (Sound *sound, GstClockTime most)
{
  for (GList *each = sound->items.head, *next; each != NULL && (sound->waiting > most || sound->items.length > MOST_PIECES); each = next)
    {
      GstBuffer *buffer = each->data;

      next = each->next;
      if (!GST_IS_BUFFER (buffer))
        continue;
      if (GST_BUFFER_DURATION_IS_VALID (buffer))
        sound->waiting -= MIN (sound->waiting, GST_BUFFER_DURATION (buffer));
      gst_buffer_unref (buffer);
      g_queue_delete_link (&sound->items, each);
    }
}

/* What only tells of the sound that comes: no output waits with it. */
static gboolean
only_tells (gpointer item)
{
  return GST_IS_EVENT (item)
         && (GST_EVENT_TYPE (item) == GST_EVENT_STREAM_START || GST_EVENT_TYPE (item) == GST_EVENT_CAPS || GST_EVENT_TYPE (item) == GST_EVENT_SEGMENT);
}

/* With the lock. */
static gboolean
has_to_leave (Sound *sound)
{
  return sound->over || (!sound->playing && n_waiting > 0);
}

/* TRUE: there is something to do. */
static gboolean
has_work (Sound *sound)
{
  gpointer first = g_queue_peek_head (&sound->items);

  return has_to_leave (sound) || sound->broken || sound->flush || sound->moved || (first != NULL && (sound->playing || only_tells (first)));
}

/* For how long the end of BUFFER is past, by the film; less than 0: it is still to come. */
static GstClockTimeDiff
output_get_lag (Output *self, GstBuffer *buffer)
{
  const GstSegment *segment;
  GstClockTime end;

  if (self->clock == NULL || self->kept[SEGMENT] == NULL || !GST_BUFFER_PTS_IS_VALID (buffer) || !GST_BUFFER_DURATION_IS_VALID (buffer))
    return -1;
  gst_event_parse_segment (self->kept[SEGMENT], &segment);
  end = gst_segment_to_running_time (segment, GST_FORMAT_TIME, GST_BUFFER_PTS (buffer) + GST_BUFFER_DURATION (buffer));
  return end != GST_CLOCK_TIME_NONE ? GST_CLOCK_DIFF (self->base + end, gst_clock_get_time (self->clock)) : -1;
}

/* FALSE: the output takes no more. */
static gboolean
output_take (Output *self, Sound *sound, gpointer item)
{
  gboolean caps;
  GstFlowReturn flow;

  if (GST_IS_BUFFER (item))
    {
      g_autoptr (GstBuffer) buffer = item;

      /* Its time has passed before it could be handed over. */
      if (output_get_lag (self, buffer) > 0)
        return TRUE;
      flow = gst_pad_push (self->from, gst_buffer_ref (buffer));
      self->late = output_get_lag (self, buffer) > (GstClockTimeDiff) LATE;
      if (!self->late && GST_BUFFER_DURATION_IS_VALID (buffer))
        self->heard += GST_BUFFER_DURATION (buffer);
      return flow == GST_FLOW_OK || flow == GST_FLOW_FLUSHING || flow == GST_FLOW_EOS;
    }
  caps = GST_EVENT_TYPE (item) == GST_EVENT_CAPS;
  gst_pad_push_event (self->from, item);
  if (caps)
    {
      g_mutex_lock (&lock);
      sound->ready = TRUE;
      g_cond_broadcast (&changed);
      g_mutex_unlock (&lock);
    }
  return TRUE;
}

/* What it has is not wanted any more; the segment that comes next has still to be told. */
static void
output_flush (Output *self)
{
  gst_pad_push_event (self->from, gst_event_new_flush_start ());
  gst_pad_push_event (self->from, gst_event_new_flush_stop (TRUE));
}

/* With the lock, that it lets go of: the film plays, or stands still. */
static gboolean
output_move (Output *self, Sound *sound)
{
  gboolean playing = sound->playing;
  GstClockTime base = sound->base;
  g_autoptr (GstClock) clock = sound->clock != NULL ? gst_object_ref (sound->clock) : NULL;

  sound->moved = FALSE;
  begin (sound);
  if (playing)
    {
      gst_object_replace ((GstObject **) &self->clock, GST_OBJECT (clock));
      self->base = base;
      gst_pipeline_use_clock (GST_PIPELINE (self->pipeline), clock);
      gst_element_set_base_time (self->pipeline, base);
    }
  return gst_element_set_state (self->pipeline, playing ? GST_STATE_PLAYING : GST_STATE_PAUSED) != GST_STATE_CHANGE_FAILURE;
}

/* With the lock: there is no output, or it is broken. FALSE: it is not to be looked for now. */
static gboolean
wait_for_retry (Sound *sound, gint64 until)
{
  if (sound->since == 0)
    sound->since = g_get_monotonic_time ();
  sound->ready = TRUE;
  g_cond_broadcast (&changed);
  while (!has_to_leave (sound) && g_get_monotonic_time () < until)
    g_cond_wait_until (&changed, &lock, until);
  return !has_to_leave (sound);
}

/* For as long as SOUND has the output. */
static void
sound_play (Sound *sound, Output *out)
{
  gint64 tried = g_get_monotonic_time ();
  gboolean good = output_open (out, sound);

  g_mutex_lock (&lock);
  sound->moved = TRUE;
  g_mutex_unlock (&lock);
  for (;;)
    {
      g_mutex_lock (&lock);
      good = good && !sound->broken;
      if (!has_to_leave (sound) && (!good || (out->late && !sound->flush)))
        {
          gboolean again = good || wait_for_retry (sound, tried + RETRY_USEC);

          /* Since when it was waited for is not forgotten yet: when this waits as well, that is all one silence. */
          g_mutex_unlock (&lock);
          if (!again)
            continue;
          if (!good || out->heard > HEARD_BEFORE)
            {
              output_close (out);
              tried = g_get_monotonic_time ();
              good = output_open (out, sound);
            }
          else
            {
              output_flush (out);
              gst_pad_push_event (out->from, gst_event_ref (out->kept[SEGMENT]));
              out->late = FALSE;
            }
          g_mutex_lock (&lock);
          sound->moved = TRUE;
          g_mutex_unlock (&lock);
          continue;
        }
      if (!has_to_leave (sound))
        sound->since = 0;
      while (!has_work (sound))
        g_cond_wait (&changed, &lock);
      if (has_to_leave (sound))
        {
          sound->since = 0;
          g_mutex_unlock (&lock);
          break;
        }
      if (sound->broken)
        g_mutex_unlock (&lock);
      else if (sound->flush)
        {
          sound->flush = FALSE;
          out->late = FALSE;
          begin (sound);
          gst_clear_event (&out->kept[SEGMENT]);
          output_flush (out);
        }
      else if (sound->moved)
        good = output_move (out, sound);
      else
        {
          gpointer item = g_queue_pop_head (&sound->items);

          if (GST_IS_BUFFER (item) && GST_BUFFER_DURATION_IS_VALID (item))
            sound->waiting -= MIN (sound->waiting, GST_BUFFER_DURATION (item));
          begin (sound);
          if (GST_IS_EVENT (item))
            output_keep (out, item);
          good = output_take (out, sound, item);
        }
    }
  output_close (out);
}

static gpointer
sound_thread (gpointer data)
{
  Sound *sound = data;
  Output out = { 0 };

  g_mutex_lock (&lock);
  while (!sound->over)
    {
      n_waiting++;
      g_cond_broadcast (&changed);
      while (taken && !sound->over)
        g_cond_wait (&changed, &lock);
      n_waiting--;
      if (sound->over)
        break;
      taken = TRUE;
      g_mutex_unlock (&lock);
      sound_play (sound, &out);
      g_mutex_lock (&lock);
      taken = FALSE;
      g_cond_broadcast (&changed);
      /* Another one has it now. */
      while (!sound->over && !sound->playing)
        g_cond_wait (&changed, &lock);
      sound->since = g_get_monotonic_time ();
    }
  g_mutex_unlock (&lock);
  g_clear_pointer (&out.clock, gst_object_unref);
  for (guint i = 0; i < N_KEPT; i++)
    gst_clear_event (&out.kept[i]);
  sound_unref (sound);
  return NULL;
}

/* The film */

#define BANYAN_TYPE_SOUND (banyan_sound_get_type ())
G_DECLARE_FINAL_TYPE (BanyanSound, banyan_sound, BANYAN, SOUND, GstBin)

struct _BanyanSound
{
  GstBin parent_instance;

  GstElement *volume;
  Sound *sound; /* NULL: it is not open */
};

G_DEFINE_FINAL_TYPE (BanyanSound, banyan_sound, GST_TYPE_BIN)

static gboolean
sound_tell (gpointer data)
{
  Sound *sound = data;
  gboolean over, silent;

  g_mutex_lock (&lock);
  over = sound->over;
  silent = sound->silent;
  g_mutex_unlock (&lock);
  /* Of a film that is closed nobody wants to hear. */
  if (!over)
    {
      g_debug ("%s", silent ? "nobody takes the sound" : "the sound is taken");
      told (silent, told_data);
    }
  return G_SOURCE_REMOVE;
}

/* With the lock. */
static void
sound_look (Sound *sound)
{
  gboolean silent = is_stuck (sound);

  if (silent == sound->silent)
    return;
  sound->silent = silent;
  g_idle_add_full (G_PRIORITY_DEFAULT, sound_tell, g_atomic_rc_box_acquire (sound), sound_unref);
}

/* With the lock: the film goes on at another place. What kind of sound it is will not be told again, so that stays. */
static void
sound_forget_items (Sound *sound)
{
  for (GList *each = sound->items.head, *next; each != NULL; each = next)
    {
      next = each->next;
      if (only_tells (each->data) && GST_EVENT_TYPE (each->data) != GST_EVENT_SEGMENT)
        continue;
      gst_mini_object_unref (each->data);
      g_queue_delete_link (&sound->items, each);
    }
  sound->waiting = 0;
}

static GstPadProbeReturn
sound_comes (GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
  BanyanSound *self = data;
  GstMiniObject *item = GST_PAD_PROBE_INFO_DATA (info);
  Sound *sound;
  gboolean first = FALSE;

  g_mutex_lock (&lock);
  sound = self->sound != NULL ? g_atomic_rc_box_acquire (self->sound) : NULL;
  if (sound == NULL)
    {
      g_mutex_unlock (&lock);
      return GST_PAD_PROBE_OK;
    }
  if (GST_IS_BUFFER (item))
    {
      g_queue_push_tail (&sound->items, gst_mini_object_ref (item));
      if (GST_BUFFER_DURATION_IS_VALID (item))
        sound->waiting += GST_BUFFER_DURATION (item);
      sound_forget_buffers (sound, MOST_WAITING);
      sound_look (sound);
    }
  else
    switch (GST_EVENT_TYPE (item))
      {
      case GST_EVENT_FLUSH_START:
        sound_forget_items (sound);
        sound->flush = TRUE;
        break;
      case GST_EVENT_CAPS:
        first = !sound->ready;
        G_GNUC_FALLTHROUGH;
      case GST_EVENT_STREAM_START:
      case GST_EVENT_SEGMENT:
      case GST_EVENT_GAP:
      case GST_EVENT_EOS:
        g_queue_push_tail (&sound->items, gst_mini_object_ref (item));
        break;
      default:
        break;
      }
  g_cond_broadcast (&changed);
  if (first)
    {
      gint64 until = g_get_monotonic_time () + START_USEC;

      while (!sound->ready && !sound->over && g_cond_wait_until (&changed, &lock, until))
        ;
    }
  g_mutex_unlock (&lock);
  sound_unref (sound);
  return GST_PAD_PROBE_OK;
}

static void
volume_changed (GstElement *volume, GParamSpec *pspec, BanyanSound *self)
{
  double level;
  gboolean mute;
  g_autoptr (GstElement) other = NULL;

  g_object_get (volume, "volume", &level, "mute", &mute, NULL);
  g_mutex_lock (&lock);
  if (self->sound != NULL)
    {
      self->sound->level = level;
      self->sound->mute = mute;
      other = self->sound->volume != NULL ? gst_object_ref (self->sound->volume) : NULL;
    }
  g_mutex_unlock (&lock);
  if (other != NULL)
    g_object_set (other, "volume", level, "mute", mute, NULL);
}

static void
banyan_sound_open (BanyanSound *self)
{
  Sound *sound = g_atomic_rc_box_new0 (Sound);

  g_queue_init (&sound->items);
  g_object_get (self->volume, "volume", &sound->level, "mute", &sound->mute, NULL);
  /* Until it has the output it is as one that is not taken. */
  sound->since = g_get_monotonic_time ();
  g_mutex_lock (&lock);
  self->sound = sound;
  g_mutex_unlock (&lock);
  g_thread_unref (g_thread_new ("sound", sound_thread, g_atomic_rc_box_acquire (sound)));
}

static void
banyan_sound_close (BanyanSound *self)
{
  Sound *sound;

  g_mutex_lock (&lock);
  sound = g_steal_pointer (&self->sound);
  if (sound != NULL)
    {
      sound->over = TRUE;
      sound_forget_items (sound);
      g_cond_broadcast (&changed);
    }
  g_mutex_unlock (&lock);
  if (sound != NULL)
    sound_unref (sound);
}

static void
banyan_sound_move (BanyanSound *self, gboolean playing)
{
  g_autoptr (GstClock) clock = gst_element_get_clock (GST_ELEMENT (self));

  g_mutex_lock (&lock);
  if (self->sound != NULL)
    {
      self->sound->playing = playing;
      self->sound->moved = TRUE;
      self->sound->base = gst_element_get_base_time (GST_ELEMENT (self));
      gst_object_replace ((GstObject **) &self->sound->clock, (GstObject *) clock);
      g_cond_broadcast (&changed);
    }
  g_mutex_unlock (&lock);
}

static GstStateChangeReturn
banyan_sound_change_state (GstElement *element, GstStateChange transition)
{
  BanyanSound *self = BANYAN_SOUND (element);
  GstStateChangeReturn result;

  if (transition == GST_STATE_CHANGE_READY_TO_PAUSED)
    banyan_sound_open (self);
  else if (transition == GST_STATE_CHANGE_PAUSED_TO_PLAYING)
    banyan_sound_move (self, TRUE);
  else if (transition == GST_STATE_CHANGE_PLAYING_TO_PAUSED)
    banyan_sound_move (self, FALSE);
  else if (transition == GST_STATE_CHANGE_PAUSED_TO_READY)
    banyan_sound_close (self);
  result = GST_ELEMENT_CLASS (banyan_sound_parent_class)->change_state (element, transition);
  if (result == GST_STATE_CHANGE_FAILURE && transition == GST_STATE_CHANGE_READY_TO_PAUSED)
    banyan_sound_close (self);
  return result;
}

static void
banyan_sound_dispose (GObject *object)
{
  banyan_sound_close (BANYAN_SOUND (object));
  G_OBJECT_CLASS (banyan_sound_parent_class)->dispose (object);
}

static void
banyan_sound_class_init (BanyanSoundClass *klass)
{
  static GstStaticPadTemplate sink = GST_STATIC_PAD_TEMPLATE ("sink", GST_PAD_SINK, GST_PAD_ALWAYS, GST_STATIC_CAPS ("audio/x-raw"));

  G_OBJECT_CLASS (klass)->dispose = banyan_sound_dispose;
  GST_ELEMENT_CLASS (klass)->change_state = banyan_sound_change_state;
  gst_element_class_add_static_pad_template (GST_ELEMENT_CLASS (klass), &sink);
  gst_element_class_set_static_metadata (GST_ELEMENT_CLASS (klass), "Sound beside the film", "Sink/Audio",
                                         "Plays sound in a thread the film does not wait for", "The Dodotux authors");
}

static void
banyan_sound_init (BanyanSound *self)
{
  GstElement *queue = gst_element_factory_make ("queue", NULL), *sink = gst_element_factory_make ("fakesink", NULL);
  g_autoptr (GstPad) pad = NULL;

  /* GTK sets the volume of what it finds in here that has one. */
  self->volume = gst_element_factory_make ("volume", NULL);
  g_object_set (queue, "max-size-buffers", 0, "max-size-bytes", 0, "max-size-time", (guint64) LEAD, "silent", TRUE, NULL);
  g_object_set (sink, "sync", TRUE, "enable-last-sample", FALSE, "silent", TRUE, NULL);
  gst_bin_add_many (GST_BIN (self), queue, self->volume, sink, NULL);
  gst_element_link_many (queue, self->volume, sink, NULL);
  g_signal_connect (self->volume, "notify::volume", G_CALLBACK (volume_changed), self);
  g_signal_connect (self->volume, "notify::mute", G_CALLBACK (volume_changed), self);
  pad = gst_element_get_static_pad (queue, "sink");
  gst_pad_add_probe (pad, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM | GST_PAD_PROBE_TYPE_EVENT_FLUSH, sound_comes, self, NULL);
  gst_element_add_pad (GST_ELEMENT (self), gst_ghost_pad_new ("sink", pad));
}

/* From now on sound goes this way, whoever plays it in this process. Once, after gst_init(). FUNC is called in the main thread. */
void
banyan_sound_set_up (BanyanSoundFunc func, gpointer data)
{
  g_autoptr (GstElementFactory) found = gst_element_factory_find ("autoaudiosink");
  g_autoptr (GstElementFactory) volume = gst_element_factory_find ("volume");

  if (found == NULL || volume == NULL)
    return;
  /* Loaded first: with its plugin its name would come back. */
  output = GST_ELEMENT_FACTORY (gst_plugin_feature_load (GST_PLUGIN_FEATURE (found)));
  if (output == NULL)
    return;
  told = func;
  told_data = data;
  gst_element_register (NULL, "autoaudiosink", GST_RANK_NONE, BANYAN_TYPE_SOUND);
}
