/* GStreamer
 *
 * Unit test for Apple VideoToolbox decoder (vtdec)
 * Copyright (C) 2026 Pexip AS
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

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <gst/gst.h>
#include <gst/app/gstappsrc.h>
#include <gst/app/gstappsink.h>
#include <gst/check/gstcheck.h>
#include <gst/video/video.h>

/* More than GST_VTDEC_DPB_MAX_SIZE (16) so vtdec always emits decoded frames
 * before draining regardless of the H.264 DPB size chosen by the encoder. */
#define TEST_FRAMES_PER_ROUND 18

typedef struct
{
  gint mismatches;
  gint total_frames;
  gint latest_sink_width;
  gint reconfigures_during_drain;
} FrameCheckData;

static GstPadProbeReturn
check_sink_caps_probe (GstPad * pad, GstPadProbeInfo * info, gpointer user_data)
{
  FrameCheckData *data = user_data;
  GstEvent *event = GST_PAD_PROBE_INFO_EVENT (info);

  (void) pad;
  if (event && GST_EVENT_TYPE (event) == GST_EVENT_CAPS) {
    GstCaps *caps = NULL;
    GstVideoInfo vinfo;

    gst_event_parse_caps (event, &caps);
    if (caps && gst_video_info_from_caps (&vinfo, caps))
      g_atomic_int_set (&data->latest_sink_width, vinfo.width);
  }

  return GST_PAD_PROBE_OK;
}

static GstPadProbeReturn
check_meta_probe (GstPad * pad, GstPadProbeInfo * info, gpointer user_data)
{
  FrameCheckData *data = user_data;
  GstBuffer *buf = GST_PAD_PROBE_INFO_BUFFER (info);
  GstCaps *caps = gst_pad_get_current_caps (pad);

  if (caps && buf) {
    GstVideoInfo vinfo;
    GstVideoMeta *meta = gst_buffer_get_video_meta (buf);

    if (gst_video_info_from_caps (&vinfo, caps) && meta) {
      gint sink_w = g_atomic_int_get (&data->latest_sink_width);

      g_atomic_int_inc (&data->total_frames);
      if ((gint) meta->width != vinfo.width
          || (gint) meta->height != vinfo.height) {
        GST_ERROR_OBJECT (pad,
            "VideoMeta/caps dimension mismatch: caps=%dx%d meta=%ux%u",
            vinfo.width, vinfo.height, meta->width, meta->height);
        g_atomic_int_inc (&data->mismatches);
      }

      /* Send RECONFIGURE synchronously from the output loop thread so the next
       * finish_frame() call during a format-change drain hits vtdec's
       * negotiation deferral guard. */
      gst_pad_send_event (pad, gst_event_new_reconfigure ());
      if (sink_w != 0 && sink_w != vinfo.width)
        g_atomic_int_inc (&data->reconfigures_during_drain);
    }
    gst_caps_unref (caps);
  }

  return GST_PAD_PROBE_OK;
}

static GstBufferList *
encode_h264_frames (gint width, gint height, gint nframes,
    GstCaps ** out_caps, GstClockTime * pts)
{
  GstElement *pipe, *src, *enc, *parse, *sink;
  GstCaps *avc_caps, *icaps;
  GstVideoInfo vi;
  GstBufferList *bl;
  gint i;

  pipe = gst_pipeline_new (NULL);
  src = gst_element_factory_make ("appsrc", NULL);
  enc = gst_element_factory_make ("vtenc_h264", NULL);
  parse = gst_element_factory_make ("h264parse", NULL);
  sink = gst_element_factory_make ("appsink", NULL);
  fail_unless (src && enc && parse && sink);

  g_object_set (enc, "realtime", TRUE, "allow-frame-reordering", FALSE, NULL);
  gst_bin_add_many (GST_BIN (pipe), src, enc, parse, sink, NULL);

  avc_caps =
      gst_caps_from_string ("video/x-h264,stream-format=avc,alignment=au");
  fail_unless (gst_element_link_many (src, enc, parse, NULL));
  fail_unless (gst_element_link_filtered (parse, sink, avc_caps));
  gst_caps_unref (avc_caps);

  gst_video_info_set_format (&vi, GST_VIDEO_FORMAT_NV12, width, height);
  vi.fps_n = 30;
  vi.fps_d = 1;
  icaps = gst_video_info_to_caps (&vi);
  g_object_set (src, "caps", icaps, "format", GST_FORMAT_TIME, NULL);
  gst_caps_unref (icaps);

  fail_unless (gst_element_set_state (pipe, GST_STATE_PLAYING) !=
      GST_STATE_CHANGE_FAILURE);

  for (i = 0; i < nframes; i++) {
    GstBuffer *b = gst_buffer_new_allocate (NULL, vi.size, NULL);

    gst_buffer_memset (b, 0, (i * 17) & 0xff, vi.size);
    GST_BUFFER_PTS (b) = *pts;
    GST_BUFFER_DURATION (b) = GST_SECOND / 30;
    *pts += GST_SECOND / 30;
    fail_unless_equals_int (gst_app_src_push_buffer (GST_APP_SRC (src), b),
        GST_FLOW_OK);
  }
  fail_unless_equals_int (gst_app_src_end_of_stream (GST_APP_SRC (src)),
      GST_FLOW_OK);

  bl = gst_buffer_list_new ();
  for (;;) {
    GstSample *s = gst_app_sink_pull_sample (GST_APP_SINK (sink));

    if (!s)
      break;
    if (!*out_caps)
      *out_caps = gst_caps_ref (gst_sample_get_caps (s));
    gst_buffer_list_add (bl, gst_buffer_ref (gst_sample_get_buffer (s)));
    gst_sample_unref (s);
  }

  gst_element_set_state (pipe, GST_STATE_NULL);
  gst_object_unref (pipe);
  return bl;
}

static GstElement *
make_vtdec_pipeline (GstElement ** out_src, GstElement ** out_dec)
{
  GstElement *pipe = gst_pipeline_new (NULL);
  GstElement *src = gst_element_factory_make ("appsrc", NULL);
  GstElement *dec = gst_element_factory_make ("vtdec", NULL);
  GstElement *sink = gst_element_factory_make ("fakesink", NULL);

  fail_unless (src && dec && sink);
  g_object_set (sink, "sync", FALSE, NULL);
  gst_bin_add_many (GST_BIN (pipe), src, dec, sink, NULL);
  fail_unless (gst_element_link_many (src, dec, sink, NULL));

  *out_src = src;
  *out_dec = dec;
  return pipe;
}

static void
push_frames (GstElement * src, GstCaps * caps, GstBufferList * bl,
    guint limit, GstClockTime * pts)
{
  guint i, count = MIN (limit, gst_buffer_list_length (bl));

  g_object_set (src, "caps", caps, NULL);

  for (i = 0; i < count; i++) {
    GstBuffer *b = gst_buffer_copy (gst_buffer_list_get (bl, i));

    GST_BUFFER_PTS (b) = *pts;
    GST_BUFFER_DURATION (b) = GST_SECOND / 30;
    *pts += GST_SECOND / 30;
    fail_unless_equals_int (gst_app_src_push_buffer (GST_APP_SRC (src), b),
        GST_FLOW_OK);
  }
}

GST_START_TEST (test_vtdec_resolution_change_reconfigure)
{
  GstClockTime pts = 0;
  GstCaps *caps_hi = NULL, *caps_lo = NULL;
  GstBufferList *bl_hi, *bl_lo;
  GstElement *pipe, *src, *dec;
  GstPad *srcpad, *sinkpad;
  GstMessage *msg;
  FrameCheckData check_data = { 0 };
  gint round;

  bl_hi = encode_h264_frames (640, 360, TEST_FRAMES_PER_ROUND, &caps_hi, &pts);
  bl_lo = encode_h264_frames (320, 180, TEST_FRAMES_PER_ROUND, &caps_lo, &pts);
  fail_unless (caps_hi != NULL && caps_lo != NULL);

  pipe = make_vtdec_pipeline (&src, &dec);
  srcpad = gst_element_get_static_pad (dec, "src");
  sinkpad = gst_element_get_static_pad (dec, "sink");
  gst_pad_add_probe (srcpad, GST_PAD_PROBE_TYPE_BUFFER, check_meta_probe,
      &check_data, NULL);
  gst_pad_add_probe (sinkpad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
      check_sink_caps_probe, &check_data, NULL);

  fail_unless (gst_element_set_state (pipe, GST_STATE_PLAYING) !=
      GST_STATE_CHANGE_FAILURE);

  for (round = 0; round < 20; round++) {
    GstCaps *c = (round % 2 == 0) ? caps_hi : caps_lo;
    GstBufferList *bl = (round % 2 == 0) ? bl_hi : bl_lo;

    push_frames (src, c, bl, G_MAXUINT, &pts);
  }

  fail_unless_equals_int (gst_app_src_end_of_stream (GST_APP_SRC (src)),
      GST_FLOW_OK);
  msg = gst_bus_timed_pop_filtered (GST_ELEMENT_BUS (pipe), 10 * GST_SECOND,
      GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
  fail_unless (msg != NULL);
  fail_unless_equals_int (GST_MESSAGE_TYPE (msg), GST_MESSAGE_EOS);
  gst_message_unref (msg);

  gst_element_set_state (pipe, GST_STATE_NULL);
  gst_object_unref (srcpad);
  gst_object_unref (sinkpad);
  gst_object_unref (pipe);
  gst_buffer_list_unref (bl_hi);
  gst_buffer_list_unref (bl_lo);
  gst_caps_unref (caps_hi);
  gst_caps_unref (caps_lo);

  fail_unless (g_atomic_int_get (&check_data.total_frames) > 0);
  fail_unless (g_atomic_int_get (&check_data.reconfigures_during_drain) > 0);
  fail_unless_equals_int (g_atomic_int_get (&check_data.mismatches), 0);
}

GST_END_TEST;

typedef struct
{
  GMutex lock;
  GCond cond;
  gboolean saw_hi_frame;
  gboolean saw_lo_caps;
} StopRestartSync;

static void
wait_for_flag (StopRestartSync * sync, gboolean * flag, const gchar * what)
{
  gint64 deadline = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;

  g_mutex_lock (&sync->lock);
  while (!*flag)
    fail_unless (g_cond_wait_until (&sync->cond, &sync->lock, deadline),
        "timed out waiting for %s", what);
  g_mutex_unlock (&sync->lock);
}

static GstPadProbeReturn
stop_restart_src_probe (GstPad * pad, GstPadProbeInfo * info,
    gpointer user_data)
{
  StopRestartSync *sync = user_data;
  GstCaps *caps = gst_pad_get_current_caps (pad);

  (void) info;
  if (caps) {
    GstVideoInfo vinfo;

    if (gst_video_info_from_caps (&vinfo, caps) && vinfo.width == 640
        && vinfo.height == 360) {
      g_mutex_lock (&sync->lock);
      sync->saw_hi_frame = TRUE;
      g_cond_broadcast (&sync->cond);
      g_mutex_unlock (&sync->lock);
    }
    gst_caps_unref (caps);
  }

  return GST_PAD_PROBE_OK;
}

static GstPadProbeReturn
stop_restart_sink_event_probe (GstPad * pad, GstPadProbeInfo * info,
    gpointer user_data)
{
  StopRestartSync *sync = user_data;
  GstEvent *event = GST_PAD_PROBE_INFO_EVENT (info);

  (void) pad;
  if (event && GST_EVENT_TYPE (event) == GST_EVENT_CAPS) {
    GstCaps *caps = NULL;
    GstVideoInfo vinfo;

    gst_event_parse_caps (event, &caps);
    if (caps && gst_video_info_from_caps (&vinfo, caps) && vinfo.width == 320
        && vinfo.height == 180) {
      g_mutex_lock (&sync->lock);
      sync->saw_lo_caps = TRUE;
      g_cond_broadcast (&sync->cond);
      g_mutex_unlock (&sync->lock);
    }
  }

  return GST_PAD_PROBE_OK;
}

GST_START_TEST (test_vtdec_stop_during_resolution_change)
{
  GstClockTime pts = 0;
  GstCaps *caps_hi = NULL, *caps_lo = NULL;
  GstBufferList *bl_hi, *bl_lo;
  GstElement *pipe, *src, *dec;
  GstPad *srcpad, *sinkpad;
  StopRestartSync sync = { 0 };
  gint round;

  g_mutex_init (&sync.lock);
  g_cond_init (&sync.cond);

  bl_hi = encode_h264_frames (640, 360, TEST_FRAMES_PER_ROUND, &caps_hi, &pts);
  bl_lo = encode_h264_frames (320, 180, 8, &caps_lo, &pts);
  fail_unless (caps_hi != NULL && caps_lo != NULL);

  pipe = make_vtdec_pipeline (&src, &dec);
  srcpad = gst_element_get_static_pad (dec, "src");
  sinkpad = gst_element_get_static_pad (dec, "sink");
  gst_pad_add_probe (srcpad, GST_PAD_PROBE_TYPE_BUFFER,
      stop_restart_src_probe, &sync, NULL);
  gst_pad_add_probe (sinkpad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
      stop_restart_sink_event_probe, &sync, NULL);

  for (round = 0; round < 5; round++) {
    g_mutex_lock (&sync.lock);
    sync.saw_hi_frame = FALSE;
    sync.saw_lo_caps = FALSE;
    g_mutex_unlock (&sync.lock);

    fail_unless (gst_element_set_state (pipe, GST_STATE_PLAYING) !=
        GST_STATE_CHANGE_FAILURE);
    push_frames (src, caps_hi, bl_hi, G_MAXUINT, &pts);
    wait_for_flag (&sync, &sync.saw_hi_frame, "decoded 640x360 frame");

    g_mutex_lock (&sync.lock);
    sync.saw_lo_caps = FALSE;
    g_mutex_unlock (&sync.lock);

    push_frames (src, caps_lo, bl_lo, 4, &pts);
    wait_for_flag (&sync, &sync.saw_lo_caps, "320x180 caps on vtdec");

    fail_unless_equals_int (gst_element_set_state (pipe, GST_STATE_NULL),
        GST_STATE_CHANGE_SUCCESS);
  }

  /* Verify decoding resumes cleanly after the final stop. */
  g_mutex_lock (&sync.lock);
  sync.saw_hi_frame = FALSE;
  g_mutex_unlock (&sync.lock);
  fail_unless (gst_element_set_state (pipe, GST_STATE_PLAYING) !=
      GST_STATE_CHANGE_FAILURE);
  push_frames (src, caps_hi, bl_hi, G_MAXUINT, &pts);
  wait_for_flag (&sync, &sync.saw_hi_frame, "decoded frame after restart");
  fail_unless_equals_int (gst_element_set_state (pipe, GST_STATE_NULL),
      GST_STATE_CHANGE_SUCCESS);

  gst_object_unref (srcpad);
  gst_object_unref (sinkpad);
  gst_object_unref (pipe);
  gst_buffer_list_unref (bl_hi);
  gst_buffer_list_unref (bl_lo);
  gst_caps_unref (caps_hi);
  gst_caps_unref (caps_lo);
  g_mutex_clear (&sync.lock);
  g_cond_clear (&sync.cond);
}

GST_END_TEST;

static Suite *
vtdec_suite (void)
{
  Suite *s = suite_create ("vtdec");
  TCase *tc_chain = tcase_create ("general");

  suite_add_tcase (s, tc_chain);
  tcase_add_test (tc_chain, test_vtdec_resolution_change_reconfigure);
  tcase_add_test (tc_chain, test_vtdec_stop_during_resolution_change);

  return s;
}

GST_CHECK_MAIN (vtdec);
