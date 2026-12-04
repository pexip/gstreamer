/* GStreamer
 *
 * Helper shared by the vp8enc and vp9enc unit tests: a property read must not
 * wait for the encoder lock.
 *
 * Copyright (C) 2026 Pexip AS.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin St, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#ifndef __VPXENC_PROBE_H__
#define __VPXENC_PROBE_H__

#include <gst/check/gstcheck.h>
#include <gst/check/gstharness.h>
#include <gst/video/video.h>

/* How long a property read may take once the encoder lock is held elsewhere.
 * It only runs out when the read is stuck behind that lock. */
#define VPXENC_PROBE_READ_TIMEOUT (5 * G_TIME_SPAN_SECOND)

typedef struct
{
  GstHarness *h;
  GParamSpec *pspec;

  GMutex lock;
  GCond cond;
  /* The encoder posted an error and the bus handler holds the streaming
   * thread, which owns the encoder lock, until release is set */
  gboolean error_posted;
  gboolean release;
  gboolean caps_done;
  gboolean read_done;
} VpxEncProbe;

static GstBusSyncReply
vpxenc_probe_bus_handler (G_GNUC_UNUSED GstBus * bus, GstMessage * message,
    gpointer user_data)
{
  VpxEncProbe *p = user_data;

  if (GST_MESSAGE_TYPE (message) == GST_MESSAGE_ERROR) {
    g_mutex_lock (&p->lock);
    p->error_posted = TRUE;
    g_cond_broadcast (&p->cond);
    while (!p->release)
      g_cond_wait (&p->cond, &p->lock);
    g_mutex_unlock (&p->lock);
  }

  /* The handler owns the message when it drops it */
  gst_message_unref (message);

  return GST_BUS_DROP;
}

static gpointer
vpxenc_probe_set_caps (gpointer data)
{
  VpxEncProbe *p = data;
  GstCaps *caps = gst_caps_new_simple ("video/x-raw",
      "format", G_TYPE_STRING, "I420", "width", G_TYPE_INT, 320,
      "height", G_TYPE_INT, 240, "framerate", GST_TYPE_FRACTION, 30, 1, NULL);

  /* The result says nothing: errors of sticky events are only reported by
   * the data flow that follows */
  gst_pad_push_event (p->h->srcpad, gst_event_new_caps (caps));
  gst_caps_unref (caps);

  g_mutex_lock (&p->lock);
  p->caps_done = TRUE;
  g_cond_broadcast (&p->cond);
  g_mutex_unlock (&p->lock);

  return NULL;
}

static gpointer
vpxenc_probe_read_property (gpointer data)
{
  VpxEncProbe *p = data;
  GValue value = G_VALUE_INIT;

  g_value_init (&value, p->pspec->value_type);
  g_object_get_property (G_OBJECT (p->h->element), p->pspec->name, &value);
  g_value_unset (&value);

  g_mutex_lock (&p->lock);
  p->read_done = TRUE;
  g_cond_broadcast (&p->cond);
  g_mutex_unlock (&p->lock);

  return NULL;
}

/* Reading @property of a @factory element from the application thread must
 * not wait while the streaming thread owns the encoder lock, which it does
 * across vpx_codec_encode() and vpx_codec_enc_init().
 *
 * A minimum quantizer above the maximum makes vpx_codec_enc_init() fail while
 * the caps are set. The encoder posts its error from inside set_format with
 * the encoder lock taken, and the bus handler keeps the thread there. The
 * property is read from another thread meanwhile, so that a read that waits
 * for the lock fails the test instead of hanging it. */
static void
vpxenc_check_property_read_while_encoder_locked (const gchar * factory,
    const gchar * property)
{
  VpxEncProbe p = { 0, };
  GstHarness *h = gst_harness_new (factory);
  GstBus *bus = gst_bus_new ();
  GThread *caps_thread, *read_thread = NULL;
  gboolean blocked, returned = FALSE;

  p.h = h;
  p.pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (h->element),
      property);
  fail_unless (p.pspec != NULL, "%s has no property %s", factory, property);
  g_mutex_init (&p.lock);
  g_cond_init (&p.cond);

  g_object_set (h->element, "min-quantizer", 40, "max-quantizer", 10, NULL);
  gst_bus_set_sync_handler (bus, vpxenc_probe_bus_handler, &p, NULL);
  gst_element_set_bus (h->element, bus);

  caps_thread = g_thread_new ("vpxenc-probe-caps", vpxenc_probe_set_caps, &p);

  g_mutex_lock (&p.lock);
  while (!p.error_posted && !p.caps_done)
    g_cond_wait (&p.cond, &p.lock);
  blocked = p.error_posted;
  g_mutex_unlock (&p.lock);

  if (blocked) {
    gint64 end_time = g_get_monotonic_time () + VPXENC_PROBE_READ_TIMEOUT;

    read_thread = g_thread_new ("vpxenc-probe-read",
        vpxenc_probe_read_property, &p);

    g_mutex_lock (&p.lock);
    while (!p.read_done) {
      if (!g_cond_wait_until (&p.cond, &p.lock, end_time))
        break;
    }
    returned = p.read_done;
    /* Let the streaming thread go on, also when the read is stuck behind it */
    p.release = TRUE;
    g_cond_broadcast (&p.cond);
    g_mutex_unlock (&p.lock);
  }

  g_thread_join (caps_thread);
  if (read_thread)
    g_thread_join (read_thread);

  gst_element_set_bus (h->element, NULL);
  gst_object_unref (bus);
  gst_harness_teardown (h);
  g_mutex_clear (&p.lock);
  g_cond_clear (&p.cond);

  fail_unless (blocked, "%s did not post an error with an invalid "
      "configuration", factory);
  fail_unless (returned, "reading %s waited for the encoder lock", property);
}

#endif /* __VPXENC_PROBE_H__ */
