/* GStreamer
 *
 * unit test for gstrtpsession
 *
 * Copyright (C) <2009> Wim Taymans <wim.taymans@gmail.com>
 * Copyright (C) 2013 Collabora Ltd.
 * Copyright (C) <2018> Havard Graff <havard@pexip.com>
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
#ifndef GLIB_DISABLE_DEPRECATION_WARNINGS
#  define GLIB_DISABLE_DEPRECATION_WARNINGS
#endif

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <gst/check/gstharness.h>
#include <gst/check/gstcheck.h>
#include <gst/check/gsttestclock.h>
#include <gst/check/gstharness.h>

#include <gst/rtp/gstrtpbuffer.h>
#include <gst/rtp/gstrtcpbuffer.h>
#include <gst/rtp/gstrtprepairmeta.h>
#include <gst/rtp/gstrtphdrext.h>
#include <gst/net/gstnet.h>
#include <gst/net/gstnetaddressmeta.h>
#include <gst/video/video.h>

#ifdef HAVE_VALGRIND
# include <valgrind/valgrind.h>
#else
# define RUNNING_ON_VALGRIND 0
#endif

#define TEST_BUF_CLOCK_RATE 8000
#define TEST_BUF_PT 0
#define TEST_BUF_SSRC 0x01BADBAD
#define TEST_BUF_MS  20
#define TEST_BUF_DURATION (TEST_BUF_MS * GST_MSECOND)
#define TEST_BUF_BPS 532800
/* Buffer content size from BPS
 * 28 -- udp + ip header;
 * 12 -- minimal rtp packet header;
 * 12 -- magigc number in TWCC stats makes packet size reading equal to
 *    wireshark values.
 */
#define TEST_BUF_PAYLOAD_SZ (TEST_BUF_BPS * TEST_BUF_MS / (1000 * 8) - 28 - 12 - 12)
#define TEST_RTP_TS_DURATION (TEST_BUF_CLOCK_RATE * TEST_BUF_MS / 1000)

#define TEST_TWCC_EXT_ID 5
#define TWCC_EXTMAP_STR "http://www.ietf.org/id/draft-holmer-rmcat-transport-wide-cc-extensions-01"

#define TEST_RTX_BUF_PT   100
#define TEST_RTX_BUF_SSRC 0xd3add3ad

#define BASE_SEQNUM 0xFF00

static GstCaps *
generate_caps (guint8 payload_type)
{
  return gst_caps_new_simple ("application/x-rtp",
      "clock-rate", G_TYPE_INT, TEST_BUF_CLOCK_RATE,
      "payload", G_TYPE_INT, payload_type, NULL);
}

static GstBuffer *
generate_test_buffer_full (GstClockTime ts,
    guint seqnum, guint32 rtp_ts, guint ssrc,
    gboolean marker_bit, guint8 payload_type, guint8 twcc_ext_id,
    guint16 twcc_seqnum,
    gint idx, gint rpkts_num,
    guint32 protects_ssrc, guint16 * protects_seqnums,
    guint32 * protects_timestamps, guint8 protects_len)
{
  GstBuffer *buf;
  guint8 *payload;
  guint i;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  buf = gst_rtp_buffer_new_allocate (TEST_BUF_PAYLOAD_SZ, 0, 0);
  GST_BUFFER_PTS (buf) = ts;
  GST_BUFFER_DTS (buf) = ts;

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);
  gst_rtp_buffer_set_payload_type (&rtp, payload_type);
  gst_rtp_buffer_set_seq (&rtp, seqnum);
  gst_rtp_buffer_set_timestamp (&rtp, rtp_ts);
  gst_rtp_buffer_set_ssrc (&rtp, ssrc);
  gst_rtp_buffer_set_marker (&rtp, marker_bit);

  payload = gst_rtp_buffer_get_payload (&rtp);
  for (i = 0; i < TEST_BUF_PAYLOAD_SZ; i++)
    payload[i] = 0xff;

  if (twcc_ext_id > 0) {
    guint8 twcc_seqnum_be[2];
    GST_WRITE_UINT16_BE (twcc_seqnum_be, twcc_seqnum);
    gst_rtp_buffer_add_extension_onebyte_header (&rtp, twcc_ext_id,
        twcc_seqnum_be, sizeof (twcc_seqnum_be));
  }

  gst_rtp_buffer_unmap (&rtp);
  gst_rtp_repair_meta_add (buf, idx, rpkts_num,
      protects_ssrc, protects_seqnums, protects_timestamps, protects_len);

  return buf;
}

static GstBuffer *
generate_test_buffer (guint seqnum, guint ssrc)
{
  return generate_test_buffer_full (seqnum * TEST_BUF_DURATION,
      seqnum, seqnum * TEST_RTP_TS_DURATION, ssrc, FALSE, TEST_BUF_PT, 0, 0,
      -1, -1, 0, NULL, NULL, 0);
}

static GstBuffer *
generate_twcc_recv_buffer (guint seqnum,
    GstClockTime arrival_time, gboolean marker_bit)
{
  return generate_test_buffer_full (arrival_time, seqnum,
      seqnum * TEST_RTP_TS_DURATION, TEST_BUF_SSRC, marker_bit, TEST_BUF_PT,
      TEST_TWCC_EXT_ID, seqnum, -1, -1, 0, NULL, NULL, 0);
}

static GstBuffer *
generate_twcc_send_buffer_full (guint seqnum, gboolean marker_bit,
    guint ssrc, guint8 payload_type)
{
  return generate_test_buffer_full (seqnum * TEST_BUF_DURATION,
      seqnum, seqnum * TEST_RTP_TS_DURATION, ssrc, marker_bit,
      payload_type, 0, 0, -1, -1, 0, NULL, NULL, 0);
}

static GstBuffer *
generate_twcc_send_buffer (guint seqnum, gboolean marker_bit)
{
  return generate_twcc_send_buffer_full (seqnum, marker_bit, TEST_BUF_SSRC,
      TEST_BUF_PT);
}

static GstBuffer *
generate_rtx_buffer (guint rtx_seqnum, GstBuffer * buffer)
{
  GstMemory *mem = NULL;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstRTPBuffer new_rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *new_buffer = gst_buffer_new ();
  guint32 orig_ssrc;
  guint16 orig_seqnum;
  guint32 orig_timestamp;
  GstMapInfo map;

  gst_rtp_buffer_map (buffer, GST_MAP_READ, &rtp);
  gst_rtp_buffer_get_payload (&rtp);

  /* copy fixed header */
  mem = gst_memory_copy (rtp.map[0].memory, 0, rtp.size[0]);
  gst_buffer_append_memory (new_buffer, mem);

  /* copy extension if any */
  if (rtp.size[1]) {
    mem = gst_allocator_alloc (NULL, rtp.size[1], NULL);
    gst_memory_map (mem, &map, GST_MAP_WRITE);
    memcpy (map.data, rtp.data[1], rtp.size[1]);
    gst_memory_unmap (mem, &map);
    gst_buffer_append_memory (new_buffer, mem);
  }

  /* copy payload and add OSN just before */
  mem = gst_allocator_alloc (NULL, 2 + rtp.size[2], NULL);

  gst_memory_map (mem, &map, GST_MAP_WRITE);
  GST_WRITE_UINT16_BE (map.data, gst_rtp_buffer_get_seq (&rtp));
  if (rtp.size[2])
    memcpy (map.data + 2, rtp.data[2], rtp.size[2]);
  gst_memory_unmap (mem, &map);
  gst_buffer_append_memory (new_buffer, mem);
  orig_ssrc = gst_rtp_buffer_get_ssrc (&rtp);
  orig_seqnum = gst_rtp_buffer_get_seq (&rtp);
  orig_timestamp = gst_rtp_buffer_get_timestamp (&rtp);

  /* everything needed is copied */
  gst_rtp_buffer_unmap (&rtp);

  gst_rtp_buffer_map (new_buffer, GST_MAP_WRITE, &new_rtp);
  gst_rtp_buffer_set_payload_type (&new_rtp, TEST_RTX_BUF_PT);
  gst_rtp_buffer_set_ssrc (&new_rtp, TEST_RTX_BUF_SSRC);
  gst_rtp_buffer_set_timestamp (&new_rtp, orig_timestamp);
  gst_rtp_buffer_set_seq (&new_rtp, rtx_seqnum);
  gst_rtp_buffer_unmap (&new_rtp);

  gst_rtp_repair_meta_add (new_buffer, 0, 1, orig_ssrc, &orig_seqnum,
      &orig_timestamp, 1);

  /* mark this is a RETRANSMISSION buffer */
  GST_BUFFER_FLAG_SET (new_buffer, GST_RTP_BUFFER_FLAG_RETRANSMISSION);

  return new_buffer;
}

static gint32
read_twcc_seqnum (GstBuffer * buf, guint8 twcc_ext_id)
{
  guint16 twcc_seqnum;
  gpointer ext_data;
  guint ext_size;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  if (!gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp))
    return -1;

  if (!gst_rtp_buffer_get_extension_onebyte_header (&rtp, twcc_ext_id,
          0, &ext_data, &ext_size)) {
    gst_rtp_buffer_unmap (&rtp);
    return -1;
  }

  fail_unless (ext_data != NULL);
  fail_unless (ext_size == 2);

  twcc_seqnum = GST_READ_UINT16_BE (ext_data);
  gst_rtp_buffer_unmap (&rtp);

  return twcc_seqnum;
}

static GstBuffer *
generate_test_buffer_timed (GstClockTime ts, guint seqnum, guint32 rtp_ts)
{
  return generate_test_buffer_full (ts,
      seqnum, rtp_ts, TEST_BUF_SSRC, FALSE, TEST_BUF_PT, 0, 0,
      -1, -1, 0, NULL, NULL, 0);
}

typedef struct
{
  GstHarness *send_rtp_h;
  GstHarness *recv_rtp_h;
  GstHarness *rtcp_h;

  GstElement *session;
  GObject *internal_session;
  GstTestClock *testclock;
  GstCaps *caps;

  GHashTable *pt_to_caps_map;

  gboolean running;
  GMutex lock;
  GstStructure *last_twcc_stats;
  guint timeout_ssrc;
  guint timeout_sender_ssrc;
} SessionHarness;

static GstCaps *
_pt_map_requested (G_GNUC_UNUSED GstElement * element, guint pt, gpointer data)
{
  SessionHarness *h = data;
  GstCaps *caps = g_hash_table_lookup (h->pt_to_caps_map,
      GUINT_TO_POINTER (pt));

  if (caps)
    return gst_caps_copy (caps);

  return gst_caps_copy (h->caps);
}

static void
_on_timeout (G_GNUC_UNUSED GstElement * element, guint ssrc, gpointer data)
{
  SessionHarness *h = data;
  h->timeout_ssrc = ssrc;
}

static void
_on_sender_timeout (G_GNUC_UNUSED GstElement * element,
    guint ssrc, gpointer data)
{
  SessionHarness *h = data;
  h->timeout_sender_ssrc = ssrc;
}

static void
_notify_twcc_stats (GParamSpec * spec G_GNUC_UNUSED,
    GObject * object G_GNUC_UNUSED, gpointer data)
{
  SessionHarness *h = data;
  GstStructure *stats;
  g_object_get (h->session, "twcc-stats", &stats, NULL);

  g_mutex_lock (&h->lock);
  if (h->last_twcc_stats)
    gst_structure_free (h->last_twcc_stats);
  h->last_twcc_stats = stats;
  g_mutex_unlock (&h->lock);
}

static GstStructure *
session_harness_get_twcc_stats_full (SessionHarness * h,
    GstClockTime stats_window_size, GstClockTime stats_window_delay)
{
  GstStructure *ret;
  g_signal_emit_by_name (h->internal_session, "get-twcc-windowed-stats",
      stats_window_size, stats_window_delay, &ret);
  return ret;
}

static GstStructure *
session_harness_get_twcc_stats (SessionHarness * h)
{
  return session_harness_get_twcc_stats_full (h,
      300 * GST_MSECOND, 200 * GST_MSECOND);
}

static SessionHarness *
session_harness_new (void)
{
  SessionHarness *h = g_new0 (SessionHarness, 1);
  h->caps = generate_caps (TEST_BUF_PT);
  g_mutex_init (&h->lock);

  h->pt_to_caps_map =
      g_hash_table_new_full (NULL, NULL, NULL, (GDestroyNotify) gst_caps_unref);

  h->testclock = GST_TEST_CLOCK_CAST (gst_test_clock_new ());
  gst_system_clock_set_default (GST_CLOCK_CAST (h->testclock));

  h->session = gst_element_factory_make ("rtpsession", NULL);
  gst_element_set_clock (h->session, GST_CLOCK_CAST (h->testclock));

  h->send_rtp_h = gst_harness_new_with_element (h->session,
      "send_rtp_sink", "send_rtp_src");
  gst_harness_set_src_caps (h->send_rtp_h, gst_caps_copy (h->caps));

  h->recv_rtp_h = gst_harness_new_with_element (h->session,
      "recv_rtp_sink", "recv_rtp_src");
  gst_harness_set_src_caps (h->recv_rtp_h, gst_caps_copy (h->caps));

  h->rtcp_h = gst_harness_new_with_element (h->session,
      "recv_rtcp_sink", "send_rtcp_src");
  gst_harness_set_src_caps_str (h->rtcp_h, "application/x-rtcp");

  g_signal_connect (h->session, "request-pt-map",
      (GCallback) _pt_map_requested, h);

  g_signal_connect (h->session, "on-timeout", (GCallback) _on_timeout, h);

  g_signal_connect (h->session, "on-sender-timeout",
      (GCallback) _on_sender_timeout, h);

  g_signal_connect (h->session, "notify::twcc-stats",
      (GCallback) _notify_twcc_stats, h);

  g_object_get (h->session, "internal-session", &h->internal_session, NULL);
  g_object_set (h->internal_session, "twcc-base-seqnum", BASE_SEQNUM, NULL);

  return h;
}

static void
session_harness_free (SessionHarness * h)
{
  gst_system_clock_set_default (NULL);

  gst_caps_unref (h->caps);
  gst_object_unref (h->testclock);

  g_hash_table_destroy (h->pt_to_caps_map);

  gst_harness_teardown (h->rtcp_h);
  gst_harness_teardown (h->recv_rtp_h);
  gst_harness_teardown (h->send_rtp_h);

  g_mutex_clear (&h->lock);

  if (h->last_twcc_stats)
    gst_structure_free (h->last_twcc_stats);

  g_object_unref (h->internal_session);
  gst_object_unref (h->session);
  g_free (h);
}

static GstFlowReturn
session_harness_send_rtp (SessionHarness * h, GstBuffer * buf)
{
  return gst_harness_push (h->send_rtp_h, buf);
}

static GstBuffer *
session_harness_pull_send_rtp (SessionHarness * h)
{
  return gst_harness_pull (h->send_rtp_h);
}

static GstFlowReturn
session_harness_recv_rtp (SessionHarness * h, GstBuffer * buf)
{
  return gst_harness_push (h->recv_rtp_h, buf);
}

static GstFlowReturn
session_harness_recv_rtcp (SessionHarness * h, GstBuffer * buf)
{
  return gst_harness_push (h->rtcp_h, buf);
}

static GstBuffer *
session_harness_pull_rtcp (SessionHarness * h)
{
  return gst_harness_pull (h->rtcp_h);
}

static void
session_harness_crank_clock (SessionHarness * h)
{
  gst_test_clock_crank (h->testclock);
}

static gboolean
session_harness_advance_and_crank (SessionHarness * h, GstClockTime delta)
{
  GstClockID res, pending;
  gboolean result;
  gst_test_clock_wait_for_next_pending_id (h->testclock, &pending);
  gst_test_clock_advance_time (h->testclock, delta);
  res = gst_test_clock_process_next_clock_id (h->testclock);
  if (res == pending)
    result = TRUE;
  else
    result = FALSE;
  if (res)
    gst_clock_id_unref (res);
  gst_clock_id_unref (pending);
  return result;
}

static void
session_harness_produce_rtcp (SessionHarness * h, guint num_rtcp_packets)
{
  /* due to randomness in rescheduling of RTCP timeout, we need to
     keep cranking until we have the desired amount of packets */
  while (gst_harness_buffers_in_queue (h->rtcp_h) < num_rtcp_packets) {
    session_harness_crank_clock (h);
    /* allow the rtcp-thread to settle before checking the queue */
    gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);
  }
}

static void
session_harness_force_key_unit (SessionHarness * h,
    guint count, guint ssrc, guint payload, gint * reqid, guint64 * sfr)
{
  GstClockTime running_time = GST_CLOCK_TIME_NONE;
  gboolean all_headers = TRUE;

  GstStructure *s = gst_structure_new ("GstForceKeyUnit",
      "running-time", GST_TYPE_CLOCK_TIME, running_time,
      "all-headers", G_TYPE_BOOLEAN, all_headers,
      "count", G_TYPE_UINT, count,
      "ssrc", G_TYPE_UINT, ssrc,
      "payload", G_TYPE_UINT, payload,
      NULL);

  if (reqid)
    gst_structure_set (s, "reqid", G_TYPE_INT, *reqid, NULL);
  if (sfr)
    gst_structure_set (s, "sfr", G_TYPE_UINT64, *sfr, NULL);

  gst_harness_push_upstream_event (h->recv_rtp_h,
      gst_event_new_custom (GST_EVENT_CUSTOM_UPSTREAM, s));
}

static void
session_harness_rtp_retransmission_request (SessionHarness * h,
    guint ssrc, guint seqnum, guint delay, guint deadline, guint avg_rtt)
{
  GstClockTime running_time = GST_CLOCK_TIME_NONE;

  GstStructure *s = gst_structure_new ("GstRTPRetransmissionRequest",
      "running-time", GST_TYPE_CLOCK_TIME, running_time,
      "ssrc", G_TYPE_UINT, ssrc,
      "seqnum", G_TYPE_UINT, seqnum,
      "delay", G_TYPE_UINT, delay,
      "deadline", G_TYPE_UINT, deadline,
      "avg-rtt", G_TYPE_UINT, avg_rtt,
      NULL);
  gst_harness_push_upstream_event (h->recv_rtp_h,
      gst_event_new_custom (GST_EVENT_CUSTOM_UPSTREAM, s));
}

static void
_add_twcc_field_to_caps (GstCaps * caps, guint8 ext_id)
{
  gchar *name = g_strdup_printf ("extmap-%u", ext_id);
  gst_caps_set_simple (caps, name, G_TYPE_STRING, TWCC_EXTMAP_STR, NULL);
  g_free (name);
}

static void
session_harness_set_twcc_recv_ext_id (SessionHarness * h, guint8 ext_id)
{
  _add_twcc_field_to_caps (h->caps, ext_id);
  g_signal_emit_by_name (h->session, "clear-pt-map");
}

static void
session_harness_add_caps_for_pt (SessionHarness * h, GstCaps * caps, guint8 pt)
{
  g_hash_table_insert (h->pt_to_caps_map, GUINT_TO_POINTER (pt), caps);
  g_signal_emit_by_name (h->session, "clear-pt-map");
}

static void
session_harness_add_twcc_caps_for_pt (SessionHarness * h, guint8 pt)
{
  GstCaps *caps = generate_caps (pt);
  _add_twcc_field_to_caps (caps, TEST_TWCC_EXT_ID);
  session_harness_add_caps_for_pt (h, caps, pt);
}

static GstBuffer *
create_buffer (guint8 * data, gsize size)
{
  return gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      data, size, 0, size, NULL, NULL);
}

/* A non-empty @padding sets the P bit, its last byte is the padding count */
static GstBuffer *
generate_padded_fb_rtcp (GstRTCPType type, guint8 fmt, guint32 sender_ssrc,
    guint32 media_ssrc, const guint8 * fci, guint fci_length,
    const guint8 * padding, guint pad_length)
{
  guint8 data[64];
  guint size = 12 + fci_length + pad_length;

  fail_unless (size <= sizeof (data));
  fail_unless_equals_int (size % 4, 0);

  data[0] = (GST_RTCP_VERSION << 6) | (pad_length > 0 ? 0x20 : 0x00) | fmt;
  data[1] = type;
  GST_WRITE_UINT16_BE (&data[2], size / 4 - 1);
  GST_WRITE_UINT32_BE (&data[4], sender_ssrc);
  GST_WRITE_UINT32_BE (&data[8], media_ssrc);
  if (fci_length > 0)
    memcpy (&data[12], fci, fci_length);
  if (pad_length > 0)
    memcpy (&data[12 + fci_length], padding, pad_length);

  return gst_rtcp_buffer_new_copy_data (data, size);
}

static GPtrArray *
pull_upstream_custom_events (GstHarness * h, const gchar * name)
{
  GPtrArray *events =
      g_ptr_array_new_with_free_func ((GDestroyNotify) gst_event_unref);
  GstEvent *event;

  while ((event = gst_harness_try_pull_upstream_event (h))) {
    if (GST_EVENT_TYPE (event) == GST_EVENT_RECONFIGURE) {
      gst_event_unref (event);
      continue;
    }
    fail_unless (gst_event_has_name (event, name),
        "Unexpected upstream event %s", GST_EVENT_TYPE_NAME (event));
    g_ptr_array_add (events, event);
  }

  return events;
}

typedef struct
{
  guint count;
  GstBuffer *fci;
} FeedbackFCIData;

static void
record_feedback_fci_cb (G_GNUC_UNUSED GObject * session,
    G_GNUC_UNUSED guint type, G_GNUC_UNUSED guint fbtype,
    G_GNUC_UNUSED guint sender_ssrc, G_GNUC_UNUSED guint media_ssrc,
    GstBuffer * fci, FeedbackFCIData * data)
{
  data->count++;
  gst_clear_buffer (&data->fci);
  if (fci)
    data->fci = gst_buffer_ref (fci);
}

GST_START_TEST (test_multiple_ssrc_rr)
{
  SessionHarness *h = session_harness_new ();
  GstFlowReturn res;
  GstBuffer *in_buf, *out_buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint i, j;
  guint ssrc_match;

  guint ssrcs[] = {
    0x01BADBAD,
    0xDEADBEEF,
  };

  /* receive buffers with multiple ssrcs */
  for (i = 0; i < 2; i++) {
    for (j = 0; j < G_N_ELEMENTS (ssrcs); j++) {
      in_buf = generate_test_buffer (i, ssrcs[j]);
      res = session_harness_recv_rtp (h, in_buf);
      fail_unless_equals_int (GST_FLOW_OK, res);
    }
  }

  /* crank the rtcp-thread and pull out the rtcp-packet we have generated */
  session_harness_crank_clock (h);
  out_buf = session_harness_pull_rtcp (h);

  /* verify we have report blocks for both ssrcs */
  g_assert_nonnull (out_buf);
  fail_unless (gst_rtcp_buffer_validate (out_buf));
  gst_rtcp_buffer_map (out_buf, GST_MAP_READ, &rtcp);
  g_assert_true (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));

  fail_unless_equals_int (G_N_ELEMENTS (ssrcs),
      gst_rtcp_packet_get_rb_count (&rtcp_packet));

  ssrc_match = 0;
  for (i = 0; i < G_N_ELEMENTS (ssrcs); i++) {
    guint32 ssrc;
    gst_rtcp_packet_get_rb (&rtcp_packet, i, &ssrc,
        NULL, NULL, NULL, NULL, NULL, NULL);
    for (j = 0; j < G_N_ELEMENTS (ssrcs); j++) {
      if (ssrcs[j] == ssrc)
        ssrc_match++;
    }
  }
  fail_unless_equals_int (G_N_ELEMENTS (ssrcs), ssrc_match);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (out_buf);

  session_harness_free (h);
}

GST_END_TEST;

/* This verifies that rtpsession will correctly place RBs round-robin
 * across multiple RRs when there are too many senders that their RBs
 * do not fit in one RR */
GST_START_TEST (test_multiple_senders_roundrobin_rbs)
{
  SessionHarness *h = session_harness_new ();
  GstFlowReturn res;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint i, j, k;
  guint32 ssrc;
  GHashTable *rb_ssrcs, *tmp_set;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* this is a hack to prevent the sources from timing out when cranking and
     hence messing with RTCP-generation, making the test fail 1/1000 times */
  g_object_set (h->session, "rtcp-min-interval", 20 * GST_SECOND, NULL);

  for (i = 0; i < 2; i++) {     /* cycles between RR reports */
    for (j = 0; j < 5; j++) {   /* packets per ssrc */
      gint seq = (i * 5) + j;
      for (k = 0; k < 35; k++) {        /* number of ssrcs */
        buf = generate_test_buffer (seq, 10000 + k);
        res = session_harness_recv_rtp (h, buf);
        fail_unless_equals_int (GST_FLOW_OK, res);
      }
    }
  }

  rb_ssrcs = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
      (GDestroyNotify) g_hash_table_unref);

  /* verify the rtcp packets */
  for (i = 0; i < 2; i++) {
    guint expected_rb_count = (i < 1) ? GST_RTCP_MAX_RB_COUNT :
        (35 - GST_RTCP_MAX_RB_COUNT);

    session_harness_produce_rtcp (h, 1);
    buf = session_harness_pull_rtcp (h);
    g_assert_nonnull (buf);
    fail_unless (gst_rtcp_buffer_validate (buf));

    gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
    fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
    fail_unless_equals_int (GST_RTCP_TYPE_RR,
        gst_rtcp_packet_get_type (&rtcp_packet));

    ssrc = gst_rtcp_packet_rr_get_ssrc (&rtcp_packet);
    fail_unless_equals_int (0xDEADBEEF, ssrc);

    /* inspect the RBs */
    fail_unless_equals_int (expected_rb_count,
        gst_rtcp_packet_get_rb_count (&rtcp_packet));

    if (i == 0) {
      tmp_set = g_hash_table_new (g_direct_hash, g_direct_equal);
      g_hash_table_insert (rb_ssrcs, GUINT_TO_POINTER (ssrc), tmp_set);
    } else {
      tmp_set = g_hash_table_lookup (rb_ssrcs, GUINT_TO_POINTER (ssrc));
      g_assert_nonnull (tmp_set);
    }

    for (j = 0; j < expected_rb_count; j++) {
      gst_rtcp_packet_get_rb (&rtcp_packet, j, &ssrc, NULL, NULL,
          NULL, NULL, NULL, NULL);
      g_assert_cmpint (ssrc, >=, 10000);
      g_assert_cmpint (ssrc, <=, 10035);
      g_hash_table_add (tmp_set, GUINT_TO_POINTER (ssrc));
    }

    gst_rtcp_buffer_unmap (&rtcp);
    gst_buffer_unref (buf);
  }

  /* now verify all received ssrcs have been reported */
  fail_unless_equals_int (1, g_hash_table_size (rb_ssrcs));
  tmp_set = g_hash_table_lookup (rb_ssrcs, GUINT_TO_POINTER (0xDEADBEEF));
  g_assert_nonnull (tmp_set);
  fail_unless_equals_int (35, g_hash_table_size (tmp_set));

  g_hash_table_unref (rb_ssrcs);
  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_no_rbs_for_internal_senders)
{
  SessionHarness *h = session_harness_new ();
  GstFlowReturn res;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  gint i, j, k;
  guint32 ssrc;
  GHashTable *sr_ssrcs;
  GHashTable *rb_ssrcs, *tmp_set;

  /* Push RTP from our send SSRCs */
  for (j = 0; j < 5; j++) {     /* packets per ssrc */
    for (k = 0; k < 2; k++) {   /* number of ssrcs */
      buf = generate_test_buffer (j, 10000 + k);
      res = session_harness_send_rtp (h, buf);
      fail_unless_equals_int (GST_FLOW_OK, res);
    }
  }

  /* crank the RTCP pad thread */
  session_harness_crank_clock (h);

  sr_ssrcs = g_hash_table_new (g_direct_hash, g_direct_equal);

  /* verify the rtcp packets */
  for (i = 0; i < 2; i++) {
    buf = session_harness_pull_rtcp (h);
    g_assert_nonnull (buf);
    g_assert_true (gst_rtcp_buffer_validate (buf));

    gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
    g_assert_true (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
    fail_unless_equals_int (GST_RTCP_TYPE_SR,
        gst_rtcp_packet_get_type (&rtcp_packet));

    gst_rtcp_packet_sr_get_sender_info (&rtcp_packet, &ssrc, NULL, NULL,
        NULL, NULL);
    g_assert_cmpint (ssrc, >=, 10000);
    g_assert_cmpint (ssrc, <=, 10001);
    g_hash_table_add (sr_ssrcs, GUINT_TO_POINTER (ssrc));

    /* There should be no RBs as there are no remote senders */
    fail_unless_equals_int (0, gst_rtcp_packet_get_rb_count (&rtcp_packet));

    gst_rtcp_buffer_unmap (&rtcp);
    gst_buffer_unref (buf);
  }

  /* Ensure both internal senders generated RTCP */
  fail_unless_equals_int (2, g_hash_table_size (sr_ssrcs));
  g_hash_table_unref (sr_ssrcs);

  /* Generate RTP from remote side */
  for (j = 0; j < 5; j++) {     /* packets per ssrc */
    for (k = 0; k < 2; k++) {   /* number of ssrcs */
      buf = generate_test_buffer (j, 20000 + k);
      res = session_harness_recv_rtp (h, buf);
      fail_unless_equals_int (GST_FLOW_OK, res);
    }
  }

  sr_ssrcs = g_hash_table_new (g_direct_hash, g_direct_equal);
  rb_ssrcs = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
      (GDestroyNotify) g_hash_table_unref);

  /* verify the rtcp packets */
  for (i = 0; i < 2; i++) {
    session_harness_produce_rtcp (h, 1);
    buf = session_harness_pull_rtcp (h);
    g_assert_nonnull (buf);
    g_assert_true (gst_rtcp_buffer_validate (buf));

    gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
    g_assert_true (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
    fail_unless_equals_int (GST_RTCP_TYPE_SR,
        gst_rtcp_packet_get_type (&rtcp_packet));

    gst_rtcp_packet_sr_get_sender_info (&rtcp_packet, &ssrc, NULL, NULL,
        NULL, NULL);
    g_assert_cmpint (ssrc, >=, 10000);
    g_assert_cmpint (ssrc, <=, 10001);
    g_hash_table_add (sr_ssrcs, GUINT_TO_POINTER (ssrc));

    /* There should be 2 RBs: one for each remote sender */
    fail_unless_equals_int (2, gst_rtcp_packet_get_rb_count (&rtcp_packet));

    tmp_set = g_hash_table_new (g_direct_hash, g_direct_equal);
    g_hash_table_insert (rb_ssrcs, GUINT_TO_POINTER (ssrc), tmp_set);

    for (j = 0; j < 2; j++) {
      gst_rtcp_packet_get_rb (&rtcp_packet, j, &ssrc, NULL, NULL,
          NULL, NULL, NULL, NULL);
      g_assert_cmpint (ssrc, >=, 20000);
      g_assert_cmpint (ssrc, <=, 20001);
      g_hash_table_add (tmp_set, GUINT_TO_POINTER (ssrc));
    }

    gst_rtcp_buffer_unmap (&rtcp);
    gst_buffer_unref (buf);
  }

  /* now verify all received ssrcs have been reported */
  fail_unless_equals_int (2, g_hash_table_size (sr_ssrcs));
  fail_unless_equals_int (2, g_hash_table_size (rb_ssrcs));
  for (i = 10000; i < 10002; i++) {
    tmp_set = g_hash_table_lookup (rb_ssrcs, GUINT_TO_POINTER (i));
    g_assert_nonnull (tmp_set);
    fail_unless_equals_int (2, g_hash_table_size (tmp_set));
  }

  g_hash_table_unref (rb_ssrcs);
  g_hash_table_unref (sr_ssrcs);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_internal_sources_timeout)
{
  SessionHarness *h = session_harness_new ();
  guint internal_ssrc;
  guint32 ssrc;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  GstRTCPType rtcp_type;
  GstFlowReturn res;
  gint i, j;
  GstCaps *caps;
  gboolean seen_bye;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);
  g_object_get (h->internal_session, "internal-ssrc", &internal_ssrc, NULL);
  fail_unless_equals_int (0xDEADBEEF, internal_ssrc);

  /* this is a hack to prevent the sources from timing out when cranking and
     hence messing with RTCP-generation, making the test fail 1/100 times */
  g_object_set (h->session, "rtcp-min-interval", 20 * GST_SECOND, NULL);

  for (i = 1; i < 4; i++) {
    buf = generate_test_buffer (i, 0xBEEFDEAD);
    res = session_harness_recv_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
  }

  /* verify that rtpsession has sent RR for an internally-created
   * RTPSource that is using the internal-ssrc */
  session_harness_produce_rtcp (h, 1);
  buf = session_harness_pull_rtcp (h);

  fail_unless (buf != NULL);
  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  ssrc = gst_rtcp_packet_rr_get_ssrc (&rtcp_packet);
  fail_unless_equals_int (ssrc, internal_ssrc);
  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  /* ok, now let's push some RTP packets */
  caps = generate_caps (TEST_BUF_PT);
  gst_caps_set_simple (caps,
      "ssrc", G_TYPE_UINT, 0x01BADBAD,
      "rtx-ssrc", G_TYPE_UINT, 0x01020304, NULL);
  gst_harness_set_src_caps (h->send_rtp_h, caps);

  for (i = 1; i < 4; i++) {
    buf = generate_test_buffer (i, 0x01BADBAD);
    res = session_harness_send_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
  }

  /* "rtx" packet */
  buf = generate_test_buffer (5, 0x01020304);
  res = session_harness_send_rtp (h, buf);
  fail_unless_equals_int (GST_FLOW_OK, res);

  /* internal ssrc must have changed already */
  g_object_get (h->internal_session, "internal-ssrc", &internal_ssrc, NULL);
  fail_unless (internal_ssrc != ssrc);
  fail_unless_equals_int (0x01BADBAD, internal_ssrc);

  /* verify SR and RR */
  j = 0;
  for (i = 0; i < 5; i++) {
    session_harness_produce_rtcp (h, 1);
    buf = session_harness_pull_rtcp (h);
    g_assert_nonnull (buf);
    fail_unless (gst_rtcp_buffer_validate (buf));
    gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
    fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
    rtcp_type = gst_rtcp_packet_get_type (&rtcp_packet);

    if (rtcp_type == GST_RTCP_TYPE_SR) {
      gst_rtcp_packet_sr_get_sender_info (&rtcp_packet, &ssrc, NULL, NULL, NULL,
          NULL);
      if (ssrc == 0x01BADBAD) {
        g_assert_cmpint (ssrc, ==, internal_ssrc);
        j |= 0x1;
      } else {
        g_assert_cmpint (ssrc, !=, internal_ssrc);
        g_assert_cmpint (ssrc, ==, 0x01020304);
        j |= 0x4;
      }
    } else if (rtcp_type == GST_RTCP_TYPE_RR) {
      ssrc = gst_rtcp_packet_rr_get_ssrc (&rtcp_packet);
      if (internal_ssrc != ssrc)
        j |= 0x2;
    }
    gst_rtcp_buffer_unmap (&rtcp);
    gst_buffer_unref (buf);
  }
  fail_unless_equals_int (0x7, j);      /* verify we got both SR and RR */

  /* go 30 seconds in the future and observe both sources timing out:
   * 0xDEADBEEF -> BYE,
   * 0x01BADBAD -> becomes receiver only,
   * 0x01020304 -> becomes receiver only */
  fail_unless (session_harness_advance_and_crank (h, 30 * GST_SECOND));

  /* verify BYE and RR */
  j = 0;
  seen_bye = FALSE;
  while (!seen_bye) {
    session_harness_produce_rtcp (h, 1);
    buf = session_harness_pull_rtcp (h);
    fail_unless (buf != NULL);
    fail_unless (gst_rtcp_buffer_validate (buf));
    gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
    fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
    rtcp_type = gst_rtcp_packet_get_type (&rtcp_packet);

    if (rtcp_type == GST_RTCP_TYPE_RR) {
      ssrc = gst_rtcp_packet_rr_get_ssrc (&rtcp_packet);
      if (ssrc == 0x01BADBAD) {
        j |= 0x1;
        fail_unless_equals_int (internal_ssrc, ssrc);
        /* 2 => RR, SDES. There is no BYE here */
        fail_unless_equals_int (2, gst_rtcp_buffer_get_packet_count (&rtcp));
      } else if (ssrc == 0x01020304) {
        j |= 0x4;
        g_assert_cmpint (ssrc, !=, internal_ssrc);
        /* 2 => RR, SDES. There is no BYE here */
        g_assert_cmpint (gst_rtcp_buffer_get_packet_count (&rtcp), ==, 2);
      } else if (ssrc == 0xDEADBEEF) {
        j |= 0x2;
        g_assert_cmpint (ssrc, !=, internal_ssrc);
        /* 3 => RR, SDES, BYE */
        if (gst_rtcp_buffer_get_packet_count (&rtcp) == 3) {
          fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));
          fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));
          fail_unless_equals_int (GST_RTCP_TYPE_BYE,
              gst_rtcp_packet_get_type (&rtcp_packet));
          seen_bye = TRUE;
        }
      }
    }
    gst_rtcp_buffer_unmap (&rtcp);
    gst_buffer_unref (buf);
  }
  fail_unless_equals_int (0x7, j);      /* verify we got both all BYE and RR */

  /* verify the received SSRC times out as well */
  fail_unless_equals_int (0xBEEFDEAD, h->timeout_ssrc);

  session_harness_free (h);
}

GST_END_TEST;

static GstBuffer *
generate_rtcp_sr_buffer (guint ssrc)
{
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;

  buf = gst_rtcp_buffer_new (1000);
  fail_unless (gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_SR, &packet));
  gst_rtcp_packet_sr_set_sender_info (&packet, ssrc, 0, 0, 1, 1);
  gst_rtcp_buffer_unmap (&rtcp);
  return buf;
}

GST_START_TEST (test_internal_sources_timeout_rtcp_sr)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstFlowReturn res;
  gint i;

  /* receive some packets from deadbeef */
  for (i = 1; i < 4; i++) {
    buf = generate_test_buffer (i, 0xDEADBEEF);
    res = session_harness_recv_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
  }

  /* advance the clock over the timeout time */
  while (h->timeout_ssrc == 0)
    session_harness_crank_clock (h);

  /* verify deadbeef is reported as timed out */
  fail_unless_equals_int (0xDEADBEEF, h->timeout_ssrc);

  /* reset the expectations */
  h->timeout_ssrc = 0;

  /* receive a rtcp message from deadbeef */
  buf = generate_rtcp_sr_buffer (0xDEADBEEF);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  /* advance the clock over the timeout time */
  for (i = 0; i < 20; i++)
    session_harness_crank_clock (h);

  /* the rtcp packet should not resurrect the timeout ssrcs */
  fail_unless_equals_int (0, h->timeout_ssrc);

  session_harness_free (h);
}

GST_END_TEST;

static GstBuffer *
generate_rtcp_rr_buffer (guint ssrc)
{
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;

  buf = gst_rtcp_buffer_new (1000);
  fail_unless (gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_RR, &packet));
  gst_rtcp_packet_rr_set_ssrc (&packet, ssrc);
  gst_rtcp_buffer_unmap (&rtcp);
  return buf;
}

GST_START_TEST (test_internal_sources_timeout_rtcp_rr)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  gint i;

  /* receive some rtcp_rr packets from deadbeef */
  for (i = 1; i < 4; i++) {
    buf = generate_rtcp_rr_buffer (0xDEADBEEF);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));
  }

  /* verify deadbeef is NOT reported as timed out */
  fail_unless_equals_int (0, h->timeout_ssrc);

  /* push some more rtcp-rr packets, while making the clock tick */
  while (h->timeout_ssrc == 0) {
    GST_ERROR ("Crank and push rtcp-rr (1) %d", i);
    buf = generate_rtcp_rr_buffer (0xDEADBEEF);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));
    session_harness_crank_clock (h);
  }

  /* verify deadbeef is reported as timed out */
  fail_unless_equals_int (0xDEADBEEF, h->timeout_ssrc);

  /* reset the expectations */
  h->timeout_ssrc = 0;

  /* push a single rtcp-rr packet, while making the clock tick, and check that it triggers timeout */
  buf = generate_rtcp_rr_buffer (0xDEADBEEF);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  /* advance the clock over the timeout time */
  while (h->timeout_ssrc == 0) {
    session_harness_crank_clock (h);
  }

  /* verify deadbeef is reported as timed out */
  fail_unless_equals_int (0xDEADBEEF, h->timeout_ssrc);

  session_harness_free (h);
}

GST_END_TEST;

static void
_push_buffer_on_timeout (G_GNUC_UNUSED GstElement * element,
    G_GNUC_UNUSED guint ssrc, gpointer data)
{
  SessionHarness *h = data;
  GstBuffer *buf;
  GstFlowReturn res;

  buf = generate_test_buffer (4, 0xDEADBEEF);
  res = session_harness_recv_rtp (h, buf);
  fail_unless_equals_int (GST_FLOW_OK, res);
}

GST_START_TEST (test_internal_source_timeout_race)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstFlowReturn res;
  gint i;
  GObject *source = NULL;

  g_signal_connect (h->session, "on-timeout",
      (GCallback) _push_buffer_on_timeout, h);

  /* receive some packets from deadbeef */
  for (i = 1; i < 4; i++) {
    buf = generate_test_buffer (i, 0xDEADBEEF);
    res = session_harness_recv_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
  }

  /* crank until the ssrc times out */
  while (h->timeout_ssrc == 0) {
    session_harness_crank_clock (h);
  }

  /* since we pushed a buffer immediately after the source timed out, we
     expect the source to still be there */
  g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", 0xDEADBEEF,
      &source);
  fail_unless (source);

  gst_object_unref (source);
  session_harness_free (h);
}

GST_END_TEST;

typedef struct
{
  guint8 subtype;
  guint32 ssrc;
  gchar *name;
  GstBuffer *data;
} RTCPAppResult;

static void
on_app_rtcp_cb (G_GNUC_UNUSED GObject * session, guint subtype, guint ssrc,
    const gchar * name, GstBuffer * data, RTCPAppResult * result)
{
  result->subtype = subtype;
  result->ssrc = ssrc;
  result->name = g_strdup (name);
  result->data = data ? gst_buffer_ref (data) : NULL;
}

GST_START_TEST (test_receive_rtcp_app_packet)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  RTCPAppResult result = { 0 };
  guint8 data[] = { 0x11, 0x22, 0x33, 0x44 };

  g_signal_connect (h->internal_session, "on-app-rtcp",
      G_CALLBACK (on_app_rtcp_cb), &result);

  /* Push APP buffer with no data */
  buf = gst_rtcp_buffer_new (1000);
  fail_unless (gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_APP, &packet));
  gst_rtcp_packet_app_set_subtype (&packet, 21);
  gst_rtcp_packet_app_set_ssrc (&packet, 0x11111111);
  gst_rtcp_packet_app_set_name (&packet, "Test");
  gst_rtcp_buffer_unmap (&rtcp);

  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  fail_unless_equals_int (21, result.subtype);
  fail_unless_equals_int (0x11111111, result.ssrc);
  fail_unless_equals_string ("Test", result.name);
  fail_unless_equals_pointer (NULL, result.data);

  g_free (result.name);

  /* Push APP buffer with data */
  memset (&result, 0, sizeof (result));
  buf = gst_rtcp_buffer_new (1000);
  fail_unless (gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_APP, &packet));
  gst_rtcp_packet_app_set_subtype (&packet, 22);
  gst_rtcp_packet_app_set_ssrc (&packet, 0x22222222);
  gst_rtcp_packet_app_set_name (&packet, "Test");
  gst_rtcp_packet_app_set_data_length (&packet, sizeof (data) / 4);
  memcpy (gst_rtcp_packet_app_get_data (&packet), data, sizeof (data));
  gst_rtcp_buffer_unmap (&rtcp);

  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  fail_unless_equals_int (22, result.subtype);
  fail_unless_equals_int (0x22222222, result.ssrc);
  fail_unless_equals_string ("Test", result.name);
  fail_unless (gst_buffer_memcmp (result.data, 0, data, sizeof (data)) == 0);

  g_free (result.name);
  gst_buffer_unref (result.data);

  session_harness_free (h);
}

GST_END_TEST;

static void
stats_test_cb (G_GNUC_UNUSED GObject * object, G_GNUC_UNUSED GParamSpec * spec,
    gpointer data)
{
  guint num_sources = 0;
  gboolean *cb_called = data;
  g_assert_false (*cb_called);

  /* We should be able to get a rtpsession property
     without introducing the deadlock */
  g_object_get (object, "num-sources", &num_sources, NULL);

  *cb_called = TRUE;
}

GST_START_TEST (test_dont_lock_on_stats)
{
  SessionHarness *h = session_harness_new ();
  gboolean cb_called = FALSE;

  /* connect to the stats-reporting */
  g_signal_connect (h->session, "notify::stats",
      G_CALLBACK (stats_test_cb), &cb_called);

  /* Push RTP buffer to make sure RTCP-thread have started */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 0xDEADBEEF)));

  /* crank the RTCP-thread and pull out rtcp, generating a stats-callback */
  session_harness_crank_clock (h);
  gst_buffer_unref (session_harness_pull_rtcp (h));
  fail_unless (cb_called);

  session_harness_free (h);
}

GST_END_TEST;

static void
suspicious_bye_cb (GObject * object, G_GNUC_UNUSED GParamSpec * spec,
    gpointer data)
{
  GValueArray *stats_arr;
  GstStructure *stats, *internal_stats;
  gboolean *cb_called = data;
  gboolean internal = FALSE, sent_bye = TRUE;
  guint ssrc = 0;
  guint i;

  g_assert_false (*cb_called);
  *cb_called = TRUE;

  g_object_get (object, "stats", &stats, NULL);
  stats_arr =
      g_value_get_boxed (gst_structure_get_value (stats, "source-stats"));
  g_assert_nonnull (stats_arr);
  fail_unless (stats_arr->n_values >= 1);

  for (i = 0; i < stats_arr->n_values; i++) {
    internal_stats = g_value_get_boxed (g_value_array_get_nth (stats_arr, i));
    g_assert_nonnull (internal_stats);

    gst_structure_get (internal_stats,
        "ssrc", G_TYPE_UINT, &ssrc,
        "internal", G_TYPE_BOOLEAN, &internal,
        "received-bye", G_TYPE_BOOLEAN, &sent_bye, NULL);

    if (ssrc == 0xDEADBEEF) {
      fail_unless (internal);
      fail_unless (!sent_bye);
      break;
    }
  }
  fail_unless_equals_int (ssrc, 0xDEADBEEF);

  gst_structure_free (stats);
}

static GstBuffer *
create_bye_rtcp (guint32 ssrc)
{
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GSocketAddress *saddr;
  GstBuffer *buffer = gst_rtcp_buffer_new (1000);

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_BYE, &packet));
  gst_rtcp_packet_bye_add_ssrc (&packet, ssrc);
  gst_rtcp_buffer_unmap (&rtcp);

  /* Need to add meta to trigger collision detection */
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 3490);
  gst_buffer_add_net_address_meta (buffer, saddr);
  g_object_unref (saddr);
  return buffer;
}

GST_START_TEST (test_ignore_suspicious_bye)
{
  SessionHarness *h = session_harness_new ();
  gboolean cb_called = FALSE;

  /* connect to the stats-reporting */
  g_signal_connect (h->session, "notify::stats",
      G_CALLBACK (suspicious_bye_cb), &cb_called);

  /* Push RTP buffer making our internal SSRC=0xDEADBEEF */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 0xDEADBEEF)));

  /* Receive BYE RTCP referencing our internal SSRC(!?!) (0xDEADBEEF) */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtcp (h, create_bye_rtcp (0xDEADBEEF)));

  /* "crank" and check the stats */
  session_harness_crank_clock (h);
  gst_buffer_unref (session_harness_pull_rtcp (h));
  fail_unless (cb_called);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_rr_stats_assignment)
{
  SessionHarness *h = session_harness_new ();
  GstFlowReturn res;
  GstBuffer *in_buf, *rtcp_buf;
  guint i, j;

  guint ssrcs[] = {
    0x01BADBAD,
    0xDEADBEEF,
  };

  /* receive buffers with multiple ssrcs */
  for (i = 0; i < 2; i++) {
    for (j = 0; j < G_N_ELEMENTS (ssrcs); j++) {
      in_buf = generate_test_buffer (i, ssrcs[j]);
      res = session_harness_recv_rtp (h, in_buf);
      fail_unless_equals_int (GST_FLOW_OK, res);
    }
  }

  /* crank the rtcp-thread and pull out the rtcp-packet we have generated */
  session_harness_crank_clock (h);
  rtcp_buf = session_harness_pull_rtcp (h);

  g_assert_nonnull (rtcp_buf);
  fail_unless (gst_rtcp_buffer_validate (rtcp_buf));

  /* Now take this RTCP buffer to a second 'sender' session and check
   * that the RR info gets assigned to the correct internal senders */
  session_harness_free (h);
  h = session_harness_new ();

  /* Send some packets to create the sources */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 0x01BADBAD)));
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 0xDEADBEEF)));

  session_harness_recv_rtcp (h, rtcp_buf);

  for (i = 0; i < G_N_ELEMENTS (ssrcs); i++) {
    guint32 ssrc = ssrcs[i], rb_ssrc;
    GObject *source;
    GstStructure *stats;
    gboolean have_rb = FALSE;

    g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", ssrc,
        &source);

    g_object_get (source, "stats", &stats, NULL);

    GST_DEBUG ("Got stats from source %" GST_PTR_FORMAT " %" GST_PTR_FORMAT,
        source, stats);

    fail_unless (gst_structure_get_boolean (stats, "have-rb", &have_rb));
    fail_unless (gst_structure_get_uint (stats, "rb-ssrc", &rb_ssrc));
    fail_unless (rb_ssrc == ssrc);

    gst_structure_free (stats);
    g_object_unref (source);
  }
  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_receive_regular_pli)
{
  SessionHarness *h = session_harness_new ();
  GstEvent *ev;
  const GstStructure *s;

  /* PLI packet */
  guint8 rtcp_pkt[] = {
    0x81,                       /* PLI */
    0xce,                       /* Type 206 Application layer feedback */
    0x00, 0x02,                 /* Length */
    0x37, 0x56, 0x93, 0xed,     /* Sender SSRC */
    0x37, 0x56, 0x93, 0xed      /* Media SSRC */
  };

  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 928420845)));

  session_harness_recv_rtcp (h, create_buffer (rtcp_pkt, sizeof (rtcp_pkt)));
  fail_unless_equals_int (3,
      gst_harness_upstream_events_received (h->send_rtp_h));

  /* Remove the first 2 reconfigure events */
  fail_unless ((ev = gst_harness_pull_upstream_event (h->send_rtp_h)) != NULL);
  fail_unless_equals_int (GST_EVENT_RECONFIGURE, GST_EVENT_TYPE (ev));
  gst_event_unref (ev);
  fail_unless ((ev = gst_harness_pull_upstream_event (h->send_rtp_h)) != NULL);
  fail_unless_equals_int (GST_EVENT_RECONFIGURE, GST_EVENT_TYPE (ev));
  gst_event_unref (ev);

  /* Then pull and check the force key-unit event */
  fail_unless ((ev = gst_harness_pull_upstream_event (h->send_rtp_h)) != NULL);
  fail_unless_equals_int (GST_EVENT_CUSTOM_UPSTREAM, GST_EVENT_TYPE (ev));
  fail_unless (gst_video_event_is_force_key_unit (ev));
  s = gst_event_get_structure (ev);
  fail_unless (s);
  fail_unless (G_VALUE_HOLDS_UINT (gst_structure_get_value (s, "ssrc")));
  gst_event_unref (ev);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_receive_pli_no_sender_ssrc)
{
  SessionHarness *h = session_harness_new ();
  GstEvent *ev;
  const GstStructure *s;

  /* PLI packet */
  guint8 rtcp_pkt[] = {
    0x81,                       /* PLI */
    0xce,                       /* Type 206 Application layer feedback */
    0x00, 0x02,                 /* Length */
    0x00, 0x00, 0x00, 0x00,     /* Sender SSRC */
    0x37, 0x56, 0x93, 0xed      /* Media SSRC */
  };

  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 928420845)));

  session_harness_recv_rtcp (h, create_buffer (rtcp_pkt, sizeof (rtcp_pkt)));
  fail_unless_equals_int (3,
      gst_harness_upstream_events_received (h->send_rtp_h));

  /* Remove the first 2 reconfigure events */
  fail_unless ((ev = gst_harness_pull_upstream_event (h->send_rtp_h)) != NULL);
  fail_unless_equals_int (GST_EVENT_RECONFIGURE, GST_EVENT_TYPE (ev));
  gst_event_unref (ev);
  fail_unless ((ev = gst_harness_pull_upstream_event (h->send_rtp_h)) != NULL);
  fail_unless_equals_int (GST_EVENT_RECONFIGURE, GST_EVENT_TYPE (ev));
  gst_event_unref (ev);

  /* Then pull and check the force key-unit event */
  fail_unless ((ev = gst_harness_pull_upstream_event (h->send_rtp_h)) != NULL);
  fail_unless_equals_int (GST_EVENT_CUSTOM_UPSTREAM, GST_EVENT_TYPE (ev));
  fail_unless (gst_video_event_is_force_key_unit (ev));
  s = gst_event_get_structure (ev);
  fail_unless (s);
  fail_unless (G_VALUE_HOLDS_UINT (gst_structure_get_value (s, "ssrc")));
  gst_event_unref (ev);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_receive_pli_padding)
{
  SessionHarness *h = session_harness_new ();
  /* The low byte of the SSRC is also a valid RTCP padding count */
  const guint32 ssrc = 0x37569304;
  const guint8 pli_with_padding[] = {
    0xa1,                       /* P=1, PLI */
    0xce,                       /* Type 206 Application layer feedback */
    0x00, 0x03,                 /* Length */
    0x37, 0x56, 0x93, 0x04,     /* Sender SSRC */
    0x37, 0x56, 0x93, 0x04,     /* Media SSRC */
    0x00, 0x00, 0x00, 0x04,     /* Padding */
  };
  const guint8 pli_padding_over_ssrc[] = {
    0xa1,                       /* P=1, PLI */
    0xce,                       /* Type 206 Application layer feedback */
    0x00, 0x02,                 /* Length */
    0x37, 0x56, 0x93, 0x04,     /* Sender SSRC */
    0x37, 0x56, 0x93, 0x04,     /* Media SSRC, ends with the padding count */
  };
  gboolean valid_padding = (__i__ == 0);
  FeedbackFCIData fb = { 0, NULL };
  GPtrArray *events;
  GstBuffer *buf;

  g_signal_connect (h->internal_session, "on-feedback-rtcp",
      G_CALLBACK (record_feedback_fci_cb), &fb);
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, ssrc)));

  if (valid_padding)
    buf = gst_rtcp_buffer_new_copy_data (pli_with_padding,
        sizeof (pli_with_padding));
  else
    buf = gst_rtcp_buffer_new_copy_data (pli_padding_over_ssrc,
        sizeof (pli_padding_over_ssrc));
  fail_unless (gst_rtcp_buffer_validate_reduced (buf));
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  events = pull_upstream_custom_events (h->send_rtp_h, "GstForceKeyUnit");
  fail_unless_equals_int (events->len, valid_padding ? 1 : 0);
  fail_unless_equals_int (fb.count, valid_padding ? 1 : 0);
  /* Padding is not FCI */
  fail_unless (fb.fci == NULL);
  g_ptr_array_unref (events);

  session_harness_free (h);
}

GST_END_TEST;

static void
add_rtcp_sdes_packet (GstBuffer * gstbuf, guint32 ssrc, const char *cname)
{
  GstRTCPPacket packet;
  GstRTCPBuffer buffer = GST_RTCP_BUFFER_INIT;

  gst_rtcp_buffer_map (gstbuf, GST_MAP_READWRITE, &buffer);

  fail_unless (gst_rtcp_buffer_add_packet (&buffer, GST_RTCP_TYPE_SDES,
          &packet) == TRUE);
  fail_unless (gst_rtcp_packet_sdes_add_item (&packet, ssrc) == TRUE);
  fail_unless (gst_rtcp_packet_sdes_add_entry (&packet, GST_RTCP_SDES_CNAME,
          (guint8) strlen (cname), (const guint8 *) cname));

  gst_rtcp_buffer_unmap (&buffer);
}


static void
on_ssrc_collision_cb (G_GNUC_UNUSED GstElement * rtpsession,
    G_GNUC_UNUSED guint ssrc, gpointer user_data)
{
  gboolean *had_collision = user_data;

  *had_collision = TRUE;
}

GST_START_TEST (test_ssrc_collision_when_sending)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstEvent *ev;
  GSocketAddress *saddr;
  gboolean had_collision = FALSE;

  g_signal_connect (h->internal_session, "on-ssrc-collision",
      G_CALLBACK (on_ssrc_collision_cb), &had_collision);


  /* Push SDES with identical SSRC as what we will use for sending RTP,
     establishing this as a non-internal SSRC */
  buf = gst_rtcp_buffer_new (1400);
  add_rtcp_sdes_packet (buf, 0x12345678, "test@foo.bar");
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  session_harness_recv_rtcp (h, buf);

  fail_unless (had_collision == FALSE);

  /* Push RTP buffer making our internal SSRC=0x12345678 */
  buf = generate_test_buffer (0, 0x12345678);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h, buf));

  fail_unless (had_collision == TRUE);

  /* Verify the packet we just sent is not being boomeranged back to us
     as a received packet! */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->recv_rtp_h));

  while ((ev = gst_harness_try_pull_upstream_event (h->send_rtp_h)) != NULL) {
    if (GST_EVENT_CUSTOM_UPSTREAM == GST_EVENT_TYPE (ev) &&
        gst_event_has_name (ev, "GstRTPCollision"))
      break;
    gst_event_unref (ev);
  }
  fail_unless (ev != NULL);
  gst_event_unref (ev);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_ssrc_collision_when_sending_loopback)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstEvent *ev;
  GSocketAddress *saddr;
  gboolean had_collision = FALSE;
  guint new_ssrc;
  const GstStructure *s;

  g_signal_connect (h->internal_session, "on-ssrc-collision",
      G_CALLBACK (on_ssrc_collision_cb), &had_collision);

  /* Push SDES with identical SSRC as what we will use for sending RTP,
     establishing this as a non-internal SSRC */
  buf = gst_rtcp_buffer_new (1400);
  add_rtcp_sdes_packet (buf, 0x12345678, "test@foo.bar");
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  session_harness_recv_rtcp (h, buf);

  fail_unless (had_collision == FALSE);

  /* Push RTP buffer making our internal SSRC=0x12345678 */
  buf = generate_test_buffer (0, 0x12345678);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h, buf));

  fail_unless (had_collision == TRUE);

  /* Verify the packet we just sent is not being boomeranged back to us
     as a received packet! */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->recv_rtp_h));

  while ((ev = gst_harness_try_pull_upstream_event (h->send_rtp_h)) != NULL) {
    if (GST_EVENT_CUSTOM_UPSTREAM == GST_EVENT_TYPE (ev) &&
        gst_event_has_name (ev, "GstRTPCollision"))
      break;
    gst_event_unref (ev);
  }
  fail_unless (ev != NULL);

  s = gst_event_get_structure (ev);
  fail_unless (gst_structure_get_uint (s, "ssrc", &new_ssrc));
  gst_event_unref (ev);

  /* reset collision detection */
  had_collision = FALSE;

  /* Push SDES from same address but with the new SSRC, as if someone
   * was looping back our packets to us */
  buf = gst_rtcp_buffer_new (1400);
  add_rtcp_sdes_packet (buf, new_ssrc, "test@foo.bar");
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  session_harness_recv_rtcp (h, buf);

  /* Make sure we didn't detect a collision */
  fail_unless (had_collision == FALSE);

  /* Make sure there is no collision event either */
  while ((ev = gst_harness_try_pull_upstream_event (h->send_rtp_h)) != NULL) {
    fail_if (GST_EVENT_CUSTOM_UPSTREAM == GST_EVENT_TYPE (ev) &&
        gst_event_has_name (ev, "GstRTPCollision"));
    gst_event_unref (ev);
  }

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_ssrc_collision_when_receiving)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstEvent *ev;
  GSocketAddress *saddr;
  gboolean had_collision = FALSE;

  g_signal_connect (h->internal_session, "on-ssrc-collision",
      G_CALLBACK (on_ssrc_collision_cb), &had_collision);

  /* Push RTP buffer making our internal SSRC=0x12345678 */
  buf = generate_test_buffer (0, 0x12345678);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h, buf));

  fail_unless (had_collision == FALSE);

  /* Push SDES with identical SSRC as what we used to send RTP,
     to create a collision */
  buf = gst_rtcp_buffer_new (1400);
  add_rtcp_sdes_packet (buf, 0x12345678, "test@foo.bar");
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  session_harness_recv_rtcp (h, buf);

  fail_unless (had_collision == TRUE);

  /* Verify the packet we just sent is not being boomeranged back to us
     as a received packet! */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->recv_rtp_h));

  while ((ev = gst_harness_try_pull_upstream_event (h->send_rtp_h)) != NULL) {
    if (GST_EVENT_CUSTOM_UPSTREAM == GST_EVENT_TYPE (ev))
      break;
    gst_event_unref (ev);
  }
  fail_unless (ev != NULL);
  gst_event_unref (ev);

  session_harness_free (h);
}

GST_END_TEST;


GST_START_TEST (test_ssrc_collision_third_party)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GSocketAddress *saddr;
  gboolean had_collision = FALSE;
  guint i;

  g_signal_connect (h->internal_session, "on-ssrc-collision",
      G_CALLBACK (on_ssrc_collision_cb), &had_collision);

  for (i = 0; i < 4; i++) {
    /* Receive 4 buffers SSRC=0x12345678 from 127.0.0.1 to pass probation */
    buf = generate_test_buffer (i, 0x12345678);
    saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
    gst_buffer_add_net_address_meta (buf, saddr);
    g_object_unref (saddr);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));
  }

  /* Check that we received the first 4 buffer */
  for (i = 0; i < 4; i++) {
    buf = gst_harness_pull (h->recv_rtp_h);
    fail_unless (buf);
    gst_buffer_unref (buf);
  }
  fail_unless (had_collision == FALSE);

  /* Receive buffer SSRC=0x12345678 from 127.0.0.2 */
  buf = generate_test_buffer (0, 0x12345678);
  saddr = g_inet_socket_address_new_from_string ("127.0.0.2", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));

  /* Verify the packet we just sent has been dropped */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->recv_rtp_h));

  /* Receive another buffer SSRC=0x12345678 from 127.0.0.1 */
  buf = generate_test_buffer (0, 0x12345678);
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));


  /* Check that we received the other buffer */
  buf = gst_harness_pull (h->recv_rtp_h);
  fail_unless (buf);
  gst_buffer_unref (buf);
  fail_unless (had_collision == FALSE);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_ssrc_collision_third_party_disable)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GSocketAddress *saddr;
  gboolean had_collision = FALSE;
  guint i;
  GObject *source;
  GstStructure *stats;

  g_object_set (h->internal_session,
      "ssrc-collision-detection", FALSE, "favor-new", TRUE, NULL);
  g_signal_connect (h->internal_session, "on-ssrc-collision",
      G_CALLBACK (on_ssrc_collision_cb), &had_collision);

  for (i = 0; i < 4; i++) {
    /* Receive 4 buffers SSRC=0x12345678 from 127.0.0.1 to pass probation */
    buf = generate_test_buffer (i, 0x12345678);
    saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
    gst_buffer_add_net_address_meta (buf, saddr);
    g_object_unref (saddr);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));
  }

  /* Check that we received the first 4 buffer */
  for (i = 0; i < 4; i++) {
    buf = gst_harness_pull (h->recv_rtp_h);
    fail_unless (buf);
    gst_buffer_unref (buf);
  }
  fail_unless (had_collision == FALSE);

  /* Check the source address reported by the source  */
  g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", 0x12345678,
      &source);
  g_object_get (source, "stats", &stats, NULL);

  fail_unless_equals_string (gst_structure_get_string (stats, "rtp-from"),
      "127.0.0.1:8080");

  gst_structure_free (stats);
  g_object_unref (source);

  /* Receive buffer SSRC=0x12345678 from 127.0.0.2 */
  buf = generate_test_buffer (0, 0x12345678);
  saddr = g_inet_socket_address_new_from_string ("127.0.0.2", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));

  /* Check that we received the other buffer */
  buf = gst_harness_pull (h->recv_rtp_h);
  fail_unless (buf);
  gst_buffer_unref (buf);
  fail_unless (had_collision == FALSE);

  /* Check the source address reported by the source has changed */
  g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", 0x12345678,
      &source);
  g_object_get (source, "stats", &stats, NULL);

  fail_unless_equals_string (gst_structure_get_string (stats, "rtp-from"),
      "127.0.0.2:8080");

  gst_structure_free (stats);
  g_object_unref (source);

  /* Receive another buffer SSRC=0x12345678 from 127.0.0.1 */
  buf = generate_test_buffer (0, 0x12345678);
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));


  /* Check that we received the other buffer */
  buf = gst_harness_pull (h->recv_rtp_h);
  fail_unless (buf);
  gst_buffer_unref (buf);
  fail_unless (had_collision == FALSE);

  /* Check the source address reported by the source has reverted back to the original */
  g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", 0x12345678,
      &source);
  g_object_get (source, "stats", &stats, NULL);

  fail_unless_equals_string (gst_structure_get_string (stats, "rtp-from"),
      "127.0.0.1:8080");

  gst_structure_free (stats);
  g_object_unref (source);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_ssrc_collision_third_party_favor_new)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GSocketAddress *saddr;
  gboolean had_collision = FALSE;
  guint i;

  g_object_set (h->internal_session, "favor-new", TRUE, NULL);
  g_signal_connect (h->internal_session, "on-ssrc-collision",
      G_CALLBACK (on_ssrc_collision_cb), &had_collision);

  for (i = 0; i < 4; i++) {
    /* Receive 4 buffers SSRC=0x12345678 from 127.0.0.1 to pass probation */
    buf = generate_test_buffer (i, 0x12345678);
    saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
    gst_buffer_add_net_address_meta (buf, saddr);
    g_object_unref (saddr);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));
  }

  /* Check that we received the first 4 buffer */
  for (i = 0; i < 4; i++) {
    buf = gst_harness_pull (h->recv_rtp_h);
    fail_unless (buf);
    gst_buffer_unref (buf);
  }
  fail_unless (had_collision == FALSE);

  /* Receive buffer SSRC=0x12345678 from 127.0.0.2 */
  buf = generate_test_buffer (0, 0x12345678);
  saddr = g_inet_socket_address_new_from_string ("127.0.0.2", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  g_object_unref (saddr);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h, buf));

  /* Check that we received the other buffer */
  buf = gst_harness_pull (h->recv_rtp_h);
  fail_unless (buf);
  gst_buffer_unref (buf);
  fail_unless (had_collision == FALSE);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_ssrc_collision_never_send_on_non_internal_source)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstEvent *ev;
  GSocketAddress *saddr;
  gboolean had_collision = FALSE;

  g_signal_connect (h->internal_session, "on-ssrc-collision",
      G_CALLBACK (on_ssrc_collision_cb), &had_collision);

  /* Push SDES with identical SSRC as what we will use for sending RTP,
     establishing this as a non-internal SSRC */
  buf = gst_rtcp_buffer_new (1400);
  add_rtcp_sdes_packet (buf, 0xdeadbeef, "test@foo.bar");
  saddr = g_inet_socket_address_new_from_string ("127.0.0.1", 8080);
  gst_buffer_add_net_address_meta (buf, saddr);
  session_harness_recv_rtcp (h, buf);
  g_object_unref (saddr);

  fail_unless (had_collision == FALSE);

  /* Push RTP buffer making our internal SSRC=0xdeadbeef */
  buf = generate_test_buffer (0, 0xdeadbeef);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h, buf));

  fail_unless (had_collision == TRUE);

  /* verify we drop this packet because of SSRC collision */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->send_rtp_h));
  /* Verify the packet we just sent is not being boomeranged back to us
     as a received packet! */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->recv_rtp_h));

  /* verify we get an upstream GstRTPCollision event */
  while ((ev = gst_harness_try_pull_upstream_event (h->send_rtp_h)) != NULL) {
    if (GST_EVENT_CUSTOM_UPSTREAM == GST_EVENT_TYPE (ev) &&
        gst_event_has_name (ev, "GstRTPCollision"))
      break;
    gst_event_unref (ev);
  }
  fail_unless (ev != NULL);
  gst_event_unref (ev);

  /* Push another RTP buffer and verify that one is not send or "received" as well */
  buf = generate_test_buffer (1, 0xdeadbeef);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h, buf));
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->send_rtp_h));
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->recv_rtp_h));

  /* now generate a BYE to the non-internal SSRC */
  session_harness_produce_rtcp (h, 1);

  /* and verify we can now send using that SSRC */
  buf = generate_test_buffer (2, 0xdeadbeef);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h, buf));
  fail_unless_equals_int (1, gst_harness_buffers_in_queue (h->send_rtp_h));
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->recv_rtp_h));

  session_harness_free (h);
}

GST_END_TEST;

static guint32
_get_ssrc_from_event (GstEvent * event)
{
  guint ret = 0;
  const GstStructure *s = gst_event_get_structure (event);
  gst_structure_get_uint (s, "ssrc", &ret);
  return ret;
}

GST_START_TEST (test_request_fir)
{
  SessionHarness *send_h = session_harness_new ();
  SessionHarness *recv_h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint8 *fci_data;
  guint32 ssrc0 = 0x12345678;
  guint32 ssrc1 = 0x87654321;
  GstEvent *ev;

  /* add FIR-capabilites to our caps */
  gst_caps_set_simple (recv_h->caps, "rtcp-fb-ccm-fir", G_TYPE_BOOLEAN, TRUE,
      NULL);
  /* clear pt-map to removed the cached caps without fir */
  g_signal_emit_by_name (recv_h->session, "clear-pt-map");

  g_object_set (recv_h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* "send" 2 different SSRCs from from the sender */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (send_h, generate_test_buffer (0, ssrc0)));
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (send_h, generate_test_buffer (0, ssrc1)));

  /* pull them from the sender and push them on to the receiver */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (recv_h,
          session_harness_pull_send_rtp (send_h)));
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (recv_h,
          session_harness_pull_send_rtp (send_h)));

  /* fix to make the test deterministic: We need to wait for the RTCP-thread
     to have settled to ensure the key-unit will considered once released */
  gst_test_clock_wait_for_next_pending_id (recv_h->testclock, NULL);

  /* request FIR for both SSRCs */
  session_harness_force_key_unit (recv_h, 0, ssrc0, TEST_BUF_PT, NULL, NULL);
  session_harness_force_key_unit (recv_h, 0, ssrc1, TEST_BUF_PT, NULL, NULL);

  session_harness_produce_rtcp (recv_h, 1);
  buf = session_harness_pull_rtcp (recv_h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our FIR */
  fail_unless_equals_int (GST_RTCP_TYPE_PSFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_PSFB_TYPE_FIR,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  /* FIR has sender-ssrc as normal, but media-ssrc set to 0, because
     it can have multiple media-ssrcs in its fci-data */
  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0, gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));
  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);

  fail_unless_equals_int (16,
      gst_rtcp_packet_fb_get_fci_length (&rtcp_packet) * sizeof (guint32));

  /* verify the FIR contains both SSRCs */
  fail_unless_equals_int (ssrc1, GST_READ_UINT32_BE (fci_data));
  fail_unless_equals_int (1, fci_data[4]);
  fail_unless_equals_int (0, fci_data[5]);
  fail_unless_equals_int (0, fci_data[6]);
  fail_unless_equals_int (0, fci_data[7]);
  fci_data += 8;

  fail_unless_equals_int (ssrc0, GST_READ_UINT32_BE (fci_data));
  fail_unless_equals_int (1, fci_data[4]);
  fail_unless_equals_int (0, fci_data[5]);
  fail_unless_equals_int (0, fci_data[6]);
  fail_unless_equals_int (0, fci_data[7]);

  gst_rtcp_buffer_unmap (&rtcp);

  /* now "send" the produced RTCP FIR back to the sender */
  session_harness_recv_rtcp (send_h, buf);

  /* Remove the first 2 reconfigure events */
  ev = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  fail_unless_equals_int (GST_EVENT_RECONFIGURE, GST_EVENT_TYPE (ev));
  gst_event_unref (ev);
  ev = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  fail_unless_equals_int (GST_EVENT_RECONFIGURE, GST_EVENT_TYPE (ev));
  gst_event_unref (ev);

  /* Then pull and check the force key-unit events, for the right SSRCs */
  ev = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  fail_unless_equals_int (GST_EVENT_CUSTOM_UPSTREAM, GST_EVENT_TYPE (ev));
  fail_unless (gst_video_event_is_force_key_unit (ev));
  fail_unless_equals_int (ssrc1, _get_ssrc_from_event (ev));
  gst_event_unref (ev);

  ev = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  fail_unless_equals_int (GST_EVENT_CUSTOM_UPSTREAM, GST_EVENT_TYPE (ev));
  fail_unless (gst_video_event_is_force_key_unit (ev));
  fail_unless_equals_int (ssrc0, _get_ssrc_from_event (ev));
  gst_event_unref (ev);

  session_harness_free (send_h);
  session_harness_free (recv_h);
}

GST_END_TEST;

GST_START_TEST (test_request_pli)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;

  /* add PLI-capabilites to our caps */
  gst_caps_set_simple (h->caps, "rtcp-fb-nack-pli", G_TYPE_BOOLEAN, TRUE, NULL);
  /* clear pt-map to removed the cached caps without PLI */
  g_signal_emit_by_name (h->session, "clear-pt-map");

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Wait for first regular RTCP to be sent so that we are clear to send early RTCP */
  session_harness_produce_rtcp (h, 1);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  /* request PLI */
  session_harness_force_key_unit (h, 0, 0x12345678, TEST_BUF_PT, NULL, NULL);

  /* PLI should be produced immediately as early RTCP is allowed. Pull buffer
     without advancing the clock to ensure this is the case */
  buf = session_harness_pull_rtcp (h);
  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our PLI */
  fail_unless_equals_int (GST_RTCP_TYPE_PSFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_PSFB_TYPE_PLI,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));
  fail_unless_equals_int (0, gst_rtcp_packet_fb_get_fci_length (&rtcp_packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);
  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_request_fir_after_pli_in_caps)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint8 *fci_data;

  /* add PLI-capabilites to our caps */
  gst_caps_set_simple (h->caps, "rtcp-fb-nack-pli", G_TYPE_BOOLEAN, TRUE, NULL);
  /* clear pt-map to removed the cached caps without PLI */
  g_signal_emit_by_name (h->session, "clear-pt-map");

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Wait for first regular RTCP to be sent so that we are clear to send early RTCP */
  session_harness_produce_rtcp (h, 1);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  /* request PLI */
  session_harness_force_key_unit (h, 0, 0x12345678, TEST_BUF_PT, NULL, NULL);

  /* PLI should be produced immediately as early RTCP is allowed. Pull buffer
     without advancing the clock to ensure this is the case */
  buf = session_harness_pull_rtcp (h);
  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our PLI */
  fail_unless_equals_int (GST_RTCP_TYPE_PSFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_PSFB_TYPE_PLI,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));
  fail_unless_equals_int (0, gst_rtcp_packet_fb_get_fci_length (&rtcp_packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  /* Rebuild the caps */
  gst_caps_unref (h->caps);
  h->caps = generate_caps (TEST_BUF_PT);

  /* add FIR-capabilites to our caps */
  gst_caps_set_simple (h->caps, "rtcp-fb-ccm-fir", G_TYPE_BOOLEAN, TRUE, NULL);
  /* clear pt-map to removed the cached caps without fir */
  g_signal_emit_by_name (h->session, "clear-pt-map");

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* fix to make the test deterministic: We need to wait for the RTCP-thread
     to have settled to ensure the key-unit will considered once released */
  gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);

  /* request FIR */
  session_harness_force_key_unit (h, 0, 0x12345678, TEST_BUF_PT, NULL, NULL);

  session_harness_produce_rtcp (h, 1);
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our FIR */
  fail_unless_equals_int (GST_RTCP_TYPE_PSFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_PSFB_TYPE_FIR,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  /* FIR has sender-ssrc as normal, but media-ssrc set to 0, because
     it can have multiple media-ssrcs in its fci-data */
  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0, gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));
  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);

  fail_unless_equals_int (8,
      gst_rtcp_packet_fb_get_fci_length (&rtcp_packet) * sizeof (guint32));

  /* verify the FIR contains the SSRC */
  fail_unless_equals_int (0x12345678, GST_READ_UINT32_BE (fci_data));
  fail_unless_equals_int (1, fci_data[4]);
  fail_unless_equals_int (0, fci_data[5]);
  fail_unless_equals_int (0, fci_data[6]);
  fail_unless_equals_int (0, fci_data[7]);
  fail_unless_equals_int (0, fci_data[7]);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);
  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_illegal_rtcp_fb_packet)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  /* Zero length RTCP feedback packet (reduced size) */
  const guint8 rtcp_zero_fb_pkt[] = { 0x8f, 0xce, 0x00, 0x00 };

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  buf = gst_buffer_new_and_alloc (sizeof (rtcp_zero_fb_pkt));
  gst_buffer_fill (buf, 0, rtcp_zero_fb_pkt, sizeof (rtcp_zero_fb_pkt));
  GST_BUFFER_DTS (buf) = GST_BUFFER_PTS (buf) = G_GUINT64_CONSTANT (0);

  /* Push the packet, this did previously crash because length of packet was
   * never validated. */
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_illegal_rtcp_type_packet)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  const guint8 rtcp_invalid_type_pkt[] = {
    /* Initial SR vaid packet */
    0x81, 0xc8, 0x00, 0x0c, 0x3f, 0x33, 0xa4, 0xed,
    0xdf, 0xfe, 0x6d, 0x48, 0xad, 0xad, 0xf4, 0x28,
    0x04, 0xce, 0x6d, 0x92, 0x00, 0x00, 0x02, 0x08,
    0x00, 0x05, 0x7b, 0x69, 0x1c, 0x71, 0x28, 0x33,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x03, 0x3b, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    /* Invalid RTCP packet type (ignore it) */
    0x80, 0x00, 0x00, 0x00
  };
  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  buf = gst_buffer_new_and_alloc (sizeof (rtcp_invalid_type_pkt));
  gst_buffer_fill (buf, 0, rtcp_invalid_type_pkt,
      sizeof (rtcp_invalid_type_pkt));
  GST_BUFFER_DTS (buf) = GST_BUFFER_PTS (buf) = G_GUINT64_CONSTANT (0);

  /* Push the packet */
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  session_harness_free (h);
}

GST_END_TEST;

static const struct
{
  guint8 fci[8];
  guint fci_length;
  guint8 padding[4];
  guint pad_length;
  guint n_seqnums;
  guint seqnum;
} nack_padding_cases[] = {
  /* A padding word must not become a NACK for #0 and #3 */
  {{0x00, 0x64, 0x00, 0x00}, 4, {0x00, 0x00, 0x00, 0x04}, 4, 1, 100},
  /* A partial entry before the padding drops the NACK, whole entries too */
  {{0x00, 0x64, 0x00, 0x00, 0x07}, 5, {0x00, 0x00, 0x03}, 3, 0, 0},
  /* Padding reaching into the feedback header drops the packet */
  {{0x00, 0x64, 0x00, 0x00}, 4, {0x00, 0x00, 0x00, 0x09}, 4, 0, 0},
};

GST_START_TEST (test_receive_nack_padding)
{
  SessionHarness *h = session_harness_new ();
  const guint32 media_ssrc = 0xDEADBEEF;
  GPtrArray *events;

  /* NACKs are only handled for our own sources */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, media_ssrc)));

  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h,
          generate_padded_fb_rtcp (GST_RTCP_TYPE_RTPFB,
              GST_RTCP_RTPFB_TYPE_NACK, 0x12345678, media_ssrc,
              nack_padding_cases[__i__].fci,
              nack_padding_cases[__i__].fci_length,
              nack_padding_cases[__i__].padding,
              nack_padding_cases[__i__].pad_length)));

  events = pull_upstream_custom_events (h->send_rtp_h,
      "GstRTPRetransmissionRequest");
  fail_unless_equals_int (events->len, nack_padding_cases[__i__].n_seqnums);
  if (events->len > 0) {
    const GstStructure *s =
        gst_event_get_structure (g_ptr_array_index (events, 0));
    guint seqnum, ssrc;

    fail_unless (gst_structure_get_uint (s, "seqnum", &seqnum));
    fail_unless_equals_int (seqnum, nack_padding_cases[__i__].seqnum);
    fail_unless (gst_structure_get_uint (s, "ssrc", &ssrc));
    fail_unless_equals_uint64 (ssrc, media_ssrc);
  }
  g_ptr_array_unref (events);

  session_harness_free (h);
}

GST_END_TEST;

static const struct
{
  guint8 fci[12];
  guint fci_length;
  guint8 padding[8];
  guint pad_length;
  guint n_requests;
} fir_padding_cases[] = {
  /* FIR for our SSRC followed by a word of padding */
  {{0x12, 0x34, 0x56, 0x02, 0x01, 0, 0, 0}, 8,
      {0x00, 0x00, 0x00, 0x04}, 4, 1},
  /* Padding that looks like a FIR entry for our SSRC */
  {{0xca, 0xfe, 0xba, 0xbe, 0x01, 0, 0, 0}, 8,
      {0x12, 0x34, 0x56, 0x02, 0x00, 0x00, 0x00, 0x08}, 8, 0},
  /* Our SSRC split between a partial FCI entry and the padding */
  {{0xca, 0xfe, 0xba, 0xbe, 0x01, 0, 0, 0, 0x12, 0x34}, 10,
      {0x56, 0x02}, 2, 0},
  /* A half entry before the padding drops the FIR, whole entries too */
  {{0x12, 0x34, 0x56, 0x02, 0x01, 0, 0, 0, 0x12, 0x34, 0x56, 0x02}, 12,
      {0x00, 0x00, 0x00, 0x04}, 4, 0},
};

GST_START_TEST (test_receive_fir_padding)
{
  SessionHarness *h = session_harness_new ();
  /* The low byte doubles as the padding count of the last case */
  const guint32 media_ssrc = 0x12345602;
  const guint32 sender_ssrc = 0x87654321;
  GPtrArray *events;
  guint i;

  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, media_ssrc)));
  /* FIR is only handled from a known sender */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, sender_ssrc)));

  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h,
          generate_padded_fb_rtcp (GST_RTCP_TYPE_PSFB, GST_RTCP_PSFB_TYPE_FIR,
              sender_ssrc, 0, fir_padding_cases[__i__].fci,
              fir_padding_cases[__i__].fci_length,
              fir_padding_cases[__i__].padding,
              fir_padding_cases[__i__].pad_length)));

  events = pull_upstream_custom_events (h->send_rtp_h, "GstForceKeyUnit");
  fail_unless_equals_int (events->len, fir_padding_cases[__i__].n_requests);
  for (i = 0; i < events->len; i++) {
    const GstStructure *s =
        gst_event_get_structure (g_ptr_array_index (events, i));
    guint ssrc;
    gboolean all_headers;

    fail_unless (gst_structure_get_uint (s, "ssrc", &ssrc));
    fail_unless_equals_uint64 (ssrc, media_ssrc);
    fail_unless (gst_structure_get_boolean (s, "all-headers", &all_headers));
    fail_unless (all_headers);
  }
  g_ptr_array_unref (events);

  session_harness_free (h);
}

GST_END_TEST;

/* Key unit requests from a remote source, about the streams of a session that
 * sends several (as when simulcasting). A session has a single sender SSRC
 * for its feedback, so these are all requested by the same remote source. */
#define KEY_UNIT_REQUESTER 0xAAAAAAAA
#define KEY_UNIT_REQUESTER_2 0xBBBBBBBB
#define KEY_UNIT_SSRC_A 0x11111111
#define KEY_UNIT_SSRC_B 0x22222222
#define KEY_UNIT_SSRC_C 0x33333333
#define KEY_UNIT_START_TIME (10 * GST_SECOND)
/* Requests are throttled for 2 RTT, which is 500 ms with this round-trip */
#define KEY_UNIT_RTT (250 * GST_MSECOND)

static const guint32 key_unit_ssrcs[] =
    { KEY_UNIT_SSRC_A, KEY_UNIT_SSRC_B, KEY_UNIT_SSRC_C };

typedef struct
{
  guint32 ssrc;
  /* 0 if the report has no LSR, which makes the round-trip time unknown */
  GstClockTime rtt;
} KeyUnitReport;

/* The NTP time as rtp_source_process_rb() computes it from @ntpns */
static guint32
ntp_short_format (GstClockTime ntpns)
{
  guint64 ntp =
      gst_util_uint64_scale (ntpns, G_GUINT64_CONSTANT (1) << 32, GST_SECOND);

  return ((ntp + 0xffff) >> 16) & 0xffffffff;
}

/* An RR with a report block per entry in @reports. When received at @ntpns,
 * each gets the round-trip time of its entry. */
static void
add_rtcp_rr_packet (GstBuffer * gstbuf, guint32 sender_ssrc,
    GstClockTime ntpns, const KeyUnitReport * reports, guint n_reports)
{
  GstRTCPPacket packet;
  GstRTCPBuffer buffer = GST_RTCP_BUFFER_INIT;
  guint i;

  gst_rtcp_buffer_map (gstbuf, GST_MAP_READWRITE, &buffer);
  fail_unless (gst_rtcp_buffer_add_packet (&buffer, GST_RTCP_TYPE_RR, &packet));
  gst_rtcp_packet_rr_set_ssrc (&packet, sender_ssrc);
  for (i = 0; i < n_reports; i++) {
    guint32 lsr = 0;

    if (reports[i].rtt != 0)
      lsr = ntp_short_format (ntpns) -
          gst_util_uint64_scale (reports[i].rtt, 65536, GST_SECOND);
    fail_unless (gst_rtcp_packet_add_rb (&packet, reports[i].ssrc, 0, 0, 0, 0,
            lsr, 0));
  }
  gst_rtcp_buffer_unmap (&buffer);
}

static void
add_rtcp_pli_packet (GstBuffer * gstbuf, guint32 sender_ssrc,
    guint32 media_ssrc)
{
  GstRTCPPacket packet;
  GstRTCPBuffer buffer = GST_RTCP_BUFFER_INIT;

  gst_rtcp_buffer_map (gstbuf, GST_MAP_READWRITE, &buffer);
  fail_unless (gst_rtcp_buffer_add_packet (&buffer, GST_RTCP_TYPE_PSFB,
          &packet));
  gst_rtcp_packet_fb_set_type (&packet, GST_RTCP_PSFB_TYPE_PLI);
  gst_rtcp_packet_fb_set_sender_ssrc (&packet, sender_ssrc);
  gst_rtcp_packet_fb_set_media_ssrc (&packet, media_ssrc);
  gst_rtcp_buffer_unmap (&buffer);
}

static void
add_rtcp_fir_packet (GstBuffer * gstbuf, guint32 sender_ssrc,
    const guint32 * media_ssrcs, guint n_ssrcs)
{
  GstRTCPPacket packet;
  GstRTCPBuffer buffer = GST_RTCP_BUFFER_INIT;
  guint8 *fci;
  guint i;

  gst_rtcp_buffer_map (gstbuf, GST_MAP_READWRITE, &buffer);
  fail_unless (gst_rtcp_buffer_add_packet (&buffer, GST_RTCP_TYPE_PSFB,
          &packet));
  gst_rtcp_packet_fb_set_type (&packet, GST_RTCP_PSFB_TYPE_FIR);
  gst_rtcp_packet_fb_set_sender_ssrc (&packet, sender_ssrc);
  /* the media SSRCs are in the FCI */
  gst_rtcp_packet_fb_set_media_ssrc (&packet, 0);
  fail_unless (gst_rtcp_packet_fb_set_fci_length (&packet, 2 * n_ssrcs));
  fci = gst_rtcp_packet_fb_get_fci (&packet);
  for (i = 0; i < n_ssrcs; i++) {
    GST_WRITE_UINT32_BE (fci + 8 * i, media_ssrcs[i]);
    /* sequence number and reserved bytes */
    GST_WRITE_UINT32_BE (fci + 8 * i + 4, 0x01000000);
  }
  gst_rtcp_buffer_unmap (&buffer);
}

static void
session_harness_recv_rr (SessionHarness * h, guint32 sender_ssrc,
    const KeyUnitReport * reports, guint n_reports)
{
  GstBuffer *buf = gst_rtcp_buffer_new (1000);

  add_rtcp_rr_packet (buf, sender_ssrc,
      gst_clock_get_time (GST_CLOCK (h->testclock)), reports, n_reports);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));
}

static void
session_harness_recv_pli (SessionHarness * h, guint32 sender_ssrc,
    guint32 media_ssrc)
{
  GstBuffer *buf = gst_rtcp_buffer_new (1000);

  add_rtcp_pli_packet (buf, sender_ssrc, media_ssrc);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));
}

static void
session_harness_recv_fir (SessionHarness * h, guint32 sender_ssrc,
    const guint32 * media_ssrcs, guint n_ssrcs)
{
  GstBuffer *buf = gst_rtcp_buffer_new (1000);

  add_rtcp_fir_packet (buf, sender_ssrc, media_ssrcs, n_ssrcs);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));
}

/* A session sending the 3 streams, with an NTP time that follows the
 * TestClock to be able to craft reports with a known round-trip time. */
static SessionHarness *
session_harness_new_key_unit_sender (void)
{
  SessionHarness *h = session_harness_new ();
  guint i;

  gst_util_set_object_arg (G_OBJECT (h->session), "ntp-time-source",
      "clock-time");
  gst_test_clock_set_time (h->testclock, KEY_UNIT_START_TIME);

  for (i = 0; i < G_N_ELEMENTS (key_unit_ssrcs); i++)
    fail_unless_equals_int (GST_FLOW_OK,
        session_harness_send_rtp (h, generate_test_buffer (i,
                key_unit_ssrcs[i])));

  return h;
}

/* Verify, and consume, the key units requested from upstream since the last
 * call: exactly the ones for @ssrcs, in that order. */
static void
fail_unless_key_unit_requests (SessionHarness * h, const guint32 * ssrcs,
    guint n_ssrcs)
{
  GPtrArray *events =
      pull_upstream_custom_events (h->send_rtp_h, "GstForceKeyUnit");
  guint i;

  fail_unless_equals_int (events->len, n_ssrcs);
  for (i = 0; i < n_ssrcs; i++)
    fail_unless_equals_uint64 (_get_ssrc_from_event (g_ptr_array_index (events,
                i)), ssrcs[i]);

  g_ptr_array_unref (events);
}

static guint
session_harness_get_throttled_key_units (SessionHarness * h, guint32 ssrc)
{
  GObject *source = NULL;
  GstStructure *stats = NULL;
  guint count = G_MAXUINT;

  g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", ssrc,
      &source);
  fail_unless (source != NULL);
  g_object_get (source, "stats", &stats, NULL);
  fail_unless (gst_structure_get_uint (stats, "recv-key-unit-throttled-count",
          &count));

  gst_structure_free (stats);
  g_object_unref (source);

  return count;
}

/* One PLI per stream used to be throttled as a single request, as they all
 * come from the same remote source, so only the first one made it. */
GST_START_TEST (test_receive_key_unit_several_ssrcs)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = {
    {KEY_UNIT_SSRC_A, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_B, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_C, KEY_UNIT_RTT},
  };
  guint i;

  if (__i__ == 0) {
    /* all in the same compound packet */
    GstBuffer *buf = gst_rtcp_buffer_new (1000);

    add_rtcp_rr_packet (buf, KEY_UNIT_REQUESTER,
        gst_clock_get_time (GST_CLOCK (h->testclock)), reports,
        G_N_ELEMENTS (reports));
    for (i = 0; i < G_N_ELEMENTS (key_unit_ssrcs); i++)
      add_rtcp_pli_packet (buf, KEY_UNIT_REQUESTER, key_unit_ssrcs[i]);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));
  } else {
    /* or in a packet each, a millisecond apart */
    session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
        G_N_ELEMENTS (reports));
    for (i = 0; i < G_N_ELEMENTS (key_unit_ssrcs); i++) {
      session_harness_recv_pli (h, KEY_UNIT_REQUESTER, key_unit_ssrcs[i]);
      gst_test_clock_advance_time (h->testclock, GST_MSECOND);
    }
  }

  fail_unless_key_unit_requests (h, key_unit_ssrcs,
      G_N_ELEMENTS (key_unit_ssrcs));
  for (i = 0; i < G_N_ELEMENTS (key_unit_ssrcs); i++)
    fail_unless_equals_int (0,
        session_harness_get_throttled_key_units (h, key_unit_ssrcs[i]));

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_receive_key_unit_throttled_per_ssrc)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = { {KEY_UNIT_SSRC_A, KEY_UNIT_RTT} };
  const guint32 a[] = { KEY_UNIT_SSRC_A };

  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));

  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);

  /* repeating it within 2 RTT is dropped, whether as PLI or FIR... */
  gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
  session_harness_recv_fir (h, KEY_UNIT_REQUESTER, a, 1);
  fail_unless_key_unit_requests (h, NULL, 0);
  fail_unless_equals_int (2,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));

  /* ...and dropped requests do not extend the window, this is 550 ms after
   * the forwarded one */
  gst_test_clock_advance_time (h->testclock, 350 * GST_MSECOND);
  session_harness_recv_fir (h, KEY_UNIT_REQUESTER, a, 1);
  fail_unless_key_unit_requests (h, a, 1);

  /* a PLI is throttled by that FIR */
  gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, NULL, 0);
  fail_unless_equals_int (3,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));

  /* the window is less than 2 RTT, relative to the forwarded FIR */
  gst_test_clock_advance_time (h->testclock, 400 * GST_MSECOND - GST_NSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, NULL, 0);
  gst_test_clock_advance_time (h->testclock, GST_NSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);
  fail_unless_equals_int (4,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));

  session_harness_free (h);
}

GST_END_TEST;

/* The streams are throttled independently of each other */
GST_START_TEST (test_receive_key_unit_throttled_per_ssrc_interleaved)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = {
    {KEY_UNIT_SSRC_A, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_B, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_C, KEY_UNIT_RTT},
  };
  const guint32 a[] = { KEY_UNIT_SSRC_A };
  const guint32 b[] = { KEY_UNIT_SSRC_B };
  const guint32 c[] = { KEY_UNIT_SSRC_C };

  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));

  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);

  gst_test_clock_advance_time (h->testclock, 300 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_B);
  fail_unless_key_unit_requests (h, b, 1);
  /* still throttled for A */
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, NULL, 0);

  gst_test_clock_advance_time (h->testclock, 300 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_C);
  fail_unless_key_unit_requests (h, c, 1);
  /* A is over, and B is still throttled */
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_B);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);

  fail_unless_equals_int (1,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));
  fail_unless_equals_int (1,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_B));
  fail_unless_equals_int (0,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_C));

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_receive_key_unit_two_requesters)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = { {KEY_UNIT_SSRC_A, KEY_UNIT_RTT} };
  const guint32 a_twice[] = { KEY_UNIT_SSRC_A, KEY_UNIT_SSRC_A };

  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));
  session_harness_recv_rr (h, KEY_UNIT_REQUESTER_2, reports,
      G_N_ELEMENTS (reports));

  /* two remote sources can ask for the same stream */
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER_2, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a_twice, 2);

  /* and each is throttled by its own previous request */
  gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER_2, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, NULL, 0);
  fail_unless_equals_int (2,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));

  gst_test_clock_advance_time (h->testclock, 500 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER_2, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a_twice, 2);

  session_harness_free (h);
}

GST_END_TEST;

/* A FIR for several streams is evaluated per stream, it was all or nothing */
GST_START_TEST (test_receive_key_unit_fir_several_ssrcs)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = {
    {KEY_UNIT_SSRC_A, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_B, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_C, KEY_UNIT_RTT},
  };
  const guint32 b[] = { KEY_UNIT_SSRC_B };
  const guint32 a_and_c[] = { KEY_UNIT_SSRC_A, KEY_UNIT_SSRC_C };

  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));

  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_B);
  fail_unless_key_unit_requests (h, b, 1);

  /* only B is throttled */
  gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
  session_harness_recv_fir (h, KEY_UNIT_REQUESTER, key_unit_ssrcs,
      G_N_ELEMENTS (key_unit_ssrcs));
  fail_unless_key_unit_requests (h, a_and_c, 2);
  fail_unless_equals_int (0,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));
  fail_unless_equals_int (1,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_B));
  fail_unless_equals_int (0,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_C));

  /* 600 ms after A and C, 700 ms after B */
  gst_test_clock_advance_time (h->testclock, 600 * GST_MSECOND);
  session_harness_recv_fir (h, KEY_UNIT_REQUESTER, key_unit_ssrcs,
      G_N_ELEMENTS (key_unit_ssrcs));
  fail_unless_key_unit_requests (h, key_unit_ssrcs,
      G_N_ELEMENTS (key_unit_ssrcs));

  /* all are throttled */
  gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
  session_harness_recv_fir (h, KEY_UNIT_REQUESTER, key_unit_ssrcs,
      G_N_ELEMENTS (key_unit_ssrcs));
  fail_unless_key_unit_requests (h, NULL, 0);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_receive_key_unit_unknown_rtt)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  /* No LSR, so the round-trip time can not be computed */
  const KeyUnitReport reports[] = { {KEY_UNIT_SSRC_A, 0} };
  const guint32 a[] = { KEY_UNIT_SSRC_A };
  const guint32 a_thrice[] =
      { KEY_UNIT_SSRC_A, KEY_UNIT_SSRC_A, KEY_UNIT_SSRC_A };

  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));

  /* nothing to throttle with */
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  session_harness_recv_fir (h, KEY_UNIT_REQUESTER, a, 1);
  fail_unless_key_unit_requests (h, a_thrice, 3);
  fail_unless_equals_int (0,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));

  session_harness_free (h);
}

GST_END_TEST;

/* An absurd round-trip time must not disable the key units */
GST_START_TEST (test_receive_key_unit_rtt_capped)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = { {KEY_UNIT_SSRC_A, 6 * GST_SECOND} };
  const guint32 a[] = { KEY_UNIT_SSRC_A };

  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));

  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);

  /* it is considered to be 500 ms, so 1 s of throttling */
  gst_test_clock_advance_time (h->testclock, 500 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, NULL, 0);

  gst_test_clock_advance_time (h->testclock, 600 * GST_MSECOND);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);

  session_harness_free (h);
}

GST_END_TEST;

/* Without the sender SSRC, each stream is its own requester */
GST_START_TEST (test_receive_key_unit_no_sender_ssrc)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = {
    {KEY_UNIT_SSRC_A, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_B, KEY_UNIT_RTT},
    {KEY_UNIT_SSRC_C, KEY_UNIT_RTT},
  };
  const guint32 a[] = { KEY_UNIT_SSRC_A };

  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));

  session_harness_recv_pli (h, 0, KEY_UNIT_SSRC_A);
  session_harness_recv_pli (h, 0, KEY_UNIT_SSRC_B);
  session_harness_recv_pli (h, 0, KEY_UNIT_SSRC_C);
  fail_unless_key_unit_requests (h, key_unit_ssrcs,
      G_N_ELEMENTS (key_unit_ssrcs));

  /* the round-trip time is known from the last report about that stream */
  gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
  session_harness_recv_pli (h, 0, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, NULL, 0);
  fail_unless_equals_int (1,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));

  gst_test_clock_advance_time (h->testclock, 500 * GST_MSECOND);
  session_harness_recv_pli (h, 0, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);

  session_harness_free (h);
}

GST_END_TEST;

/* Only the streams that the session sends can be requested */
GST_START_TEST (test_receive_key_unit_not_our_ssrc)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = { {KEY_UNIT_SSRC_A, KEY_UNIT_RTT} };
  const guint32 remote_ssrc = 0xCCCCCCCC;
  const guint32 unknown_ssrc = 0xDDDDDDDD;
  const guint32 fir_ssrcs[] = { remote_ssrc, unknown_ssrc, KEY_UNIT_SSRC_A };
  const guint32 a[] = { KEY_UNIT_SSRC_A };

  /* a stream that we receive */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, remote_ssrc)));
  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));

  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, remote_ssrc);
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, unknown_ssrc);
  session_harness_recv_fir (h, KEY_UNIT_REQUESTER, fir_ssrcs,
      G_N_ELEMENTS (fir_ssrcs));
  fail_unless_key_unit_requests (h, a, 1);
  fail_unless_equals_int (0,
      session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));

  session_harness_free (h);
}

GST_END_TEST;

/* The round-trip time is the one of the report about the requested stream,
 * or if there is none, of the last report that the requester sent. */
GST_START_TEST (test_receive_key_unit_rtt_source)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const guint32 a[] = { KEY_UNIT_SSRC_A };
  const guint32 b[] = { KEY_UNIT_SSRC_B };
  const guint32 a_and_b[] = { KEY_UNIT_SSRC_A, KEY_UNIT_SSRC_B };

  if (__i__ == 0) {
    /* The last report is about B, with a round-trip time that gives a
     * 100 ms window. That one is not for A. */
    const KeyUnitReport reports[] = {
      {KEY_UNIT_SSRC_A, KEY_UNIT_RTT},
      {KEY_UNIT_SSRC_B, KEY_UNIT_RTT / 5},
    };

    session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
        G_N_ELEMENTS (reports));
    session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
    session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_B);
    fail_unless_key_unit_requests (h, a_and_b, 2);

    gst_test_clock_advance_time (h->testclock, 300 * GST_MSECOND);
    session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
    session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_B);
    fail_unless_key_unit_requests (h, b, 1);
  } else {
    /* The report about A has no LSR, use the last report which is about B */
    const KeyUnitReport reports[] = {
      {KEY_UNIT_SSRC_A, 0},
      {KEY_UNIT_SSRC_B, KEY_UNIT_RTT},
    };

    session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
        G_N_ELEMENTS (reports));
    session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
    fail_unless_key_unit_requests (h, a, 1);

    gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
    session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
    fail_unless_key_unit_requests (h, NULL, 0);
    fail_unless_equals_int (1,
        session_harness_get_throttled_key_units (h, KEY_UNIT_SSRC_A));
  }

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_receive_key_unit_stream_replacement)
{
  SessionHarness *h = session_harness_new_key_unit_sender ();
  const KeyUnitReport reports[] = { {KEY_UNIT_SSRC_A, KEY_UNIT_RTT} };
  const guint32 a[] = { KEY_UNIT_SSRC_A };
  GstClockTime request_time;
  GstBuffer *buf;
  GObject *source;
  guint i;

  g_object_set (h->session, "rtcp-min-interval", 20 * GST_MSECOND, NULL);
  session_harness_recv_rr (h, KEY_UNIT_REQUESTER, reports,
      G_N_ELEMENTS (reports));
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);
  request_time = gst_clock_get_time (GST_CLOCK (h->testclock));

  g_signal_emit_by_name (h->session, "send-bye");
  for (i = 0; i < 8; i++) {
    session_harness_produce_rtcp (h, 1);
    buf = session_harness_pull_rtcp (h);
    fail_unless (buf != NULL);
    gst_buffer_unref (buf);

    source = NULL;
    g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc",
        KEY_UNIT_SSRC_A, &source);
    if (source == NULL)
      break;
    g_object_unref (source);
  }
  fail_unless (source == NULL);
  fail_unless (gst_clock_get_time (GST_CLOCK (h->testclock)) - request_time <
      2 * KEY_UNIT_RTT);

  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, KEY_UNIT_SSRC_A)));
  session_harness_recv_pli (h, KEY_UNIT_REQUESTER, KEY_UNIT_SSRC_A);
  fail_unless_key_unit_requests (h, a, 1);

  session_harness_free (h);
}

GST_END_TEST;

/* Key unit requests made by a session, for the streams it receives */
#define KEY_UNIT_OWN_SSRC 0xDEADBEEF

typedef enum
{
  /* FIR rather than PLI */
  KEY_UNIT_FIR = 1 << 0,
  KEY_UNIT_REDUCED_SIZE = 1 << 1,
  /* rtcp-key-unit-max-delay is 0, rather than the default */
  KEY_UNIT_INSTANT = 1 << 2,
} KeyUnitFlags;

/* The packets of an RTCP buffer, like "RR SDES PLI(deadbeef>11111111)". The
 * feedback has its sender SSRC and what it is about. A FIR has an item for
 * each entry, with its sequence number: "FIR(deadbeef>11111111#1)". */
static gchar *
rtcp_buffer_describe (GstBuffer * buf)
{
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GString *desc = g_string_new (NULL);
  gboolean more;

  fail_unless (gst_rtcp_buffer_validate_reduced (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);

  for (more = gst_rtcp_buffer_get_first_packet (&rtcp, &packet); more;
      more = gst_rtcp_packet_move_to_next (&packet)) {
    GstRTCPType type = gst_rtcp_packet_get_type (&packet);

    if (desc->len > 0)
      g_string_append_c (desc, ' ');

    if (type == GST_RTCP_TYPE_SR) {
      g_string_append (desc, "SR");
    } else if (type == GST_RTCP_TYPE_RR) {
      g_string_append (desc, "RR");
    } else if (type == GST_RTCP_TYPE_SDES) {
      g_string_append (desc, "SDES");
    } else if (type == GST_RTCP_TYPE_PSFB
        && gst_rtcp_packet_fb_get_type (&packet) == GST_RTCP_PSFB_TYPE_PLI) {
      g_string_append_printf (desc, "PLI(%08x>%08x)",
          gst_rtcp_packet_fb_get_sender_ssrc (&packet),
          gst_rtcp_packet_fb_get_media_ssrc (&packet));
    } else if (type == GST_RTCP_TYPE_PSFB
        && gst_rtcp_packet_fb_get_type (&packet) == GST_RTCP_PSFB_TYPE_FIR) {
      const guint8 *fci = gst_rtcp_packet_fb_get_fci (&packet);
      guint n_entries = gst_rtcp_packet_fb_get_fci_length (&packet) / 2;
      guint i;

      for (i = 0; i < n_entries; i++)
        g_string_append_printf (desc, "%sFIR(%08x>%08x#%u)", i > 0 ? " " : "",
            gst_rtcp_packet_fb_get_sender_ssrc (&packet),
            GST_READ_UINT32_BE (fci + 8 * i), fci[8 * i + 4]);
    } else if (type == GST_RTCP_TYPE_RTPFB
        && gst_rtcp_packet_fb_get_type (&packet) == GST_RTCP_RTPFB_TYPE_NACK) {
      g_string_append_printf (desc, "NACK(%08x>%08x)",
          gst_rtcp_packet_fb_get_sender_ssrc (&packet),
          gst_rtcp_packet_fb_get_media_ssrc (&packet));
    } else {
      g_string_append_printf (desc, "?%u", type);
    }
  }

  gst_rtcp_buffer_unmap (&rtcp);

  return g_string_free (desc, FALSE);
}

typedef struct
{
  guint regular;
  guint early;
} RtcpPacketCounts;

static gboolean
count_rtcp_packets (G_GNUC_UNUSED GObject * rtpsession,
    G_GNUC_UNUSED GstBuffer * rtcp_buffer, gboolean is_early,
    RtcpPacketCounts * counts)
{
  if (is_early)
    counts->early++;
  else
    counts->regular++;

  return TRUE;
}

/* A session requesting key units for the first @n_streams streams of
 * KEY_UNIT_SSRC_A, B and C. It has the RTCP timing of the session default, or
 * the one of the instant path with KEY_UNIT_INSTANT. */
static SessionHarness *
session_harness_new_key_unit_requester (KeyUnitFlags flags, guint n_streams)
{
  SessionHarness *h = session_harness_new ();
  guint i;

  gst_caps_set_simple (h->caps,
      (flags & KEY_UNIT_FIR) ? "rtcp-fb-ccm-fir" : "rtcp-fb-nack-pli",
      G_TYPE_BOOLEAN, TRUE, NULL);
  /* clear pt-map to remove the cached caps without the feedback */
  g_signal_emit_by_name (h->session, "clear-pt-map");

  g_object_set (h->internal_session, "internal-ssrc", KEY_UNIT_OWN_SSRC,
      "rtcp-reduced-size", (flags & KEY_UNIT_REDUCED_SIZE) != 0, NULL);
  if (flags & KEY_UNIT_INSTANT)
    g_object_set (h->internal_session, "rtcp-key-unit-max-delay", (guint64) 0,
        NULL);

  for (i = 0; i < n_streams; i++)
    fail_unless_equals_int (GST_FLOW_OK,
        session_harness_recv_rtp (h, generate_test_buffer (0,
                key_unit_ssrcs[i])));

  /* wait for the RTCP thread to have settled, to ensure that the key unit
   * requests are considered once they are made */
  gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);

  return h;
}

/* The feedback of a key unit request, like "PLI(deadbeef>11111111)" */
static gchar *
key_unit_feedback (KeyUnitFlags flags, guint32 ssrc, guint fir_seqnum)
{
  if (flags & KEY_UNIT_FIR)
    return g_strdup_printf ("FIR(%08x>%08x#%u)", KEY_UNIT_OWN_SSRC, ssrc,
        fir_seqnum);

  return g_strdup_printf ("PLI(%08x>%08x)", KEY_UNIT_OWN_SSRC, ssrc);
}

/* The whole packet for a key unit request. An early one has no report with
 * reduced-size RTCP, unlike a regular one. */
static gchar *
key_unit_rtcp (KeyUnitFlags flags, gboolean early, guint32 ssrc,
    guint fir_seqnum)
{
  gchar *feedback = key_unit_feedback (flags, ssrc, fir_seqnum);
  gchar *rtcp;

  if (early && (flags & KEY_UNIT_REDUCED_SIZE))
    return feedback;

  rtcp = g_strconcat ("RR SDES ", feedback, NULL);
  g_free (feedback);

  return rtcp;
}

/* A regular RTCP packet, then 1 ms on. An early packet at the time of the
 * regular one looks like it to the rules for the early ones that follow, which
 * would then not be held. */
static void
session_harness_send_regular_rtcp (SessionHarness * h)
{
  session_harness_produce_rtcp (h, 1);
  gst_buffer_unref (session_harness_pull_rtcp (h));
  gst_test_clock_advance_time (h->testclock, GST_MSECOND);
}

/* The description of the single packet that the RTCP thread has sent by the
 * time it has settled */
static gchar *
session_harness_pull_rtcp_description (SessionHarness * h)
{
  GstBuffer *buf;
  gchar *desc;

  gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);
  fail_unless_equals_int (1, gst_harness_buffers_in_queue (h->rtcp_h));
  buf = session_harness_pull_rtcp (h);
  desc = rtcp_buffer_describe (buf);
  gst_buffer_unref (buf);

  return desc;
}

static void
fail_unless_key_unit_rtcp_sent (SessionHarness * h, KeyUnitFlags flags,
    gboolean early, guint32 ssrc, guint fir_seqnum)
{
  gchar *desc = session_harness_pull_rtcp_description (h);
  gchar *expected = key_unit_rtcp (flags, early, ssrc, fir_seqnum);

  fail_unless_equals_string (desc, expected);
  g_free (desc);
  g_free (expected);
}

static void
fail_unless_no_rtcp_sent (SessionHarness * h)
{
  gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->rtcp_h));
}

#define fail_unless_clock_time(h, expected) \
    fail_unless_equals_uint64 (expected, \
        gst_clock_get_time (GST_CLOCK ((h)->testclock)))

GST_START_TEST (test_rtcp_key_unit_max_delay_property)
{
  SessionHarness *h = session_harness_new ();
  guint64 max_delay;

  /* 5 s, as it was before there was a property */
  g_object_get (h->internal_session, "rtcp-key-unit-max-delay", &max_delay,
      NULL);
  fail_unless_equals_uint64 (5 * GST_SECOND, max_delay);

  g_object_set (h->internal_session, "rtcp-key-unit-max-delay", (guint64) 0,
      NULL);
  g_object_get (h->internal_session, "rtcp-key-unit-max-delay", &max_delay,
      NULL);
  fail_unless_equals_uint64 (0, max_delay);

  g_object_set (h->internal_session, "rtcp-key-unit-max-delay",
      200 * GST_MSECOND, NULL);
  g_object_get (h->internal_session, "rtcp-key-unit-max-delay", &max_delay,
      NULL);
  fail_unless_equals_uint64 (200 * GST_MSECOND, max_delay);

  session_harness_free (h);
}

GST_END_TEST;

/* The first request after a regular RTCP packet is sent at once, in an early
 * packet. The one for another stream right after it is sent at once too with
 * the instant path. By default, the rules of RFC 4585 hold it until about T_rr
 * after the early packet. */
GST_START_TEST (test_request_key_unit_after_early_rtcp)
{
  KeyUnitFlags flags = __i__;
  SessionHarness *h = session_harness_new_key_unit_requester (flags, 2);
  GstClockTime start;
  gchar *desc, *feedback;

  session_harness_send_regular_rtcp (h);
  start = gst_clock_get_time (GST_CLOCK (h->testclock));

  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_A, TEST_BUF_PT, NULL,
      NULL);
  fail_unless_key_unit_rtcp_sent (h, flags, TRUE, KEY_UNIT_SSRC_A, 1);
  fail_unless_clock_time (h, start);

  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_B, TEST_BUF_PT, NULL,
      NULL);
  if (flags & KEY_UNIT_INSTANT) {
    fail_unless_key_unit_rtcp_sent (h, flags, TRUE, KEY_UNIT_SSRC_B, 1);
    fail_unless_clock_time (h, start);
  } else {
    fail_unless_no_rtcp_sent (h);

    /* T_rr is several seconds with this session. The packet is an early one,
     * or a regular one if it is also time for a report, so only the end of it
     * is compared. */
    session_harness_produce_rtcp (h, 1);
    desc = session_harness_pull_rtcp_description (h);
    feedback = key_unit_feedback (flags, KEY_UNIT_SSRC_B, 1);
    fail_unless (g_str_has_suffix (desc, feedback), "unexpected %s", desc);
    fail_unless (gst_clock_get_time (GST_CLOCK (h->testclock)) >=
        start + GST_SECOND);
    g_free (desc);
    g_free (feedback);
  }

  session_harness_free (h);
}

GST_END_TEST;

/* There is no early packet before the first regular one: a request is sent in
 * the first one, which is made at once with the instant path. */
GST_START_TEST (test_request_key_unit_first_rtcp)
{
  KeyUnitFlags flags = __i__;
  SessionHarness *h = session_harness_new_key_unit_requester (flags, 1);
  RtcpPacketCounts counts = { 0, };
  GstClockTime start = gst_clock_get_time (GST_CLOCK (h->testclock));

  g_signal_connect (h->internal_session, "on-sending-rtcp",
      G_CALLBACK (count_rtcp_packets), &counts);
  fail_unless (gst_test_clock_get_next_entry_time (h->testclock) > start);

  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_A, TEST_BUF_PT, NULL,
      NULL);
  if (flags & KEY_UNIT_INSTANT) {
    fail_unless_clock_time (h, start);
  } else {
    fail_unless_no_rtcp_sent (h);
    session_harness_produce_rtcp (h, 1);
    fail_unless (gst_clock_get_time (GST_CLOCK (h->testclock)) > start);
  }

  /* with the report, even with reduced-size RTCP */
  fail_unless_key_unit_rtcp_sent (h, flags, FALSE, KEY_UNIT_SSRC_A, 1);
  fail_unless_equals_int (1, counts.regular);
  fail_unless_equals_int (0, counts.early);

  session_harness_free (h);
}

GST_END_TEST;

/* The streams of a bundled or simulcast session that a key unit is requested
 * for together do not wait for the RTCP of one another: right after one is
 * sent, the others are sent at once too, with the same sender SSRC. */
GST_START_TEST (test_request_key_unit_several_ssrcs_instantly)
{
  KeyUnitFlags flags = KEY_UNIT_INSTANT | __i__;
  SessionHarness *h = session_harness_new_key_unit_requester (flags, 3);
  gboolean sent[3] = { FALSE, };
  guint n_sent = 0, attempts, i;
  GstClockTime start;

  session_harness_send_regular_rtcp (h);
  start = gst_clock_get_time (GST_CLOCK (h->testclock));

  /* The first request is sent at once in any case, being after a regular
   * packet. As it is sent before the next ones are made, they are held by
   * default whatever the scheduling of the RTCP thread. */
  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_A, TEST_BUF_PT, NULL,
      NULL);
  fail_unless_key_unit_rtcp_sent (h, flags, TRUE, KEY_UNIT_SSRC_A, 1);

  for (i = 1; i < 3; i++)
    session_harness_force_key_unit (h, 0, key_unit_ssrcs[i], TEST_BUF_PT, NULL,
        NULL);

  /* in a packet or in several ones, depending on when the RTCP thread gets to
   * them */
  for (attempts = 0; n_sent < 2 && attempts < 10; attempts++) {
    gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);

    while (gst_harness_buffers_in_queue (h->rtcp_h) > 0) {
      GstBuffer *buf = session_harness_pull_rtcp (h);
      gchar *desc = rtcp_buffer_describe (buf);

      for (i = 1; i < 3; i++) {
        gchar *feedback = key_unit_feedback (flags, key_unit_ssrcs[i], 1);

        if (strstr (desc, feedback)) {
          fail_if (sent[i], "%s sent twice", feedback);
          sent[i] = TRUE;
          n_sent++;
        }
        g_free (feedback);
      }

      g_free (desc);
      gst_buffer_unref (buf);
    }

    if (n_sent < 2) {
      /* A request that is made while the RTCP thread makes a packet is waited
       * for at the time it was made, which the test clock does not release by
       * itself. It is due, as that is the current time. */
      GstClockID id = gst_test_clock_process_next_clock_id (h->testclock);

      fail_unless (id != NULL, "%u of 2 sent, the others are held", n_sent);
      gst_clock_id_unref (id);
    }
  }

  fail_unless_equals_int (2, n_sent);
  fail_unless_clock_time (h, start);

  session_harness_free (h);
}

GST_END_TEST;

/* A FIR has the sequence number of the stream, that goes up with each one */
GST_START_TEST (test_request_fir_instantly)
{
  KeyUnitFlags flags =
      KEY_UNIT_INSTANT | KEY_UNIT_FIR | (__i__ ? KEY_UNIT_REDUCED_SIZE : 0);
  SessionHarness *h = session_harness_new_key_unit_requester (flags, 2);
  GstClockTime start;

  session_harness_send_regular_rtcp (h);
  start = gst_clock_get_time (GST_CLOCK (h->testclock));

  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_A, TEST_BUF_PT, NULL,
      NULL);
  fail_unless_key_unit_rtcp_sent (h, flags, TRUE, KEY_UNIT_SSRC_A, 1);
  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_B, TEST_BUF_PT, NULL,
      NULL);
  fail_unless_key_unit_rtcp_sent (h, flags, TRUE, KEY_UNIT_SSRC_B, 1);
  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_A, TEST_BUF_PT, NULL,
      NULL);
  fail_unless_key_unit_rtcp_sent (h, flags, TRUE, KEY_UNIT_SSRC_A, 2);
  fail_unless_clock_time (h, start);

  session_harness_free (h);
}

GST_END_TEST;

/* Early packets postpone the regular ones, which are still sent about as often
 * as without them: an early packet becomes a regular one once an interval has
 * passed since the last regular one. */
GST_START_TEST (test_request_key_unit_instantly_regular_rtcp)
{
  KeyUnitFlags flags = KEY_UNIT_INSTANT | (__i__ ? KEY_UNIT_REDUCED_SIZE : 0);
  SessionHarness *h = session_harness_new_key_unit_requester (flags, 1);
  gchar *feedback = key_unit_feedback (flags, KEY_UNIT_SSRC_A, 1);
  RtcpPacketCounts counts = { 0, };
  GstClockTime now, last_regular, max_gap = 0;
  guint i;

  g_signal_connect (h->internal_session, "on-sending-rtcp",
      G_CALLBACK (count_rtcp_packets), &counts);

  session_harness_send_regular_rtcp (h);
  last_regular = now = gst_clock_get_time (GST_CLOCK (h->testclock));

  /* 10 seconds with a request every 100 ms, while regular RTCP is every 0.5 s
   * or so for the session */
  for (i = 0; i < 100; i++) {
    guint regular = counts.regular;
    gchar *desc;

    gst_test_clock_advance_time (h->testclock, 100 * GST_MSECOND);
    session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_A, TEST_BUF_PT, NULL,
        NULL);
    desc = session_harness_pull_rtcp_description (h);
    fail_unless (g_str_has_suffix (desc, feedback), "unexpected %s", desc);
    g_free (desc);

    now = gst_clock_get_time (GST_CLOCK (h->testclock));
    if (counts.regular > regular) {
      max_gap = MAX (max_gap, now - last_regular);
      last_regular = now;
    }
  }
  max_gap = MAX (max_gap, now - last_regular);

  fail_unless (max_gap <= 2 * GST_SECOND, "%u regular packets, up to %"
      GST_TIME_FORMAT " apart", counts.regular, GST_TIME_ARGS (max_gap));

  g_free (feedback);
  session_harness_free (h);
}

GST_END_TEST;

/* NACK is sent at once whatever rtcp-key-unit-max-delay is, also right after a
 * key unit request */
GST_START_TEST (test_request_nack_after_key_unit)
{
  KeyUnitFlags flags = __i__ ? KEY_UNIT_INSTANT : 0;
  SessionHarness *h = session_harness_new_key_unit_requester (flags, 1);
  GstClockTime start;
  gchar *desc;

  session_harness_send_regular_rtcp (h);
  start = gst_clock_get_time (GST_CLOCK (h->testclock));

  session_harness_force_key_unit (h, 0, KEY_UNIT_SSRC_A, TEST_BUF_PT, NULL,
      NULL);
  fail_unless_key_unit_rtcp_sent (h, flags, TRUE, KEY_UNIT_SSRC_A, 1);

  session_harness_rtp_retransmission_request (h, KEY_UNIT_SSRC_A, 1234, 0, 0,
      0);
  desc = session_harness_pull_rtcp_description (h);
  fail_unless_equals_string (desc, "RR SDES NACK(deadbeef>11111111)");
  fail_unless_clock_time (h, start);
  g_free (desc);

  session_harness_free (h);
}

GST_END_TEST;

/* Memory that can be mapped, but neither shared nor copied */
typedef struct
{
  GstMemory mem;
  guint8 *data;
} NoCopyMemory;

typedef struct
{
  GstAllocator parent;
} NoCopyAllocator;

typedef struct
{
  GstAllocatorClass parent_class;
} NoCopyAllocatorClass;

GType no_copy_allocator_get_type (void);
G_DEFINE_TYPE (NoCopyAllocator, no_copy_allocator, GST_TYPE_ALLOCATOR);

static gpointer
no_copy_mem_map (GstMemory * mem, G_GNUC_UNUSED gsize maxsize,
    G_GNUC_UNUSED GstMapFlags flags)
{
  return ((NoCopyMemory *) mem)->data;
}

static void
no_copy_mem_unmap (G_GNUC_UNUSED GstMemory * mem)
{
}

static GstMemory *
no_copy_mem_share (G_GNUC_UNUSED GstMemory * mem,
    G_GNUC_UNUSED gssize offset, G_GNUC_UNUSED gssize size)
{
  return NULL;
}

static void
no_copy_allocator_free (G_GNUC_UNUSED GstAllocator * allocator,
    GstMemory * mem)
{
  g_free (((NoCopyMemory *) mem)->data);
  g_free (mem);
}

static void
no_copy_allocator_class_init (NoCopyAllocatorClass * klass)
{
  klass->parent_class.free = no_copy_allocator_free;
}

static void
no_copy_allocator_init (NoCopyAllocator * self)
{
  GstAllocator *allocator = GST_ALLOCATOR_CAST (self);

  allocator->mem_type = "NoCopyMemory";
  allocator->mem_map = no_copy_mem_map;
  allocator->mem_unmap = no_copy_mem_unmap;
  allocator->mem_share = no_copy_mem_share;
  allocator->mem_copy = no_copy_mem_share;
}

/* Moves the bytes of @buf into one memory from @allocator */
static GstBuffer *
buffer_in_no_copy_memory (GstAllocator * allocator, GstBuffer * buf)
{
  NoCopyMemory *mem = g_new0 (NoCopyMemory, 1);
  gsize size = gst_buffer_get_size (buf);
  GstBuffer *out = gst_buffer_new ();

  mem->data = g_malloc (size);
  gst_buffer_extract (buf, 0, mem->data, size);
  gst_buffer_unref (buf);
  gst_memory_init (GST_MEMORY_CAST (mem), 0, allocator, NULL, size, 0, 0,
      size);
  gst_buffer_append_memory (out, GST_MEMORY_CAST (mem));

  return out;
}

GST_START_TEST (test_receive_feedback_copy_failure)
{
  SessionHarness *h = session_harness_new ();
  GstAllocator *allocator = g_object_new (no_copy_allocator_get_type (), NULL);
  const guint8 rr[] = { 0x80, 0xc9, 0x00, 0x01, 0x12, 0x34, 0x56, 0x78 };
  const guint8 fci[] = { 0x00, 0x64, 0x00, 0x00 };
  const guint32 media_ssrc = 0xDEADBEEF;
  FeedbackFCIData fb = { 0, NULL };
  GPtrArray *events;
  GstBuffer *buf;

  gst_object_ref_sink (allocator);
  /* #0 only retains the NACK, #1 also copies its FCI for the signal */
  if (__i__ == 1)
    g_signal_connect (h->internal_session, "on-feedback-rtcp",
        G_CALLBACK (record_feedback_fci_cb), &fb);

  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, media_ssrc)));

  /* After an RR, so that neither copy covers the whole buffer */
  buf = gst_buffer_append (gst_rtcp_buffer_new_copy_data (rr, sizeof (rr)),
      generate_padded_fb_rtcp (GST_RTCP_TYPE_RTPFB, GST_RTCP_RTPFB_TYPE_NACK,
          0x12345678, media_ssrc, fci, sizeof (fci), NULL, 0));
  buf = buffer_in_no_copy_memory (allocator, buf);
  fail_unless (gst_buffer_copy_region (buf, GST_BUFFER_COPY_MEMORY, 8,
          16) == NULL);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));

  /* The NACK is still handled and the signal gets a copy of its FCI */
  events = pull_upstream_custom_events (h->send_rtp_h,
      "GstRTPRetransmissionRequest");
  fail_unless_equals_int (events->len, 1);
  g_ptr_array_unref (events);
  fail_unless_equals_int (fb.count, __i__);
  if (__i__ == 1) {
    fail_unless (fb.fci != NULL);
    fail_unless_equals_int (gst_buffer_get_size (fb.fci), sizeof (fci));
    fail_unless_equals_int (gst_buffer_memcmp (fb.fci, 0, fci, sizeof (fci)),
        0);
  }
  gst_clear_buffer (&fb.fci);

  session_harness_free (h);
  gst_object_unref (allocator);
}

GST_END_TEST;

typedef struct
{
  GCond *cond;
  GMutex *mutex;
  gboolean fired;
} FeedbackRTCPCallbackData;

static void
feedback_rtcp_cb (G_GNUC_UNUSED GstElement * element,
    G_GNUC_UNUSED guint fbtype, G_GNUC_UNUSED guint fmt,
    G_GNUC_UNUSED guint sender_ssrc, G_GNUC_UNUSED guint media_ssrc,
    G_GNUC_UNUSED GstBuffer * fci, FeedbackRTCPCallbackData * cb_data)
{
  g_mutex_lock (cb_data->mutex);
  cb_data->fired = TRUE;
  g_cond_wait (cb_data->cond, cb_data->mutex);
  g_mutex_unlock (cb_data->mutex);
}

static void *
send_feedback_rtcp (SessionHarness * h)
{
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstBuffer *buffer = gst_rtcp_buffer_new (1000);

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_PSFB, &packet));
  gst_rtcp_packet_fb_set_type (&packet, GST_RTCP_PSFB_TYPE_PLI);
  gst_rtcp_packet_fb_set_fci_length (&packet, 0);
  gst_rtcp_packet_fb_set_media_ssrc (&packet, 0xABE2B0B);
  gst_rtcp_packet_fb_set_media_ssrc (&packet, 0xDEADBEEF);
  gst_rtcp_buffer_unmap (&rtcp);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buffer));

  return NULL;
}

GST_START_TEST (test_feedback_rtcp_race)
{
  SessionHarness *h = session_harness_new ();

  GCond cond;
  GMutex mutex;
  FeedbackRTCPCallbackData cb_data;
  GThread *send_rtcp_thread;

  g_cond_init (&cond);
  g_mutex_init (&mutex);
  cb_data.cond = &cond;
  cb_data.mutex = &mutex;
  cb_data.fired = FALSE;
  g_signal_connect (h->internal_session, "on-feedback-rtcp",
      G_CALLBACK (feedback_rtcp_cb), &cb_data);

  /* Push RTP buffer making external source with SSRC=0xDEADBEEF */
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h,
          generate_test_buffer (0, 0xDEADBEEF)));

  /* Push feedback RTCP with media SSRC=0xDEADBEEF */
  send_rtcp_thread = g_thread_new (NULL, (GThreadFunc) send_feedback_rtcp, h);

  /* Waiting for feedback RTCP callback to fire */
  while (!cb_data.fired)
    g_usleep (G_USEC_PER_SEC / 100);

  /* While send_rtcp_thread thread is waiting for our signal
     advance the clock by 30sec triggering removal of 0xDEADBEEF,
     as if the source was inactive for too long */
  session_harness_advance_and_crank (h, GST_SECOND * 30);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  /* Let send_rtcp_thread finish */
  g_mutex_lock (&mutex);
  g_cond_signal (&cond);
  g_mutex_unlock (&mutex);
  g_thread_join (send_rtcp_thread);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_dont_send_rtcp_while_idle)
{
  SessionHarness *h = session_harness_new ();

  /* verify the RTCP thread has not started */
  fail_unless_equals_int (0, gst_test_clock_peek_id_count (h->testclock));
  /* and that no RTCP has been pushed */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->rtcp_h));

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_send_rtcp_when_signalled)
{
  SessionHarness *h = session_harness_new ();
  gboolean ret;

  /* verify the RTCP thread has not started */
  fail_unless_equals_int (0, gst_test_clock_peek_id_count (h->testclock));
  /* and that no RTCP has been pushed */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->rtcp_h));

  /* then ask explicitly to send RTCP */
  g_signal_emit_by_name (h->internal_session,
      "send-rtcp-full", GST_SECOND, &ret);
  /* this is FALSE due to no next RTCP check time */
  fail_unless (ret == FALSE);

  /* "crank" and verify RTCP now was sent */
  session_harness_crank_clock (h);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  session_harness_free (h);
}

GST_END_TEST;

static void
validate_sdes_priv (GstBuffer * buf, const char *name_ref, const char *value)
{
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket pkt;

  fail_unless (gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp));

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &pkt));

  do {
    if (gst_rtcp_packet_get_type (&pkt) == GST_RTCP_TYPE_SDES) {
      fail_unless (gst_rtcp_packet_sdes_first_entry (&pkt));

      do {
        GstRTCPSDESType type;
        guint8 len;
        guint8 *data;

        fail_unless (gst_rtcp_packet_sdes_get_entry (&pkt, &type, &len, &data));

        if (type == GST_RTCP_SDES_PRIV) {
          char *name = g_strndup ((const gchar *) &data[1], data[0]);
          len -= data[0] + 1;
          data += data[0] + 1;

          fail_unless_equals_int (len, strlen (value));
          fail_unless (!strncmp (value, (char *) data, len));
          fail_unless_equals_string (name, name_ref);
          g_free (name);
          goto sdes_done;
        }
      } while (gst_rtcp_packet_sdes_next_entry (&pkt));

      g_assert_not_reached ();
    }
  } while (gst_rtcp_packet_move_to_next (&pkt));

  g_assert_not_reached ();

sdes_done:

  fail_unless (gst_rtcp_buffer_unmap (&rtcp));

}

GST_START_TEST (test_change_sent_sdes)
{
  SessionHarness *h = session_harness_new ();
  GstStructure *s;
  GstBuffer *buf;
  gboolean ret;
  GstFlowReturn res;

  /* verify the RTCP thread has not started */
  fail_unless_equals_int (0, gst_test_clock_peek_id_count (h->testclock));
  /* and that no RTCP has been pushed */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->rtcp_h));

  s = gst_structure_new ("application/x-rtp-source-sdes",
      "other", G_TYPE_STRING, "first", NULL);
  g_object_set (h->internal_session, "sdes", s, NULL);
  gst_structure_free (s);

  /* then ask explicitly to send RTCP */
  g_signal_emit_by_name (h->internal_session,
      "send-rtcp-full", GST_SECOND, &ret);
  /* this is FALSE due to no next RTCP check time */
  fail_unless (ret == FALSE);

  /* "crank" and verify RTCP now was sent */
  session_harness_crank_clock (h);
  buf = session_harness_pull_rtcp (h);
  fail_unless (buf);
  validate_sdes_priv (buf, "other", "first");
  gst_buffer_unref (buf);

  /* Change the SDES */
  s = gst_structure_new ("application/x-rtp-source-sdes",
      "other", G_TYPE_STRING, "second", NULL);
  g_object_set (h->internal_session, "sdes", s, NULL);
  gst_structure_free (s);

  /* Send an RTP packet */
  buf = generate_test_buffer (22, 10000);
  res = session_harness_send_rtp (h, buf);
  fail_unless_equals_int (GST_FLOW_OK, res);

  /* "crank" enough to ensure a RTCP packet has been produced ! */
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);
  session_harness_crank_clock (h);

  /* and verify RTCP now was sent with new SDES */
  buf = session_harness_pull_rtcp (h);
  validate_sdes_priv (buf, "other", "second");
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_request_nack)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint8 *fci_data;
  guint32 fci_length;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Wait for first regular RTCP to be sent so that we are clear to send early RTCP */
  session_harness_produce_rtcp (h, 1);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  /* request NACK immediately */
  session_harness_rtp_retransmission_request (h, 0x12345678, 1234, 0, 0, 0);

  /* NACK should be produced immediately as early RTCP is allowed. Pull buffer
     without advancing the clock to ensure this is the case */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_NACK,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));

  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);
  fci_length =
      gst_rtcp_packet_fb_get_fci_length (&rtcp_packet) * sizeof (guint32);
  fail_unless_equals_int (4, fci_length);
  fail_unless_equals_int (GST_READ_UINT32_BE (fci_data), 1234L << 16);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

/* Sends several nack requests and check if they all lead to OutOfOrder
   RTCP packets.
*/
GST_START_TEST (test_request_multiple_ooo_nack)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint8 *fci_data;
  guint32 fci_length;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Wait for first regular RTCP to be sent so that we are clear to send early RTCP */
  session_harness_produce_rtcp (h, 1);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  /* request NACK immediately */
  session_harness_rtp_retransmission_request (h, 0x12345678, 1234, 34, 150,
      100);
  session_harness_rtp_retransmission_request (h, 0x12345678, 1234, 0, 0, 0);

  /* NACK should be produced immediately as early RTCP is allowed. Pull buffer
     without advancing the clock to ensure this is the case */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_NACK,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));

  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);
  fci_length =
      gst_rtcp_packet_fb_get_fci_length (&rtcp_packet) * sizeof (guint32);
  fail_unless_equals_int (4, fci_length);
  fail_unless_equals_int (GST_READ_UINT32_BE (fci_data), 1234L << 16);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

typedef struct
{
  gulong id;
  GstPad *pad;
  GMutex mutex;
  GCond cond;
  gboolean blocked;
} BlockingProbeData;

static GstPadProbeReturn
on_rtcp_pad_blocked (G_GNUC_UNUSED GstPad * pad,
    G_GNUC_UNUSED GstPadProbeInfo * info, gpointer user_data)
{
  BlockingProbeData *probe = user_data;

  g_mutex_lock (&probe->mutex);
  probe->blocked = TRUE;
  g_cond_signal (&probe->cond);
  g_mutex_unlock (&probe->mutex);

  return GST_PAD_PROBE_OK;
}

static void
session_harness_block_rtcp (SessionHarness * h, BlockingProbeData * probe)
{
  probe->pad = gst_element_get_static_pad (h->session, "send_rtcp_src");
  fail_unless (probe->pad);

  g_mutex_init (&probe->mutex);
  g_cond_init (&probe->cond);
  probe->blocked = FALSE;
  probe->id = gst_pad_add_probe (probe->pad,
      GST_PAD_PROBE_TYPE_BLOCK | GST_PAD_PROBE_TYPE_BUFFER |
      GST_PAD_PROBE_TYPE_BUFFER_LIST, on_rtcp_pad_blocked, probe, NULL);

  g_mutex_lock (&probe->mutex);
  while (!probe->blocked) {
    session_harness_crank_clock (h);
    g_cond_wait (&probe->cond, &probe->mutex);
  }
  g_mutex_unlock (&probe->mutex);
}

static void
session_harness_unblock_rtcp (G_GNUC_UNUSED SessionHarness * h,
    BlockingProbeData * probe)
{
  gst_pad_remove_probe (probe->pad, probe->id);
  gst_object_unref (probe->pad);
  g_mutex_clear (&probe->mutex);
}

GST_START_TEST (test_request_nack_surplus)
{
  SessionHarness *h = session_harness_new ();
  GstRTCPPacket rtcp_packet;
  BlockingProbeData probe;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 *fci_data;
  gint i;
  GstStructure *sdes;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* sdes cname has variable size, fix it */
  g_object_get (h->internal_session, "sdes", &sdes, NULL);
  gst_structure_set (sdes, "cname", G_TYPE_STRING, "user@test", NULL);
  g_object_set (h->internal_session, "sdes", sdes, NULL);
  gst_structure_free (sdes);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Block on first regular RTCP so we can fill the nack list */
  session_harness_block_rtcp (h, &probe);

  /* request 400 NACK with 17 seqnum distance to optain the worst possible
   * packing  */
  for (i = 0; i < 350; i++)
    session_harness_rtp_retransmission_request (h, 0x12345678, 1234 + i * 17,
        0, 0, 0);
  /* and the last 50 with a 2s deadline */
  for (i = 350; i < 400; i++)
    session_harness_rtp_retransmission_request (h, 0x12345678, 1234 + i * 17,
        0, 2000, 0);

  /* Unblock and wait for the regular and first early packet */
  session_harness_unblock_rtcp (h, &probe);
  session_harness_produce_rtcp (h, 2);

  /* Move time forward, so that only the remaining 50 are still up to date */
  session_harness_advance_and_crank (h, GST_SECOND);
  session_harness_produce_rtcp (h, 3);

  /* ignore the regular RTCP packet */
  buf = session_harness_pull_rtcp (h);
  gst_buffer_unref (buf);

  /* validate the first early RTCP which should hold 335 Nack */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_NACK,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));

  fail_unless_equals_int (340,
      gst_rtcp_packet_fb_get_fci_length (&rtcp_packet));
  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);
  fail_unless_equals_int (GST_READ_UINT32_BE (fci_data), 1234L << 16);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  /* validate the second early RTCP which should hold 50 Nack */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_NACK,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));

  fail_unless_equals_int (50, gst_rtcp_packet_fb_get_fci_length (&rtcp_packet));
  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);
  fail_unless_equals_int (GST_READ_UINT32_BE (fci_data),
      (guint16) (1234 + 350 * 17) << 16);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_request_nack_packing)
{
  SessionHarness *h = session_harness_new ();
  GstRTCPPacket rtcp_packet;
  BlockingProbeData probe;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 *fci_data;
  gint i;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Block on first regular RTCP so we can fill the nack list */
  session_harness_block_rtcp (h, &probe);

  /* append 16 consecutive seqnum */
  for (i = 1; i < 17; i++)
    session_harness_rtp_retransmission_request (h, 0x12345678, 1234 + i,
        0, 0, 0);
  /* prepend one, still consecutive */
  session_harness_rtp_retransmission_request (h, 0x12345678, 1234, 0, 0, 0);
  /* update it */
  session_harness_rtp_retransmission_request (h, 0x12345678, 1234, 0, 0, 0);

  /* Unblock and wait for the regular and first early packet */
  session_harness_unblock_rtcp (h, &probe);
  session_harness_produce_rtcp (h, 2);

  /* ignore the regular RTCP packet */
  buf = session_harness_pull_rtcp (h);
  gst_buffer_unref (buf);

  /* validate the early RTCP which should hold 1 Nack */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_NACK,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));

  fail_unless_equals_int (1, gst_rtcp_packet_fb_get_fci_length (&rtcp_packet));
  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);
  fail_unless_equals_int (GST_READ_UINT32_BE (fci_data), 1234L << 16 | 0xFFFF);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_disable_sr_timestamp)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint64 ntptime;
  guint32 rtptime;

  g_object_set (h->internal_session, "disable-sr-timestamp", TRUE, NULL);

  /* Push RTP buffer to make sure RTCP-thread have started */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 0xDEADBEEF)));

  /* crank the RTCP-thread and pull out rtcp, generating a stats-callback */
  session_harness_crank_clock (h);
  buf = session_harness_pull_rtcp (h);

  gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  fail_unless_equals_int (GST_RTCP_TYPE_SR,
      gst_rtcp_packet_get_type (&rtcp_packet));

  gst_rtcp_packet_sr_get_sender_info (&rtcp_packet, NULL, &ntptime, &rtptime,
      NULL, NULL);

  fail_unless_equals_uint64 (ntptime, 0);
  fail_unless (rtptime == 0);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

static guint
on_sending_nacks (G_GNUC_UNUSED GObject * internal_session,
    G_GNUC_UNUSED guint sender_ssrc, guint media_ssrc, GArray * nacks,
    GstBuffer * buffer)
{
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  guint16 seqnum = g_array_index (nacks, guint16, 0);
  guint8 *data;

  if (seqnum == 1235)
    return 0;

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_APP, &packet));

  gst_rtcp_packet_app_set_ssrc (&packet, media_ssrc);
  gst_rtcp_packet_app_set_name (&packet, "TEST");

  fail_unless (gst_rtcp_packet_app_set_data_length (&packet, 1));
  data = gst_rtcp_packet_app_get_data (&packet);
  GST_WRITE_UINT32_BE (data, seqnum);

  gst_rtcp_buffer_unmap (&rtcp);
  return 1;
}

GST_START_TEST (test_on_sending_nacks)
{
  SessionHarness *h = session_harness_new ();
  BlockingProbeData probe;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint8 *data;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Block on first regular RTCP so we can fill the nack list */
  session_harness_block_rtcp (h, &probe);
  g_signal_connect (h->internal_session, "on-sending-nacks",
      G_CALLBACK (on_sending_nacks), NULL);

  /* request NACK immediately */
  session_harness_rtp_retransmission_request (h, 0x12345678, 1234, 0, 0, 0);
  session_harness_rtp_retransmission_request (h, 0x12345678, 1235, 0, 0, 0);

  session_harness_unblock_rtcp (h, &probe);
  gst_buffer_unref (session_harness_pull_rtcp (h));
  session_harness_produce_rtcp (h, 2);

  /* first packet only includes seqnum 1234 in an APP FB */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_APP,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_string ("TEST",
      gst_rtcp_packet_app_get_name (&rtcp_packet));

  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_app_get_ssrc (&rtcp_packet));

  fail_unless_equals_int (1,
      gst_rtcp_packet_app_get_data_length (&rtcp_packet));
  data = gst_rtcp_packet_app_get_data (&rtcp_packet);
  fail_unless_equals_int (GST_READ_UINT32_BE (data), 1234L);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  /* second will contain seqnum 1235 in a generic nack packet */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_NACK,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));

  fail_unless_equals_int (1, gst_rtcp_packet_fb_get_fci_length (&rtcp_packet));
  data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);
  fail_unless_equals_int (GST_READ_UINT32_BE (data), 1235L << 16);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

static void
disable_probation_on_new_ssrc (G_GNUC_UNUSED GObject * session,
    GObject * source)
{
  g_object_set (source, "probation", 0, NULL);
}

GST_START_TEST (test_disable_probation)
{
  SessionHarness *h = session_harness_new ();

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);
  g_signal_connect (h->internal_session, "on-new-ssrc",
      G_CALLBACK (disable_probation_on_new_ssrc), NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* When probation is disabled, the packet should be produced immediately */
  fail_unless_equals_int (1, gst_harness_buffers_in_queue (h->recv_rtp_h));

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_request_late_nack)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint8 *fci_data;
  guint32 fci_length;

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Wait for first regular RTCP to be sent so that we are clear to send early RTCP */
  session_harness_produce_rtcp (h, 1);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  /* request NACK immediately, but also advance the clock, so the request is
   * now late, but it should be kept to avoid sending an early rtcp without
   * NACK. This would otherwise lead to a stall if the late packet was cause
   * by high RTT, we need to send some RTX in order to update that statistic. */
  session_harness_rtp_retransmission_request (h, 0x12345678, 1234, 0, 0, 0);
  gst_test_clock_advance_time (h->testclock, 100 * GST_USECOND);

  /* NACK should be produced immediately as early RTCP is allowed. Pull buffer
     without advancing the clock to ensure this is the case */
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));

  /* first a Receiver Report */
  fail_unless_equals_int (GST_RTCP_TYPE_RR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and then our NACK */
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_NACK,
      gst_rtcp_packet_fb_get_type (&rtcp_packet));

  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_fb_get_sender_ssrc (&rtcp_packet));
  fail_unless_equals_int (0x12345678,
      gst_rtcp_packet_fb_get_media_ssrc (&rtcp_packet));

  fci_data = gst_rtcp_packet_fb_get_fci (&rtcp_packet);
  fci_length =
      gst_rtcp_packet_fb_get_fci_length (&rtcp_packet) * sizeof (guint32);
  fail_unless_equals_int (4, fci_length);
  fail_unless_equals_int (GST_READ_UINT32_BE (fci_data), 1234L << 16);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

static gpointer
_push_caps_events (gpointer user_data)
{
  SessionHarness *h = user_data;
  gint payload = 0;
  while (h->running) {

    GstCaps *caps = gst_caps_new_simple ("application/x-rtp",
        "payload", G_TYPE_INT, payload,
        NULL);
    gst_harness_set_src_caps (h->recv_rtp_h, caps);
    g_thread_yield ();
    payload++;
  }

  return NULL;
}

GST_START_TEST (test_clear_pt_map_stress)
{
  SessionHarness *h = session_harness_new ();
  GThread *thread;
  guint i;

  h->running = TRUE;
  thread = g_thread_new (NULL, _push_caps_events, h);

  for (i = 0; i < 1000; i++) {
    g_signal_emit_by_name (h->session, "clear-pt-map");
    g_thread_yield ();
  }

  h->running = FALSE;
  g_thread_join (thread);

  session_harness_free (h);
}

GST_END_TEST;

static GstBuffer *
generate_stepped_ts_buffer (guint i, gboolean stepped)
{
  GstBuffer *buf;
  guint ts = (TEST_BUF_CLOCK_RATE * i) / 1000;

  if (stepped) {
    const int TEST_BUF_CLOCK_STEP = TEST_BUF_CLOCK_RATE / 30;

    ts /= TEST_BUF_CLOCK_STEP;
    ts *= TEST_BUF_CLOCK_STEP;
  }
  GST_LOG ("ts: %" GST_TIME_FORMAT " rtp: %u (%" GST_TIME_FORMAT "), seq: %u\n",
      GST_TIME_ARGS (i * GST_MSECOND), ts,
      GST_TIME_ARGS (gst_util_uint64_scale_int (GST_SECOND, ts,
              TEST_BUF_CLOCK_RATE)), i);

  buf = generate_test_buffer_full (i * GST_MSECOND, i, ts, 0xAAAA, FALSE,
      TEST_BUF_PT, 0, 0, -1, -1, 0, NULL, NULL, 0);
  return buf;
}

static void
test_packet_rate_impl (gboolean stepped)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  guint i;
  const guint PROBATION_CNT = 5;
  GstStructure *stats;
  GObject *source;
  guint pktrate;

  /* First do probation */
  for (i = 0; i < PROBATION_CNT; i++) {
    buf = generate_stepped_ts_buffer (i, stepped);
    fail_unless_equals_int (session_harness_recv_rtp (h, buf), GST_FLOW_OK);
  }
  for (i = 0; i < PROBATION_CNT; i++) {
    buf = gst_harness_pull (h->recv_rtp_h);
    fail_unless (buf);
    gst_buffer_unref (buf);
  }

  /* Now run the real test */
  for (i = PROBATION_CNT; i < 10000; i++) {
    buf = generate_stepped_ts_buffer (i, stepped);
    fail_unless_equals_int (session_harness_recv_rtp (h, buf), GST_FLOW_OK);

    buf = gst_harness_pull (h->recv_rtp_h);
    fail_unless (buf);
    gst_buffer_unref (buf);
  }

  g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", 0xAAAA,
      &source);

  g_object_get (source, "stats", &stats, NULL);

  fail_unless (gst_structure_get_uint (stats, "recv-packet-rate", &pktrate));
  g_print ("pktrate: %u\n\n\n", pktrate);
  fail_unless (pktrate > 900 && pktrate < 1100);        /* Allow 10% of error */

  gst_structure_free (stats);
  g_object_unref (source);

  session_harness_free (h);
}

GST_START_TEST (test_packet_rate)
{
  test_packet_rate_impl (FALSE);
}

GST_END_TEST;

GST_START_TEST (test_stepped_packet_rate)
{
  test_packet_rate_impl (FALSE);
}

GST_END_TEST;


static const guint8 pse_data[] = {
  0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77
};

static void
_creating_srrr (G_GNUC_UNUSED GObject * session, G_GNUC_UNUSED GObject * src,
    GstRTCPPacket * packet)
{
  fail_unless_equals_int (GST_RTCP_TYPE_RR, gst_rtcp_packet_get_type (packet));
  gst_rtcp_packet_add_profile_specific_ext (packet, pse_data,
      sizeof (pse_data));
}

static void
_ssrc_pse (G_GNUC_UNUSED GObject * session, GObject * src, guint type,
    GstBuffer * pse, G_GNUC_UNUSED guint rb_count, gpointer userdata)
{
  g_object_get (src, "ssrc", userdata, NULL);

  fail_unless_equals_int (GST_RTCP_TYPE_RR, type);
  fail_unless_equals_int (0,
      gst_buffer_memcmp (pse, 0, pse_data, sizeof (pse_data)));
}

GST_START_TEST (test_creating_srrr)
{
  SessionHarness *h = session_harness_new ();
  guint i;
  GstFlowReturn res;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  guint pse_ssrc = 0;

  /* Connect to on-creating-sr-rr which will append 8 bytes of
   * profile-specific extension data */
  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);
  g_signal_connect (h->internal_session, "on-creating-sr-rr",
      G_CALLBACK (_creating_srrr), NULL);

  /* receive some buffers */
  for (i = 0; i < 2; i++) {
    buf = generate_test_buffer (i, 0x01BADBAD);
    res = session_harness_recv_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
  }

  session_harness_produce_rtcp (h, 1);
  buf = session_harness_pull_rtcp (h);
  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (GST_RTCP_TYPE_RR, gst_rtcp_packet_get_type (&packet));
  fail_unless_equals_int (2,    /* 2x 32bit words */
      gst_rtcp_packet_get_profile_specific_ext_length (&packet));
  gst_rtcp_buffer_unmap (&rtcp);

  /* now "receive" the same RTCP buffer into the session to test
   * on-ssrc-profile-specific-ext signal */
  g_signal_connect (h->internal_session, "on-ssrc-profile-specific-ext",
      G_CALLBACK (_ssrc_pse), &pse_ssrc);
  fail_unless_equals_int (0, pse_ssrc);
  fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtcp (h, buf));
  fail_unless_equals_int (0xDEADBEEF, pse_ssrc);

  session_harness_free (h);
}

GST_END_TEST;

/********************* TWCC-tests *********************/

static GstRTCPFBType
_gst_buffer_get_rtcp_fbtype (GstBuffer * buf)
{
  GstRTCPFBType ret = GST_RTCP_FB_TYPE_INVALID;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;

  if (!gst_rtcp_buffer_validate_reduced (buf))
    return ret;

  if (!gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp))
    return ret;

  if (!gst_rtcp_buffer_get_first_packet (&rtcp, &packet))
    goto done;

  if (GST_RTCP_TYPE_RTPFB != gst_rtcp_packet_get_type (&packet))
    goto done;

  ret = gst_rtcp_packet_fb_get_type (&packet);

done:
  gst_rtcp_buffer_unmap (&rtcp);
  return ret;
}

static GstBuffer *
session_harness_produce_twcc (SessionHarness * h)
{
  GstBuffer *buf = NULL;
  while (TRUE) {
    session_harness_crank_clock (h);
    buf = session_harness_pull_rtcp (h);
    if (GST_RTCP_RTPFB_TYPE_TWCC == _gst_buffer_get_rtcp_fbtype (buf)) {
      break;
    } else {
      gst_buffer_unref (buf);
    }
    /* allow the rtcp-thread to settle before cranking again */
    gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);
  }
  return buf;
}

typedef struct
{
  guint16 base_seqnum;
  guint16 num_packets;
  GstClockTime base_time;
  GstClockTime duration;
} TWCCTestData;

static TWCCTestData twcc_header_and_run_length_test_data[] = {
  {0, 10, 0, 33 * GST_MSECOND},
  {65530, 12, 37 * 64 * GST_MSECOND, 10 * GST_MSECOND}, /* seqnum wrap */
  {99, 200, 1024 * 64 * GST_MSECOND, 10 * GST_MSECOND}, /* many packets */
  {20000, 23, 0, 250 * GST_USECOND},    /* minimal duration */
  {56000, 15, 1000 * 64 * GST_MSECOND, 10 * GST_MSECOND},       /* timestamp offset */
};

GST_START_TEST (test_twcc_header_and_run_length)
{
  SessionHarness *h = session_harness_new ();
  gint i;
  GstFlowReturn res;
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  guint8 *fci_data;
  guint16 run_length;

  TWCCTestData *td = &twcc_header_and_run_length_test_data[__i__];

  /* enable twcc */
  session_harness_set_twcc_recv_ext_id (h, TEST_TWCC_EXT_ID);

  /* receive some buffers */
  for (i = 0; i < td->num_packets; i++) {
    gboolean last_packet = i == (td->num_packets - 1);

    GstClockTime now = gst_clock_get_time (GST_CLOCK_CAST (h->testclock));
    GstClockTime ts = td->base_time + i * td->duration;
    if (ts > now)
      gst_test_clock_set_time (h->testclock, ts);

    buf = generate_twcc_recv_buffer (i + td->base_seqnum, ts, last_packet);
    res = session_harness_recv_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
  }

  buf = session_harness_produce_twcc (h);
  fail_unless (buf);

  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fci_data = gst_rtcp_packet_fb_get_fci (&packet);

  /* base seqnum */
  fail_unless_equals_int (td->base_seqnum, GST_READ_UINT16_BE (&fci_data[0]));

  /*  packet count */
  fail_unless_equals_int (td->num_packets, GST_READ_UINT16_BE (&fci_data[2]));

  /* reference time (in 64ms units) */
  fail_unless_equals_int (td->base_time,
      GST_READ_UINT24_BE (&fci_data[4]) * 64 * GST_MSECOND);

  /* feedback packet number */
  fail_unless_equals_int (0, fci_data[7]);

  /* run-length coding */
  fail_unless_equals_int (0, fci_data[8] & 0x80);

  /* status: small-delta */
  fail_unless_equals_int (0x20, fci_data[8] & 0x60);

  /* packets in run_length */
  run_length = GST_READ_UINT16_BE (&fci_data[8]);
  run_length = run_length & ~0xE000;    /* mask out the upper 3 status bits */
  fail_unless_equals_int (td->num_packets, run_length);

  /* first recv-delta always 0 */
  fail_unless_equals_int (0, fci_data[10]);

  /* following recv-delta equal to duration (in 250us units) */
  fail_unless_equals_clocktime (td->duration, fci_data[11] * 250 * GST_USECOND);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

typedef struct
{
  guint16 seqnum;
  GstClockTime timestamp;
  gboolean marker;
} TWCCPacket;

#define TWCC_DELTA_UNIT (250 * GST_USECOND)
#define TWCC_REF_TIME_UNIT (64 * GST_MSECOND)
#define TWCC_REF_TIME_INITIAL_OFFSET ((1 << 24) * TWCC_REF_TIME_UNIT)

static void
fail_unless_equals_twcc_clocktime (GstClockTime twcc_packet_ts,
    GstClockTime pkt_ts)
{
  fail_unless_equals_clocktime (
      (twcc_packet_ts / TWCC_DELTA_UNIT) * TWCC_DELTA_UNIT +
      TWCC_REF_TIME_INITIAL_OFFSET, pkt_ts);
}

#define twcc_push_packets(h, packets)                                          \
G_STMT_START {                                                                 \
  guint i;                                                                     \
  session_harness_set_twcc_recv_ext_id ((h), TEST_TWCC_EXT_ID);                \
  for (i = 0; i < G_N_ELEMENTS ((packets)); i++) {                             \
    TWCCPacket *twcc_pkt = &(packets)[i];                                      \
    GstClockTime now = gst_clock_get_time (GST_CLOCK_CAST (h->testclock));     \
    if (twcc_pkt->timestamp > now)                                             \
      gst_test_clock_set_time ((h->testclock), twcc_pkt->timestamp);           \
    fail_unless_equals_int (GST_FLOW_OK,                                       \
        session_harness_recv_rtp ((h),                                         \
            generate_twcc_recv_buffer (twcc_pkt->seqnum,                       \
                twcc_pkt->timestamp, twcc_pkt->marker)));                      \
  }                                                                            \
} G_STMT_END

#define twcc_verify_fci(buf, exp_fci)                                          \
G_STMT_START {                                                                 \
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;                                   \
  GstRTCPPacket packet;                                                        \
  guint8 *fci_data;                                                            \
  guint16 fci_length;                                                          \
  fail_unless (gst_rtcp_buffer_validate_reduced (buf));                        \
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);                              \
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));             \
  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,                                 \
      gst_rtcp_packet_get_type (&packet));                                     \
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_TWCC,                            \
      gst_rtcp_packet_fb_get_type (&packet));                                  \
  fci_data = gst_rtcp_packet_fb_get_fci (&packet);                             \
  fci_length = gst_rtcp_packet_fb_get_fci_length (&packet) * sizeof (guint32); \
  GST_MEMDUMP ("fci:", fci_data, fci_length);                                  \
  fail_unless_equals_int (fci_length, sizeof (exp_fci));                       \
  fail_unless_equals_int (0, memcmp (fci_data, (exp_fci), fci_length));        \
  gst_rtcp_buffer_unmap (&rtcp);                                               \
} G_STMT_END

#define twcc_verify_packets_to_fci(h, packets, exp_fci)                        \
G_STMT_START {                                                                 \
  GstBuffer *buf;                                                              \
  twcc_push_packets (h, packets);                                              \
  buf = session_harness_produce_twcc ((h));                                    \
  twcc_verify_fci (buf, exp_fci);                                              \
  gst_buffer_unref (buf);                                                      \
} G_STMT_END

#define twcc_verify_packets_to_event(packets, event)                           \
G_STMT_START {                                                                 \
  guint i;                                                                     \
  guint j = 0;                                                                 \
  GValueArray *packets_array = g_value_get_boxed (                             \
      gst_structure_get_value (gst_event_get_structure ((event)), "packets")); \
  g_assert (packets_array);                                                    \
  for (i = 0; i < packets_array->n_values; i++) {                              \
    TWCCPacket *twcc_pkt = NULL;                                               \
    GstClockTime ts = 0;                                                       \
    guint seqnum = 0;                                                          \
    gboolean lost = FALSE;                                                     \
    const GstStructure *pkt_s =                                                \
        gst_value_get_structure (g_value_array_get_nth (packets_array, i));    \
    g_assert (pkt_s);                                                          \
    fail_unless (gst_structure_get_boolean (pkt_s, "lost", &lost));            \
    if (!lost) {                                                               \
      fail_unless (gst_structure_get_clock_time (pkt_s, "remote-ts", &ts));    \
      fail_unless (gst_structure_get_uint (pkt_s, "seqnum", &seqnum));         \
      if (j < G_N_ELEMENTS (packets)) {                                        \
        twcc_pkt = &(packets[j]);                                              \
        j++;                                                                   \
      }                                                                        \
      if (twcc_pkt) {                                                          \
        fail_unless_equals_int (twcc_pkt->seqnum, seqnum);                     \
        fail_unless_equals_twcc_clocktime (twcc_pkt->timestamp, ts);           \
      }                                                                        \
    }                                                                          \
  }                                                                            \
  gst_event_unref (event);                                                     \
} G_STMT_END

#define twcc_verify_packets_to_packets(send_h, recv_h, recv_pkt, parsed_pkt)   \
G_STMT_START {                                                                 \
  guint i;                                                                     \
  GstEvent *event;                                                             \
  twcc_push_packets ((recv_h), recv_pkt);                                      \
  session_harness_recv_rtcp ((send_h),                                         \
      session_harness_produce_twcc ((recv_h)));                                \
  for (i = 0; i < 2; i++)                                                      \
    gst_event_unref (gst_harness_pull_upstream_event ((send_h)->send_rtp_h));  \
  event = gst_harness_pull_upstream_event ((send_h)->send_rtp_h);              \
  twcc_verify_packets_to_event (parsed_pkt, event);                            \
} G_STMT_END

#define twcc_verify_stats(twcc_stats, bitrate_sent, bitrate_recv, pkts_sent, pkts_recv, loss_pct, avg_dod)  \
G_STMT_START {                                                                                     \
  guint stats_bitrate_sent;                                                                        \
  guint stats_bitrate_recv;                                                                        \
  guint stats_packets_sent;                                                                        \
  guint stats_packets_recv;                                                                        \
  gdouble stats_loss_pct;                                                                          \
  GstClockTimeDiff stats_avg_dod;                                                                  \
  fail_unless (gst_structure_get (twcc_stats,                                                      \
          "bitrate-sent", G_TYPE_UINT, &stats_bitrate_sent,                                        \
          "bitrate-recv", G_TYPE_UINT, &stats_bitrate_recv,                                        \
          "packets-sent", G_TYPE_UINT, &stats_packets_sent,                                        \
          "packets-recv", G_TYPE_UINT, &stats_packets_recv,                                        \
          "packet-loss-pct", G_TYPE_DOUBLE, &stats_loss_pct,                                       \
          "avg-delta-of-delta", G_TYPE_INT64, &stats_avg_dod, NULL));                              \
  fail_unless_equals_int (bitrate_sent, stats_bitrate_sent);                                       \
  fail_unless_equals_int (bitrate_recv, stats_bitrate_recv);                                       \
  fail_unless_equals_int (pkts_sent, stats_packets_sent);                                          \
  fail_unless_equals_int (pkts_recv, stats_packets_recv);                                          \
  fail_unless_equals_float (loss_pct, stats_loss_pct);                                             \
  fail_unless_equals_int64 (avg_dod, stats_avg_dod);                                               \
} G_STMT_END

#define twcc_send_recv_buffers(h_send, h_recv, buffers)                       \
G_STMT_START {                                                                \
  guint i;                                                                    \
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);            \
  for (i = 0; i < G_N_ELEMENTS(buffers); i++) {                               \
    GstBuffer *buf = buffers[i];                                              \
    GstFlowReturn res = session_harness_send_rtp (h_send, buf);               \
    fail_unless_equals_int (GST_FLOW_OK, res);                                \
    buf = session_harness_pull_send_rtp (h_send);                             \
    session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);            \
    res = session_harness_recv_rtp (h_recv, buf);                             \
    fail_unless_equals_int (GST_FLOW_OK, res);                                \
  }                                                                           \
  session_harness_recv_rtcp (h_send, session_harness_produce_twcc (h_recv));  \
} G_STMT_END

GST_START_TEST (test_twcc_1_bit_status_vector)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {10, 0 * GST_MSECOND, FALSE},
    {12, 12 * GST_MSECOND, FALSE},
    {14, 14 * GST_MSECOND, FALSE},
    {15, 15 * GST_MSECOND, FALSE},
    {17, 17 * GST_MSECOND, FALSE},
    {20, 20 * GST_MSECOND, FALSE},
    {21, 21 * GST_MSECOND, FALSE},
    {23, 23 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x0a,                 /* base sequence number: 10 */
    0x00, 0x0e,                 /* packet status count: 14 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0xab, 0x4d,                 /* packet chunk: 1 0 1 0 1 0 1 1 | 0 1 0 0 1 1 0 1 */
    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x30,                       /* recv delta: +0:00:00.012000000 */
    0x08,                       /* recv delta: +0:00:00.002000000 */
    0x04,                       /* recv delta: +0:00:00.001000000 */
    0x08,                       /* recv delta: +0:00:00.002000000 */
    0x0c,                       /* recv delta: +0:00:00.003000000 */
    0x04,                       /* recv delta: +0:00:00.001000000 */
    0x08,                       /* recv delta: +0:00:00.002000000 */
    0x00, 0x00,                 /* padding */
  };

  /* check we get the expected fci */
  twcc_verify_packets_to_fci (h0, packets, exp_fci);

  /* and check we can parse this back to the original packets */
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_status_vector_split_large_delta)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {1, 1 * 60 * GST_MSECOND, FALSE},
    {2, 2 * 60 * GST_MSECOND, FALSE},
    {3, 3 * 60 * GST_MSECOND, FALSE},
    {4, 4 * 60 * GST_MSECOND, FALSE},
    {5, 5 * 60 * GST_MSECOND, FALSE},
    {6, 6 * 60 * GST_MSECOND, FALSE},
    {7, 7 * 60 * GST_MSECOND, FALSE},
    {8, 8 * 60 * GST_MSECOND, FALSE},
    {9, 9 * 60 * GST_MSECOND, FALSE},
    {10, 10 * 60 * GST_MSECOND, FALSE},
    {11, 11 * 60 * GST_MSECOND, FALSE},
    {12, 12 * 60 * GST_MSECOND, FALSE},
    {13, 13 * 60 * GST_MSECOND, FALSE},
    {14, 14 * 60 * GST_MSECOND, FALSE},

    {15, 60 * 60 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x0f,                 /* packet status count: 15 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0x20, 0x0e,                 /* run-length chunk with small delta for #1 to #14:  0 0 1 0 0 0 0 0 | 0 0 0 0 1 1 1 0 */
    0x40, 0x01,                 /* rung-length with large delta for #15:             0 1 0 0 0 0 0 0 | 0 0 0 0 0 0 0 1 */

    /* recv deltas: */
    0xf0, 0xf0,                 /* 14 small deltas : +0:00:00.060000000 */
    0xf0, 0xf0,
    0xf0, 0xf0,
    0xf0, 0xf0,
    0xf0, 0xf0,
    0xf0, 0xf0,
    0xf0, 0xf0,
    0x2b, 0x20,                 /* large delta: +0:00:02.760000000 */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_2_bit_status_vector)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {5, 5 * 64 * GST_MSECOND, FALSE},
    {7, 7 * 64 * GST_MSECOND, FALSE},
    {8, 8 * 64 * GST_MSECOND, FALSE},
    {11, 12 * 64 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x05,                 /* base sequence number: 5 */
    0x00, 0x07,                 /* packet status count: 7 */
    0x00, 0x00, 0x05,           /* reference time: 5 */
    0x00,                       /* feedback packet count: 0 */
    0xd2, 0x82,                 /* packet chunk: 1 1 0 1 0 0 1 0 | 1 0 0 0 0 0 1 0 */
    /* normal, missing, large, large, missing, missing, large */
    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x02, 0x00,                 /* recv delta: +0:00:00.128000000 */
    0x01, 0x00,                 /* recv delta: +0:00:00.064000000 */
    0x04, 0x00,                 /* recv delta: +0:00:00.256000000 */
    0x00, 0x00, 0x00,           /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);

  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_2_bit_over_capacity)
{
  SessionHarness *h = session_harness_new ();

  TWCCPacket packets[] = {
    {0, 0 * GST_MSECOND, FALSE},
    {6, 250 * 250 + 250 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x00,                 /* base sequence number: 0 */
    0x00, 0x07,                 /* packet status count: 7 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0xd0, 0x02,                 /* packet chunk: 1 1 0 1 0 0 0 0 | 0 0 0 0 0 0 1 0 */
    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x03, 0xe8,                 /* recv delta: +0:00:00.000000000 */
    0x00, 0x00, 0x00,           /* padding */
  };

  twcc_verify_packets_to_fci (h, packets, exp_fci);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_status_vector_split_with_gap)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {0, 0 * GST_MSECOND, FALSE},
    {7, (250 * 250) + 250 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x00,                 /* base sequence number: 0 */
    0x00, 0x08,                 /* packet status count: 8 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0xd0, 0x00,                 /* packet chunk: 1 1 0 1 0 0 0 0 | 0 0 0 0 0 0 0 0 */
    0xe0, 0x00,                 /* packet chunk: 1 1 1 0 0 0 0 0 | 0 0 0 0 0 0 1 0 */
    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x03, 0xe8,                 /* recv delta: +0:00:00.250000000 */
    0x00,                       /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_status_vector_split_into_three)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    /* 7 packets with small deltas */
    {0, 0 * 250 * GST_USECOND, FALSE},
    {1, 1 * 250 * GST_USECOND, FALSE},
    {2, 2 * 250 * GST_USECOND, FALSE},
    {3, 3 * 250 * GST_USECOND, FALSE},
    {4, 4 * 250 * GST_USECOND, FALSE},
    {5, 5 * 250 * GST_USECOND, FALSE},
    {6, 6 * 250 * GST_USECOND, FALSE},

    /* 2 large delta, #8 will present a negative delta */
    {7, 7 * 250 * GST_MSECOND, FALSE},
    {8, 8 * 250 * GST_USECOND, FALSE},

    /* 13 packets with small deltas */
    {9, 9 * 250 * GST_USECOND, FALSE},
    {10, 10 * 250 * GST_USECOND, FALSE},
    {11, 11 * 250 * GST_USECOND, FALSE},
    {12, 12 * 250 * GST_USECOND, FALSE},
    {13, 13 * 250 * GST_USECOND, FALSE},
    {14, 14 * 250 * GST_USECOND, FALSE},
    {15, 15 * 250 * GST_USECOND, FALSE},
    {16, 16 * 250 * GST_USECOND, FALSE},
    {17, 17 * 250 * GST_USECOND, FALSE},
    {18, 18 * 250 * GST_USECOND, FALSE},
    {19, 19 * 250 * GST_USECOND, FALSE},
    {20, 20 * 250 * GST_USECOND, FALSE},
    {21, 21 * 250 * GST_USECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x00,                 /* base sequence number: 0 */
    0x00, 0x16,                 /* packet status count: 22 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0x20, 0x07,                 /* run-length chunk (small deltas) for #0 to #6:   0 0 1 0 0 0 0 0 | 0 0 0 0 0 1 1 1 */
    0x40, 0x02,                 /* run-length chunk (large deltas) for #7 and #8   0 1 0 0 0 0 0 0 | 0 0 0 0 0 0 1 0 */
    0x20, 0x0d,                 /* run-length chunk (small deltas) for #9 and #21  0 1 0 0 0 0 0 0 | 0 0 0 0 1 1 0 1 */

    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */

    0x1b, 0x52,                 /* recv delta: +0:00:01.748500000 */
    0xe4, 0xb0,                 /* recv delta: -0:00:01.748000000 */

    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */

    0x00, 0x00,                 /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_2_bit_full_status_vector)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {1, 1 * 64 * GST_MSECOND, FALSE},
    {2, 2 * 64 * GST_MSECOND, FALSE},
    {6, 6 * 64 * GST_MSECOND, FALSE},
    {7, 7 * 64 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x07,                 /* packet status count: 7 */
    0x00, 0x00, 0x01,           /* reference time: 1 */
    0x00,                       /* feedback packet count: 0 */
    0xd8, 0x0a,                 /* packet chunk: 1 1 0 1 1 0 0 0 | 0 0 0 0 1 0 1 0 */
    0x00, 0x01,                 /* recv delta: +0:00:00.064000000 */
    0x00, 0x04,                 /* recv delta: +0:00:00.256000000 */
    0x00, 0x01,                 /* recv delta: +0:00:00.064000000 */
    0x00, 0x00, 0x00, 0x00,     /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_various_gaps)
{
  SessionHarness *h = session_harness_new ();
  guint16 seq = 1 + __i__;

  TWCCPacket packets[] = {
    {0, 0 * 250 * GST_USECOND, FALSE},
    {seq, seq * 250 * GST_USECOND, TRUE},
  };

  twcc_verify_packets_to_packets (h, h, packets, packets);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_negative_delta)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {0, 0 * 250 * GST_USECOND, FALSE},
    {1, 2 * 250 * GST_USECOND, FALSE},
    {2, 1 * 250 * GST_USECOND, FALSE},
    {3, 3 * 250 * GST_USECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x00,                 /* base sequence number: 0 */
    0x00, 0x04,                 /* packet status count: 4 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0xd6, 0x40,                 /* packet chunk: 1 1 0 1 0 1 1 0 | 0 1 0 0 0 0 0 0 */
    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x02,                       /* recv delta: +0:00:00.000500000 */
    0xff, 0xff,                 /* recv delta: -0:00:00.000250000 */
    0x02,                       /* recv delta: +0:00:00.000500000 */
    0x00,                       /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);

  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_seqnum_wrap)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {65534, 0 * 250 * GST_USECOND, FALSE},
    {65535, 1 * 250 * GST_USECOND, FALSE},
    {0, 2 * 250 * GST_USECOND, FALSE},
    {1, 3 * 250 * GST_USECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0xff, 0xfe,                 /* base sequence number: 65534 */
    0x00, 0x04,                 /* packet status count: 4 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0x20, 0x04,                 /* packet chunk: 0 0 1 0 0 0 0 0 | 0 0 0 0 0 1 0 0 */
    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x01,                       /* recv delta: +0:00:00.000250000 */
    0x00, 0x00,                 /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_seqnum_wrap_with_loss)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;

  TWCCPacket packets[] = {
    {65534, 0 * 250 * GST_USECOND, TRUE},
    {1, 3 * 250 * GST_USECOND, TRUE},
  };

  guint8 exp_fci0[] = {
    0xff, 0xfe,                 /* base sequence number: 65534 */
    0x00, 0x01,                 /* packet status count: 1 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0x20, 0x01,                 /* packet chunk: 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 1  */
    0x00,                       /* recv delta: +0:00:00.000000000 */
    0x00,                       /* padding */
  };

  guint8 exp_fci1[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x01,                 /* packet status count: 1 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* feedback packet count: 1 */
    0x20, 0x01,                 /* packet chunk: 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 1  */
    0x03,                       /* recv delta: +0:00:00.000750000 */
    0x00,                       /* padding */
  };

  twcc_push_packets (h, packets);

  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci0);
  gst_buffer_unref (buf);

  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci1);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_double_packets)
{
  SessionHarness *h = session_harness_new ();

  TWCCPacket packets0[] = {
    {11, 11 * GST_MSECOND, FALSE},
    {12, 12 * GST_MSECOND, TRUE},
  };

  TWCCPacket packets1[] = {
    {13, 13 * GST_MSECOND, FALSE},
    {14, 14 * GST_MSECOND, FALSE},
    {15, 15 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci0[] = {
    0x00, 0x0b,                 /* base sequence number: 11 */
    0x00, 0x02,                 /* packet status count: 2 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0x20, 0x02,                 /* packet chunk: 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 1 0 */
    0x2c, 0x04,                 /* recv deltas */
  };

  guint8 exp_fci1[] = {
    0x00, 0x0d,                 /* base sequence number: 13 */
    0x00, 0x03,                 /* packet status count: 3 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* feedback packet count: 1 */
    0x20, 0x03,                 /* packet chunk: 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 1 1 */
    0x34, 0x04, 0x04,           /* recv deltas */
    0x00, 0x00, 0x00,           /* padding */
  };

  twcc_verify_packets_to_fci (h, packets0, exp_fci0);
  twcc_verify_packets_to_fci (h, packets1, exp_fci1);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_huge_seqnum_gap)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {9, 4 * 32 * GST_MSECOND, FALSE},
    {10, 5 * 32 * GST_MSECOND, FALSE},
    {30011, 6 * 32 * GST_MSECOND, FALSE},
    {30012, 7 * 32 * GST_MSECOND, FALSE},
    {30013, 8 * 32 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x09,                 /* base sequence number: 9 */
    0x75, 0x35,                 /* packet status count: 30005 */
    0x00, 0x00, 0x02,           /* reference time: 2 */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0xb0, 0x00,                 /* run-length: 1 bit 2 there, 12 lost: 1 0 1 1 0 0 0 0 | 0 0 0 0 0 0 0 0 */
    0x1f, 0xff,                 /* run-length: 8191 lost:  0 0 0 1 1 1 1 1 | 1 1 1 1 1 1 1 1 */
    0x1f, 0xff,                 /* run-length: 8191 lost:  0 0 0 1 1 1 1 1 | 1 1 1 1 1 1 1 1 */
    0x1f, 0xff,                 /* run-length: 8191 lost:  0 0 0 1 1 1 1 1 | 1 1 1 1 1 1 1 1 */
    0x15, 0x27,                 /* run-length: 5415 lost:  0 0 0 1 0 1 0 1 | 0 0 1 0 0 1 1 1 */
    /* 12 + 8191 + 8191 + 8191 + 5415 = 30000 lost packets */
    0xb8, 0x00,                 /* 1 bit 3 there         : 1 0 1 1 1 0 0 0 | 0 0 0 0 0 0 0 0 */

    0x00, 0x80, 0x80, 0x80, 0x80,       /* recv deltas */
    0x00, 0x00, 0x00,           /* padding */
  };

  twcc_push_packets (h0, packets);

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_duplicate_seqnums)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;

  /* A duplicate seqnum can be interpreted as a gap of 65536 packets.
     Whatever the cause might be, we will follow the behavior of reordered
     packets, and drop it */
  TWCCPacket packets[] = {
    {1, 4 * 32 * GST_MSECOND, FALSE},
    {2, 5 * 32 * GST_MSECOND, FALSE},
    {1, 6 * 32 * GST_MSECOND, FALSE},
    {3, 7 * 32 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x03,                 /* packet status count: 2 */
    0x00, 0x00, 0x02,           /* reference time: 2 * 64ms */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0xd6, 0x00,                 /* 1 1 0 1 0 1 1 0 | 0 0 0 0 0 0 0 0  */
    0x00, 0x80,                 /* recv deltas: +0, +32ms, + 64ms */
    0x01, 0x00,
    0x00, 0x00,                 /* padding */
  };

  twcc_push_packets (h, packets);

  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_duplicate_previous_seqnums)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;

  /* We receive pkt #1 again and this last one should be ignored */
  TWCCPacket packets[] = {
    {1, 4 * 32 * GST_MSECOND, FALSE},
    {2, 5 * 32 * GST_MSECOND, FALSE},
    {1, 6 * 32 * GST_MSECOND, FALSE},
    {3, 7 * 32 * GST_MSECOND, TRUE},
  };

  guint8 exp_fci[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x03,                 /* packet status count: 2 */
    0x00, 0x00, 0x02,           /* reference time: 2 * 64ms */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0xd6, 0x00,                 /* 1 1 0 1 0 1 1 0 | 0 0 0 0 0 0 0 0  */
    0x00, 0x80,                 /* recv deltas: +0, +32ms, + 64ms */
    0x01, 0x00,
    0x00, 0x00,                 /* padding */
  };

  twcc_push_packets (h, packets);

  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_missing_packet_duplicates_last)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;

  /* Verify the behavior that if we have had a packetloss in the
     previous report, we start the next report with the last packet
     of the previous report */

  /* first we have a gap of 12 packets */
  TWCCPacket packets0[] = {
    {10, 0 * 250 * GST_USECOND, FALSE},
    {22, 1 * 250 * GST_USECOND, TRUE},
  };

  /* and then two "normal" ones */
  TWCCPacket packets1[] = {
    {23, 2 * 250 * GST_USECOND, FALSE},
    {24, 3 * 250 * GST_USECOND, TRUE},
  };

  guint8 exp_fci0[] = {
    0x00, 0x0a,                 /* base sequence number: 10 */
    0x00, 0x0d,                 /* packet status count: 13 */
    0x00, 0x00, 0x00,           /* reference time: 0 ms */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0xa0, 0x02,                 /* */
    0x00, 0x01,                 /* recv deltas: +0, +1 */
  };

  guint8 exp_fci1[] = {
    0x00, 0x16,                 /* base sequence number: 22 */
    0x00, 0x03,                 /* packet status count: 3 */
    0x00, 0x00, 0x00,           /* reference time: 0 ms */
    0x01,                       /* feedback packet count: 1 */
    /* packet chunks: */
    0x20, 0x03,                 /*  */
    0x01, 0x01, 0x01,           /* recv deltas: +1, +1, +1 */
    0x00, 0x00, 0x00,           /* padding */
  };

  twcc_push_packets (h, packets0);
  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci0);
  gst_buffer_unref (buf);

  twcc_push_packets (h, packets1);
  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci1);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;


GST_START_TEST (test_twcc_multiple_markers)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;

  /* for this test, notice how the first recv-delta should relate back to
     the reference-time, which is 0 in this case. The packets are incrementing
     in timestamps equal to the smallest unit for TWCC (250 microseconds) */
  TWCCPacket packets[] = {
    {1, 1 * 250 * GST_USECOND, FALSE},
    {2, 2 * 250 * GST_USECOND, FALSE},
    {3, 3 * 250 * GST_USECOND, TRUE},
    {4, 4 * 250 * GST_USECOND, FALSE},
    {5, 5 * 250 * GST_USECOND, TRUE},
    {6, 6 * 250 * GST_USECOND, FALSE},
    {7, 7 * 250 * GST_USECOND, FALSE},
    {8, 8 * 250 * GST_USECOND, FALSE},
    {9, 9 * 250 * GST_USECOND, TRUE},
  };

  guint8 exp_fci0[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x03,                 /* packet status count: 3 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0x20, 0x03,                 /* 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 1 1  */
    0x01, 0x01, 0x01,           /* recv deltas, +1, +1, +1 */
    0x00, 0x00, 0x00,           /* padding */
  };

  guint8 exp_fci1[] = {
    0x00, 0x04,                 /* base sequence number: 4 */
    0x00, 0x02,                 /* packet status count: 2 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* feedback packet count: 1 */
    /* packet chunks: */
    0x20, 0x02,                 /* 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 1 0 */
    0x04, 0x01,                 /* recv deltas, +4, +1, +1 */
  };

  guint8 exp_fci2[] = {
    0x00, 0x06,                 /* base sequence number: 6 */
    0x00, 0x04,                 /* packet status count: 4 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x02,                       /* feedback packet count: 2 */
    /* packet chunks: */
    0x20, 0x04,                 /* 0 0 1 0 0 0 0 0 | 0 0 0 0 0 1 0 0 */
    0x06, 0x01, 0x01, 0x01,     /* recv deltas, +6, +1, +1, +1 */
    0x00, 0x00,
  };

  twcc_push_packets (h, packets);

  /* we should get 1 SR/RR, and then 3x TWCC packets */
  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci0);
  gst_buffer_unref (buf);

  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci1);
  gst_buffer_unref (buf);

  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci2);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_no_marker_and_gaps)
{
  SessionHarness *h = session_harness_new ();
  guint i;

  g_object_set (h->internal_session, "probation", 1, NULL);

  /* Push packets with gaps and no marker bit. This should not prevent
     the feedback packets from being sent at all. */
  for (i = 0; i < 100; i += 10) {
    TWCCPacket packets[] = { {i, i * 250 * GST_USECOND, FALSE}
    };
    twcc_push_packets (h, packets);
  }

  /* verify we did receive some feedback for these packets */
  gst_buffer_unref (session_harness_produce_twcc (h));

  session_harness_free (h);
}

GST_END_TEST;

static GstBuffer *
generate_twcc_feedback_rtcp (const guint8 * fci_data, guint fci_length)
{
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint fci_words = (fci_length + 3) / 4;
  GstBuffer *buffer = gst_rtcp_buffer_new (12 + fci_words * 4);
  guint8 *fci;

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_RTPFB,
          &packet));
  gst_rtcp_packet_fb_set_type (&packet, GST_RTCP_RTPFB_TYPE_TWCC);
  fail_unless (gst_rtcp_packet_fb_set_fci_length (&packet, fci_words));
  fci = gst_rtcp_packet_fb_get_fci (&packet);
  memcpy (fci, fci_data, fci_length);
  memset (fci + fci_length, 0, fci_words * 4 - fci_length);
  gst_rtcp_packet_fb_set_sender_ssrc (&packet, TEST_BUF_SSRC);
  gst_rtcp_packet_fb_set_media_ssrc (&packet, 0);
  gst_rtcp_buffer_unmap (&rtcp);

  return buffer;
}

GST_START_TEST (test_twcc_bad_rtcp)
{
  SessionHarness *h = session_harness_new ();
  guint i;
  GstBuffer *buf;
  GstEvent *event;
  GValueArray *packets_array;

  guint8 fci[] = {
    0xff, 0xff,                 /* base sequence number: max */
    0xff, 0xff,                 /* packet status count: max */
    0xff, 0xff, 0xff,           /* reference time: max */
    0xff,                       /* feedback packet count: max */
    0x3f, 0xff,                 /* packet chunk: run-length, max */
    0x00,                       /* only 1 recv-delta */
  };

  buf = generate_twcc_feedback_rtcp (fci, sizeof (fci));
  session_harness_recv_rtcp (h, buf);

  /* two reconfigure events */
  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (h->send_rtp_h));

  event = gst_harness_pull_upstream_event (h->send_rtp_h);
  packets_array =
      g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
          (event), "packets"));

  /* this ends up with 0 packets, due to completely invalid data */
  fail_unless_equals_int (packets_array->n_values, 0);

  gst_event_unref (event);
  session_harness_free (h);
}

GST_END_TEST;

static const struct
{
  guint8 fci[16];
  guint fci_length;
  gint n_packets;
  gint delta_units[4];
} twcc_feedback_bounds_cases[] = {
  /* Short header, or header without a complete chunk: no feedback event. */
  {{0xff, 0xff, 0x00, 0x01}, 4, -1, {0}},
  {{0xff, 0xff, 0x00, 0x01, 0, 0, 0, 0}, 8, -1, {0}},
  /* Two small deltas end exactly at the FCI boundary, including unsigned 255. */
  {{0xff, 0xff, 0x00, 0x02, 0, 0, 0, 0,
          0x20, 0x02, 0x01, 0xff}, 12, 2, {1, 256}},
  /* A third small delta is missing: only the valid prefix is reported. */
  {{0xff, 0xff, 0x00, 0x03, 0, 0, 0, 0,
          0x20, 0x03, 0x01, 0xff}, 12, 2, {1, 256}},
  /* Positive and negative large deltas end exactly at the FCI boundary. */
  {{0xff, 0xff, 0x00, 0x01, 0, 0, 0, 0,
          0x40, 0x01, 0x01, 0x00}, 12, 1, {256}},
  {{0xff, 0xff, 0x00, 0x01, 0, 0, 0, 0,
          0x40, 0x01, 0xff, 0xfe}, 12, 1, {-2}},
  /* The second large delta has no bytes remaining. */
  {{0xff, 0xff, 0x00, 0x02, 0, 0, 0, 0,
          0x40, 0x02, 0x01, 0x00}, 12, 1, {256}},
  /* A large delta has only one byte remaining after a small delta. */
  {{0xff, 0xff, 0x00, 0x02, 0, 0, 0, 0,
          0xd8, 0x00, 0x01, 0xff}, 12, 1, {1}},
  /* Complete chunks, but no bytes for the first small or large delta. */
  {{0xff, 0xff, 0x00, 0x02, 0, 0, 0, 0,
          0x00, 0x01, 0x20, 0x01}, 12, 0, {0}},
  {{0xff, 0xff, 0x00, 0x02, 0, 0, 0, 0,
          0x00, 0x01, 0x40, 0x01}, 12, 0, {0}},
  /* Missing chunks must not be read from the next RTCP packet. */
  {{0xff, 0xff, 0x00, 0x03, 0, 0, 0, 0,
          0x20, 0x01, 0x00, 0x00}, 12, 0, {0}},
  /* Mixed deltas and sequence wrap, with no spare bytes at the end. */
  {{0xff, 0xff, 0x00, 0x04, 0, 0, 0, 0,
          0xda, 0x40, 0xff, 0x01, 0x00, 0xff, 0xfe, 0x01},
      16, 4, {255, 511, 509, 510}},
};

GST_START_TEST (test_twcc_feedback_bounds)
{
  guint compound;

  for (compound = 0; compound < 2; compound++) {
    SessionHarness *h = session_harness_new ();
    GstBuffer *buf =
        generate_twcc_feedback_rtcp (twcc_feedback_bounds_cases[__i__].fci,
        twcc_feedback_bounds_cases[__i__].fci_length);
    GstEvent *event;
    GValueArray *packets;
    guint i;

    fail_unless_equals_int (gst_buffer_get_size (buf),
        12 + twcc_feedback_bounds_cases[__i__].fci_length);
    if (compound) {
      /* The following RR is mapped memory, but is not part of the TWCC FCI. */
      const guint8 rr[] = { 0x80, 0xc9, 0x00, 0x01, 0, 0, 0, 1 };
      buf = gst_buffer_append (buf,
          gst_rtcp_buffer_new_copy_data (rr, sizeof (rr)));
    }
    fail_unless (gst_rtcp_buffer_validate_reduced (buf));
    fail_unless_equals_int (session_harness_recv_rtcp (h, buf), GST_FLOW_OK);

    for (i = 0; i < 2; i++) {
      event = gst_harness_pull_upstream_event (h->send_rtp_h);
      fail_unless_equals_int (GST_EVENT_TYPE (event), GST_EVENT_RECONFIGURE);
      gst_event_unref (event);
    }

    event = gst_harness_try_pull_upstream_event (h->send_rtp_h);
    if (twcc_feedback_bounds_cases[__i__].n_packets < 0) {
      fail_unless (event == NULL);
    } else {
      fail_unless (event != NULL);
      fail_unless (gst_structure_has_name (gst_event_get_structure (event),
              "RTPTWCCPackets"));
      packets =
          g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
              (event), "packets"));
      fail_unless_equals_int (packets->n_values,
          twcc_feedback_bounds_cases[__i__].n_packets);
      for (i = 0; i < packets->n_values; i++) {
        const GstStructure *packet =
            gst_value_get_structure (g_value_array_get_nth (packets, i));
        guint seqnum;
        GstClockTime timestamp;
        gboolean lost;

        fail_unless (gst_structure_get_uint (packet, "seqnum", &seqnum));
        fail_unless_equals_int (seqnum, (guint16) (G_MAXUINT16 + i));
        fail_unless (gst_structure_get_clock_time (packet, "remote-ts",
                &timestamp));
        fail_unless_equals_clocktime (timestamp, TWCC_REF_TIME_INITIAL_OFFSET +
            twcc_feedback_bounds_cases[__i__].delta_units[i] *
            (GstClockTimeDiff) TWCC_DELTA_UNIT);
        fail_unless (gst_structure_get_boolean (packet, "lost", &lost));
        fail_if (lost);
      }
      gst_event_unref (event);
    }
    fail_unless (gst_harness_try_pull_upstream_event (h->send_rtp_h) == NULL);
    session_harness_free (h);
  }
}

GST_END_TEST;

GST_START_TEST (test_twcc_feedback_compact_runs)
{
  SessionHarness *h = session_harness_new ();
  const guint8 fci[] = {
    0xff, 0xf0,                 /* base sequence number: 65520 */
    0x00, 0x40,                 /* packet status count: 64 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x20,                 /* 32 lost packets */
    0x60, 0x20,                 /* 32 received packets without deltas */
  };
  GstEvent *event;
  GValueArray *packets;
  guint i;

  fail_unless_equals_int (session_harness_recv_rtcp (h,
          generate_twcc_feedback_rtcp (fci, sizeof (fci))), GST_FLOW_OK);
  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (h->send_rtp_h));

  event = gst_harness_pull_upstream_event (h->send_rtp_h);
  packets =
      g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
          (event), "packets"));
  fail_unless_equals_int (packets->n_values, 32);
  for (i = 0; i < packets->n_values; i++) {
    const GstStructure *packet =
        gst_value_get_structure (g_value_array_get_nth (packets, i));
    guint seqnum;
    GstClockTime timestamp;
    gboolean lost;

    fail_unless (gst_structure_get_uint (packet, "seqnum", &seqnum));
    fail_unless_equals_int (seqnum, 16 + i);
    fail_unless (gst_structure_get_clock_time (packet, "remote-ts",
            &timestamp));
    fail_unless_equals_clocktime (timestamp, GST_CLOCK_TIME_NONE);
    /* The existing event represents received-without-delta with lost=TRUE. */
    fail_unless (gst_structure_get_boolean (packet, "lost", &lost));
    fail_unless (lost);
  }
  gst_event_unref (event);
  fail_unless (gst_harness_try_pull_upstream_event (h->send_rtp_h) == NULL);
  session_harness_free (h);
}

GST_END_TEST;

typedef enum
{
  /* TWCC parses the FCI without the padding */
  FB_PADDING_PARSED,
  /* the padding covers the whole FCI */
  FB_PADDING_EMPTY_FCI,
  /* the padding reaches into the feedback header */
  FB_PADDING_DROPPED,
  /* rejected by gst_rtcp_buffer_validate_reduced() */
  FB_PADDING_INVALID_RTCP,
} FBPaddingResult;

typedef struct
{
  guint8 fci[16];
  guint fci_length;
  guint8 padding[4];
  guint pad_length;
  FBPaddingResult result;
  gint n_packets;
  /* cumulative, -1 for received without delta */
  gint delta_units[4];
  guint packets_sent;
  guint packets_recv;
} TWCCFeedbackPaddingCase;

static const TWCCFeedbackPaddingCase twcc_feedback_padding_cases[] = {
  /* Chrome-style padding after three small deltas */
  {{0xff, 0x00, 0x00, 0x03, 0, 0, 0, 0, 0x20, 0x03, 0x00, 0x50, 0x50}, 13,
      {0x00, 0x00, 0x03}, 3, FB_PADDING_PARSED, 3, {0, 80, 160}, 3, 3},
  /* One byte of padding after two chunks */
  {{0xff, 0x00, 0x00, 0x03, 0, 0, 0, 0, 0x20, 0x01, 0x20, 0x02, 0x00, 0x50,
          0x50}, 15, {0x01}, 1, FB_PADDING_PARSED, 3, {0, 80, 160}, 3, 3},
  /* A whole word of padding */
  {{0xff, 0x00, 0x00, 0x02, 0, 0, 0, 0, 0x20, 0x02, 0x00, 0x50}, 12,
      {0x00, 0x00, 0x00, 0x04}, 4, FB_PADDING_PARSED, 2, {0, 80}, 2, 2},
  /* A large delta ending where the padding starts */
  {{0xff, 0x00, 0x00, 0x02, 0, 0, 0, 0, 0xd8, 0x00, 0x00, 0x00, 0x50}, 13,
      {0x00, 0x00, 0x03}, 3, FB_PADDING_PARSED, 2, {0, 80}, 2, 2},
  /* A compact run without deltas in the shortest possible FCI */
  {{0xff, 0x00, 0x00, 0x04, 0, 0, 0, 0, 0x60, 0x04}, 10, {0x00, 0x02}, 2,
      FB_PADDING_PARSED, 4, {-1, -1, -1, -1}, 4, 4},
  /* The fourth small delta is missing, not taken from the padding */
  {{0xff, 0x00, 0x00, 0x04, 0, 0, 0, 0, 0x20, 0x04, 0x00, 0x50, 0x50}, 13,
      {0x00, 0x00, 0x03}, 3, FB_PADDING_PARSED, 3, {0, 80, 160}, 3, 3},
  /* The fourth small delta is missing, not taken from the padding count */
  {{0xff, 0x00, 0x00, 0x04, 0, 0, 0, 0, 0x20, 0x02, 0x20, 0x02, 0x00, 0x50,
          0x50}, 15, {0x01}, 1, FB_PADDING_PARSED, 3, {0, 80, 160}, 3, 3},
  /* A large delta truncated by the end of the FCI */
  {{0xff, 0x00, 0x00, 0x03, 0, 0, 0, 0, 0xd6, 0x00, 0x00, 0x50, 0x01}, 13,
      {0x00, 0x00, 0x03}, 3, FB_PADDING_PARSED, 2, {0, 80}, 2, 2},
  /* A large delta missing, not taken from the padding */
  {{0xff, 0x00, 0x00, 0x03, 0, 0, 0, 0, 0xd6, 0x00, 0x00, 0x50}, 12,
      {0x00, 0x00, 0x00, 0x04}, 4, FB_PADDING_PARSED, 2, {0, 80}, 2, 2},
  /* Padding count one byte longer than the FCI */
  {{0xff, 0x00, 0x00, 0x02, 0, 0, 0, 0, 0x20, 0x02, 0x00, 0x50}, 12,
      {0x00, 0x00, 0x00, 0x11}, 4, FB_PADDING_DROPPED, 0, {0}, 0, 0},
  /* Padding count as long as the whole packet payload */
  {{0xff, 0x00, 0x00, 0x02, 0, 0, 0, 0, 0x20, 0x02, 0x00, 0x50}, 12,
      {0x00, 0x00, 0x00, 0x18}, 4, FB_PADDING_DROPPED, 0, {0}, 0, 0},
  /* Padding count as long as the FCI */
  {{0xff, 0x00, 0x00, 0x02, 0, 0, 0, 0, 0x20, 0x02, 0x00, 0x50}, 12,
      {0x00, 0x00, 0x00, 0x10}, 4, FB_PADDING_EMPTY_FCI, 0, {0}, 0, 0},
  /* Zero padding count */
  {{0xff, 0x00, 0x00, 0x02, 0, 0, 0, 0, 0x20, 0x02, 0x00, 0x50}, 12,
      {0x00, 0x00, 0x00, 0x00}, 4, FB_PADDING_INVALID_RTCP, 0, {0}, 0, 0},
  /* Padding count longer than the packet */
  {{0xff, 0x00, 0x00, 0x02, 0, 0, 0, 0, 0x20, 0x02, 0x00, 0x50}, 12,
      {0x00, 0x00, 0x00, 0x19}, 4, FB_PADDING_INVALID_RTCP, 0, {0}, 0, 0},
};

GST_START_TEST (test_twcc_feedback_padding)
{
  const TWCCFeedbackPaddingCase *tc = &twcc_feedback_padding_cases[__i__];
  const guint8 rr[] = { 0x80, 0xc9, 0x00, 0x01, 0, 0, 0, 1 };
  guint layout;

  /* standalone, last in a compound packet, not last in a compound packet */
  for (layout = 0; layout < 3; layout++) {
    SessionHarness *h = session_harness_new ();
    FBPaddingResult result = tc->result;
    FeedbackFCIData fb = { 0, NULL };
    GPtrArray *events;
    GstStructure *stats;
    GstBuffer *buf;
    gboolean have_twcc_stats;
    guint packets_sent, packets_recv;
    guint i;

    /* TWCC seqnums BASE_SEQNUM .. BASE_SEQNUM + 3, as in the feedback */
    session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
    for (i = 0; i < 4; i++) {
      fail_unless_equals_int (GST_FLOW_OK,
          session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE)));
      session_harness_advance_and_crank (h, TEST_BUF_DURATION);
    }
    g_signal_connect (h->internal_session, "on-feedback-rtcp",
        G_CALLBACK (record_feedback_fci_cb), &fb);

    buf = generate_padded_fb_rtcp (GST_RTCP_TYPE_RTPFB,
        GST_RTCP_RTPFB_TYPE_TWCC, TEST_BUF_SSRC, 0, tc->fci, tc->fci_length,
        tc->padding, tc->pad_length);
    if (layout == 1) {
      buf = gst_buffer_append (gst_rtcp_buffer_new_copy_data (rr,
              sizeof (rr)), buf);
    } else if (layout == 2) {
      buf = gst_buffer_append (buf, gst_rtcp_buffer_new_copy_data (rr,
              sizeof (rr)));
      result = FB_PADDING_INVALID_RTCP;
    }
    fail_unless_equals_int (gst_rtcp_buffer_validate_reduced (buf),
        result != FB_PADDING_INVALID_RTCP);
    fail_unless_equals_int (session_harness_recv_rtcp (h, buf), GST_FLOW_OK);

    events = pull_upstream_custom_events (h->send_rtp_h, "RTPTWCCPackets");
    fail_unless_equals_int (events->len, result == FB_PADDING_PARSED);
    if (events->len > 0) {
      GValueArray *packets =
          g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
              (g_ptr_array_index (events, 0)), "packets"));

      fail_unless_equals_int (packets->n_values, tc->n_packets);
      for (i = 0; i < packets->n_values; i++) {
        const GstStructure *packet =
            gst_value_get_structure (g_value_array_get_nth (packets, i));
        guint seqnum;
        GstClockTime timestamp;
        gboolean lost;

        fail_unless (gst_structure_get_uint (packet, "seqnum", &seqnum));
        fail_unless_equals_int (seqnum, (guint16) (BASE_SEQNUM + i));
        fail_unless (gst_structure_get_clock_time (packet, "remote-ts",
                &timestamp));
        fail_unless (gst_structure_get_boolean (packet, "lost", &lost));
        if (tc->delta_units[i] < 0) {
          fail_unless_equals_clocktime (timestamp, GST_CLOCK_TIME_NONE);
          fail_unless (lost);
        } else {
          fail_unless_equals_clocktime (timestamp,
              TWCC_REF_TIME_INITIAL_OFFSET +
              tc->delta_units[i] * TWCC_DELTA_UNIT);
          fail_if (lost);
        }
      }
    }
    g_ptr_array_unref (events);

    if (result == FB_PADDING_PARSED) {
      fail_unless_equals_int (fb.count, 1);
      fail_unless (fb.fci != NULL);
      fail_unless_equals_int (gst_buffer_get_size (fb.fci), tc->fci_length);
      fail_unless_equals_int (gst_buffer_memcmp (fb.fci, 0, tc->fci,
              tc->fci_length), 0);
    } else if (result == FB_PADDING_EMPTY_FCI) {
      fail_unless_equals_int (fb.count, 1);
      fail_unless (fb.fci == NULL);
    } else {
      fail_unless_equals_int (fb.count, 0);
    }
    gst_clear_buffer (&fb.fci);

    g_mutex_lock (&h->lock);
    have_twcc_stats = h->last_twcc_stats != NULL;
    g_mutex_unlock (&h->lock);
    fail_unless_equals_int (have_twcc_stats, result == FB_PADDING_PARSED);

    stats = session_harness_get_twcc_stats_full (h, 4 * TEST_BUF_DURATION, 0);
    fail_unless (gst_structure_get (stats,
            "packets-sent", G_TYPE_UINT, &packets_sent,
            "packets-recv", G_TYPE_UINT, &packets_recv, NULL));
    fail_unless_equals_int (packets_sent,
        result == FB_PADDING_PARSED ? tc->packets_sent : 0);
    fail_unless_equals_int (packets_recv,
        result == FB_PADDING_PARSED ? tc->packets_recv : 0);
    gst_structure_free (stats);

    session_harness_free (h);
  }
}

GST_END_TEST;

GST_START_TEST (test_twcc_delta_ts_rounding)
{
  SessionHarness *h = session_harness_new ();
  guint i, j = 0;
  GstEvent *event;
  GstBuffer *buf;
  GValueArray *packets_array;

  TWCCPacket packets[] = {
    {2002, 9 * GST_SECOND + 366458177, FALSE}
    ,
    {2003, 9 * GST_SECOND + 366497068, FALSE}
    ,
    {2017, 9 * GST_SECOND + 366929482, FALSE}
    ,
    {2019, 9 * GST_SECOND + 391595309, FALSE}
    ,
    {2020, 9 * GST_SECOND + 426883507, FALSE}
    ,
    {2025, 9 * GST_SECOND + 427021638, TRUE}
    ,
  };

  TWCCPacket exp_packets[] = {
    {2002, TWCC_REF_TIME_INITIAL_OFFSET + 9 * GST_SECOND + 366250000, FALSE}
    ,
    {2003, TWCC_REF_TIME_INITIAL_OFFSET + 9 * GST_SECOND + 366250000, FALSE}
    ,
    {2017, TWCC_REF_TIME_INITIAL_OFFSET + 9 * GST_SECOND + 366750000, FALSE}
    ,
    {2019, TWCC_REF_TIME_INITIAL_OFFSET + 9 * GST_SECOND + 391500000, FALSE}
    ,
    {2020, TWCC_REF_TIME_INITIAL_OFFSET + 9 * GST_SECOND + 426750000, FALSE}
    ,
    {2025, TWCC_REF_TIME_INITIAL_OFFSET + 9 * GST_SECOND + 427000000, TRUE}
    ,
  };

  guint8 exp_fci[] = {
    0x07, 0xd2,                 /* base sequence number: 2002 */
    0x00, 0x18,                 /* packet status count: 24 */
    0x00, 0x00, 0x92,           /* reference time: 0:00:09.344000000 */
    0x00,                       /* feedback packet count: 0 */
    0xb0, 0x00,                 /* packet chunk: 1 0 1 1 0 0 0 0 | 0 0 0 0 0 0 0 0 */
    0x96, 0x10,                 /* packet chunk: 1 0 0 1 0 1 1 0 | 0 0 0 1 0 0 0 0 */
    0x59,                       /* recv delta: 0:00:00.022250000 abs: 0:00:09.366250000 */
    0x00,                       /* recv delta: 0:00:00.000000000 abs: 0:00:09.366250000 */
    0x02,                       /* recv delta: 0:00:00.000500000 abs: 0:00:09.366750000 */
    0x63,                       /* recv delta: 0:00:00.024750000 abs: 0:00:09.391500000 */
    0x8d,                       /* recv delta: 0:00:00.035250000 abs: 0:00:09.426750000 */
    0x01,                       /* recv delta: 0:00:00.000250000 abs: 0:00:09.427000000 */
    0x00, 0x00,                 /* padding */
  };

  twcc_push_packets (h, packets);
  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci);

  session_harness_recv_rtcp (h, buf);
  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (h->send_rtp_h));
  event = gst_harness_pull_upstream_event (h->send_rtp_h);

  packets_array =
      g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
          (event), "packets"));
  for (i = 0; i < packets_array->n_values; i++) {
    TWCCPacket *twcc_pkt;
    const GstStructure *pkt_s =
        gst_value_get_structure (g_value_array_get_nth (packets_array, i));
    GstClockTime ts;
    guint seqnum;
    gboolean lost;
    fail_unless (gst_structure_get_boolean (pkt_s, "lost", &lost));
    if (lost)
      continue;
    twcc_pkt = &exp_packets[j++];

    fail_unless (gst_structure_get_clock_time (pkt_s, "remote-ts", &ts));
    fail_unless (gst_structure_get_uint (pkt_s, "seqnum", &seqnum));

    fail_unless_equals_int (twcc_pkt->seqnum, seqnum);
    fail_unless_equals_clocktime (twcc_pkt->timestamp, ts);
  }

  gst_event_unref (event);
  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_double_gap)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    {1202, 5 * GST_SECOND + 717000000, FALSE}
    ,
    {1215, 5 * GST_SECOND + 760250000, FALSE}
    ,
    {1221, 5 * GST_SECOND + 775500000, TRUE}
    ,
  };

  guint8 exp_fci[] = {
    0x04, 0xb2,                 /* base sequence number: 1202 */
    0x00, 0x14,                 /* packet status count: 20 */
    0x00, 0x00, 0x59,           /* reference time: 0:00:05.696000000 */
    0x00,                       /* feedback packet count: 0 */
    0xa0, 0x01,                 /* packet chunk: 1 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 1 */
    0x81, 0x00,                 /* packet chunk: 1 0 0 0 0 0 0 1 | 0 0 0 0 0 0 0 0 */
    0x54,                       /* recv delta: +0:00:00.021000000 */
    0xad,                       /* recv delta: +0:00:00.043250000 */
    0x3d,                       /* recv delta: +0:00:00.015250000 */
    0x00,                       /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_recv_packets_reordered)
{
  SessionHarness *h = session_harness_new ();

  /* *INDENT-OFF* */
  TWCCPacket packets0[] = {
    { 1, 1 * 250 * GST_USECOND, FALSE},
    { 2, 2 * 250 * GST_USECOND, FALSE},
    { 3, 3 * 250 * GST_USECOND, FALSE},
    { 4, 4 * 250 * GST_USECOND, FALSE},
    {10, 5 * 250 * GST_USECOND, TRUE},
  };

  TWCCPacket packets1[] = {
    { 5, 6 * 250 * GST_USECOND, FALSE},
    { 6, 7 * 250 * GST_USECOND, FALSE},
    { 7, 8 * 250 * GST_USECOND, FALSE},
    { 8, 9 * 250 * GST_USECOND, TRUE},
  };

  TWCCPacket packets2[] = {
    {  9, 10 * 250 * GST_USECOND, FALSE},
    { 11, 11 * 250 * GST_USECOND, TRUE},
  };
  /* *INDENT-ON* */

  /* this reports 1 to 4, then 5 to 9 missing, and then 10 */
  guint8 exp_fci0[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x0a,                 /* packet status count: 10 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0xbc, 0x10,
    0x01, 0x01, 0x01, 0x01, 0x01,
    0x00,                       /* padding */
  };

  /* this reports 5 to 8, 9 missing and then 10 (again) */
  guint8 exp_fci1[] = {
    0x00, 0x05,                 /* base sequence number: 5 */
    0x00, 0x06,                 /* packet status count: 6 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* feedback packet count: 1 */
    /* packet chunks: */
    0xd5, 0x48,
    0x06,
    0x01, 0x01, 0x01,
    0xff, 0xfc,
  };

  /* this reports 9, 10 (again!) and 11 */
  guint8 exp_fci2[] = {
    0x00, 0x09,                 /* base sequence number: 4 */
    0x00, 0x03,                 /* packet status count: 3 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x02,                       /* feedback packet count: 2 */
    /* packet chunks: */
    0xd9, 0x00,
    0x0a,
    0xff, 0xfb,
    0x06,
    0x00, 0x00,                 /* padding */
  };

  twcc_verify_packets_to_fci (h, packets0, exp_fci0);
  twcc_verify_packets_to_fci (h, packets1, exp_fci1);
  twcc_verify_packets_to_fci (h, packets2, exp_fci2);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_recv_packets_reordered_and_lost)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  /* *INDENT-OFF* */
  TWCCPacket packets[] = {
    { 1488, 557500000, FALSE},
    { 1494, 558500000, FALSE},
    { 1503, 555250000, FALSE},
    { 1504, 559500000, FALSE},
    { 1509, 595500000, TRUE},
  };
  /* *INDENT-ON* */

  /* this reports 1 to 4, then 5 to 9 missing, and then 10 */
  guint8 exp_fci[] = {
    0x05, 0xd0,                 /* base sequence number: 1488 */
    0x00, 0x16,                 /* packet status count: 22 */
    0x00, 0x00, 0x08,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0xd0, 0x01,                 /* 11 01 00 00 | 00 00 00 01 - packet 1488, then 5 missing, then 1494 */
    0x00, 0x08,                 /* 00 00 00 00 | 00 00 10 00 - run length of 8 missing packets, 1495 to 1502 */
    0xe4, 0x01,                 /* 11 10 01 00 | 00 00 00 01 - packets 1503, 1504 and 1509                 */

    0xb6, 0x04, 0xff, 0xf3, 0x11, 0x90,
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;


GST_START_TEST (test_twcc_recv_packets_reordered_within_report_interval)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  /* a reordered seqence, all within the same report */
  TWCCPacket packets[] = {
    {3, 250 * GST_USECOND, FALSE},
    {1, 500 * GST_USECOND, FALSE},
    {2, 750 * GST_USECOND, FALSE},
    {4, 1000 * GST_USECOND, TRUE},
  };

  TWCCPacket reorderd_packets[] = {
    {1, 500 * GST_USECOND, FALSE},
    {2, 750 * GST_USECOND, FALSE},
    {3, 250 * GST_USECOND, FALSE},
    {4, 1000 * GST_USECOND, TRUE},
  };

  /* we expect this to be handled gracefully */
  guint8 exp_fci[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x04,                 /* packet status count: 3 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    /* packet chunks: */
    0xd6, 0x40,                 /* 11 - Status Vector Chunk, 2 bit
                                   01 - Packet received, small delta
                                   01 - Packet received, small delta
                                   10 - Packet received, large or negative delta
                                   01 - Packet received, small delta
                                 */
    0x02,                       /* + 500us - abs:  500us */
    0x01,                       /* + 250us - abs:  750us */
    0xff, 0xfe,                 /* - 500us - abs:  250us */
    0x03,                       /* + 750us - abs: 1000us */
    0x00,                       /* padding */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, reorderd_packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_reordering_send_recv)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  GList *bufs = NULL;
  GstBuffer *buf;
  GstStructure *twcc_stats;

  g_object_set (h_recv->internal_session, "twcc-feedback-interval",
      50 * GST_MSECOND, NULL);

  /* enable twcc */
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);

  /* sender sends the buffers */
  for (guint i = 0; i < 12; i++) {
    fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h_send,
            generate_twcc_send_buffer (i, FALSE)));
    session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);
    /* get the buffer ready for the network */
    bufs = g_list_append (bufs, session_harness_pull_send_rtp (h_send));
  }

  /* reorder packet 10 to the 5th position */
  buf = g_list_nth_data (bufs, 10);
  bufs = g_list_remove (bufs, buf);
  bufs = g_list_insert (bufs, buf, 5);

  /* 1 - send packets 0,1,2,3,4,10(!) */
  for (guint i = 0; i < 6; i++) {
    buf = g_list_nth_data (bufs, i);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h_recv,
            buf));
  }
  buf = session_harness_produce_twcc (h_recv);
  session_harness_recv_rtcp (h_send, buf);
  twcc_stats = session_harness_get_twcc_stats (h_send);
  twcc_verify_stats (twcc_stats, 0, 0, 0, 0, 0.0f, 0);
  gst_structure_free (twcc_stats);

  /* 2 - send packets 5,6,7,8 */
  for (guint i = 6; i < 10; i++) {
    buf = g_list_nth_data (bufs, i);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h_recv,
            buf));
  }
  buf = session_harness_produce_twcc (h_recv);
  session_harness_recv_rtcp (h_send, buf);
  twcc_stats = session_harness_get_twcc_stats (h_send);
  twcc_verify_stats (twcc_stats, 0, 0, 0, 0, 0.0f, 0);
  gst_structure_free (twcc_stats);

  /* 3 - send packets 9,11 */
  for (guint i = 10; i < 12; i++) {
    buf = g_list_nth_data (bufs, i);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_recv_rtp (h_recv,
            buf));
  }
  buf = session_harness_produce_twcc (h_recv);
  session_harness_recv_rtcp (h_send, buf);
  twcc_stats = session_harness_get_twcc_stats (h_send);
  twcc_verify_stats (twcc_stats, 532800, 532800, 2, 2, 0.0f, 0);
  gst_structure_free (twcc_stats);

  /* now send enough buffers to get within our stats window */
  for (guint i = 12; i < 26; i++) {
    fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h_send,
            generate_twcc_send_buffer (i, FALSE)));
    session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);
    buf = session_harness_pull_send_rtp (h_send);
    session_harness_recv_rtp (h_recv, buf);
  }
  buf = session_harness_produce_twcc (h_recv);
  session_harness_recv_rtcp (h_send, buf);

  /* we get stats for the first 16 packets, noticing no loss
     even though packets were heavily reordered */
  twcc_stats = session_harness_get_twcc_stats (h_send);
  twcc_verify_stats (twcc_stats, 532800, 532800, 16, 16, 0.0f, 0);
  gst_structure_free (twcc_stats);

  g_list_free (bufs);
  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;


GST_START_TEST (test_twcc_recv_late_packet_fb_pkt_count_wrap)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  guint i;

  guint8 exp_fci0[] = {
    0x01, 0x00,                 /* base sequence number: 256 */
    0x00, 0x01,                 /* packet status count: 1 */
    0x00, 0x00, 0x01,           /* reference time: 1 */
    0x00,                       /* feedback packet count: 00 */
    /* packet chunks: */
    0x20, 0x01,                 /* 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 1 */
    0x00,                       /* 0 recv-delta */
    0x00,                       /* padding */
  };

  guint8 exp_fci1[] = {
    0x00, 0xff,                 /* base sequence number: 255 */
    0x00, 0x01,                 /* packet status count: 1 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* feedback packet count: 1 */
    /* packet chunks: */
    0x20, 0x01,                 /* 0 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 1 */
    0xff,                       /* 1 recv-delta */
    0x00,                       /* padding */
  };

  session_harness_set_twcc_recv_ext_id ((h), TEST_TWCC_EXT_ID);

  /* Push packets to get the feedback packet count wrap limit */
  for (i = 0; i < 255; i++) {
    GstClockTime ts = i * 250 * GST_USECOND;
    gst_test_clock_set_time (h->testclock, ts);
    fail_unless_equals_int (GST_FLOW_OK,
        session_harness_recv_rtp ((h),
            generate_twcc_recv_buffer (i, ts, TRUE)));
  }

  /* push pkt #256 to jump ahead and force the overflow */
  gst_test_clock_set_time (h->testclock, 256 * 250 * GST_USECOND);
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp ((h),
          generate_twcc_recv_buffer (256, 256 * 250 * GST_USECOND, TRUE)));

  /* pkt #255 is late and should be dropped */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp ((h),
          generate_twcc_recv_buffer (255, 255 * 250 * GST_USECOND, TRUE)));


  /* push pkt #257 to verify fci is correct */
  gst_test_clock_set_time (h->testclock, 257 * 250 * GST_USECOND);
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp ((h),
          generate_twcc_recv_buffer (257, 257 * 250 * GST_USECOND, TRUE)));

  /* ignore the twcc for the first 255 packets  */
  for (i = 0; i < 255; i++)
    gst_buffer_unref (session_harness_produce_twcc (h));

  /* we expect a fci for pkt #256 */
  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci0);
  gst_buffer_unref (buf);

  /* and one fci for pkt #257 */
  buf = session_harness_produce_twcc (h);
  twcc_verify_fci (buf, exp_fci1);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_recv_rtcp_reordered)
{
  SessionHarness *send_h = session_harness_new ();
  SessionHarness *recv_h = session_harness_new ();
  GstBuffer *buf[4];
  GstEvent *event;
  guint i;

  /* three frames, two packets each */
  TWCCPacket packets0[] = {
    {1, 1 * GST_SECOND, FALSE},
    {2, 2 * GST_SECOND, TRUE},
  };
  TWCCPacket packets1[] = {
    {3, 3 * GST_SECOND, FALSE},
    {4, 4 * GST_SECOND, TRUE},
  };
  TWCCPacket packets2[] = {
    {5, 5 * GST_SECOND, FALSE},
    {6, 6 * GST_SECOND, TRUE},
  };
  TWCCPacket packets3[] = {
    {7, 7 * GST_SECOND, FALSE},
    {8, 8 * GST_SECOND, TRUE},
  };

  twcc_push_packets (recv_h, packets0);
  twcc_push_packets (recv_h, packets1);
  twcc_push_packets (recv_h, packets2);
  twcc_push_packets (recv_h, packets3);

  buf[0] = session_harness_produce_twcc (recv_h);
  buf[1] = session_harness_produce_twcc (recv_h);
  buf[2] = session_harness_produce_twcc (recv_h);
  buf[3] = session_harness_produce_twcc (recv_h);

  /* reorder the twcc-feedback */
  session_harness_recv_rtcp (send_h, buf[0]);
  session_harness_recv_rtcp (send_h, buf[2]);
  session_harness_recv_rtcp (send_h, buf[1]);
  session_harness_recv_rtcp (send_h, buf[3]);

  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (send_h->send_rtp_h));

  event = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  twcc_verify_packets_to_event (packets0, event);

  event = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  twcc_verify_packets_to_event (packets2, event);

  event = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  twcc_verify_packets_to_event (packets1, event);

  event = gst_harness_pull_upstream_event (send_h->send_rtp_h);
  twcc_verify_packets_to_event (packets3, event);

  session_harness_free (send_h);
  session_harness_free (recv_h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_packet_event)
{
  SessionHarness *send_h = session_harness_new ();
  gboolean enabled_twcc_event = __i__;
  g_object_set (send_h->session, "enable-twcc-packet-event", enabled_twcc_event,
      NULL);
  SessionHarness *recv_h = session_harness_new ();
  GstBuffer *buf;
  GstEvent *event;
  guint i;

  TWCCPacket packets[] = {
    {1, 1 * GST_SECOND, FALSE},
    {2, 2 * GST_SECOND, TRUE},
  };

  twcc_push_packets (recv_h, packets);

  buf = session_harness_produce_twcc (recv_h);
  session_harness_recv_rtcp (send_h, buf);

  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (send_h->send_rtp_h));

  if (enabled_twcc_event) {
    event = gst_harness_try_pull_upstream_event (send_h->send_rtp_h);
    twcc_verify_packets_to_event (packets, event);
  } else {
    event = gst_harness_try_pull_upstream_event (send_h->send_rtp_h);
    fail_unless (event == NULL);
  }

  session_harness_free (send_h);
  session_harness_free (recv_h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_no_exthdr_in_buffer)
{
  SessionHarness *h = session_harness_new ();

  session_harness_set_twcc_recv_ext_id (h, TEST_TWCC_EXT_ID);

  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 1234)));
  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_send_and_recv)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  guint frame;
  const guint num_frames = 2;
  const guint num_slices = 15;

  /* enable twcc */
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);

  for (frame = 0; frame < num_frames; frame++) {
    GstBuffer *buf;
    guint slice;

    for (slice = 0; slice < num_slices; slice++) {
      GstFlowReturn res;
      guint seq = frame * num_slices + slice;

      /* from payloder to rtpbin */
      buf = generate_twcc_send_buffer (seq, slice == num_slices - 1);
      res = session_harness_send_rtp (h_send, buf);
      fail_unless_equals_int (GST_FLOW_OK, res);
      session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);

      /* get the buffer ready for the network */
      buf = session_harness_pull_send_rtp (h_send);

      /* buffer arrives at the receiver */
      res = session_harness_recv_rtp (h_recv, buf);
      fail_unless_equals_int (GST_FLOW_OK, res);
    }

    /* receiver sends a TWCC packet to the sender */
    buf = session_harness_produce_twcc (h_recv);

    /* sender receives the TWCC packet */
    session_harness_recv_rtcp (h_send, buf);

    if (frame > 0) {
      GstStructure *twcc_stats = session_harness_get_twcc_stats (h_send);
      twcc_verify_stats (twcc_stats, 532800, 532800, num_slices + 1,
          num_slices + 1, 0.0f, 0);
      gst_structure_free (twcc_stats);
    }
  }

  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;

GST_START_TEST (test_twcc_multiple_payloads_below_window)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  GstStructure *twcc_stats;

  GstBuffer *buffers[] = {
    generate_twcc_send_buffer_full (0, FALSE, 0xabc, 98),
    generate_twcc_send_buffer_full (0, FALSE, 0xdef, 111),
    generate_twcc_send_buffer_full (1, FALSE, 0xdef, 111),
    generate_twcc_send_buffer_full (2, FALSE, 0xdef, 111),
    generate_twcc_send_buffer_full (1, TRUE, 0xabc, 98),
  };

  /* enable twcc */
  session_harness_add_twcc_caps_for_pt (h_send, 98);
  session_harness_add_twcc_caps_for_pt (h_send, 111);

  twcc_send_recv_buffers (h_send, h_recv, buffers);
  twcc_stats = session_harness_get_twcc_stats (h_send);
  twcc_verify_stats (twcc_stats, 0, 0, 0, 0, 0.0f, 0);
  gst_structure_free (twcc_stats);

  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;

typedef struct
{
  GstClockTime interval;
  guint num_packets;
  GstClockTime ts_delta;
  guint num_feedback;
} TWCCFeedbackIntervalCtx;

static TWCCFeedbackIntervalCtx test_twcc_feedback_interval_ctx[] = {
  {50 * GST_MSECOND, 21, 10 * GST_MSECOND, 4},
  {50 * GST_MSECOND, 16, 7 * GST_MSECOND, 2},
  {50 * GST_MSECOND, 16, 66 * GST_MSECOND, 16},
  {50 * GST_MSECOND, 15, 33 * GST_MSECOND, 9},
};

GST_START_TEST (test_twcc_feedback_interval)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  TWCCFeedbackIntervalCtx *ctx = &test_twcc_feedback_interval_ctx[__i__];
  GstClockTime ts, next_feedback_time, last_twcc_time, inter_arrival_sum;
  GstClockTime expected_inter_arrival_sum;
  guint feedback_received = 0;

  session_harness_set_twcc_recv_ext_id (h, TEST_TWCC_EXT_ID);
  g_object_set (h->internal_session, "twcc-feedback-interval", ctx->interval,
      NULL);

  ts = gst_clock_get_time (GST_CLOCK_CAST (h->testclock));
  next_feedback_time = ts + ctx->interval;
  last_twcc_time = GST_CLOCK_TIME_NONE;
  inter_arrival_sum = 0;

  for (guint i = 0; i < ctx->num_packets; i++) {
    /* Advance to last TWCC interval before ts */
    while (next_feedback_time < ts) {
      session_harness_crank_clock (h);
      gst_test_clock_wait_for_next_pending_id (h->testclock, NULL);
      next_feedback_time += ctx->interval;
    }

    /* Advance time, if we haven't already gone past it */
    if (ts > gst_clock_get_time (GST_CLOCK_CAST (h->testclock)))
      gst_test_clock_set_time ((h->testclock), ts);

    /* Push recv RTP */
    fail_unless_equals_int (GST_FLOW_OK,
        session_harness_recv_rtp (h, generate_twcc_recv_buffer (i, ts, FALSE)));

    if (next_feedback_time <= ts + ctx->ts_delta) {
      GstClockTime now;

      /* We expect a feedback report */
      buf = session_harness_produce_twcc (h);
      gst_buffer_unref (buf);

      /* Time will have advanced to the feedback send time */
      now = gst_clock_get_time (GST_CLOCK_CAST (h->testclock));
      if (GST_CLOCK_TIME_IS_VALID (last_twcc_time))
        inter_arrival_sum += (now - last_twcc_time);
      last_twcc_time = now;
      feedback_received += 1;

      /* Compute next expected feedback time */
      next_feedback_time += ctx->interval;
    }

    ts += ctx->ts_delta;
  }

  /* Compute expected inter-arrival sum for feedback reports */
  if (ctx->ts_delta <= ctx->interval) {
    /* Easy case: delta between packets is less than the feedback interval.
     * In this case we expect the feedback reports to be continuous and
     * spaced at the specified interval
     */
    expected_inter_arrival_sum = (ctx->num_feedback - 1) * ctx->interval;
  } else {
    /* Inter-packet delta is more than the feedback interval.
     * In this case we expect gaps in the feedback stream (because we do
     * not send empty feedback reports) and thus the sum of deltas between
     * feedback reports must be equal to the next multiple of the feedback
     * interval after the time at which the last packet is sent
     */
    expected_inter_arrival_sum = ((ctx->num_feedback - 1) * ctx->ts_delta) /
        ctx->interval * ctx->interval;
  }

  /* Ensure we got the reports we expected, spaced correctly */
  g_assert_cmpint (feedback_received, ==, ctx->num_feedback);
  g_assert_cmpint (inter_arrival_sum, ==, expected_inter_arrival_sum);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_feedback_count_wrap)
{
  SessionHarness *h = session_harness_new ();
  guint i;
  GstBuffer *buf;
  GstEvent *event;
  GValueArray *packets_array;

  guint8 fci1[] = {
    0x05, 0xfd,                 /* base sequence number: 1533 */
    0x00, 0x00,                 /* packet status count: 0 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0xff,                       /* feedback packet count: 255 */
    0x00, 0x00,                 /* packet chunk: run-length, 0 */
    0x00,                       /* 0 recv-delta */
  };

  guint8 fci2[] = {
    0x05, 0xfe,                 /* base sequence number: 1534 */
    0x00, 0x00,                 /* packet status count: 0 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* feedback packet count: 1 */
    0x00, 0x00,                 /* packet chunk: run-length, 0 */
    0x00,                       /* 0 recv-delta */
  };

  buf = generate_twcc_feedback_rtcp (fci1, sizeof (fci1));
  session_harness_recv_rtcp (h, buf);

  buf = generate_twcc_feedback_rtcp (fci2, sizeof (fci2));
  session_harness_recv_rtcp (h, buf);

  /* two reconfigure events */
  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (h->send_rtp_h));


  for (i = 0; i < 2; i++) {
    event = gst_harness_pull_upstream_event (h->send_rtp_h);
    packets_array =
        g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
            (event), "packets"));

    /* we expect zero packets due to feedback packet count jump ahead */
    fail_unless_equals_int (packets_array->n_values, 0);
    gst_event_unref (event);
  }

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_feedback_old_seqnum)
{
  SessionHarness *h = session_harness_new ();
  guint i;
  GstBuffer *buf;
  GstEvent *event;
  GValueArray *packets_array;

  guint8 fci1[] = {
    0x05, 0xfd,                 /* base sequence number: 1533 */
    0x00, 0x00,                 /* packet status count: 0 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 255 */
    0x00, 0x00,                 /* packet chunk: run-length, 0 */
    0x00,                       /* 0 recv-delta */
  };

  guint8 fci2[] = {
    0x05, 0xdc,                 /* base sequence number: 1500 */
    0x00, 0x00,                 /* packet status count: 0 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* feedback packet count: 1 */
    0x00, 0x00,                 /* packet chunk: run-length, 0 */
    0x00,                       /* 0 recv-delta */
  };

  buf = generate_twcc_feedback_rtcp (fci1, sizeof (fci1));
  session_harness_recv_rtcp (h, buf);

  buf = generate_twcc_feedback_rtcp (fci2, sizeof (fci2));
  session_harness_recv_rtcp (h, buf);

  /* two reconfigure events */
  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (h->send_rtp_h));

  for (i = 0; i < 2; i++) {
    event = gst_harness_pull_upstream_event (h->send_rtp_h);
    packets_array =
        g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
            (event), "packets"));

    /* we expect zero packets due to old sequence number */
    fail_unless_equals_int (packets_array->n_values, 0);
    gst_event_unref (event);
  }

  session_harness_free (h);
}

GST_END_TEST;

static guint
construct_initial_state_for_rtx (SessionHarness * h_send,
    SessionHarness * h_recv)
{
  guint i;
  guint window_size_ms = 300;
  guint num_buffers = window_size_ms / TEST_BUF_MS + 1;

  /* send and recv enough packets to be over the stats window */
  for (i = 0; i < num_buffers; i++) {
    GstFlowReturn ret;
    GstBuffer *buf;
    gboolean is_last = (i == num_buffers - 1);

    buf = generate_twcc_send_buffer (i, is_last);
    ret = session_harness_send_rtp (h_send, buf);
    fail_unless_equals_int (ret, GST_FLOW_OK);
    session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);

    buf = session_harness_pull_send_rtp (h_send);
    ret = session_harness_recv_rtp (h_recv, buf);
    fail_unless_equals_int (ret, GST_FLOW_OK);
    session_harness_advance_and_crank (h_recv, TEST_BUF_DURATION);
  }

  /* produce a twcc feedback to process those packets */
  session_harness_recv_rtcp (h_send, session_harness_produce_twcc (h_recv));

  return i;
}

static gdouble
get_recovery_pct (SessionHarness * h)
{
  gdouble stats_recovery_pct;
  GstStructure *twcc_stats;

  twcc_stats = session_harness_get_twcc_stats_full (h,
      300 * GST_MSECOND, 100 * GST_MSECOND);

  fail_unless (gst_structure_get (twcc_stats,
          "recovery-pct", G_TYPE_DOUBLE, &stats_recovery_pct, NULL));

  gst_structure_free (twcc_stats);
  return stats_recovery_pct;
}

static void
fail_unless_twcc_stats_recovery (SessionHarness * h, gdouble recovery_pct)
{
  fail_unless_equals_float (recovery_pct, get_recovery_pct (h));
}

static void
send_recv_buffer (SessionHarness * h_send, SessionHarness * h_recv,
    GstBuffer * buf, gboolean recv_buf)
{
  GstFlowReturn ret;

  ret = session_harness_send_rtp (h_send, buf);
  fail_unless_equals_int64 (ret, GST_FLOW_OK);

  session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);

  if (recv_buf) {
    ret = session_harness_recv_rtp (h_recv,
        session_harness_pull_send_rtp (h_send));
    fail_unless_equals_int64 (ret, GST_FLOW_OK);
    session_harness_advance_and_crank (h_recv, TEST_BUF_DURATION);
  } else {
    /* discard that buffer from the sender */
    gst_buffer_unref (session_harness_pull_send_rtp (h_send));
  }

}

static void
test_twcc_stats_rtx_recovery (gboolean rtx_arrive, gdouble recovery_pct)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  guint i, next_seqnum;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_RTX_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  next_seqnum = construct_initial_state_for_rtx (h_send, h_recv);

  for (i = 0; i < 3; i++) {
    GstBuffer *buf;
    GstBuffer *rtx_buf;

    buf = generate_twcc_send_buffer (next_seqnum++, FALSE);
    rtx_buf = generate_rtx_buffer (i, buf);

    /* we send a buffer but receiver doesn't get it */
    send_recv_buffer (h_send, h_recv, buf, FALSE);
    send_recv_buffer (h_send, h_recv, rtx_buf, rtx_arrive);
  }

  /* push a last buffer with the marker bit to trigger the report */
  send_recv_buffer (h_send, h_recv,
      generate_twcc_send_buffer (next_seqnum++, TRUE), TRUE);

  fail_unless_equals_int64 (GST_FLOW_OK,
      session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)));

  fail_unless_twcc_stats_recovery (h_send, recovery_pct);

  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_START_TEST (test_twcc_stats_rtx_recover_lost)
{
  test_twcc_stats_rtx_recovery (TRUE, 100.0);
}

GST_END_TEST;

static GstBuffer *
create_twcc_rtcp_from_fci (const guint8 * fci, guint fci_len,
    guint32 sender_ssrc, guint32 media_ssrc)
{
  GstBuffer *buf = generate_twcc_feedback_rtcp (fci, fci_len);
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;

  fail_unless (gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  gst_rtcp_packet_fb_set_sender_ssrc (&packet, sender_ssrc);
  gst_rtcp_packet_fb_set_media_ssrc (&packet, media_ssrc);

  gst_rtcp_buffer_unmap (&rtcp);
  return buf;
}

GST_START_TEST (test_twcc_parse_fci_robustness)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  guint next_seqnum;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  /* Build up initial state: send packets 0..N so the sender has
     seqnums to match when it receives TWCC feedback */
  next_seqnum = construct_initial_state_for_rtx (h_send, h_recv);

  /* --- Test 1: FCI too short (4 bytes, less than the 8-byte header) --- */
  {
    guint8 fci[] = { 0x00, 0x00, 0x00, 0x04 };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 2: packet_count claiming 100 packets, but only 1 chunk --- */
  {
    guint8 fci[] = {
      0x00, 0x00,               /* base_seqnum: 0 */
      0x00, 0x64,               /* packet_count: 100 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x00,                     /* fb_pkt_count: 0 */
      0x20, 0x01,               /* 1 run-length chunk: status=1, length=1 */
      0x01,                     /* 1 small delta */
    };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 3: packet_count = 0 --- */
  {
    guint8 fci[] = {
      0x00, 0x00,               /* base_seqnum: 0 */
      0x00, 0x00,               /* packet_count: 0 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x00,                     /* fb_pkt_count: 0 */
      0x20, 0x01,               /* a chunk (shouldn't be parsed) */
    };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 4: Huge run-length chunk --- */
  {
    guint8 fci[] = {
      0x00, 0x00,               /* base_seqnum: 0 */
      0xFF, 0xFF,               /* packet_count: 65535 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x00,                     /* fb_pkt_count: 0 */
      0x1F, 0xFF,               /* run-length: status=0 (NOT_RECV), length=8191 */
    };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 5: Status vector with all status=3 (NO_DELTA) --- */
  {
    guint8 fci[] = {
      0x00, 0x00,               /* base_seqnum: 0 */
      0x00, 0x07,               /* packet_count: 7 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x00,                     /* fb_pkt_count: 0 */
      0xFF, 0xFE,               /* status vector: 2-bit symbols, all 11 (status=3) */
    };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 6: Same base_seqnum range fed twice (overlapping feedback) --- */
  {
    guint8 fci[] = {
      0x00, 0x00,               /* base_seqnum: 0 */
      0x00, 0x04,               /* packet_count: 4 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x00,                     /* fb_pkt_count: 0 */
      0x20, 0x04,               /* run-length: status=1, length=4 */
      0x01, 0x01, 0x01, 0x01,   /* 4 small deltas */
    };
    /* Feed the same feedback twice */
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 7: base_seqnum referencing seqnums far in the future --- */
  {
    guint8 fci[] = {
      0xFF, 0x00,               /* base_seqnum: 65280 (never sent) */
      0x00, 0x04,               /* packet_count: 4 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x00,                     /* fb_pkt_count: 0 */
      0x20, 0x04,               /* run-length: status=1, length=4 */
      0x01, 0x01, 0x01, 0x01,   /* 4 small deltas */
    };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 8: fb_pkt_count going backwards --- */
  {
    guint8 fci_first[] = {
      0x00, 0x00,               /* base_seqnum: 0 */
      0x00, 0x02,               /* packet_count: 2 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x05,                     /* fb_pkt_count: 5 */
      0x20, 0x02,               /* run-length: status=1, length=2 */
      0x01, 0x01,               /* 2 small deltas */
    };
    guint8 fci_backwards[] = {
      0x00, 0x02,               /* base_seqnum: 2 */
      0x00, 0x02,               /* packet_count: 2 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x02,                     /* fb_pkt_count: 2 (< 5, going backwards!) */
      0x20, 0x02,               /* run-length: status=1, length=2 */
      0x01, 0x01,               /* 2 small deltas */
    };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci_first, sizeof (fci_first), 1, 0xDEAD));
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci_backwards, sizeof (fci_backwards),
            1, 0xDEAD));
  }

  /* --- Test 9: Just the 8-byte header, no chunks at all --- */
  {
    guint8 fci[] = {
      0x00, 0x00,               /* base_seqnum: 0 */
      0x00, 0x04,               /* packet_count: 4 */
      0x00, 0x00, 0x00,         /* reference_time: 0 */
      0x00,                     /* fb_pkt_count: 0 */
      /* NO chunks, NO deltas */
    };
    session_harness_recv_rtcp (h_send,
        create_twcc_rtcp_from_fci (fci, sizeof (fci), 1, 0xDEAD));
  }

  /* --- Test 10: Random garbage (fuzz) --- */
  {
    guint8 fci[64];
    GRand *rng = g_rand_new_with_seed (42);
    for (guint run = 0; run < 100; run++) {
      guint len = g_rand_int_range (rng, 8, sizeof (fci));
      /* keep a valid-looking packet_count to actually exercise the parser */
      guint16 base_seq = g_rand_int_range (rng, 0, next_seqnum);
      guint16 pkt_count = g_rand_int_range (rng, 1, 20);
      fci[0] = base_seq >> 8;
      fci[1] = base_seq & 0xFF;
      fci[2] = pkt_count >> 8;
      fci[3] = pkt_count & 0xFF;
      for (guint j = 4; j < len; j++)
        fci[j] = g_rand_int_range (rng, 0, 256);

      session_harness_recv_rtcp (h_send,
          create_twcc_rtcp_from_fci (fci, len, 1, 0xDEAD));
    }
    g_rand_free (rng);
  }

  /* --- Test 11: Feed valid TWCC then get stats (exercise the
     full feedback → stats → prune pipeline after all the malformed input) --- */
  {
    GstBuffer *buf;
    for (guint i = 0; i < 20; i++) {
      buf = generate_twcc_send_buffer (next_seqnum++, i == 19);
      send_recv_buffer (h_send, h_recv, buf, TRUE);
    }
    session_harness_recv_rtcp (h_send, session_harness_produce_twcc (h_recv));
    GstStructure *stats = session_harness_get_twcc_stats (h_send);
    fail_unless (stats != NULL);
    gst_structure_free (stats);
  }

  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;

GST_START_TEST (test_twcc_stats_no_rtx_no_recover)
{
  test_twcc_stats_rtx_recovery (FALSE, 0.0);
}

GST_END_TEST;

GST_START_TEST (test_twcc_stats_long_rtx_recover)
{
  gint loss_pct = 50;
  guint nframes = 100;
  guint nframes_to_skip = 10;
  guint pkt_in_frame = 10;

  GRand *rnd = g_rand_new_with_seed (101);

  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  guint next_seqnum;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_RTX_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  next_seqnum = construct_initial_state_for_rtx (h_send, h_recv);

  for (guint nframe = 0; nframe < nframes; nframe++) {
    for (guint i = 0; i < pkt_in_frame; i++) {
      GstBuffer *buf;
      GstBuffer *rtx_buf;

      const gboolean lost = g_rand_int_range (rnd, 0, 100) < loss_pct;
      buf = generate_twcc_send_buffer (next_seqnum++, FALSE);
      rtx_buf = generate_rtx_buffer (i, buf);
      send_recv_buffer (h_send, h_recv, buf, !lost);
      if (lost) {
        // const gboolean rtx_lost = g_rand_int_range (rnd, 0, 100) < loss_pct;
        const gboolean rtx_lost = FALSE;

        /* we send a buffer but receiver doesn't get it */
        send_recv_buffer (h_send, h_recv, rtx_buf, !rtx_lost);
      } else {
        gst_buffer_unref (rtx_buf);
      }
    }
    /* push a last buffer with the marker bit to trigger the report */
    send_recv_buffer (h_send, h_recv,
        generate_twcc_send_buffer (next_seqnum++, TRUE), TRUE);

    fail_unless_equals_int64 (GST_FLOW_OK,
        session_harness_recv_rtcp (h_send,
            session_harness_produce_twcc (h_recv)));

    if (nframe > nframes_to_skip) {
      const gdouble recovery_stats = get_recovery_pct (h_send);
      fail_if (recovery_stats != 100. && recovery_stats != -1.);
    } else {
      const gdouble recovery_stats = get_recovery_pct (h_send);
      GST_ERROR ("Frame %d: recovery stats: %f", nframe, recovery_stats);
    }
  }

  g_rand_free (rnd);
  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;


/* When TWCC feedback on RTX arrives before the original packet, TWCC
 * should not consider the original packet lost and recovered.
 */
GST_START_TEST (test_twcc_stats_rtx_recover_not_lost_stuff)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  GstStructure *twcc_stats;
  guint next_seqnum;
  gdouble recovery_stats;
  const gsize nbuffs = 10;
  GPtrArray *bufs = g_ptr_array_sized_new (0);

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_RTX_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  next_seqnum = construct_initial_state_for_rtx (h_send, h_recv);

  for (guint i = 0; i < nbuffs; i++) {
    GstBuffer *buf;
    GstBuffer *rtx_buf;

    /* Push packet through sender's rtpsession, but not deliver it yet */
    buf = generate_twcc_send_buffer (next_seqnum++, FALSE);
    fail_unless_equals_int (GST_FLOW_OK, session_harness_send_rtp (h_send,
            buf));
    g_ptr_array_add (bufs, session_harness_pull_send_rtp (h_send));

    /* Push rtx through the sender and receiver */
    rtx_buf = generate_rtx_buffer (i, buf);
    send_recv_buffer (h_send, h_recv, rtx_buf, TRUE);
  }
  /* push the last buffer with the marker bit to trigger the report */
  send_recv_buffer (h_send, h_recv,
      generate_twcc_send_buffer (next_seqnum++, TRUE), TRUE);
  fail_unless_equals_int64 (GST_FLOW_OK, session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)));
  for (guint i = 0; i < bufs->len; i++) {
    GstBuffer *buf = (GstBuffer *) g_ptr_array_index (bufs, i);
    fail_unless_equals_int64 (session_harness_recv_rtp (h_recv, buf),
        GST_FLOW_OK);
    session_harness_advance_and_crank (h_recv, TEST_BUF_DURATION);
  }
  /* push the last buffer with the marker bit to trigger the report */
  send_recv_buffer (h_send, h_recv,
      generate_twcc_send_buffer (next_seqnum++, TRUE), TRUE);

  fail_unless_equals_int64 (GST_FLOW_OK, session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)));

  twcc_stats = session_harness_get_twcc_stats_full (h_send,
      (nbuffs - 1) * TEST_BUF_DURATION, TEST_BUF_DURATION * 2);

  fail_unless (gst_structure_get (twcc_stats,
          "recovery-pct", G_TYPE_DOUBLE, &recovery_stats, NULL));
  fail_if (recovery_stats != 0. && recovery_stats != -1.);

  twcc_verify_stats (twcc_stats, 1129244, 1129244, nbuffs * 2, nbuffs * 2, 0.f,
      0);
  gst_structure_free (twcc_stats);

  g_ptr_array_free (bufs, TRUE);
  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;

GST_START_TEST (test_twcc_stats_block_fec_recover)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  guint i, next_seqnum;
  const guint window_size_ms = 400;
  const guint num_buffers = window_size_ms / TEST_BUF_MS + 1;

  guint16 fec_seqnum = 6666;
  gsize fec_num = 0;
  const guint32 fec_ssrc = 0x12345678;
  const guint8 fec_payload_type = 127;
  const gsize block_len = 7;
  const gsize block_fecs = 2;
  guint16 *protects_seqnums = g_malloc0 (sizeof (guint16) * block_len);
  guint32 *protects_timestamps = g_malloc0 (sizeof (guint32) * block_len);
  gsize protects_seqnums_i = 0;


  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_add_twcc_caps_for_pt (h_send, fec_payload_type);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  /* send and recv enough packets to be over the stats window */
  for (next_seqnum = 0; next_seqnum < num_buffers; next_seqnum++) {
    GstFlowReturn ret;
    GstBuffer *buf;
    const gboolean is_last = (next_seqnum == num_buffers - 1);

    buf = generate_twcc_send_buffer (next_seqnum, FALSE);
    ret = session_harness_send_rtp (h_send, buf);
    fail_unless_equals_int (ret, GST_FLOW_OK);
    session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);

    buf = session_harness_pull_send_rtp (h_send);
    // Lose first data packets in the block up to number of fec packets.
    if (is_last
        || next_seqnum % block_len == 0
        || next_seqnum % block_len > block_fecs) {
      ret = session_harness_recv_rtp (h_recv, buf);
      fail_unless_equals_int (ret, GST_FLOW_OK);
    } else {
      gst_buffer_unref (buf);
    }
    if (next_seqnum % block_len == (block_fecs + 1)) {
      session_harness_advance_and_crank (h_recv,
          block_fecs * TEST_BUF_DURATION);
    } else if (next_seqnum % block_len > (block_fecs + 1)) {
      session_harness_advance_and_crank (h_recv, TEST_BUF_DURATION);
    }

    protects_seqnums[protects_seqnums_i] = next_seqnum;
    protects_timestamps[protects_seqnums_i] =
        next_seqnum * TEST_RTP_TS_DURATION;
    protects_seqnums_i += 1;
    if (protects_seqnums_i >= block_len) {
      protects_seqnums_i = 0;
    }
    // Generate FEC packets for the block
    if (next_seqnum % block_len == (block_len - 1)) {
      for (i = 0; i < block_fecs; i++) {
        const gboolean is_fec_last = is_last && (i == block_fecs - 1);
        buf = generate_test_buffer_full (fec_num * TEST_BUF_DURATION,
            fec_seqnum, fec_num * TEST_RTP_TS_DURATION, fec_ssrc, is_fec_last,
            fec_payload_type, 0, 0, i, block_fecs, TEST_BUF_SSRC,
            protects_seqnums, protects_timestamps, block_len);
        send_recv_buffer (h_send, h_recv, buf, TRUE);

        fec_num++;
        fec_seqnum++;
      }
    }

  }

  /* produce a twcc feedback to process those packets */
  session_harness_recv_rtcp (h_send, session_harness_produce_twcc (h_recv));

  fail_unless_twcc_stats_recovery (h_send, 100.);

  session_harness_free (h_send);
  session_harness_free (h_recv);
  g_free (protects_seqnums);
  g_free (protects_timestamps);
}

GST_END_TEST;

GST_START_TEST (test_twcc_stats_dod)
{
  const guint window_size_ms = 400;
  /* Due to the fact that TWCC stats are calculated with the delay of 100ms
   * (which more or less reflects reality) */
  const guint num_buffers = window_size_ms / TEST_BUF_MS + 1;
  const guint bitrate = TEST_BUF_BPS;
  const GstClockTimeDiff dod = GST_USECOND * 500;
  GstClockTimeDiff clock_drift = 0;
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  GstStructure *twcc_stats;
  guint i, next_seqnum;
  next_seqnum = 0;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_RTX_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  for (i = 0; i < num_buffers; i++) {
    GstBuffer *buf;
    GstFlowReturn ret;

    const guint seqnum = next_seqnum++;
    buf =
        generate_test_buffer_full (seqnum * TEST_BUF_DURATION, seqnum,
        seqnum * TEST_RTP_TS_DURATION, TEST_BUF_SSRC, FALSE, TEST_BUF_PT, 0, 0,
        -1, -1, 0, NULL, NULL, 0);


    ret = session_harness_send_rtp (h_send, buf);
    fail_unless_equals_int64 (ret, GST_FLOW_OK);

    session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);

    GstBuffer *to_transmit = session_harness_pull_send_rtp (h_send);
    GST_BUFFER_PTS (to_transmit) += clock_drift;
    GST_BUFFER_DTS (to_transmit) += clock_drift;
    GST_ERROR ("Receive DTS %" GST_TIME_FORMAT,
        GST_TIME_ARGS (GST_BUFFER_DTS (to_transmit)));
    ret = session_harness_recv_rtp (h_recv, to_transmit);
    fail_unless_equals_int64 (ret, GST_FLOW_OK);
    session_harness_advance_and_crank (h_recv, TEST_BUF_DURATION + clock_drift);
    clock_drift += dod;
  }

  /* push a last buffer with the marker bit to trigger the report */
  send_recv_buffer (h_send, h_recv, generate_twcc_send_buffer (next_seqnum++,
          TRUE), TRUE);
  fail_unless_equals_int64 (GST_FLOW_OK, session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)));

  twcc_stats = session_harness_get_twcc_stats (h_send);
  GST_ERROR ("We've got stats: %" GST_PTR_FORMAT, twcc_stats);
  twcc_verify_stats (twcc_stats, bitrate, 519804, 12, 12, 0.0f, dod);
  gst_structure_free (twcc_stats);

  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;

GST_START_TEST (test_twcc_feedback_max_sent_packets)
{
  /* test is very intense for valgrind  or debug build */
  if (RUNNING_ON_VALGRIND || g_getenv ("EXECUTING_UNDER_DEBUG_BUILD"))
    return;

  SessionHarness *h = session_harness_new ();
  GstStructure *twcc_stats;
  guint i;

  guint8 fci[] = {
    (BASE_SEQNUM & 0xFF00) >> 8, BASE_SEQNUM & 0x00FF,  /* base sequence number */
    0xff, 0xff,                 /* packet status count: 65535 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0x1f, 0xff,                 /* (9x) run-length with max length as not recv: 0 0 0 1 1 1 1 1 | 1 1 1 1 1 1 1 1 */
    0x1f, 0xff,
    0x1f, 0xff,
    0x1f, 0xff,
    0x1f, 0xff,
    0x1f, 0xff,
    0x1f, 0xff,
    0x1f, 0xff,
    0x1f, 0xff,
  };

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);

  /* send over 65536 packets */
  for (i = 0; i < 65536 + 65535; i++) {
    session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  /* receive the feedback message and verify the packets in our window */
  session_harness_recv_rtcp (h,
      generate_twcc_feedback_rtcp (fci, sizeof (fci)));
  twcc_stats = session_harness_get_twcc_stats_full (h,
      1000 * GST_MSECOND, 40 * GST_MSECOND);
  twcc_verify_stats (twcc_stats, 532800, 0, 51, 0, 100.0f, 0);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_feedback_wraparound)
{
  SessionHarness *h = session_harness_new ();
  GstStructure *twcc_stats;
  guint i;

  const gsize n_zero = (1 << 16) - BASE_SEQNUM;
  const gsize nbuffs = n_zero * 2;
  const gsize test_window = nbuffs * 3 / 4;
  fail_unless_equals_int64 (nbuffs, 512);

  guint8 fci[] = {
    (BASE_SEQNUM & 0xFF00) >> 8, BASE_SEQNUM & 0x00FF,  /* base sequence number */
    (nbuffs & 0xFF00) >> 8, nbuffs & 0x00FF,    /* packet status count */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    0x02, 0x00,                 /* 512 lost packets */
  };

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);

  /* send so many packets to overwrap in the middle of the array */
  /*  BASE                0               nbuffs */
  /*    ^-------------(1 << 16)-------------^    */
  /*           =======================           */
  /*                 window = n / 2              */
  for (i = 0; i < nbuffs; i++) {
    session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  const GstClockTime window_span = test_window * TEST_BUF_DURATION;
  const GstClockTime window_offset = 0;

  /* receive the feedback message and verify the packets in our window */
  session_harness_recv_rtcp (h,
      generate_twcc_feedback_rtcp (fci, sizeof (fci)));
  twcc_stats = session_harness_get_twcc_stats_full (h,
      window_span, window_offset);

  twcc_verify_stats (twcc_stats, 532800, 0, test_window + 1, 0, 100.0f, 0);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
}

GST_END_TEST;

GArray *
cook_fci (const guint16 base_seqnum, const guint8 counter,
    const gsize len, gboolean received)
{
  guint16 run_len_chunk = len;
  run_len_chunk |= received ? 0x6000 : 0x0000;
  guint8 fci[] = {
    (base_seqnum & 0xFF00) >> 8, base_seqnum & 0x00FF,  /* base sequence number */
    (len & 0xFF00) >> 8, len & 0x00FF,  /* packet status count */
    0x00, 0x00, counter,        /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */
    (run_len_chunk & 0xFF00) >> 8, run_len_chunk & 0x00FF,      /* 512 lost packets */
  };
  GArray *res = g_array_new (FALSE, FALSE, 10);
  g_array_append_val (res, fci);
  return res;
}

GST_START_TEST (test_twcc_reordered_feedback)
{
  SessionHarness *h = session_harness_new ();
  GstStructure *twcc_stats;
  guint i;

  /* Sending 40 packets, receiving feedback on first 8, then 16-23th and 32-40 were lost,
     then receiving feedback that 8-15, 16-23 and 24-40 were received. */
  const gsize nbuffs = 40;

  GArray *fci[] = {
    cook_fci (BASE_SEQNUM, 0, 8, TRUE), /* received 0 7 */
    cook_fci (BASE_SEQNUM + 16, 2, 8, FALSE),   /* lost 16 23 */
    cook_fci (BASE_SEQNUM + 32, 4, 8, FALSE),   /* lost 32 39 */
    cook_fci (BASE_SEQNUM + 8, 1, 8, TRUE),     /* received 8 15 */
    cook_fci (BASE_SEQNUM + 16, 2, 8, TRUE),    /* received 16 23 */
    cook_fci (BASE_SEQNUM + 24, 3, 16, TRUE)    /* received 24 39 */
  };

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);

  for (i = 0; i < nbuffs; i++) {
    session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  /* receive the feedback message and verify the packets in our window */
  for (i = 0; i < G_N_ELEMENTS (fci); i++) {
    session_harness_recv_rtcp (h,
        generate_twcc_feedback_rtcp ((guint8 *) fci[i]->data,
            g_array_get_element_size (fci[i]) * fci[i]->len));
  }
  twcc_stats = session_harness_get_twcc_stats_full (h,
      nbuffs * TEST_BUF_DURATION, 0);

  /* Reception timestamp delta is not transmitted in this test, so TWCC statistics
   * assumes remote duration to be equal the local duration, then bitrates become
   * equal.
   */
  twcc_verify_stats (twcc_stats, TEST_BUF_BPS, TEST_BUF_BPS, nbuffs, nbuffs,
      0.f, 0);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
  for (i = 0; i < G_N_ELEMENTS (fci); i++) {
    g_array_free (fci[i], TRUE);
  }
}

GST_END_TEST;

GST_START_TEST (test_twcc_non_twcc_pkts_does_not_mark_loss)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  GstStructure *twcc_stats;

  /* *INDENT-OFF* */
  GstBuffer *buffers[] = {
    generate_twcc_send_buffer_full (0, FALSE, 0xabc, 98),
    generate_twcc_send_buffer_full (0, FALSE, 0xabc, 99),
    generate_twcc_send_buffer_full (1, FALSE, 0xabc, 99),
    generate_twcc_send_buffer_full (1, TRUE,  0xabc, 98),
    generate_twcc_send_buffer_full (2, TRUE,  0xabc, 99),
  };
  /* *INDENT-ON* */

  session_harness_add_twcc_caps_for_pt (h_send, 99);

  twcc_send_recv_buffers (h_send, h_recv, buffers);
  twcc_stats = session_harness_get_twcc_stats (h_send);
  twcc_verify_stats (twcc_stats, 0, 0, 0, 0, 0.0f, 0);
  gst_structure_free (twcc_stats);

  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;

GST_START_TEST (test_twcc_non_twcc_pt_no_twcc_seqnum)
{
  SessionHarness *h;
  GstBuffer *buf;

  h = session_harness_new ();
  session_harness_add_twcc_caps_for_pt (h, 99);

  /* push a buffer with a pt marked for twcc */
  buf = generate_twcc_send_buffer_full (0, FALSE, 0xabc, 99);
  fail_unless_equals_int64 (session_harness_send_rtp (h, buf), GST_FLOW_OK);

  /* expect the twcc-seqnum to be written */
  buf = session_harness_pull_send_rtp (h);
  fail_unless (read_twcc_seqnum (buf, TEST_TWCC_EXT_ID) == BASE_SEQNUM);
  gst_buffer_unref (buf);

  /* push a buffer with a different pt */
  buf = generate_twcc_send_buffer_full (0, FALSE, 0xabc, 98);
  fail_unless_equals_int64 (session_harness_send_rtp (h, buf), GST_FLOW_OK);

  /* expect no twcc-seqnum  */
  buf = session_harness_pull_send_rtp (h);
  fail_unless (read_twcc_seqnum (buf, TEST_TWCC_EXT_ID) == -1);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_overwrites_exthdr_seqnum_if_present)
{
  SessionHarness *h;
  GstBuffer *buf;

  h = session_harness_new ();
  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);

  /* sending the ext-id in generate_test_buffer_full() will add the one-byte
     header extension  */
  buf =
      generate_test_buffer_full (0, 0, 0, 0xabc, FALSE, TEST_BUF_PT,
      TEST_TWCC_EXT_ID, 255, -1, -1, 0, NULL, NULL, 0);
  fail_unless_equals_int64 (session_harness_send_rtp (h, buf), GST_FLOW_OK);

  buf = session_harness_pull_send_rtp (h);
  fail_unless (read_twcc_seqnum (buf, TEST_TWCC_EXT_ID) != 255);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_run_length_max)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    /* *INDENT-OFF* */
    {    0, 1000 * GST_USECOND, FALSE },
    { 8205, 2000 * GST_USECOND,  TRUE },
    /* *INDENT-ON* */
  };

  guint8 exp_fci[] = {
    0x00, 0x00,                 /* base sequence number: 0 */
    0x20, 0x0e,                 /* packet status count: 8206 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */

    0xa0, 0x00,                 /* 1bit status for #0 received:                               1 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 0 */
    0x1f, 0xff,                 /* run-length with max length is reported as not received:    0 0 0 1 1 1 1 1 | 1 1 1 1 1 1 1 1 */
    0xa0, 0x00,                 /* 1bit status for #8205 received:                            1 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 0 */

    0x04,                       /* recv delta: +0:00:00.001000000 */
    0x04,                       /* recv delta: +0:00:00.001000000 */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_run_length_min)
{
  SessionHarness *h0 = session_harness_new ();
  SessionHarness *h1 = session_harness_new ();

  TWCCPacket packets[] = {
    /* *INDENT-OFF* */
    {  0, 1000 * GST_USECOND, FALSE },
    { 29, 2000 * GST_USECOND,  TRUE },
    /* *INDENT-ON* */
  };

  guint8 exp_fci[] = {
    0x00, 0x00,                 /* base sequence number: 0 */
    0x00, 0x1e,                 /* packet status count: 30 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* feedback packet count: 0 */

    0xa0, 0x00,                 /* 1bit status for #0 received:                      1 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 0 */
    0x00, 0x0f,                 /* run-length with length of 15, all not received:   0 0 0 0 0 0 0 0 | 0 0 0 0 1 1 1 1 */
    0xa0, 0x00,                 /* 1bit status for #29 received:                     1 0 1 0 0 0 0 0 | 0 0 0 0 0 0 0 0 */

    0x04,                       /* recv delta: +0:00:00.001000000 */
    0x04,                       /* recv delta: +0:00:00.001000000 */
  };

  twcc_verify_packets_to_fci (h0, packets, exp_fci);
  twcc_verify_packets_to_packets (h1, h1, packets, packets);

  session_harness_free (h0);
  session_harness_free (h1);
}

GST_END_TEST;

GST_START_TEST (test_twcc_reference_time_wrap)
{
  SessionHarness *h = session_harness_new ();
  guint i, j;
  GstBuffer *buf;
  GstEvent *event;
  GValueArray *packets_array;

  /* This fci packet is used as a template for generating fci packets in the
   * test. In these packets only the reference time is patched, which means we
   * get a completely unrealistic sequence of packets all claiming to report the
   * status of packets with sequence number 1 and 2. This is fine in this test
   * since we're only concerned with changes to the reference timestamp and want
   * to get rid of other noise. */
  guint8 fci[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x02,                 /* packet status count: 2 */
    0xcc, 0xcc, 0xcc,           /* reference time (will be replaced in each packet sent) */
    0x00,                       /* feedback packet count: 0 */
    0x40, 0x02,                 /* run-length with large delta for 2 packets: 0 1 0 0 0 0 0 0 | 0 0 0 0 0 0 1 0 */
    /* recv deltas: */
    0x0f, 0xa0,                 /* large delta: +0:00:01.000000000 */
    0xe0, 0xc0,                 /* large delta: -0:00:02.000000000 */
    /* padding */
    0x00, 0x00
  };

  guint8 fci_base_times[][3] = {
    {0x7f, 0xff, 0xfe},         /* 0x7ffffe <=> +149:07:50.784 */
    /* increase over signed wrap */
    {0x80, 0x00, 0x03},         /* 0x800003 <=> +149:07:51.104 */
    /* decrease over signed wrap */
    {0x7f, 0xff, 0xf7},         /* 0x7ffff7 <=> +149:07:50.336 */
    /* increase over signed wrap again */
    {0xff, 0xff, 0xf1},         /* 0xfffff1 <=> +298:15:40.864 */
    /* increase over unsigned wrap */
    {0x00, 0x00, 0x05},         /* 0x000005 (+0x1000000) <=> +298:15:42.144 */
    /* decrease over unsigned wrap */
    {0xff, 0xff, 0xfe},         /* 0xfffffe <=> +298:15:41.696 */
    /* increase over unsigned wrap again */
    {0x55, 0x55, 0x55},         /* 0x555555 (+0x1000000) <=> +397:40:55.744 */
    /* increase over signed wrap again */
    {0xaa, 0xaa, 0xaa},         /* 0xaaaaaa (+0x1000000) <=> +497:06:09.664 */
    /* increase over unsigned wrap again */
    {0x00, 0x00, 0x42},         /* 0x000042 (+0x1000000) <=> +597:31:27.872 */
  };

  GstClockTime exp_ts[] = {
    TWCC_REF_TIME_INITIAL_OFFSET + 0x07ffffeLL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x07ffffeLL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x0800003LL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x0800003LL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x07ffff7LL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x07ffff7LL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x0fffff1LL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x0fffff1LL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x1000005LL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x1000005LL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x0fffffeLL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x0fffffeLL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x1555555LL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x1555555LL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x1aaaaaaLL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x1aaaaaaLL * 64 * GST_MSECOND -
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x2000042LL * 64 * GST_MSECOND +
        1 * GST_SECOND,
    TWCC_REF_TIME_INITIAL_OFFSET + 0x2000042LL * 64 * GST_MSECOND -
        1 * GST_SECOND,
  };

  for (i = 0; i < sizeof (fci_base_times) / 3; ++i) {
    /* patch our fci packet with a new reference time */
    fci[4] = fci_base_times[i][0];
    fci[5] = fci_base_times[i][1];
    fci[6] = fci_base_times[i][2];
    buf = generate_twcc_feedback_rtcp (fci, sizeof (fci));
    session_harness_recv_rtcp (h, buf);
  }

  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (h->send_rtp_h));

  for (i = 0; i < sizeof (fci_base_times) / 3; ++i) {
    event = gst_harness_pull_upstream_event (h->send_rtp_h);
    packets_array =
        g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
            (event), "packets"));

    fail_unless_equals_int (packets_array->n_values, 2);

    /* iterate all values in the array and check that the remote-ts property is set to 0 */
    for (j = 0; j < packets_array->n_values; j++) {
      const GstStructure *pkt_s =
          gst_value_get_structure (g_value_array_get_nth (packets_array, j));
      GstClockTime ts = 1;      /* initialize to non-zero */
      fail_unless (gst_structure_get_clock_time (pkt_s, "remote-ts", &ts));
      fail_unless_equals_clocktime (ts, exp_ts[i * 2 + j]);
    }

    gst_event_unref (event);
  }

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_twcc_reference_time_wrap_start_negative)
{
  SessionHarness *h = session_harness_new ();
  guint i, j;
  GstBuffer *buf;
  GstEvent *event;
  GValueArray *packets_array;

  /* This fci packet is used as a template for generating fci packets in the
   * test. In these packets only the reference time is patched, which means we
   * get a completely unrealistic sequence of packets all claiming to report the
   * status of packets with sequence number 1 and 2. This is fine in this test
   * since we're only concerned with changes to the reference timestamp and want
   * to get rid of other noise. */
  guint8 fci[] = {
    0x00, 0x01,                 /* base sequence number: 1 */
    0x00, 0x02,                 /* packet status count: 2 */
    0xcc, 0xcc, 0xcc,           /* reference time (will be replaced in each packet sent) */
    0x00,                       /* feedback packet count: 0 */
    0x40, 0x02,                 /* run-length with large delta for 2 packets: 0 1 0 0 0 0 0 0 | 0 0 0 0 0 0 1 0 */
    /* recv deltas: */
    0x0f, 0xa0,                 /* large delta: +0:00:01.000000000 */
    0xe0, 0xc0,                 /* large delta: -0:00:02.000000000 */
    /* padding */
    0x00, 0x00
  };

  guint8 fci_base_times[][3] = {
    {0x80, 0x00, 0x03},         /* 0x800003 <=> +149:07:51.104 */
    /* decrease over signed wrap */
    {0x7f, 0xff, 0xf7},         /* 0x7ffff7 <=> +149:07:50.336 */
    /* increase over signed wrap again */
    {0xff, 0xff, 0xf1},         /* 0xfffff1 <=> +298:15:40.864 */
  };

  /* note that we should not add TWCC_REF_TIME_INITIAL_OFFSET here because we
   * subtract from that */
  GstClockTime exp_ts[] = {
    0x800003LL * 64 * GST_MSECOND + 1 * GST_SECOND,
    0x800003LL * 64 * GST_MSECOND - 1 * GST_SECOND,
    0x7ffff7LL * 64 * GST_MSECOND + 1 * GST_SECOND,
    0x7ffff7LL * 64 * GST_MSECOND - 1 * GST_SECOND,
    0xfffff1LL * 64 * GST_MSECOND + 1 * GST_SECOND,
    0xfffff1LL * 64 * GST_MSECOND - 1 * GST_SECOND,
  };

  for (i = 0; i < sizeof (fci_base_times) / 3; ++i) {
    /* patch our fci packet with a new reference time */
    fci[4] = fci_base_times[i][0];
    fci[5] = fci_base_times[i][1];
    fci[6] = fci_base_times[i][2];
    buf = generate_twcc_feedback_rtcp (fci, sizeof (fci));
    session_harness_recv_rtcp (h, buf);
  }

  for (i = 0; i < 2; i++)
    gst_event_unref (gst_harness_pull_upstream_event (h->send_rtp_h));

  for (i = 0; i < sizeof (fci_base_times) / 3; ++i) {
    event = gst_harness_pull_upstream_event (h->send_rtp_h);
    packets_array =
        g_value_get_boxed (gst_structure_get_value (gst_event_get_structure
            (event), "packets"));

    fail_unless_equals_int (packets_array->n_values, 2);

    /* iterate all values in the array and check that the remote-ts property is set to 0 */
    for (j = 0; j < packets_array->n_values; j++) {
      const GstStructure *pkt_s =
          gst_value_get_structure (g_value_array_get_nth (packets_array, j));
      GstClockTime ts = 1;      /* initialize to non-zero */
      fail_unless (gst_structure_get_clock_time (pkt_s, "remote-ts", &ts));
      fail_unless_equals_clocktime (ts, exp_ts[i * 2 + j]);
    }

    gst_event_unref (event);
  }

  session_harness_free (h);
}

GST_END_TEST;

static void
set_min_rtcp_interval_on_new_sender_ssrc (GObject * session,
    G_GNUC_UNUSED GObject * source)
{
  /* The value is irrelevant here: we want the side-effect of
   * causing next_rtcp_check_time to be modified */
  g_object_set (session, "rtcp-min-interval", 5 * GST_SECOND, NULL);
}

GST_START_TEST (test_twcc_feedback_interval_new_internal_source)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;

  g_object_set (h->internal_session,
      "twcc-feedback-interval", 50 * GST_MSECOND, NULL);

  g_object_set (h->internal_session, "internal-ssrc", 0xDEADBEEF, NULL);
  g_signal_connect (h->internal_session, "on-new-sender-ssrc",
      G_CALLBACK (set_min_rtcp_interval_on_new_sender_ssrc), NULL);

  /* Receive a RTP buffer from the wire */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  /* Wait for first regular RTCP to be sent */
  session_harness_produce_rtcp (h, 1);
  buf = session_harness_pull_rtcp (h);
  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

G_GNUC_NO_INSTRUMENT static void
_count_warns_log_func (G_GNUC_UNUSED GstDebugCategory * category,
    GstDebugLevel level,
    G_GNUC_UNUSED const gchar * file,
    G_GNUC_UNUSED const gchar * function,
    G_GNUC_UNUSED gint line,
    G_GNUC_UNUSED GObject * object,
    G_GNUC_UNUSED GstDebugMessage * message, gpointer user_data)
{
  if (level == GST_LEVEL_WARNING) {
    guint *logged_warnings = user_data;
    (*logged_warnings)++;
  }
}

GST_START_TEST (test_twcc_sent_packets_wrap)
{
  SessionHarness *h;
  gint i;
  guint logged_warnings = 0;
  GstDebugLevel level = gst_debug_get_default_threshold ();

  h = session_harness_new ();
  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);

  gst_element_send_event (h->session, gst_event_new_latency (10 * GST_MSECOND));

  gst_debug_set_default_threshold (GST_LEVEL_WARNING);
  gst_debug_add_log_function (_count_warns_log_func, &logged_warnings, NULL);

  for (i = 0; i < 65536; i++) {
    GstBuffer *buf;
    GstTxFeedbackMeta *meta;
    GstClockTime ts;
    gboolean marker;

    marker = (i == 65536 - 1);
    buf = generate_twcc_send_buffer (i, marker);
    ts = i * TEST_BUF_DURATION;

    fail_unless_equals_int64 (session_harness_send_rtp (h, buf), GST_FLOW_OK);

    buf = session_harness_pull_send_rtp (h);
    meta = gst_buffer_get_tx_feedback_meta (buf);
    fail_unless (meta);

    gst_tx_feedback_meta_set_tx_time (meta, ts);
    gst_buffer_unref (buf);
  }

  /* demand no warnings have been logged, means we have should have set all
     sent packets "send" timestamps */
  fail_unless_equals_uint64 (logged_warnings, 0);

  session_harness_free (h);

  gst_debug_remove_log_function (_count_warns_log_func);
  gst_debug_set_default_threshold (level);
}

GST_END_TEST;

/* A buffer list on the send path must give every buffer its own
 * GstTxFeedbackMeta. The meta used to be attached to the list itself, which
 * wrote into memory the list does not own. */
GST_START_TEST (test_twcc_send_rtp_list_meta_per_buffer)
{
  SessionHarness *h;
  GstBufferList *list;
  guint64 first_id = 0;
  guint i;
  const guint num_buffers = 3;

  h = session_harness_new ();
  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  gst_element_send_event (h->session, gst_event_new_latency (10 * GST_MSECOND));

  list = gst_buffer_list_new_sized (num_buffers);
  for (i = 0; i < num_buffers; i++)
    gst_buffer_list_add (list,
        generate_twcc_send_buffer (i, i == num_buffers - 1));

  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h, list),
      GST_FLOW_OK);

  for (i = 0; i < num_buffers; i++) {
    GstBuffer *buf = session_harness_pull_send_rtp (h);
    GstTxFeedbackMeta *meta = gst_buffer_get_tx_feedback_meta (buf);

    fail_unless (meta != NULL);
    if (i == 0)
      first_id = meta->buffer_id;
    fail_unless_equals_uint64 (meta->buffer_id, first_id + i);
    gst_buffer_unref (buf);
  }

  session_harness_free (h);
}

GST_END_TEST;

static void
check_sent_packets (SessionHarness * h, guint32 ssrc, guint64 expected)
{
  GObject *source = NULL;
  GstStructure *stats;
  guint64 packets_sent = 0;
  gboolean is_sender = FALSE;

  g_signal_emit_by_name (h->internal_session, "get-source-by-ssrc", ssrc,
      &source);
  fail_unless (source != NULL);
  g_object_get (source, "stats", &stats, NULL);
  fail_unless (gst_structure_get (stats,
          "packets-sent", G_TYPE_UINT64, &packets_sent,
          "is-sender", G_TYPE_BOOLEAN, &is_sender, NULL));
  fail_unless (is_sender);
  fail_unless_equals_uint64 (packets_sent, expected);
  gst_structure_free (stats);
  g_object_unref (source);
}

/* A pacer merges the packets of several streams due at one moment into one
 * list. Each packet must be counted for its own SSRC, not for the SSRC of the
 * first buffer, and the list must still be sent whole and in order. */
GST_START_TEST (test_send_rtp_mixed_ssrc_list_per_source_stats)
{
  const guint32 ssrc_a = 0x0000aaaa;
  const guint32 ssrc_b = 0x0000bbbb;
  /* SSRC of each list entry: two runs of A, two runs of B. */
  const guint32 order[] = { ssrc_a, ssrc_a, ssrc_b, ssrc_a, ssrc_b, ssrc_b };
  guint16 seq_a = 100, seq_b = 200;
  SessionHarness *h = session_harness_new ();
  GstBufferList *list = gst_buffer_list_new ();
  guint i;

  for (i = 0; i < G_N_ELEMENTS (order); i++) {
    guint16 seq = order[i] == ssrc_a ? seq_a++ : seq_b++;

    gst_buffer_list_add (list, generate_test_buffer_full (0, seq, 0,
            order[i], FALSE, TEST_BUF_PT, 0, 0, -1, -1, 0, NULL, NULL, 0));
  }
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h, list),
      GST_FLOW_OK);

  for (i = 0; i < G_N_ELEMENTS (order); i++) {
    GstBuffer *buf = session_harness_pull_send_rtp (h);
    GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

    fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
    fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtp), order[i]);
    gst_rtp_buffer_unmap (&rtp);
    gst_buffer_unref (buf);
  }

  check_sent_packets (h, ssrc_a, 3);
  check_sent_packets (h, ssrc_b, 3);

  session_harness_free (h);
}

GST_END_TEST;

/* Receives 4 packets of @ssrc from an address, so that @ssrc becomes a
 * validated remote source and sending with it is a collision. */
static void
receive_remote_source (SessionHarness * h, guint32 ssrc)
{
  guint i;

  for (i = 0; i < 4; i++) {
    GstBuffer *buf = generate_test_buffer (i, ssrc);
    GSocketAddress *saddr =
        g_inet_socket_address_new_from_string ("127.0.0.1", 8080);

    gst_buffer_add_net_address_meta (buf, saddr);
    g_object_unref (saddr);
    fail_unless_equals_int (session_harness_recv_rtp (h, buf), GST_FLOW_OK);
  }
}

static GstBufferList *
mixed_ssrc_list (const guint32 * order, guint len)
{
  GstBufferList *list = gst_buffer_list_new ();
  guint i;

  for (i = 0; i < len; i++)
    gst_buffer_list_add (list, generate_test_buffer_full (0, 100 + i, 0,
            order[i], FALSE, TEST_BUF_PT, 0, 0, -1, -1, 0, NULL, NULL, 0));
  return list;
}

/* The runs of an SSRC that collides with a remote source are dropped from a
 * mixed list; the other runs still go out, whole and in order. */
GST_START_TEST (test_send_rtp_mixed_ssrc_list_drops_colliding_runs)
{
  const guint32 ssrc_a = 0x0000aaaa;
  const guint32 ssrc_x = 0x0000cccc;
  const guint32 order[] = { ssrc_a, ssrc_x, ssrc_x, ssrc_a, ssrc_x };
  SessionHarness *h = session_harness_new ();
  guint i;

  receive_remote_source (h, ssrc_x);
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h,
          mixed_ssrc_list (order, G_N_ELEMENTS (order))), GST_FLOW_OK);

  /* entries 0 and 3 of order[] are the A packets, seqnums 100 and 103 */
  for (i = 0; i < 2; i++) {
    GstBuffer *buf = session_harness_pull_send_rtp (h);
    GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

    fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
    fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtp), ssrc_a);
    fail_unless_equals_int (gst_rtp_buffer_get_seq (&rtp), 100 + 3 * i);
    gst_rtp_buffer_unmap (&rtp);
    gst_buffer_unref (buf);
  }
  fail_unless_equals_int (gst_harness_buffers_in_queue (h->send_rtp_h), 0);
  check_sent_packets (h, ssrc_a, 2);

  session_harness_free (h);
}

GST_END_TEST;

/* A mixed list whose every run collides sends nothing and frees the list. */
GST_START_TEST (test_send_rtp_mixed_ssrc_list_all_runs_collide)
{
  const guint32 ssrc_x = 0x0000cccc;
  const guint32 ssrc_y = 0x0000dddd;
  const guint32 order[] = { ssrc_x, ssrc_y, ssrc_x };
  SessionHarness *h = session_harness_new ();

  receive_remote_source (h, ssrc_x);
  receive_remote_source (h, ssrc_y);
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h,
          mixed_ssrc_list (order, G_N_ELEMENTS (order))), GST_FLOW_OK);
  fail_unless_equals_int (gst_harness_buffers_in_queue (h->send_rtp_h), 0);

  session_harness_free (h);
}

GST_END_TEST;

#define TEST_NTP64_EXT_ID 1

/* Sets up a harness whose NTP time is the running time, whose send caps
 * announce the NTP-64 header extension, and whose send segment plays at
 * @rate. */
static SessionHarness *
ntp64_session_harness_new (gdouble rate)
{
  SessionHarness *h = session_harness_new ();
  GstCaps *caps = gst_caps_copy (h->caps);
  GstSegment segment;

  gst_util_set_object_arg (G_OBJECT (h->session), "ntp-time-source",
      "running-time");
  gst_caps_set_simple (caps, "extmap-" G_STRINGIFY (TEST_NTP64_EXT_ID),
      G_TYPE_STRING, GST_RTP_HDREXT_BASE GST_RTP_HDREXT_NTP_64, NULL);
  gst_harness_set_src_caps (h->send_rtp_h, caps);

  gst_segment_init (&segment, GST_FORMAT_TIME);
  segment.rate = rate;
  fail_unless (gst_harness_push_event (h->send_rtp_h,
          gst_event_new_segment (&segment)));
  return h;
}

static GstBuffer *
generate_ntp64_buffer (GstClockTime pts, guint16 seqnum, guint32 ssrc)
{
  GstBuffer *buf = generate_test_buffer_full (pts, seqnum, 0, ssrc, FALSE,
      TEST_BUF_PT, 0, 0, -1, -1, 0, NULL, NULL, 0);
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  guint8 zero[8] = { 0, };

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp,
          TEST_NTP64_EXT_ID, zero, sizeof (zero)));
  gst_rtp_buffer_unmap (&rtp);
  return buf;
}

/* Pulls the next sent buffer and checks its SSRC and its NTP-64 time:
 * @ntpnstime in nanoseconds, or GST_CLOCK_TIME_NONE when the extension must
 * have been replaced with padding. */
static void
pull_ntp64_buffer (SessionHarness * h, guint32 ssrc, guint64 ntpnstime)
{
  GstBuffer *buf = session_harness_pull_send_rtp (h);
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  gpointer data;
  guint size;
  gboolean have_ext;

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtp), ssrc);
  have_ext = gst_rtp_buffer_get_extension_onebyte_header (&rtp,
      TEST_NTP64_EXT_ID, 0, &data, &size);
  if (ntpnstime == GST_CLOCK_TIME_NONE) {
    fail_if (have_ext);
  } else {
    fail_unless (have_ext);
    fail_unless_equals_int (size, 8);
    fail_unless_equals_uint64 (GST_READ_UINT64_BE (data),
        gst_util_uint64_scale (ntpnstime, G_GUINT64_CONSTANT (1) << 32,
            GST_SECOND));
  }
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);
}

/* Each buffer of a mixed list carries the NTP time of its own PTS, converted
 * through the send segment: at rate 2, PTS 2 s, 4 s and 6 s are the running
 * times 1 s, 2 s and 3 s. The first buffer's time must not be copied to the
 * rest, and the raw PTS distance must not be added to it. */
GST_START_TEST (test_send_rtp_mixed_ssrc_list_ntp64_per_buffer)
{
  const guint32 ssrc_a = 0x0000aaaa;
  const guint32 ssrc_b = 0x0000bbbb;
  SessionHarness *h = ntp64_session_harness_new (2.0);
  GstBufferList *list = gst_buffer_list_new ();

  gst_buffer_list_add (list, generate_ntp64_buffer (2 * GST_SECOND, 1, ssrc_a));
  gst_buffer_list_add (list, generate_ntp64_buffer (4 * GST_SECOND, 1, ssrc_b));
  gst_buffer_list_add (list, generate_ntp64_buffer (6 * GST_SECOND, 2, ssrc_a));
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h, list),
      GST_FLOW_OK);

  pull_ntp64_buffer (h, ssrc_a, 1 * GST_SECOND);
  pull_ntp64_buffer (h, ssrc_b, 2 * GST_SECOND);
  pull_ntp64_buffer (h, ssrc_a, 3 * GST_SECOND);

  session_harness_free (h);
}

GST_END_TEST;

/* A run without PTS has no running time and no NTP time. It must not
 * inherit the first buffer's time: its NTP-64 extension becomes padding. */
GST_START_TEST (test_send_rtp_mixed_ssrc_list_run_without_pts)
{
  const guint32 ssrc_a = 0x0000aaaa;
  const guint32 ssrc_b = 0x0000bbbb;
  SessionHarness *h = ntp64_session_harness_new (1.0);
  GstBufferList *list = gst_buffer_list_new ();

  gst_buffer_list_add (list, generate_ntp64_buffer (GST_SECOND, 1, ssrc_a));
  gst_buffer_list_add (list, generate_ntp64_buffer (GST_CLOCK_TIME_NONE, 1,
          ssrc_b));
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h, list),
      GST_FLOW_OK);

  pull_ntp64_buffer (h, ssrc_a, GST_SECOND);
  pull_ntp64_buffer (h, ssrc_b, GST_CLOCK_TIME_NONE);
  check_sent_packets (h, ssrc_b, 1);

  session_harness_free (h);
}

GST_END_TEST;

/* The NTP time of a mixed list does not depend on its first buffer: when
 * that buffer has no PTS, a later run still gets the send latency and an
 * NTP time from its own PTS, 1 s plus the latency of 10 ms. */
GST_START_TEST (test_send_rtp_mixed_ssrc_list_first_without_pts)
{
  const guint32 ssrc_a = 0x0000aaaa;
  const guint32 ssrc_b = 0x0000bbbb;
  SessionHarness *h = ntp64_session_harness_new (1.0);
  GstBufferList *list = gst_buffer_list_new ();

  gst_element_send_event (h->session, gst_event_new_latency (10 * GST_MSECOND));
  gst_buffer_list_add (list, generate_ntp64_buffer (GST_CLOCK_TIME_NONE, 1,
          ssrc_a));
  gst_buffer_list_add (list, generate_ntp64_buffer (GST_SECOND, 1, ssrc_b));
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h, list),
      GST_FLOW_OK);

  pull_ntp64_buffer (h, ssrc_a, GST_CLOCK_TIME_NONE);
  pull_ntp64_buffer (h, ssrc_b, GST_SECOND + 10 * GST_MSECOND);

  session_harness_free (h);
}

GST_END_TEST;

/* The runs of a colliding SSRC are not sent, so they must not take TWCC
 * sequence numbers: the receiver would report the gap as lost packets. */
GST_START_TEST (test_twcc_send_rtp_mixed_list_colliding_run)
{
  const guint32 ssrc_x = 0x0000cccc;
  SessionHarness *h = session_harness_new ();
  GstBufferList *list = gst_buffer_list_new ();
  GstBuffer *buf;
  guint16 twcc_first;

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  receive_remote_source (h, ssrc_x);

  gst_buffer_list_add (list, generate_twcc_send_buffer_full (0, FALSE,
          TEST_BUF_SSRC, TEST_BUF_PT));
  gst_buffer_list_add (list, generate_twcc_send_buffer_full (0, FALSE,
          ssrc_x, TEST_BUF_PT));
  gst_buffer_list_add (list, generate_twcc_send_buffer_full (1, TRUE,
          TEST_BUF_SSRC, TEST_BUF_PT));
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h, list),
      GST_FLOW_OK);

  buf = session_harness_pull_send_rtp (h);
  twcc_first = read_twcc_seqnum (buf, TEST_TWCC_EXT_ID);
  gst_buffer_unref (buf);
  buf = session_harness_pull_send_rtp (h);
  fail_unless_equals_int (read_twcc_seqnum (buf, TEST_TWCC_EXT_ID),
      (guint16) (twcc_first + 1));
  gst_buffer_unref (buf);
  fail_unless_equals_int (gst_harness_buffers_in_queue (h->send_rtp_h), 0);

  session_harness_free (h);
}

GST_END_TEST;

/* Sends rounds of a full-size packet of TEST_BUF_SSRC, which is lost, and a
 * smaller packet of another SSRC, which arrives, followed by an RTX of the
 * lost packet, which arrives. The two packets go either as one buffer list
 * or as two buffers. Returns the TWCC stats of the sender. */
static GstStructure *
twcc_stats_mixed_ssrc_send (gboolean as_list)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  const guint32 other_ssrc = 0xbeefcafe;
  GstStructure *stats;
  guint i, next_seqnum;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_RTX_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  next_seqnum = construct_initial_state_for_rtx (h_send, h_recv);

  for (i = 0; i < 3; i++) {
    GstBuffer *lost = generate_twcc_send_buffer (next_seqnum++, FALSE);
    /* a different RTP seqnum than the lost packet, so that registering it
     * under the first packet's SSRC and seqnum would be visible */
    GstBuffer *other = generate_twcc_send_buffer_full (1000 + i, FALSE,
        other_ssrc, TEST_BUF_PT);
    GstBuffer *rtx_buf = generate_rtx_buffer (i, lost);

    gst_buffer_resize (other, 0, gst_buffer_get_size (other) / 2);

    if (as_list) {
      GstBufferList *list = gst_buffer_list_new ();

      gst_buffer_list_add (list, lost);
      gst_buffer_list_add (list, other);
      fail_unless_equals_int (gst_harness_push_list (h_send->send_rtp_h,
              list), GST_FLOW_OK);
    } else {
      fail_unless_equals_int (session_harness_send_rtp (h_send, lost),
          GST_FLOW_OK);
      fail_unless_equals_int (session_harness_send_rtp (h_send, other),
          GST_FLOW_OK);
    }
    session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);

    gst_buffer_unref (session_harness_pull_send_rtp (h_send));
    fail_unless_equals_int (session_harness_recv_rtp (h_recv,
            session_harness_pull_send_rtp (h_send)), GST_FLOW_OK);
    session_harness_advance_and_crank (h_recv, TEST_BUF_DURATION);

    send_recv_buffer (h_send, h_recv, rtx_buf, TRUE);
  }

  /* push a last buffer with the marker bit to trigger the report */
  send_recv_buffer (h_send, h_recv,
      generate_twcc_send_buffer (next_seqnum++, TRUE), TRUE);
  fail_unless_equals_int (session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)), GST_FLOW_OK);

  stats = session_harness_get_twcc_stats_full (h_send,
      300 * GST_MSECOND, 100 * GST_MSECOND);

  session_harness_free (h_send);
  session_harness_free (h_recv);
  return stats;
}

GST_START_TEST (test_twcc_stats_mixed_ssrc_list)
{
  GstStructure *list_stats = twcc_stats_mixed_ssrc_send (TRUE);
  GstStructure *single_stats = twcc_stats_mixed_ssrc_send (FALSE);
  /* bitrate-recv is left out because it depends on timing */
  const gchar *fields[] = { "bitrate-sent", "packets-sent", "packets-recv" };
  gdouble list_recovery, single_recovery;
  guint i;

  /* every packet of the list is counted with its own size */
  for (i = 0; i < G_N_ELEMENTS (fields); i++) {
    guint list_value, single_value;

    fail_unless (gst_structure_get_uint (list_stats, fields[i], &list_value));
    fail_unless (gst_structure_get_uint (single_stats, fields[i],
            &single_value));
    GST_INFO ("%s: list %u, single %u", fields[i], list_value, single_value);
    fail_unless_equals_int (list_value, single_value);
  }

  /* the RTX finds the lost packet under its own SSRC and seqnum */
  fail_unless (gst_structure_get_double (list_stats, "recovery-pct",
          &list_recovery));
  fail_unless (gst_structure_get_double (single_stats, "recovery-pct",
          &single_recovery));
  fail_unless_equals_float (single_recovery, 100.0);
  fail_unless_equals_float (list_recovery, 100.0);

  gst_structure_free (list_stats);
  gst_structure_free (single_stats);
}

GST_END_TEST;

/* All packets of a buffer list have the same send time, so a stats window
 * that holds only one list has no time over which the delay could grow: the
 * slope is 0, not 0/0. */
GST_START_TEST (test_twcc_stats_queueing_slope_one_list)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  GstBufferList *list = gst_buffer_list_new ();
  const guint num_packets = 4;
  GstStructure *stats;
  guint packets_recv;
  gint64 avg_dod;
  gdouble slope;
  guint i;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  /* a send time of 0 is left out of the window */
  gst_test_clock_advance_time (h_send->testclock, TEST_BUF_DURATION);

  for (i = 0; i < num_packets; i++)
    gst_buffer_list_add (list,
        generate_twcc_send_buffer (i, i == num_packets - 1));
  fail_unless_equals_int (gst_harness_push_list (h_send->send_rtp_h, list),
      GST_FLOW_OK);

  /* the network spreads the packets out */
  for (i = 0; i < num_packets; i++) {
    fail_unless_equals_int (session_harness_recv_rtp (h_recv,
            session_harness_pull_send_rtp (h_send)), GST_FLOW_OK);
    session_harness_advance_and_crank (h_recv, TEST_BUF_DURATION);
  }
  fail_unless_equals_int (session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)), GST_FLOW_OK);

  stats = session_harness_get_twcc_stats_full (h_send, 300 * GST_MSECOND, 0);
  fail_unless (gst_structure_get (stats,
          "packets-recv", G_TYPE_UINT, &packets_recv,
          "avg-delta-of-delta", G_TYPE_INT64, &avg_dod,
          "queueing-slope", G_TYPE_DOUBLE, &slope, NULL));
  fail_unless_equals_int (packets_recv, num_packets);
  /* the window has delays to fit a line through */
  fail_unless (avg_dod > 0);
  fail_unless_equals_float (slope, 0.0);

  gst_structure_free (stats);
  session_harness_free (h_send);
  session_harness_free (h_recv);
}

GST_END_TEST;

/* The payload type of the first buffer must not decide TWCC for a whole list:
 * a video packet behind an audio packet without TWCC still needs its
 * sequence number, and the audio packet must stay untouched. */
GST_START_TEST (test_twcc_send_rtp_list_mixed_pt)
{
  const guint8 audio_pt = TEST_BUF_PT + 1;
  SessionHarness *h = session_harness_new ();
  GstBufferList *list = gst_buffer_list_new ();
  GstBuffer *buf;

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  /* Without its own caps the harness would answer the audio pt with the caps
   * of TEST_BUF_PT, and the session would cache them over the TWCC ones. */
  session_harness_add_caps_for_pt (h, generate_caps (audio_pt), audio_pt);

  gst_buffer_list_add (list, generate_test_buffer_full (0, 1, 0, 0x0000a0d0,
          FALSE, audio_pt, 0, 0, -1, -1, 0, NULL, NULL, 0));
  gst_buffer_list_add (list, generate_test_buffer_full (0, 1, 0,
          TEST_BUF_SSRC, TRUE, TEST_BUF_PT, TEST_TWCC_EXT_ID, 0, -1, -1, 0,
          NULL, NULL, 0));
  fail_unless_equals_int (gst_harness_push_list (h->send_rtp_h, list),
      GST_FLOW_OK);

  buf = session_harness_pull_send_rtp (h);
  fail_unless (gst_buffer_get_tx_feedback_meta (buf) == NULL);
  gst_buffer_unref (buf);

  buf = session_harness_pull_send_rtp (h);
  fail_unless (gst_buffer_get_tx_feedback_meta (buf) != NULL);
  gst_buffer_unref (buf);

  session_harness_free (h);
}

GST_END_TEST;

/* Tests scenario when network connection is lost for a long period of time
  such that sender is not recieiving any feedback for longer than internal queue
  size.
*/
GST_START_TEST (test_twcc_keep_queue_size)
{
  GstBuffer *buf;
  guint pkt_in_frame = 10;

  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  guint next_seqnum;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_add_twcc_caps_for_pt (h_send, TEST_RTX_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  next_seqnum = construct_initial_state_for_rtx (h_send, h_recv);

  for (guint i = 0; i < pkt_in_frame; i++) {
    buf = generate_twcc_send_buffer (next_seqnum++, FALSE);
    send_recv_buffer (h_send, h_recv, buf, TRUE);
  }
  /* push a last buffer with the marker bit to trigger the report */
  send_recv_buffer (h_send, h_recv,
      generate_twcc_send_buffer (next_seqnum++, TRUE), TRUE);

  fail_unless_equals_int64 (GST_FLOW_OK,
      session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)));
  gst_structure_free (session_harness_get_twcc_stats_full (h_send,
          300 * GST_MSECOND, 100 * GST_MSECOND));

  for (guint i = 0; i < 70000; i++) {
    buf = generate_twcc_send_buffer (next_seqnum++, FALSE);
    send_recv_buffer (h_send, h_recv, buf, FALSE);
  }

  /* Connection recovered, transfer one frame and get feedback */
  for (guint i = 0; i < pkt_in_frame; i++) {
    buf = generate_twcc_send_buffer (next_seqnum++, FALSE);
    send_recv_buffer (h_send, h_recv, buf, TRUE);
  }
  /* push a last buffer with the marker bit to trigger the report */
  send_recv_buffer (h_send, h_recv,
      generate_twcc_send_buffer (next_seqnum++, TRUE), TRUE);
  fail_unless_equals_int64 (GST_FLOW_OK,
      session_harness_recv_rtcp (h_send,
          session_harness_produce_twcc (h_recv)));

  /* expected_parsed_seqnum = BASE_SEQNUM + 16 + 11 = 65307
     recovery base_seqnum  = (65307 + 70000) mod 65536 + 11 = 4235
     gap = (gint16)(4235 - 65307) = 4464 packets marked LOST.
     Within the 500ms stats window (25 intervals at 20ms = 26 packets
     from TWCC 4220 to 4245):
     15 LOST flood packets  (TWCC 4220-4234)
     + 11 RECEIVED recovery   (TWCC 4235-4245)
     = 26 total sent */
  const guint gap_pkts_in_window = 15;
  const guint expected_sent = pkt_in_frame + 1 + gap_pkts_in_window;

  GstStructure *twcc_stats = session_harness_get_twcc_stats_full (h_send,
      500 * GST_MSECOND, 0 * GST_MSECOND);
  twcc_verify_stats (twcc_stats, 532800, 532800, expected_sent,
      pkt_in_frame + 1, (gap_pkts_in_window * 100) / (gfloat) expected_sent, 0);
  gst_structure_free (twcc_stats);

  session_harness_free (h_send);
  session_harness_free (h_recv);

}

GST_END_TEST;

/* Checks that check_for_lost_packets correctly
   detects gaps after RTP seqnum wrap.

   Sequence:
   1. Send 266 packets (TWCC 65280-65535, 0-9) through sender only
   2. FCI #1: base=65520, count=10, fb_pkt_count=0, all received
      → Sets expected_parsed_seqnum = 65530
   3. FCI #2: base=0, count=10, fb_pkt_count=1, all received
      → check_for_lost_packets(0, 10, 1): 0 < 65530 → "older" → SKIP!
      Gap packets 65530-65535 never marked LOST.
   4. Stats: gap packets remain UNKNOWN, loss_pct = 0.
*/
GST_START_TEST (test_twcc_seqnum_wrap_gap_detection)
{
  SessionHarness *h = session_harness_new ();
  guint i;

  /* BASE_SEQNUM = 0xFF00 = 65280. We need TWCC to wrap past 65535.
     Send 266 packets: TWCC 65280-65535 (256 pkts) + TWCC 0-9 (10 pkts). */
  const guint n_packets = 266;

  guint8 fci1[] = {
    0xFF, 0xF0,                 /* base: 65520 */
    0x00, 0x0A,                 /* count: 10 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x00,                       /* fb_pkt_count: 0 */
    0x20, 0x0A,                 /* run-length: received small_delta, count=10 */
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0        /* 10 recv-deltas, all 0 */
  };

  guint8 fci2[] = {
    0x00, 0x00,                 /* base: 0 */
    0x00, 0x0A,                 /* count: 10 */
    0x00, 0x00, 0x00,           /* reference time: 0 */
    0x01,                       /* fb_pkt_count: 1 */
    0x20, 0x0A,                 /* run-length: received small_delta, count=10 */
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0        /* 10 recv-deltas, all 0 */
  };

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);

  for (i = 0; i < n_packets; i++) {
    fail_unless_equals_int64 (GST_FLOW_OK,
        session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE)));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  session_harness_recv_rtcp (h,
      generate_twcc_feedback_rtcp (fci1, sizeof (fci1)));
  session_harness_recv_rtcp (h,
      generate_twcc_feedback_rtcp (fci2, sizeof (fci2)));

  /* Stats window 500ms/0delay covers:
     - Packet 240 (TWCC 65520, t=4800ms) through 265 (TWCC 9, t=5300ms)
     - 10 RECEIVED (65520-65529 from FCI #1) + 6 UNKNOWN (65530-65535 gap)
     + 10 RECEIVED (0-9 from FCI #2)
     - If gap detection worked: 6 LOST → loss_pct = 6/26 ≈ 23%
     - Bug: 6 UNKNOWN (not counted) → loss_pct = 0/20 = 0

     Expected correct behavior: loss_pct > 0 because 6 packets in the gap
     were sent but never received. This assertion FAILS because
     check_for_lost_packets skips the gap across the TWCC wrap boundary. */
  GstStructure *twcc_stats = session_harness_get_twcc_stats_full (h,
      500 * GST_MSECOND, 0);
  gdouble loss_pct;
  fail_unless (gst_structure_get (twcc_stats,
          "packet-loss-pct", G_TYPE_DOUBLE, &loss_pct, NULL));
  fail_unless (loss_pct > 0.0,
      "Gap packets 65530-65535 across the TWCC wrap boundary should be "
      "detected as LOST, but check_for_lost_packets skipped them due to "
      "plain unsigned comparison (0 < 65530). loss_pct=%f", loss_pct);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
}

GST_END_TEST;

static void
_count_rtptwcc_warns_log_func (GstDebugCategory * category,
    GstDebugLevel level, G_GNUC_UNUSED const gchar * file,
    G_GNUC_UNUSED const gchar * function, G_GNUC_UNUSED gint line,
    G_GNUC_UNUSED GObject * object, G_GNUC_UNUSED GstDebugMessage * message,
    gpointer user_data)
{
  if (level == GST_LEVEL_WARNING &&
      g_strcmp0 (gst_debug_category_get_name (category), "rtptwcc") == 0)
    g_atomic_int_inc ((gint *) user_data);
}

/* After a gap of more than 32768 packets some endpoints unwraps backwards and keeps
 * reporting a stale block "ahead" of what we have sent: feedback starting at
 * our in-flight packets, a long not-received run past our latest packet, then
 * the stale block. */
GST_START_TEST (test_twcc_feedback_beyond_sent)
{
  SessionHarness *h = session_harness_new ();
  GstStructure *twcc_stats;
  gint logged_warnings = 0;
  gdouble loss_pct;
  GArray *fci;
  guint i;
  const guint nbuffs = 20;
  const guint16 base = BASE_SEQNUM + nbuffs - 10;
  const guint16 count = 10 + 3000 + 4;
  guint8 phantom[] = {
    base >> 8, base & 0xff,
    count >> 8, count & 0xff,
    0x00, 0x00, 0x00,           /* reference time */
    0x00,                       /* feedback packet count */
    0x0b, 0xc2,                 /* run-length, not received: 3010 */
    0x60, 0x04,                 /* run-length, received without delta: 4 */
  };

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  for (i = 0; i < nbuffs; i++) {
    session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  gst_debug_set_threshold_for_name ("rtptwcc", GST_LEVEL_WARNING);
  gst_debug_add_log_function (_count_rtptwcc_warns_log_func, &logged_warnings,
      NULL);
  /* the receiver repeats it on every report interval */
  for (i = 0; i < 3; i++)
    session_harness_recv_rtcp (h,
        generate_twcc_feedback_rtcp (phantom, sizeof (phantom)));
  gst_debug_remove_log_function_by_data (&logged_warnings);
  gst_debug_unset_threshold_for_name ("rtptwcc");
#ifndef GST_DISABLE_GST_DEBUG
  fail_unless_equals_int (logged_warnings, 1);
#endif

  /* the 10 in-flight packets are not lost */
  twcc_stats = session_harness_get_twcc_stats_full (h,
      nbuffs * TEST_BUF_DURATION, 0);
  fail_unless (gst_structure_get_double (twcc_stats, "packet-loss-pct",
          &loss_pct));
  fail_unless_equals_float (loss_pct, 0.0);
  gst_structure_free (twcc_stats);

  /* a normal feedback acknowledging all of them still counts */
  fci = cook_fci (BASE_SEQNUM, 0, nbuffs, TRUE);
  session_harness_recv_rtcp (h, generate_twcc_feedback_rtcp ((guint8 *)
          fci->data, g_array_get_element_size (fci) * fci->len));
  g_array_free (fci, TRUE);
  twcc_stats = session_harness_get_twcc_stats_full (h,
      nbuffs * TEST_BUF_DURATION, 0);
  twcc_verify_stats (twcc_stats, TEST_BUF_BPS, TEST_BUF_BPS, nbuffs, nbuffs,
      0.f, 0);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
}

GST_END_TEST;

/* In a feedback that reaches past our latest packet, not-received statuses
 * followed by one of our received packets are still real losses. */
GST_START_TEST (test_twcc_feedback_beyond_sent_keeps_loss)
{
  SessionHarness *h = session_harness_new ();
  GstStructure *twcc_stats;
  guint packets_sent, packets_recv;
  gdouble loss_pct;
  guint i;
  const guint nbuffs = 20;
  const guint16 count = 5 + 3 + 2 + 2000;
  guint8 fci[] = {
    BASE_SEQNUM >> 8, BASE_SEQNUM & 0xff,
    count >> 8, count & 0xff,
    0x00, 0x00, 0x00,           /* reference time */
    0x00,                       /* feedback packet count */
    0x60, 0x05,                 /* received without delta: 0..4 */
    0x00, 0x03,                 /* not received: 5..7 */
    0x60, 0x02,                 /* received without delta: 8..9 */
    0x07, 0xd0,                 /* not received: 10..19, then never sent */
  };

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  for (i = 0; i < nbuffs; i++) {
    session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  session_harness_recv_rtcp (h, generate_twcc_feedback_rtcp (fci,
          sizeof (fci)));

  /* 5..7 lost, 10..19 untouched */
  twcc_stats = session_harness_get_twcc_stats_full (h,
      nbuffs * TEST_BUF_DURATION, 0);
  fail_unless (gst_structure_get (twcc_stats,
          "packets-sent", G_TYPE_UINT, &packets_sent,
          "packets-recv", G_TYPE_UINT, &packets_recv,
          "packet-loss-pct", G_TYPE_DOUBLE, &loss_pct, NULL));
  fail_unless_equals_int (packets_sent, 10);
  fail_unless_equals_int (packets_recv, 7);
  fail_unless_equals_float (loss_pct, 30.0);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
}

GST_END_TEST;

static GstBuffer *
generate_twcc_run_feedback_rtcp (guint16 base_seqnum, guint16 count,
    guint8 fb_pkt_count, gboolean received)
{
  const guint16 chunk = count | (received ? 0x6000 : 0x0000);
  guint8 fci[] = {
    base_seqnum >> 8, base_seqnum & 0xff,
    count >> 8, count & 0xff,
    0x00, 0x00, 0x00,           /* reference time */
    fb_pkt_count,
    chunk >> 8, chunk & 0xff,   /* one run-length chunk */
  };

  return generate_twcc_feedback_rtcp (fci, sizeof (fci));
}

/* A feedback covering none of our packets, whether it starts right after our
 * latest packet or further ahead, must not mark our in-flight packets lost,
 * nor stop the next feedback from finding real losses. The send history
 * crosses the 0xFFFF -> 0 wrap. */
GST_START_TEST (test_twcc_feedback_outside_sent)
{
  SessionHarness *h = session_harness_new ();
  GstStructure *twcc_stats;
  guint packets_sent, packets_recv;
  gdouble loss_pct;
  guint i;
  const guint nbuffs = 256 + 20;        /* TWCC seqnums 0xFF00..0x0013 */
  const guint16 last = (guint16) (BASE_SEQNUM + nbuffs - 1);

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  for (i = 0; i < nbuffs; i++) {
    session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  /* 0xFF00..0x0009 received, 0x000a..0x0013 in flight */
  session_harness_recv_rtcp (h,
      generate_twcc_run_feedback_rtcp (BASE_SEQNUM, nbuffs - 10, 0, TRUE));
  session_harness_recv_rtcp (h,
      generate_twcc_run_feedback_rtcp (last + 1, 50, 1, FALSE));
  session_harness_recv_rtcp (h,
      generate_twcc_run_feedback_rtcp (last + 11, 50, 2, FALSE));

  twcc_stats = session_harness_get_twcc_stats_full (h,
      nbuffs * TEST_BUF_DURATION, 0);
  fail_unless (gst_structure_get (twcc_stats,
          "packets-sent", G_TYPE_UINT, &packets_sent,
          "packets-recv", G_TYPE_UINT, &packets_recv,
          "packet-loss-pct", G_TYPE_DOUBLE, &loss_pct, NULL));
  fail_unless_equals_int (packets_sent, nbuffs - 10);
  fail_unless_equals_int (packets_recv, nbuffs - 10);
  fail_unless_equals_float (loss_pct, 0.0);
  gst_structure_free (twcc_stats);

  /* the next feedback skips 0x000a..0x000e: those are lost */
  session_harness_recv_rtcp (h,
      generate_twcc_run_feedback_rtcp (last - 4, 5, 3, TRUE));

  twcc_stats = session_harness_get_twcc_stats_full (h,
      nbuffs * TEST_BUF_DURATION, 0);
  fail_unless (gst_structure_get (twcc_stats,
          "packets-sent", G_TYPE_UINT, &packets_sent,
          "packets-recv", G_TYPE_UINT, &packets_recv, NULL));
  fail_unless_equals_int (packets_sent, nbuffs);
  fail_unless_equals_int (packets_recv, nbuffs - 5);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
}

GST_END_TEST;

/* A feedback reaching past our latest packet is only trusted up to the last
 * of our packets it reports as received. The next feedback is expected to
 * start right after that, so the packets it skips are still found lost. */
GST_START_TEST (test_twcc_feedback_beyond_sent_then_gap)
{
  SessionHarness *h = session_harness_new ();
  GstStructure *twcc_stats;
  guint packets_sent, packets_recv;
  gdouble loss_pct;
  guint i;
  const guint nbuffs = 20;
  const guint16 base = BASE_SEQNUM + 10;
  const guint16 count = 10 + 3000 + 4;
  guint8 phantom[] = {
    base >> 8, base & 0xff,
    count >> 8, count & 0xff,
    0x00, 0x00, 0x00,           /* reference time */
    0x01,                       /* feedback packet count */
    0x0b, 0xc2,                 /* run-length, not received: 3010 */
    0x60, 0x04,                 /* run-length, received without delta: 4 */
  };

  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  for (i = 0; i < nbuffs; i++) {
    session_harness_send_rtp (h, generate_twcc_send_buffer (i, FALSE));
    session_harness_advance_and_crank (h, TEST_BUF_DURATION);
  }

  /* 0..9 received, 10..19 in flight */
  session_harness_recv_rtcp (h,
      generate_twcc_run_feedback_rtcp (BASE_SEQNUM, 10, 0, TRUE));
  session_harness_recv_rtcp (h,
      generate_twcc_feedback_rtcp (phantom, sizeof (phantom)));
  /* the next feedback skips 10..14: those are lost */
  session_harness_recv_rtcp (h,
      generate_twcc_run_feedback_rtcp (BASE_SEQNUM + 15, 5, 2, TRUE));

  twcc_stats = session_harness_get_twcc_stats_full (h,
      nbuffs * TEST_BUF_DURATION, 0);
  fail_unless (gst_structure_get (twcc_stats,
          "packets-sent", G_TYPE_UINT, &packets_sent,
          "packets-recv", G_TYPE_UINT, &packets_recv,
          "packet-loss-pct", G_TYPE_DOUBLE, &loss_pct, NULL));
  fail_unless_equals_int (packets_sent, nbuffs);
  fail_unless_equals_int (packets_recv, nbuffs - 5);
  fail_unless_equals_float (loss_pct, 25.0);
  gst_structure_free (twcc_stats);

  session_harness_free (h);
}

GST_END_TEST;

/*
 * Stress-test for the race between rtp_twcc_stats_sent_pkt() (called from the
 * session thread under RTP_SESSION_LOCK) and rtp_twcc_stats_set_sock_ts()
 * (called from the network sink thread via GstTxFeedback, WITHOUT
 * RTP_SESSION_LOCK).
 *
 * Without the sent_packets_lock mutex the concurrent access to the
 * sent_packets ring buffer causes _find_sentpacket() to occasionally return
 * NULL, producing "Unable to update send-time for twcc-seqnum ..." warnings.
 */
static void
_count_twcc_sock_ts_warns_log_func (GstDebugCategory * category,
    GstDebugLevel level,
    const gchar * file,
    const gchar * function,
    gint line, GObject * object, GstDebugMessage * message, gpointer user_data)
{
  (void) category;
  (void) file;
  (void) line;
  (void) object;
  (void) message;
  if ((level == GST_LEVEL_ERROR || level == GST_LEVEL_WARNING) &&
      function && strstr (function, "rtp_twcc_stats_set_sock_ts")) {
    gint *count = user_data;
    g_atomic_int_inc (count);
  }
}

typedef struct
{
  GAsyncQueue *sent_bufs;       /* GstBuffer* with TxFeedbackMeta */
  gint sender_done;             /* atomic flag */
} TwccSetSockTsRaceCtx;

static gpointer
_twcc_set_sock_ts_race_feedback_thread (gpointer data)
{
  TwccSetSockTsRaceCtx *ctx = data;
  while (TRUE) {
    GstBuffer *buf = g_async_queue_timeout_pop (ctx->sent_bufs, 100 * 1000);
    if (buf) {
      GstTxFeedbackMeta *meta = gst_buffer_get_tx_feedback_meta (buf);
      if (meta)
        gst_tx_feedback_meta_set_tx_time (meta, GST_MSECOND);
      gst_buffer_unref (buf);
    } else if (g_atomic_int_get (&ctx->sender_done)) {
      /* Drain remaining buffers */
      while ((buf = g_async_queue_try_pop (ctx->sent_bufs)) != NULL) {
        GstTxFeedbackMeta *meta = gst_buffer_get_tx_feedback_meta (buf);
        if (meta)
          gst_tx_feedback_meta_set_tx_time (meta, GST_MSECOND);
        gst_buffer_unref (buf);
      }
      break;
    }
  }
  return NULL;
}

GST_START_TEST (test_twcc_set_sock_ts_race)
{
  SessionHarness *h;
  gint logged_sock_ts_warnings = 0;
  GstDebugLevel level;
  GThread *feedback_thread = NULL;
  TwccSetSockTsRaceCtx ctx = { NULL, FALSE };
  guint i;
  GstFlowReturn send_res;
  gint final_warn_count;
  /*
   * The sent_packets ring buffer has a compile-time capacity of 30 000
   * (MAX_STATS_PACKETS).  We first fill it up, then keep sending while a
   * second thread concurrently calls gst_tx_feedback_meta_set_tx_time().
   * Once the buffer is full every send evicts the oldest entry, changing
   * the deque head — exactly the operation that races with
   * _find_sentpacket() in the un-fixed code.
   */
  const guint warmup_packets = 30000;
  const guint stress_packets = 5000;
  const guint total_packets = warmup_packets + stress_packets;
  h = session_harness_new ();
  session_harness_add_twcc_caps_for_pt (h, TEST_BUF_PT);
  gst_element_send_event (h->session, gst_event_new_latency (10 * GST_MSECOND));
  level = gst_debug_get_default_threshold ();
  gst_debug_set_default_threshold (GST_LEVEL_WARNING);
  gst_debug_add_log_function (_count_twcc_sock_ts_warns_log_func,
      &logged_sock_ts_warnings, NULL);
  /* Phase 1: fill the ring buffer without concurrent feedback */
  for (i = 0; i < warmup_packets; i++) {
    GstBuffer *buf = generate_twcc_send_buffer (i, FALSE);
    send_res = session_harness_send_rtp (h, buf);
    if (send_res != GST_FLOW_OK)
      goto SET_SOCK_TS_RACE_CLEAR;
    buf = session_harness_pull_send_rtp (h);
    gst_buffer_unref (buf);
  }
  /*
   * Phase 2: keep sending packets (each one triggers an eviction + push in
   * the ring buffer) while a feedback thread concurrently calls
   * gst_tx_feedback_meta_set_tx_time(), which ends up in
   * rtp_twcc_stats_set_sock_ts() → _find_sentpacket().
   */
  ctx.sent_bufs = g_async_queue_new ();
  g_atomic_int_set (&ctx.sender_done, FALSE);
  feedback_thread = g_thread_new ("tx-feedback",
      _twcc_set_sock_ts_race_feedback_thread, &ctx);
  for (i = warmup_packets; i < total_packets; i++) {
    GstBuffer *buf = generate_twcc_send_buffer (i, i == total_packets - 1);
    send_res = session_harness_send_rtp (h, buf);
    if (send_res != GST_FLOW_OK)
      goto SET_SOCK_TS_RACE_CLEAR;
    buf = session_harness_pull_send_rtp (h);
    g_async_queue_push (ctx.sent_bufs, buf);
  }

SET_SOCK_TS_RACE_CLEAR:
  /* Signal the feedback thread to stop and join it before touching shared
   * state so we can safely read the warning counter and tear down. */
  g_atomic_int_set (&ctx.sender_done, TRUE);
  if (feedback_thread)
    g_thread_join (feedback_thread);

  /* Always restore process-wide debug state — even on assertion failure. */
  gst_debug_remove_log_function (_count_twcc_sock_ts_warns_log_func);
  gst_debug_set_default_threshold (level);

  if (ctx.sent_bufs)
    g_async_queue_unref (ctx.sent_bufs);
  session_harness_free (h);

  /* Defer assertions to after cleanup so global state is always restored. */
  fail_unless_equals_int64 (send_res, GST_FLOW_OK);
  /*
   * With the sent_packets_lock fix no "Unable to update send-time"
   * warnings should appear.  Without the fix the concurrent ring buffer
   * access causes _find_sentpacket() to occasionally miss a packet.
   */
  final_warn_count = g_atomic_int_get (&logged_sock_ts_warnings);
  fail_unless_equals_int (final_warn_count, 0);
}

GST_END_TEST;

/*
 * rtp_twcc_stats_set_sock_ts() writes SentPacket::socket_ts from the sink
 * thread while TWCC feedback processing reads it when computing windowed
 * stats. Meant to be run under ThreadSanitizer.
 */
GST_START_TEST (test_twcc_set_sock_ts_stats_race)
{
  SessionHarness *h_send = session_harness_new ();
  SessionHarness *h_recv = session_harness_new ();
  TwccSetSockTsRaceCtx ctx = { NULL, FALSE };
  GThread *feedback_thread;
  const guint batches = 20;
  const guint batch_size = 20;
  guint i, j;
  GstFlowReturn res = GST_FLOW_OK;

  session_harness_add_twcc_caps_for_pt (h_send, TEST_BUF_PT);
  session_harness_set_twcc_recv_ext_id (h_recv, TEST_TWCC_EXT_ID);

  ctx.sent_bufs = g_async_queue_new ();
  feedback_thread = g_thread_new ("tx-feedback",
      _twcc_set_sock_ts_race_feedback_thread, &ctx);

  for (i = 0; i < batches; i++) {
    for (j = 0; j < batch_size; j++) {
      GstBuffer *buf = generate_twcc_send_buffer (i * batch_size + j,
          j == batch_size - 1);
      res = session_harness_send_rtp (h_send, buf);
      if (res != GST_FLOW_OK)
        goto SET_SOCK_TS_STATS_RACE_CLEAR;
      buf = session_harness_pull_send_rtp (h_send);
      g_async_queue_push (ctx.sent_bufs, gst_buffer_ref (buf));
      res = session_harness_recv_rtp (h_recv, buf);
      if (res != GST_FLOW_OK)
        goto SET_SOCK_TS_STATS_RACE_CLEAR;
      session_harness_advance_and_crank (h_send, TEST_BUF_DURATION);
    }
    res = session_harness_recv_rtcp (h_send,
        session_harness_produce_twcc (h_recv));
    if (res != GST_FLOW_OK)
      goto SET_SOCK_TS_STATS_RACE_CLEAR;
  }

SET_SOCK_TS_STATS_RACE_CLEAR:
  /* Stop and join the feedback thread before asserting so a failure can't
   * leave it running against freed state. */
  g_atomic_int_set (&ctx.sender_done, TRUE);
  g_thread_join (feedback_thread);
  g_async_queue_unref (ctx.sent_bufs);

  session_harness_free (h_send);
  session_harness_free (h_recv);

  fail_unless_equals_int (res, GST_FLOW_OK);
}

GST_END_TEST;

GST_START_TEST (test_send_rtcp_instantly)
{
  SessionHarness *h = session_harness_new ();
  gboolean ret;
  const GstClockTime now = 123456789;

  /* advance the clock to "now" */
  gst_test_clock_set_time (h->testclock, now);

  /* verify the RTCP thread has not started */
  fail_unless_equals_int (0, gst_test_clock_peek_id_count (h->testclock));
  /* and that no RTCP has been pushed */
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h->rtcp_h));

  /* then ask explicitly to send RTCP with 0 timeout (now!) */
  g_signal_emit_by_name (h->internal_session, "send-rtcp-full", 0, &ret);
  /* this is TRUE due to ? */
  fail_unless (ret == TRUE);

  /* "crank" and verify RTCP now was sent */
  session_harness_crank_clock (h);
  gst_buffer_unref (session_harness_pull_rtcp (h));

  /* and check the time is "now" */
  fail_unless_equals_int64 (now, gst_clock_get_time (GST_CLOCK (h->testclock)));

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_send_bye_signal)
{
  SessionHarness *h = session_harness_new ();
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket rtcp_packet;
  guint32 ssrc;

  /* push a buffer to establish an internal source */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_send_rtp (h, generate_test_buffer (0, 0xDEADBEEF)));

  /* emit the signal to signal bye on all sources */
  g_signal_emit_by_name (h->session, "send-bye");

  session_harness_produce_rtcp (h, 1);
  buf = session_harness_pull_rtcp (h);

  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  /* our RTCP buffer has 3 packets */
  fail_unless_equals_int (3, gst_rtcp_buffer_get_packet_count (&rtcp));

  /* first a Sender Report */
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &rtcp_packet));
  fail_unless_equals_int (GST_RTCP_TYPE_SR,
      gst_rtcp_packet_get_type (&rtcp_packet));
  gst_rtcp_packet_sr_get_sender_info (&rtcp_packet, &ssrc, NULL, NULL,
      NULL, NULL);
  fail_unless_equals_int (0xDEADBEEF, ssrc);
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* then a SDES */
  fail_unless_equals_int (GST_RTCP_TYPE_SDES,
      gst_rtcp_packet_get_type (&rtcp_packet));
  fail_unless_equals_int (0xDEADBEEF,
      gst_rtcp_packet_sdes_get_ssrc (&rtcp_packet));
  fail_unless (gst_rtcp_packet_move_to_next (&rtcp_packet));

  /* and finally the BYE we asked for */
  fail_unless_equals_int (GST_RTCP_TYPE_BYE,
      gst_rtcp_packet_get_type (&rtcp_packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buf);
  session_harness_free (h);
}

GST_END_TEST;

static void
count_report_stats (G_GNUC_UNUSED GObject * object,
    G_GNUC_UNUSED GParamSpec * spec, gint * counter)
{
  *counter += 1;
}

static void
on_sending_rtcp_add_new_if_empty (G_GNUC_UNUSED GObject * rtpsession,
    GstBuffer * rtcp_buffer, G_GNUC_UNUSED gboolean is_early,
    G_GNUC_UNUSED gpointer user_data)
{
  if (gst_buffer_get_size (rtcp_buffer) == 0) {
    GstRTCPPacket packet;
    GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;

    gst_rtcp_buffer_map (rtcp_buffer, GST_MAP_READWRITE, &rtcp);

    gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_APP, &packet);
    gst_rtcp_packet_app_set_subtype (&packet, 1);
    gst_rtcp_packet_app_set_ssrc (&packet, 0x12345678);
    gst_rtcp_packet_app_set_name (&packet, "foo");

    gst_rtcp_buffer_unmap (&rtcp);
  }
}

GST_START_TEST (test_report_stats_only_on_regular_rtcp)
{
  SessionHarness *h = session_harness_new ();
  gint stats_callback_count = 0;
  gint i;

  g_object_set (h->internal_session, "probation", 1, "rtcp-reduced-size", TRUE,
      "stats-notify-min-interval", 3000, NULL);
  g_signal_connect (h->session, "notify::stats",
      G_CALLBACK (count_report_stats), &stats_callback_count);

  /* Not allowed to send empty packets, so need to add feedback */
  g_signal_connect (h->internal_session, "on-sending-rtcp",
      G_CALLBACK (on_sending_rtcp_add_new_if_empty), NULL);

  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, 0x12345678)));

  session_harness_produce_rtcp (h, 1);
  gst_buffer_unref (session_harness_pull_rtcp (h));
  fail_unless_equals_int (stats_callback_count, 1);

  /* send 10 rtcp-packets that should *not* generate stats */
  for (i = 0; i < 10; i++) {
    gboolean ret;
    g_signal_emit_by_name (h->internal_session, "send-rtcp-full", 0, &ret);
    session_harness_advance_and_crank (h, 10 * GST_MSECOND);
  }

  /* verify we have generated less than 3 stats for all these packets */
  fail_unless (stats_callback_count < 3);

  session_harness_free (h);
}

GST_END_TEST;

static void
copy_stats (GObject * object, G_GNUC_UNUSED GParamSpec * spec,
    GstStructure ** stats)
{
  g_object_get (object, "stats", stats, NULL);
}

static GstCaps *
rtpsession_request_pt_map (G_GNUC_UNUSED GstElement * element,
    G_GNUC_UNUSED guint pt, GstCaps * caps)
{
  return gst_caps_copy (caps);
}

GST_START_TEST (test_stats_transmission_duration)
{
  GstTestClock *testclock = GST_TEST_CLOCK (gst_test_clock_new ());
  GstElement *rtpsession;
  GstHarness *h, *h_rtp;
  GstStructure *stats = NULL;
  GValueArray *source_stats;
  gboolean stats_verified = FALSE;
  GstCaps *caps = generate_caps (TEST_BUF_PT);
  guint i;

  /* use testclock as the systemclock to capture the rtcp thread waits */
  gst_system_clock_set_default (GST_CLOCK (testclock));

  h = gst_harness_new_with_padnames ("rtpsession",
      "recv_rtcp_sink", "send_rtcp_src");
  h_rtp = gst_harness_new_with_element (h->element,
      "recv_rtp_sink", "recv_rtp_src");

  g_signal_connect (h->element, "notify::stats", G_CALLBACK (copy_stats),
      &stats);
  g_signal_connect (h->element, "request-pt-map",
      G_CALLBACK (rtpsession_request_pt_map), caps);

  /* Set probation=1 so that first packet is pushed through immediately. Makes
   * test simpler. */
  g_object_get (h->element, "internal-session", &rtpsession, NULL);
  g_object_set (rtpsession, "probation", 1, NULL);

  gst_harness_set_src_caps_str (h_rtp, "application/x-rtp");

  /* first frame has transmission duration of 20 ms */
  gst_test_clock_set_time (testclock, 0 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (0 * GST_MSECOND,
          0, 0 * TEST_BUF_CLOCK_RATE / 10));

  gst_test_clock_set_time (testclock, 10 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (10 * GST_MSECOND,
          1, 0 * TEST_BUF_CLOCK_RATE / 10));

  gst_test_clock_set_time (testclock, 20 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (20 * GST_MSECOND,
          2, 0 * TEST_BUF_CLOCK_RATE / 10));

  /* second frame has transmission duration of 0 ms */
  gst_test_clock_set_time (testclock, 100 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (100 * GST_MSECOND,
          3, 1 * TEST_BUF_CLOCK_RATE / 10));

  /* need third frame to register that second frame is finished */
  gst_test_clock_set_time (testclock, 200 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (200 * GST_MSECOND,
          4, 2 * TEST_BUF_CLOCK_RATE / 10));

  /* crank to get the stats */
  gst_test_clock_crank (testclock);
  while (stats == NULL)
    g_thread_yield ();
  fail_unless (stats != NULL);

  source_stats =
      g_value_get_boxed (gst_structure_get_value (stats, "source-stats"));
  fail_unless (source_stats);

  for (i = 0; i < source_stats->n_values; i++) {
    GstStructure *s =
        g_value_get_boxed (g_value_array_get_nth (source_stats, i));
    gboolean internal;
    gst_structure_get (s, "internal", G_TYPE_BOOLEAN, &internal, NULL);
    if (!internal) {
      GstClockTime avg_tdur, max_tdur;
      gst_structure_get (s,
          "avg-frame-transmission-duration", G_TYPE_UINT64, &avg_tdur,
          "max-frame-transmission-duration", G_TYPE_UINT64, &max_tdur, NULL);
      fail_unless_equals_int (max_tdur, 20 * GST_MSECOND);
      fail_unless_equals_int (avg_tdur, (0 + 1023 * 20 * GST_MSECOND) / 1024);
      stats_verified = TRUE;
      break;
    }
  }
  fail_unless (stats_verified);

  gst_structure_free (stats);

  gst_caps_unref (caps);
  gst_object_unref (testclock);
  gst_object_unref (rtpsession);
  gst_harness_teardown (h_rtp);
  gst_harness_teardown (h);

  /* Reset to default system clock */
  gst_system_clock_set_default (NULL);
}

GST_END_TEST;

GST_START_TEST (test_stats_transmission_duration_reordering)
{
  GstTestClock *testclock = GST_TEST_CLOCK (gst_test_clock_new ());
  GstElement *rtpsession;
  GstHarness *h, *h_rtp;
  GstStructure *stats = NULL;
  GValueArray *source_stats;
  gboolean stats_verified = FALSE;
  GstCaps *caps = generate_caps (TEST_BUF_PT);
  guint i;

  /* use testclock as the systemclock to capture the rtcp thread waits */
  gst_system_clock_set_default (GST_CLOCK (testclock));

  h = gst_harness_new_with_padnames ("rtpsession",
      "recv_rtcp_sink", "send_rtcp_src");
  h_rtp = gst_harness_new_with_element (h->element,
      "recv_rtp_sink", "recv_rtp_src");

  g_signal_connect (h->element, "notify::stats", G_CALLBACK (copy_stats),
      &stats);
  g_signal_connect (h->element, "request-pt-map",
      G_CALLBACK (rtpsession_request_pt_map), caps);

  /* Set probation=1 so that first packet is pushed through immediately. Makes
   * test simpler. */
  g_object_get (h->element, "internal-session", &rtpsession, NULL);
  g_object_set (rtpsession, "probation", 1, NULL);

  gst_harness_set_src_caps_str (h_rtp, "application/x-rtp");

  /* first frame has transmission duration of 20 ms */
  gst_test_clock_set_time (testclock, 0 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (0 * GST_MSECOND,
          0, 0 * TEST_BUF_CLOCK_RATE / 10));

  gst_test_clock_set_time (testclock, 50 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (50 * GST_MSECOND,
          1, 0 * TEST_BUF_CLOCK_RATE / 10));

  /* second frame comes before last packet of previous frame  */
  gst_test_clock_set_time (testclock, 100 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (100 * GST_MSECOND,
          3, 1 * TEST_BUF_CLOCK_RATE / 10));

  /* last packet of first frame arrives */
  gst_test_clock_set_time (testclock, 110 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (110 * GST_MSECOND,
          2, 0 * TEST_BUF_CLOCK_RATE / 10));

  /* need third frame to register that second frame is finished */
  gst_test_clock_set_time (testclock, 200 * GST_MSECOND);
  gst_harness_push (h_rtp, generate_test_buffer_timed (200 * GST_MSECOND,
          4, 2 * TEST_BUF_CLOCK_RATE / 10));

  /* crank to get the stats */
  gst_test_clock_crank (testclock);
  while (stats == NULL)
    g_thread_yield ();
  fail_unless (stats != NULL);

  source_stats =
      g_value_get_boxed (gst_structure_get_value (stats, "source-stats"));
  fail_unless (source_stats);

  for (i = 0; i < source_stats->n_values; i++) {
    GstStructure *s =
        g_value_get_boxed (g_value_array_get_nth (source_stats, i));
    gboolean internal;
    gst_structure_get (s, "internal", G_TYPE_BOOLEAN, &internal, NULL);
    if (!internal) {
      GstClockTime avg_tdur, max_tdur;
      gst_structure_get (s,
          "avg-frame-transmission-duration", G_TYPE_UINT64, &avg_tdur,
          "max-frame-transmission-duration", G_TYPE_UINT64, &max_tdur, NULL);
      /* the reordered packet will be ignored by stats becuase of
       * simplicity */
      fail_unless_equals_int (max_tdur, 50 * GST_MSECOND);
      fail_unless_equals_int (avg_tdur, (0 + 1023 * 50 * GST_MSECOND) / 1024);
      stats_verified = TRUE;
      break;
    }
  }
  fail_unless (stats_verified);

  gst_structure_free (stats);

  gst_caps_unref (caps);
  gst_object_unref (testclock);
  gst_object_unref (rtpsession);
  gst_harness_teardown (h_rtp);
  gst_harness_teardown (h);

  /* Reset to default system clock */
  gst_system_clock_set_default (NULL);
}

GST_END_TEST;

GST_START_TEST (test_sender_timeout)
{
  SessionHarness *h = session_harness_new ();
  GstFlowReturn res;
  GstBuffer *buf;
  GstCaps *caps;
  GstClockTime ts = 0, rtp_ts = 0;
  gint i;

  caps = generate_caps (TEST_BUF_PT);
  gst_caps_set_simple (caps, "ssrc", G_TYPE_UINT, TEST_BUF_SSRC, NULL);
  gst_harness_set_src_caps (h->send_rtp_h, caps);

  for (i = 0; i < 5; i++) {
    ts = i * TEST_BUF_DURATION;
    rtp_ts = i * TEST_RTP_TS_DURATION;
    buf = generate_test_buffer_timed (ts, i, rtp_ts);
    res = session_harness_send_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
    session_harness_crank_clock (h);
  }

  /* expect no timeout yet */
  fail_unless_equals_int (0, h->timeout_sender_ssrc);

  while (h->timeout_sender_ssrc == 0)
    session_harness_crank_clock (h);

  /* verify TEST_BUF_SSRC is reported as a timed out sender */
  fail_unless_equals_int (TEST_BUF_SSRC, h->timeout_sender_ssrc);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_recv_rtp_list_shared_buffer_list)
{
  /* Regression test: gst_rtp_session_chain_recv_rtp_list must make the
   * incoming buffer list writable before iterating over it, because the
   * processing callback sets *buffer = NULL to remove already-processed
   * entries. Without gst_buffer_list_make_writable() this corrupts any
   * other owner that still holds a ref on the same list. */
  SessionHarness *h = session_harness_new ();
  GstBufferList *list, *shared_ref;
  GstBuffer *buf;
  const guint num_buffers = 3;
  guint i;

  /* Set probation to 1 so that the very first buffer validates the source
   * and subsequent buffers are pushed through immediately. */
  g_object_set (h->internal_session, "probation", 1, NULL);

  /* Send one buffer first to pass probation for this SSRC. */
  fail_unless_equals_int (GST_FLOW_OK,
      session_harness_recv_rtp (h, generate_test_buffer (0, TEST_BUF_SSRC)));
  /* Pull the probation-passing buffer out. */
  buf = gst_harness_pull (h->recv_rtp_h);
  gst_buffer_unref (buf);

  /* Build a buffer list with sequential RTP buffers. */
  list = gst_buffer_list_new_sized (num_buffers);
  for (i = 0; i < num_buffers; i++) {
    gst_buffer_list_add (list, generate_test_buffer (1 + i, TEST_BUF_SSRC));
  }

  /* Take an extra ref so that the list is *not* writable when pushed.
   * Before the fix, this would cause the element to modify a shared
   * (non-writable) buffer list, leading to assertion failures or
   * memory corruption. */
  shared_ref = gst_buffer_list_ref (list);

  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push_list (h->recv_rtp_h, list));

  /* Verify that the output contains our buffers (as a buffer list). */
  {
    GstBufferList *out_list = gst_harness_pull_list (h->recv_rtp_h);
    fail_unless (out_list != NULL);
    fail_unless_equals_int (num_buffers, gst_buffer_list_length (out_list));
    gst_buffer_list_unref (out_list);
  }

  /* The shared ref must still be alive and have the original length.
   * Before the fix the entries would have been NULLed out in-place. */
  fail_unless_equals_int (num_buffers, gst_buffer_list_length (shared_ref));
  for (i = 0; i < num_buffers; i++) {
    fail_unless (gst_buffer_list_get (shared_ref, i) != NULL);
  }
  gst_buffer_list_unref (shared_ref);

  session_harness_free (h);
}

GST_END_TEST;

GST_START_TEST (test_rtpsession_recv_rtcp_chain_list)
{
  SessionHarness *h = session_harness_new ();
  GstBufferList *list;
  GstFlowReturn res;
  guint i;

  /* First send some RTP so the session knows about the SSRC */
  for (i = 0; i < 3; i++) {
    GstBuffer *buf = generate_test_buffer (i, 0xDEADBEEF);
    res = session_harness_recv_rtp (h, buf);
    fail_unless_equals_int (GST_FLOW_OK, res);
  }

  /* Create a buffer list with 3 RTCP SR packets */
  list = gst_buffer_list_new ();
  for (i = 0; i < 3; i++) {
    gst_buffer_list_add (list, generate_rtcp_sr_buffer (0xDEADBEEF));
  }

  /* Push the RTCP buffer list — should succeed */
  res = gst_harness_push_list (h->rtcp_h, list);
  fail_unless_equals_int (GST_FLOW_OK, res);

  session_harness_free (h);
}

GST_END_TEST;

/* An SR that is muxed with RTP (RFC 5761) comes in on recv_rtp_sink, while the
 * events for sync_src come from recv_rtcp_sink, which can have its own thread.
 * The returned harness has recv_rtcp_sink and sync_src. */
static GstHarness *
muxed_rtcp_harness_new (GstHarness ** h_rtp)
{
  GstHarness *h = gst_harness_new_with_padnames ("rtpsession",
      "recv_rtcp_sink", "sync_src");

  *h_rtp = gst_harness_new_with_element (h->element,
      "recv_rtp_sink", "recv_rtp_src");
  gst_harness_set_src_caps_str (*h_rtp, "application/x-rtp");

  return h;
}

static void
fail_unless_next_event (GstHarness * h, GstEventType type)
{
  GstEvent *event = gst_harness_try_pull_event (h);

  fail_unless (event != NULL);
  fail_unless_equals_string (GST_EVENT_TYPE_NAME (event),
      gst_event_type_get_name (type));
  gst_event_unref (event);
}

GST_START_TEST (test_muxed_rtcp_before_recv_rtcp_segment)
{
  GstHarness *h_rtp;
  GstHarness *h = muxed_rtcp_harness_new (&h_rtp);
  GstCaps *caps = gst_caps_new_empty_simple ("application/x-rtcp");
  GstSegment segment;

  /* a source on recv_rtcp_sink sends its segment only with its first buffer */
  fail_unless (gst_harness_push_event (h, gst_event_new_caps (caps)));
  gst_caps_unref (caps);
  fail_unless_next_event (h, GST_EVENT_STREAM_START);
  fail_unless_next_event (h, GST_EVENT_CAPS);

  /* the SR only gets the segment that is missing */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h_rtp, generate_rtcp_sr_buffer (TEST_BUF_SSRC)));
  fail_unless_next_event (h, GST_EVENT_SEGMENT);
  fail_unless_equals_int (0, gst_harness_events_in_queue (h));
  fail_unless_equals_int (1, gst_harness_buffers_in_queue (h));

  /* recv_rtcp_sink still gets its own segment and SR through */
  gst_segment_init (&segment, GST_FORMAT_TIME);
  fail_unless (gst_harness_push_event (h, gst_event_new_segment (&segment)));
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h, generate_rtcp_sr_buffer (TEST_BUF_SSRC)));
  fail_unless_next_event (h, GST_EVENT_SEGMENT);
  fail_unless_equals_int (0, gst_harness_events_in_queue (h));
  fail_unless_equals_int (2, gst_harness_buffers_in_queue (h));

  gst_harness_teardown (h_rtp);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_muxed_rtcp_after_recv_rtcp_flush)
{
  GstHarness *h_rtp;
  GstHarness *h = muxed_rtcp_harness_new (&h_rtp);

  gst_harness_set_src_caps_str (h, "application/x-rtcp");
  fail_unless_next_event (h, GST_EVENT_STREAM_START);
  fail_unless_next_event (h, GST_EVENT_CAPS);
  fail_unless_next_event (h, GST_EVENT_SEGMENT);

  /* nothing is missing */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h_rtp, generate_rtcp_sr_buffer (TEST_BUF_SSRC)));
  fail_unless_equals_int (0, gst_harness_events_in_queue (h));
  fail_unless_equals_int (1, gst_harness_buffers_in_queue (h));

  fail_unless (gst_harness_push_event (h, gst_event_new_flush_start ()));
  fail_unless (gst_harness_push_event (h, gst_event_new_flush_stop (TRUE)));
  fail_unless_next_event (h, GST_EVENT_FLUSH_START);
  fail_unless_next_event (h, GST_EVENT_FLUSH_STOP);

  /* the flush only removed the segment */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h_rtp, generate_rtcp_sr_buffer (TEST_BUF_SSRC)));
  fail_unless_next_event (h, GST_EVENT_SEGMENT);
  fail_unless_equals_int (0, gst_harness_events_in_queue (h));
  fail_unless_equals_int (2, gst_harness_buffers_in_queue (h));

  gst_harness_teardown (h_rtp);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_muxed_rtcp_after_recv_rtcp_eos)
{
  GstHarness *h_rtp;
  GstHarness *h = muxed_rtcp_harness_new (&h_rtp);
  GstCaps *caps = gst_caps_new_empty_simple ("application/x-rtcp");

  /* a source on recv_rtcp_sink can stop before it sends its segment */
  fail_unless (gst_harness_push_event (h, gst_event_new_caps (caps)));
  gst_caps_unref (caps);
  fail_unless (gst_harness_push_event (h, gst_event_new_eos ()));
  fail_unless_next_event (h, GST_EVENT_STREAM_START);
  fail_unless_next_event (h, GST_EVENT_CAPS);
  fail_unless_next_event (h, GST_EVENT_EOS);

  /* that must not stop the source on recv_rtp_sink */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h_rtp, generate_rtcp_sr_buffer (TEST_BUF_SSRC)));
  fail_unless_next_event (h, GST_EVENT_STREAM_START);
  fail_unless_next_event (h, GST_EVENT_SEGMENT);
  fail_unless_equals_int (0, gst_harness_events_in_queue (h));
  fail_unless_equals_int (1, gst_harness_buffers_in_queue (h));

  gst_harness_teardown (h_rtp);
  gst_harness_teardown (h);
}

GST_END_TEST;

typedef struct
{
  GstHarness *h;
  GThread *thread;
  GMutex lock;
  GCond cond;
  gboolean flush_started;
  gboolean flush_stopped;
} RecvRtcpFlushCtx;

static gpointer
_flush_recv_rtcp_thread (gpointer data)
{
  RecvRtcpFlushCtx *ctx = data;

  gst_harness_push_event (ctx->h, gst_event_new_flush_start ());
  g_mutex_lock (&ctx->lock);
  ctx->flush_started = TRUE;
  g_cond_signal (&ctx->cond);
  g_mutex_unlock (&ctx->lock);

  gst_harness_push_event (ctx->h, gst_event_new_flush_stop (TRUE));
  g_mutex_lock (&ctx->lock);
  ctx->flush_stopped = TRUE;
  g_cond_signal (&ctx->cond);
  g_mutex_unlock (&ctx->lock);

  return NULL;
}

/* Flushes recv_rtcp_sink while the thread with the SR is between sending the
 * segment and sending the SR */
static GstPadProbeReturn
_flush_recv_rtcp_probe (G_GNUC_UNUSED GstPad * pad, GstPadProbeInfo * info,
    gpointer data)
{
  RecvRtcpFlushCtx *ctx = data;
  gint64 end_time;

  if (GST_EVENT_TYPE (GST_PAD_PROBE_INFO_EVENT (info)) != GST_EVENT_SEGMENT)
    return GST_PAD_PROBE_OK;

  ctx->thread = g_thread_new ("flush-recv-rtcp", _flush_recv_rtcp_thread, ctx);

  g_mutex_lock (&ctx->lock);
  while (!ctx->flush_started)
    g_cond_wait (&ctx->cond, &ctx->lock);

  /* The flush-stop removes the segment, so it has to wait for us. Give it the
   * time to go wrong. */
  end_time = g_get_monotonic_time () + 100 * G_TIME_SPAN_MILLISECOND;
  while (!ctx->flush_stopped) {
    if (!g_cond_wait_until (&ctx->cond, &ctx->lock, end_time))
      break;
  }
  g_mutex_unlock (&ctx->lock);

  return GST_PAD_PROBE_REMOVE;
}

GST_START_TEST (test_muxed_rtcp_recv_rtcp_flush_race)
{
  GstHarness *h_rtp;
  GstHarness *h = muxed_rtcp_harness_new (&h_rtp);
  RecvRtcpFlushCtx ctx = { h, };
  GstPad *sync_src;

  g_mutex_init (&ctx.lock);
  g_cond_init (&ctx.cond);

  sync_src = gst_element_get_static_pad (h->element, "sync_src");
  gst_pad_add_probe (sync_src, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
      _flush_recv_rtcp_probe, &ctx, NULL);
  gst_object_unref (sync_src);

  /* the flush-start does not wait, so this SR is dropped */
  fail_unless_equals_int (GST_FLOW_FLUSHING,
      gst_harness_push (h_rtp, generate_rtcp_sr_buffer (TEST_BUF_SSRC)));
  g_thread_join (ctx.thread);
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h));

  /* the next SR gets a new segment */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h_rtp, generate_rtcp_sr_buffer (TEST_BUF_SSRC)));
  fail_unless_next_event (h, GST_EVENT_STREAM_START);
  fail_unless_next_event (h, GST_EVENT_CAPS);
  fail_unless_next_event (h, GST_EVENT_FLUSH_START);
  fail_unless_next_event (h, GST_EVENT_FLUSH_STOP);
  fail_unless_next_event (h, GST_EVENT_SEGMENT);
  fail_unless_equals_int (0, gst_harness_events_in_queue (h));
  fail_unless_equals_int (1, gst_harness_buffers_in_queue (h));

  g_mutex_clear (&ctx.lock);
  g_cond_clear (&ctx.cond);
  gst_harness_teardown (h_rtp);
  gst_harness_teardown (h);
}

GST_END_TEST;

/*
 * Verify that iterating sess->ssrcs to schedule NACK deadlines does not
 * race with concurrent insertion of new sources.
 *
 * Multiple threads push RTP from previously-unseen SSRCs, forcing
 * g_hash_table_insert() on sess->ssrcs, while the main thread floods
 * NACK requests that wake the RTCP thread and cause it to iterate the
 * same hash table inside rtp_session_on_timeout().
 *
 * The session must hold its lock for the entire iteration and only call
 * rtp_session_send_rtcp_with_deadline() after releasing it; otherwise
 * GLib detects the mid-iteration mutation and fires a version assertion.
 */

typedef struct
{
  GstElement *rtpsession;
  GstPad *recv_rtp_sinkpad;
  gint stop;
  guint32 ssrc_base;
} NackHashtableRaceCtx;

static GstBuffer *
_make_rtp_buffer (guint16 seqnum, guint32 ssrc)
{
  GstBuffer *buf;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  buf = gst_rtp_buffer_new_allocate (10, 0, 0);
  GST_BUFFER_PTS (buf) = seqnum * 20 * GST_MSECOND;
  GST_BUFFER_DTS (buf) = GST_BUFFER_PTS (buf);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);
  gst_rtp_buffer_set_payload_type (&rtp, 96);
  gst_rtp_buffer_set_seq (&rtp, seqnum);
  gst_rtp_buffer_set_timestamp (&rtp, seqnum * 160);
  gst_rtp_buffer_set_ssrc (&rtp, ssrc);
  gst_rtp_buffer_unmap (&rtp);

  return buf;
}

static gpointer
_nack_race_push_thread (gpointer data)
{
  NackHashtableRaceCtx *ctx = data;
  guint32 ssrc = (guint32) g_atomic_int_add (&ctx->ssrc_base, 100000) + 0x10000;
  guint i = 0;

  while (!g_atomic_int_get (&ctx->stop)) {
    GstBuffer *buf = _make_rtp_buffer (0, ssrc + i);
    gst_pad_push (ctx->recv_rtp_sinkpad, buf);
    i++;
  }

  return NULL;
}

static GstPadProbeReturn
_drop_buffer_probe (GstPad * pad, GstPadProbeInfo * info, gpointer user_data)
{
  return GST_PAD_PROBE_DROP;
}

GST_START_TEST (test_schedule_nack_hashtable_race)
{
  GstElement *rtpsession;
  GstPad *recv_rtp_sink, *recv_rtp_src, *send_rtcp_src;
  GstPad *rtp_srcpad, *rtp_sinkpad, *rtcp_sinkpad;
  GstCaps *caps;
  NackHashtableRaceCtx ctx;
  GThread *push_threads[4];
  guint i, t;
  const guint iterations = 5000;

  /* Reset system clock to real clock (undo any previous test's override) */
  gst_system_clock_set_default (NULL);

  rtpsession = gst_element_factory_make ("rtpsession", NULL);
  fail_unless (rtpsession != NULL);

  /* Request pads */
  recv_rtp_sink = gst_element_request_pad_simple (rtpsession, "recv_rtp_sink");
  fail_unless (recv_rtp_sink != NULL);
  send_rtcp_src = gst_element_request_pad_simple (rtpsession, "send_rtcp_src");
  fail_unless (send_rtcp_src != NULL);

  /* Get the recv_rtp_src pad (created when recv_rtp_sink was requested) */
  recv_rtp_src = gst_element_get_static_pad (rtpsession, "recv_rtp_src");
  fail_unless (recv_rtp_src != NULL);

  /* Create a srcpad to push RTP into recv_rtp_sink */
  rtp_srcpad = gst_pad_new ("rtp_src", GST_PAD_SRC);
  gst_pad_set_active (rtp_srcpad, TRUE);
  fail_unless (gst_pad_link (rtp_srcpad, recv_rtp_sink) == GST_PAD_LINK_OK);

  /* Create a sinkpad linked to recv_rtp_src (drop buffers, send upstream events) */
  rtp_sinkpad = gst_pad_new ("rtp_sink", GST_PAD_SINK);
  gst_pad_add_probe (rtp_sinkpad, GST_PAD_PROBE_TYPE_BUFFER,
      _drop_buffer_probe, NULL, NULL);
  gst_pad_set_active (rtp_sinkpad, TRUE);
  fail_unless (gst_pad_link (recv_rtp_src, rtp_sinkpad) == GST_PAD_LINK_OK);

  /* Create a sinkpad linked to send_rtcp_src (drop RTCP output) */
  rtcp_sinkpad = gst_pad_new ("rtcp_sink", GST_PAD_SINK);
  gst_pad_add_probe (rtcp_sinkpad, GST_PAD_PROBE_TYPE_BUFFER,
      _drop_buffer_probe, NULL, NULL);
  gst_pad_set_active (rtcp_sinkpad, TRUE);
  fail_unless (gst_pad_link (send_rtcp_src, rtcp_sinkpad) == GST_PAD_LINK_OK);

  /* Start the element with the real system clock */
  gst_element_set_state (rtpsession, GST_STATE_PLAYING);

  /* Send negotiation events on the srcpad */
  {
    GstSegment segment;
    gst_segment_init (&segment, GST_FORMAT_TIME);
    gst_pad_push_event (rtp_srcpad, gst_event_new_stream_start ("test-stream"));
    caps = gst_caps_new_simple ("application/x-rtp",
        "clock-rate", G_TYPE_INT, 8000, "payload", G_TYPE_INT, 96, NULL);
    gst_pad_push_event (rtp_srcpad, gst_event_new_caps (caps));
    gst_caps_unref (caps);
    gst_pad_push_event (rtp_srcpad, gst_event_new_segment (&segment));
  }

  /* Establish the NACK source: receive a few packets from 0xDEADBEEF */
  for (i = 0; i < 3; i++) {
    GstBuffer *buf = _make_rtp_buffer (i, 0xDEADBEEF);
    gst_pad_push (rtp_srcpad, buf);
  }

  /* Set up the push thread context */
  ctx.rtpsession = rtpsession;
  ctx.recv_rtp_sinkpad = rtp_srcpad;
  g_atomic_int_set (&ctx.stop, FALSE);
  ctx.ssrc_base = 0x10000;

  /* Start multiple push threads: continuously push packets from new SSRCs */
  for (t = 0; t < G_N_ELEMENTS (push_threads); t++) {
    gchar *name = g_strdup_printf ("nack-race-push-%u", t);
    push_threads[t] = g_thread_new (name, _nack_race_push_thread, &ctx);
    g_free (name);
  }

  /* Flood NACK requests to wake the RTCP thread repeatedly; each wake
   * triggers rtp_session_on_timeout() which iterates sess->ssrcs while
   * the push threads are inserting new sources concurrently. */
  for (i = 0; i < iterations; i++) {
    GstStructure *s;
    GstEvent *event;

    s = gst_structure_new ("GstRTPRetransmissionRequest",
        "running-time", GST_TYPE_CLOCK_TIME, GST_CLOCK_TIME_NONE,
        "ssrc", G_TYPE_UINT, (guint) 0xDEADBEEF,
        "seqnum", G_TYPE_UINT, (guint) (i % 3),
        "delay", G_TYPE_UINT, (guint) 0,
        "deadline", G_TYPE_UINT, (guint) 100,
        "avg-rtt", G_TYPE_UINT, (guint) 0, NULL);
    event = gst_event_new_custom (GST_EVENT_CUSTOM_UPSTREAM, s);
    /* Push upstream from the sinkpad connected to recv_rtp_src */
    gst_pad_push_event (rtp_sinkpad, event);
  }

  /* Stop all push threads */
  g_atomic_int_set (&ctx.stop, TRUE);
  for (t = 0; t < G_N_ELEMENTS (push_threads); t++)
    g_thread_join (push_threads[t]);

  gst_element_set_state (rtpsession, GST_STATE_NULL);

  gst_pad_set_active (rtp_srcpad, FALSE);
  gst_pad_set_active (rtp_sinkpad, FALSE);
  gst_pad_set_active (rtcp_sinkpad, FALSE);
  gst_object_unref (rtp_srcpad);
  gst_object_unref (rtp_sinkpad);
  gst_object_unref (rtcp_sinkpad);
  gst_object_unref (recv_rtp_sink);
  gst_object_unref (recv_rtp_src);
  gst_object_unref (send_rtcp_src);
  gst_object_unref (rtpsession);
}

GST_END_TEST;

static Suite *
rtpsession_suite (void)
{
  Suite *s = suite_create ("rtpsession");
  TCase *tc_chain = tcase_create ("general");

  suite_add_tcase (s, tc_chain);
  tcase_add_test (tc_chain, test_multiple_ssrc_rr);
  tcase_add_test (tc_chain, test_multiple_senders_roundrobin_rbs);
  tcase_add_test (tc_chain, test_no_rbs_for_internal_senders);
  tcase_add_test (tc_chain, test_internal_sources_timeout);
  tcase_add_test (tc_chain, test_internal_sources_timeout_rtcp_sr);
  tcase_add_test (tc_chain, test_internal_sources_timeout_rtcp_rr);
  tcase_add_test (tc_chain, test_internal_source_timeout_race);

  tcase_add_test (tc_chain, test_receive_rtcp_app_packet);
  tcase_add_test (tc_chain, test_dont_lock_on_stats);
  tcase_add_test (tc_chain, test_ignore_suspicious_bye);
  tcase_add_test (tc_chain, test_rr_stats_assignment);

  tcase_add_test (tc_chain, test_ssrc_collision_when_sending);
  tcase_add_test (tc_chain, test_ssrc_collision_when_sending_loopback);
  tcase_add_test (tc_chain, test_ssrc_collision_when_receiving);
  tcase_add_test (tc_chain, test_ssrc_collision_third_party);
  tcase_add_test (tc_chain, test_ssrc_collision_third_party_disable);
  tcase_add_test (tc_chain, test_ssrc_collision_third_party_favor_new);
  tcase_add_test (tc_chain,
      test_ssrc_collision_never_send_on_non_internal_source);

  tcase_add_test (tc_chain, test_request_fir);
  tcase_add_test (tc_chain, test_request_pli);
  tcase_add_test (tc_chain, test_request_fir_after_pli_in_caps);
  tcase_add_test (tc_chain, test_request_nack);
  tcase_add_test (tc_chain, test_request_multiple_ooo_nack);
  tcase_add_test (tc_chain, test_request_nack_surplus);
  tcase_add_test (tc_chain, test_request_nack_packing);
  tcase_add_test (tc_chain, test_illegal_rtcp_fb_packet);
  tcase_add_test (tc_chain, test_illegal_rtcp_type_packet);
  tcase_add_loop_test (tc_chain, test_receive_nack_padding, 0,
      G_N_ELEMENTS (nack_padding_cases));
  tcase_add_loop_test (tc_chain, test_receive_fir_padding, 0,
      G_N_ELEMENTS (fir_padding_cases));
  tcase_add_loop_test (tc_chain, test_receive_feedback_copy_failure, 0, 2);
  tcase_add_test (tc_chain, test_feedback_rtcp_race);
  tcase_add_test (tc_chain, test_receive_regular_pli);
  tcase_add_test (tc_chain, test_receive_pli_no_sender_ssrc);
  tcase_add_loop_test (tc_chain, test_receive_pli_padding, 0, 2);
  tcase_add_loop_test (tc_chain, test_receive_key_unit_several_ssrcs, 0, 2);
  tcase_add_test (tc_chain, test_receive_key_unit_throttled_per_ssrc);
  tcase_add_test (tc_chain,
      test_receive_key_unit_throttled_per_ssrc_interleaved);
  tcase_add_test (tc_chain, test_receive_key_unit_two_requesters);
  tcase_add_test (tc_chain, test_receive_key_unit_fir_several_ssrcs);
  tcase_add_test (tc_chain, test_receive_key_unit_unknown_rtt);
  tcase_add_test (tc_chain, test_receive_key_unit_rtt_capped);
  tcase_add_test (tc_chain, test_receive_key_unit_no_sender_ssrc);
  tcase_add_test (tc_chain, test_receive_key_unit_not_our_ssrc);
  tcase_add_loop_test (tc_chain, test_receive_key_unit_rtt_source, 0, 2);
  tcase_add_test (tc_chain, test_receive_key_unit_stream_replacement);
  tcase_add_test (tc_chain, test_rtcp_key_unit_max_delay_property);
  tcase_add_loop_test (tc_chain, test_request_key_unit_after_early_rtcp, 0, 8);
  tcase_add_loop_test (tc_chain, test_request_key_unit_first_rtcp, 0, 8);
  tcase_add_loop_test (tc_chain,
      test_request_key_unit_several_ssrcs_instantly, 0, 4);
  tcase_add_loop_test (tc_chain, test_request_fir_instantly, 0, 2);
  tcase_add_loop_test (tc_chain, test_request_key_unit_instantly_regular_rtcp,
      0, 2);
  tcase_add_loop_test (tc_chain, test_request_nack_after_key_unit, 0, 2);
  tcase_add_test (tc_chain, test_dont_send_rtcp_while_idle);
  tcase_add_test (tc_chain, test_send_rtcp_when_signalled);
  tcase_add_test (tc_chain, test_change_sent_sdes);
  tcase_add_test (tc_chain, test_disable_sr_timestamp);
  tcase_add_test (tc_chain, test_on_sending_nacks);
  tcase_add_test (tc_chain, test_disable_probation);
  tcase_add_test (tc_chain, test_request_late_nack);
  tcase_add_test (tc_chain, test_clear_pt_map_stress);
  tcase_add_test (tc_chain, test_packet_rate);
  tcase_add_test (tc_chain, test_stepped_packet_rate);
  tcase_add_test (tc_chain, test_creating_srrr);

  /* twcc */
  tcase_add_loop_test (tc_chain, test_twcc_header_and_run_length,
      0, G_N_ELEMENTS (twcc_header_and_run_length_test_data));
  tcase_add_test (tc_chain, test_twcc_run_length_max);
  tcase_add_test (tc_chain, test_twcc_run_length_min);
  tcase_add_test (tc_chain, test_twcc_1_bit_status_vector);
  tcase_add_test (tc_chain, test_twcc_2_bit_status_vector);
  tcase_add_test (tc_chain, test_twcc_2_bit_over_capacity);
  tcase_add_test (tc_chain, test_twcc_2_bit_full_status_vector);
  tcase_add_test (tc_chain, test_twcc_status_vector_split_large_delta);
  tcase_add_test (tc_chain, test_twcc_status_vector_split_with_gap);
  tcase_add_test (tc_chain, test_twcc_status_vector_split_into_three);
  tcase_add_loop_test (tc_chain, test_twcc_various_gaps, 0, 50);
  tcase_add_test (tc_chain, test_twcc_negative_delta);
  tcase_add_test (tc_chain, test_twcc_seqnum_wrap);
  tcase_add_test (tc_chain, test_twcc_seqnum_wrap_with_loss);
  tcase_add_test (tc_chain, test_twcc_huge_seqnum_gap);
  tcase_add_test (tc_chain, test_twcc_double_packets);
  tcase_add_test (tc_chain, test_twcc_duplicate_seqnums);
  tcase_add_test (tc_chain, test_twcc_duplicate_previous_seqnums);
  tcase_add_test (tc_chain, test_twcc_missing_packet_duplicates_last);
  tcase_add_test (tc_chain, test_twcc_multiple_markers);
  tcase_add_test (tc_chain, test_twcc_no_marker_and_gaps);
  tcase_add_test (tc_chain, test_twcc_bad_rtcp);
  tcase_add_loop_test (tc_chain, test_twcc_feedback_bounds, 0,
      G_N_ELEMENTS (twcc_feedback_bounds_cases));
  tcase_add_test (tc_chain, test_twcc_feedback_compact_runs);
  tcase_add_loop_test (tc_chain, test_twcc_feedback_padding, 0,
      G_N_ELEMENTS (twcc_feedback_padding_cases));
  tcase_add_test (tc_chain, test_twcc_delta_ts_rounding);
  tcase_add_test (tc_chain, test_twcc_double_gap);
  tcase_add_test (tc_chain, test_twcc_recv_packets_reordered);
  tcase_add_test (tc_chain, test_twcc_recv_packets_reordered_and_lost);
  tcase_add_test (tc_chain,
      test_twcc_recv_packets_reordered_within_report_interval);
  tcase_add_test (tc_chain, test_twcc_reordering_send_recv);
  tcase_add_test (tc_chain, test_twcc_recv_late_packet_fb_pkt_count_wrap);
  tcase_add_test (tc_chain, test_twcc_recv_rtcp_reordered);
  tcase_add_loop_test (tc_chain, test_twcc_packet_event, 0, 2);
  tcase_add_test (tc_chain, test_twcc_no_exthdr_in_buffer);
  tcase_add_test (tc_chain, test_twcc_send_and_recv);
  tcase_add_test (tc_chain, test_twcc_multiple_payloads_below_window);
  tcase_add_loop_test (tc_chain, test_twcc_feedback_interval, 0,
      G_N_ELEMENTS (test_twcc_feedback_interval_ctx));
  tcase_add_test (tc_chain, test_twcc_feedback_interval_new_internal_source);
  tcase_add_test (tc_chain, test_twcc_feedback_count_wrap);
  tcase_add_test (tc_chain, test_twcc_feedback_old_seqnum);
  tcase_add_test (tc_chain, test_twcc_reference_time_wrap);
  tcase_add_test (tc_chain, test_twcc_reference_time_wrap_start_negative);
  tcase_add_test (tc_chain, test_twcc_stats_rtx_recover_lost);
  tcase_add_test (tc_chain, test_twcc_parse_fci_robustness);
  tcase_add_test (tc_chain, test_twcc_stats_no_rtx_no_recover);
  tcase_add_test (tc_chain, test_twcc_stats_long_rtx_recover);
  tcase_add_test (tc_chain, test_twcc_stats_rtx_recover_not_lost_stuff);
  tcase_add_test (tc_chain, test_twcc_stats_block_fec_recover);
  tcase_add_test (tc_chain, test_twcc_stats_dod);
  tcase_add_test (tc_chain, test_twcc_feedback_max_sent_packets);
  tcase_add_test (tc_chain, test_twcc_feedback_wraparound);
  tcase_add_test (tc_chain, test_twcc_reordered_feedback);
  tcase_add_test (tc_chain, test_twcc_non_twcc_pkts_does_not_mark_loss);
  tcase_add_test (tc_chain, test_twcc_non_twcc_pt_no_twcc_seqnum);
  tcase_add_test (tc_chain, test_twcc_overwrites_exthdr_seqnum_if_present);
  tcase_add_test (tc_chain, test_twcc_sent_packets_wrap);
  tcase_add_test (tc_chain, test_twcc_send_rtp_list_meta_per_buffer);
  tcase_add_test (tc_chain, test_send_rtp_mixed_ssrc_list_per_source_stats);
  tcase_add_test (tc_chain, test_send_rtp_mixed_ssrc_list_drops_colliding_runs);
  tcase_add_test (tc_chain, test_send_rtp_mixed_ssrc_list_all_runs_collide);
  tcase_add_test (tc_chain, test_send_rtp_mixed_ssrc_list_ntp64_per_buffer);
  tcase_add_test (tc_chain, test_send_rtp_mixed_ssrc_list_run_without_pts);
  tcase_add_test (tc_chain, test_send_rtp_mixed_ssrc_list_first_without_pts);
  tcase_add_test (tc_chain, test_twcc_send_rtp_mixed_list_colliding_run);
  tcase_add_test (tc_chain, test_twcc_stats_mixed_ssrc_list);
  tcase_add_test (tc_chain, test_twcc_stats_queueing_slope_one_list);
  tcase_add_test (tc_chain, test_twcc_send_rtp_list_mixed_pt);
  tcase_add_test (tc_chain, test_twcc_keep_queue_size);
  tcase_add_test (tc_chain, test_twcc_seqnum_wrap_gap_detection);
  tcase_add_test (tc_chain, test_twcc_feedback_beyond_sent);
  tcase_add_test (tc_chain, test_twcc_feedback_beyond_sent_keeps_loss);
  tcase_add_test (tc_chain, test_twcc_feedback_outside_sent);
  tcase_add_test (tc_chain, test_twcc_feedback_beyond_sent_then_gap);
  tcase_add_test (tc_chain, test_twcc_set_sock_ts_race);
  tcase_add_test (tc_chain, test_twcc_set_sock_ts_stats_race);

  tcase_add_test (tc_chain, test_send_rtcp_instantly);
  tcase_add_test (tc_chain, test_send_bye_signal);
  tcase_add_test (tc_chain, test_report_stats_only_on_regular_rtcp);
  tcase_add_test (tc_chain, test_stats_transmission_duration);
  tcase_add_test (tc_chain, test_stats_transmission_duration_reordering);
  tcase_add_test (tc_chain, test_sender_timeout);
  tcase_add_test (tc_chain, test_recv_rtp_list_shared_buffer_list);
  tcase_add_test (tc_chain, test_rtpsession_recv_rtcp_chain_list);
  tcase_add_test (tc_chain, test_muxed_rtcp_before_recv_rtcp_segment);
  tcase_add_test (tc_chain, test_muxed_rtcp_after_recv_rtcp_flush);
  tcase_add_test (tc_chain, test_muxed_rtcp_after_recv_rtcp_eos);
  tcase_add_test (tc_chain, test_muxed_rtcp_recv_rtcp_flush_race);
  tcase_add_test (tc_chain, test_schedule_nack_hashtable_race);
  return s;
}

GST_CHECK_MAIN (rtpsession);
