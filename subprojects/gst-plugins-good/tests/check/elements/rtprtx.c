/* GStreamer
 *
 * Copyright (C) 2013 Collabora Ltd.
 *   @author Julien Isorce <julien.isorce@collabora.co.uk>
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
#include <gst/check/gstcheck.h>
#include <gst/check/gstharness.h>
#include <gst/rtp/rtp.h>
#include <gst/rtp/gstrtprepairmeta.h>

#define check_repairmeta(buf, ssrc_, seqnum_)                                        \
  G_STMT_START {                                                                     \
    GstRTPRepairMeta *repmeta = gst_rtp_repair_meta_get (buf);                \
    fail_unless (repmeta != NULL);                                                   \
    fail_unless (repmeta->ssrc == (guint32)(ssrc_));                                 \
    fail_unless (repmeta->seqnums->len == 1);                                        \
    fail_unless (g_array_index (repmeta->seqnums, guint16, 0) == (guint16)(seqnum_));\
  } G_STMT_END


#define verify_buf(buf, is_rtx, expected_ssrc, expted_pt, expected_seqnum,       \
                   orig_ssrc, orig_seqnum)                                       \
  G_STMT_START {                                                                 \
    GstRTPBuffer _rtp = GST_RTP_BUFFER_INIT;                                     \
    fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &_rtp));                 \
    fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&_rtp), expected_ssrc);     \
    fail_unless_equals_int (gst_rtp_buffer_get_payload_type (&_rtp), expted_pt); \
    if (!(is_rtx)) {                                                             \
      fail_unless_equals_int (gst_rtp_buffer_get_seq (&_rtp), expected_seqnum);  \
    } else {                                                                     \
      /* Don't check rtx repair meta on stuffing */                              \
      if ((gint64)(orig_ssrc)-1 >= -1 && (gint64)(orig_seqnum)-1 >= -1) {        \
        check_repairmeta (buf, orig_ssrc, orig_seqnum);      \
      }                                                                          \
      fail_unless_equals_int (GST_READ_UINT16_BE (gst_rtp_buffer_get_payload     \
              (&_rtp)), expected_seqnum);                                        \
      fail_unless (GST_BUFFER_FLAG_IS_SET (buf,                                  \
          GST_RTP_BUFFER_FLAG_RETRANSMISSION));                                  \
    }                                                                            \
    gst_rtp_buffer_unmap (&_rtp);                                                \
  } G_STMT_END

#define pull_and_verify(h, is_rtx, expected_ssrc, expted_pt, expected_seqnum, \
                        orig_ssrc, orig_seqnum)                               \
  G_STMT_START {                                                              \
    GstBuffer *_buf = gst_harness_pull (h);                                   \
    verify_buf (_buf, is_rtx, expected_ssrc, expted_pt, expected_seqnum,      \
                orig_ssrc, orig_seqnum);                                      \
    gst_buffer_unref (_buf);                                                  \
  } G_STMT_END

#define push_pull_and_verify(h, buf, is_rtx, expected_ssrc, expted_pt, expected_seqnum, \
                             orig_ssrc, orig_seqnum)                                    \
  G_STMT_START {                                                                        \
    gst_harness_push (h, buf);                                                          \
    pull_and_verify (h, is_rtx, expected_ssrc, expted_pt, expected_seqnum,              \
                     orig_ssrc, orig_seqnum);                                           \
  } G_STMT_END

static GstEvent *
create_rtx_event (guint32 ssrc, guint8 payload_type, guint16 seqnum)
{
  return gst_event_new_custom (GST_EVENT_CUSTOM_UPSTREAM,
      gst_structure_new ("GstRTPRetransmissionRequest",
          "seqnum", G_TYPE_UINT, seqnum,
          "ssrc", G_TYPE_UINT, ssrc,
          "payload-type", G_TYPE_UINT, payload_type, NULL));
}

static void
compare_rtp_packets (GstBuffer * a, GstBuffer * b)
{
  GstRTPBuffer rtp_a = GST_RTP_BUFFER_INIT;
  GstRTPBuffer rtp_b = GST_RTP_BUFFER_INIT;

  gst_rtp_buffer_map (a, GST_MAP_READ, &rtp_a);
  gst_rtp_buffer_map (b, GST_MAP_READ, &rtp_b);

  fail_unless_equals_int (gst_rtp_buffer_get_header_len (&rtp_a),
      gst_rtp_buffer_get_header_len (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_version (&rtp_a),
      gst_rtp_buffer_get_version (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtp_a),
      gst_rtp_buffer_get_ssrc (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_seq (&rtp_a),
      gst_rtp_buffer_get_seq (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_csrc_count (&rtp_a),
      gst_rtp_buffer_get_csrc_count (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_marker (&rtp_a),
      gst_rtp_buffer_get_marker (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_payload_type (&rtp_a),
      gst_rtp_buffer_get_payload_type (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_timestamp (&rtp_a),
      gst_rtp_buffer_get_timestamp (&rtp_b));
  fail_unless_equals_int (gst_rtp_buffer_get_extension (&rtp_a),
      gst_rtp_buffer_get_extension (&rtp_b));

  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp_a),
      gst_rtp_buffer_get_payload_len (&rtp_b));
  fail_unless_equals_int (memcmp (gst_rtp_buffer_get_payload (&rtp_a),
          gst_rtp_buffer_get_payload (&rtp_b),
          gst_rtp_buffer_get_payload_len (&rtp_a)), 0);

  if (gst_rtp_buffer_get_extension (&rtp_a)) {
    guint16 ext_bits_a, ext_bits_b;
    guint8 *ext_data_a, *ext_data_b;
    guint wordlen_a, wordlen_b;

    fail_unless_equals_int (TRUE, gst_rtp_buffer_get_extension_data (&rtp_a,
            &ext_bits_a, (gpointer) & ext_data_a, &wordlen_a));
    fail_unless_equals_int (TRUE, gst_rtp_buffer_get_extension_data (&rtp_b,
            &ext_bits_b, (gpointer) & ext_data_b, &wordlen_b));
    fail_unless_equals_int (ext_bits_a, ext_bits_b);
    fail_unless_equals_int (wordlen_a, wordlen_b);
    fail_unless_equals_int (0, memcmp (ext_data_a, ext_data_b, wordlen_a * 4));
  }

  gst_rtp_buffer_unmap (&rtp_a);
  gst_rtp_buffer_unmap (&rtp_b);
}

static GstRTPBuffer *
create_rtp_buffer_ex (guint32 ssrc, guint8 payload_type, guint16 seqnum,
    guint32 timestamp, guint payload_size)
{
  GstRTPBuffer *ret = g_new0 (GstRTPBuffer, 1);
  GstBuffer *buf = gst_rtp_buffer_new_allocate (payload_size, 0, 0);

  gst_rtp_buffer_map (buf, GST_MAP_WRITE, ret);
  gst_rtp_buffer_set_ssrc (ret, ssrc);
  gst_rtp_buffer_set_payload_type (ret, payload_type);
  gst_rtp_buffer_set_seq (ret, seqnum);
  gst_rtp_buffer_set_timestamp (ret, (guint32) timestamp);
  memset (gst_rtp_buffer_get_payload (ret), 0, payload_size);
  return ret;
}

static GstBuffer *
create_rtp_buffer_with_payload_size (guint32 ssrc, guint8 payload_type,
    guint16 seqnum, guint payload_size)
{
  guint64 timestamp = gst_util_uint64_scale_int (seqnum, 90000, 30);
  GstRTPBuffer *rtpbuf = create_rtp_buffer_ex (ssrc, payload_type, seqnum,
      (guint32) timestamp, payload_size);
  GstBuffer *ret = rtpbuf->buffer;

  memset (gst_rtp_buffer_get_payload (rtpbuf), 0x29, payload_size);

  gst_rtp_buffer_unmap (rtpbuf);
  g_free (rtpbuf);
  return ret;
}

static GstBuffer *
create_rtp_buffer_with_twcc_ext (guint32 ssrc, guint8 payload_type,
    guint16 seqnum, guint payload_size, guint8 twcc_ext_id, guint16 twcc_seqnum)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf =
      create_rtp_buffer_with_payload_size (ssrc, payload_type, seqnum,
      payload_size);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  if (twcc_ext_id > 0) {
    guint8 twcc_seqnum_be[2];
    GST_WRITE_UINT16_BE (twcc_seqnum_be, twcc_seqnum);
    gst_rtp_buffer_add_extension_onebyte_header (&rtp, twcc_ext_id,
        twcc_seqnum_be, sizeof (twcc_seqnum_be));
  }

  gst_rtp_buffer_unmap (&rtp);

  return buf;
}

static gint16
read_twcc_seqnum (GstBuffer * buf, guint8 twcc_ext_id)
{
  gint16 twcc_seqnum;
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
create_rtp_buffer (guint32 ssrc, guint8 payload_type, guint16 seqnum)
{
  return create_rtp_buffer_with_payload_size (ssrc, payload_type, seqnum, 29);
}

static GstBuffer *
create_rtp_buffer_with_timestamp (guint32 ssrc, guint8 payload_type,
    guint16 seqnum, guint32 timestamp, GstClockTime pts)
{
  guint payload_size = 29;
  GstRTPBuffer *rtpbuf = create_rtp_buffer_ex (ssrc, payload_type, seqnum,
      timestamp, payload_size);
  GstBuffer *ret = rtpbuf->buffer;

  memset (gst_rtp_buffer_get_payload (rtpbuf), 0x29, payload_size);

  gst_rtp_buffer_unmap (rtpbuf);
  g_free (rtpbuf);

  GST_BUFFER_PTS (ret) = pts;

  return ret;
}

static GstStructure *
create_rtx_map (const gchar * name, guint key, guint value)
{
  gchar *key_str = g_strdup_printf ("%u", key);
  GstStructure *s = gst_structure_new (name,
      key_str, G_TYPE_UINT, value, NULL);
  g_free (key_str);
  return s;
}

GST_START_TEST (test_rtxsend_basic)
{
  const guint32 main_ssrc = 1234567;
  const guint main_pt = 96;
  const guint32 rtx_ssrc = 7654321;
  const guint rtx_pt = 106;

  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstStructure *ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", main_ssrc, rtx_ssrc);
  GstStructure *pt_map =
      create_rtx_map ("application/x-rtp-pt-map", main_pt, rtx_pt);

  g_object_set (h->element, "ssrc-map", ssrc_map, NULL);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* push a packet */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h, create_rtp_buffer (main_ssrc, main_pt, 0)));

  /* and check it came through */
  pull_and_verify (h, FALSE, main_ssrc, main_pt, 0, 0, 0);

  /* now request this packet as rtx */
  gst_harness_push_upstream_event (h, create_rtx_event (main_ssrc, main_pt, 0));

  /* and verify we got an rtx-packet for it */
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 0, main_ssrc, 0);

  gst_structure_free (ssrc_map);
  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsend_disabled_enabled_disabled)
{
  const guint32 main_ssrc = 1234567;
  const guint main_pt = 96;
  const guint32 rtx_ssrc = 7654321;
  const guint rtx_pt = 106;

  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstStructure *ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", main_ssrc, rtx_ssrc);
  GstStructure *pt_map =
      create_rtx_map ("application/x-rtp-pt-map", main_pt, rtx_pt);
  GstStructure *empty_pt_map =
      gst_structure_new_empty ("application/x-rtp-pt-map");

  /* set ssrc-map, but not pt-map, making the element work in passthrough */
  g_object_set (h->element, "ssrc-map", ssrc_map, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* push, pull, request-rtx, verify nothing arrives */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h, create_rtp_buffer (main_ssrc, main_pt, 0)));
  pull_and_verify (h, FALSE, main_ssrc, main_pt, 0, 0, 0);
  gst_harness_push_upstream_event (h, create_rtx_event (main_ssrc, main_pt, 0));
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h));
  /* verify there is no task on the rtxsend srcpad */
  fail_unless (GST_PAD_TASK (GST_PAD_PEER (h->sinkpad)) == NULL);

  /* now enable rtx by setting the pt-map */
  g_object_set (h->element, "payload-type-map", pt_map, NULL);

  /* push, pull, request rtx, pull rtx */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h, create_rtp_buffer (main_ssrc, main_pt, 1)));
  pull_and_verify (h, FALSE, main_ssrc, main_pt, 1, 0, 0);
  gst_harness_push_upstream_event (h, create_rtx_event (main_ssrc, main_pt, 1));
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 1, main_ssrc, 1);
  /* verify there is a task on the rtxsend srcpad */
  fail_unless (GST_PAD_TASK (GST_PAD_PEER (h->sinkpad)) != NULL);

  /* now enable disable rtx agian by setting an empty pt-map */
  g_object_set (h->element, "payload-type-map", empty_pt_map, NULL);

  /* push, pull, request-rtx, verify nothing arrives */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push (h, create_rtp_buffer (main_ssrc, main_pt, 2)));
  pull_and_verify (h, FALSE, main_ssrc, main_pt, 2, 0, 0);
  gst_harness_push_upstream_event (h, create_rtx_event (main_ssrc, main_pt, 2));
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h));
  /* verify the task is gone again */
  fail_unless (GST_PAD_TASK (GST_PAD_PEER (h->sinkpad)) == NULL);

  gst_structure_free (ssrc_map);
  gst_structure_free (pt_map);
  gst_structure_free (empty_pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsend_configured_not_playing_cleans_up)
{
  GstElement *rtxsend = gst_element_factory_make ("rtprtxsend", NULL);
  GstStructure *ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", 123, 96);
  GstStructure *pt_map = create_rtx_map ("application/x-rtp-pt-map", 321, 106);

  g_object_set (rtxsend, "ssrc-map", ssrc_map, NULL);
  g_object_set (rtxsend, "payload-type-map", pt_map, NULL);
  gst_structure_free (ssrc_map);
  gst_structure_free (pt_map);

  g_usleep (G_USEC_PER_SEC);

  gst_object_unref (rtxsend);
}

GST_END_TEST;

/* Creates an RTP packet as payloaders do, with the payload in its own
 * read-only memory wrapping @payload. */
static GstBuffer *
create_rtp_buffer_with_payload_memory (guint32 ssrc, guint8 payload_type,
    guint16 seqnum, guint8 csrc_count, guint8 * payload, gsize payload_size)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf = gst_rtp_buffer_new_allocate (0, 0, csrc_count);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  gst_rtp_buffer_set_ssrc (&rtp, ssrc);
  gst_rtp_buffer_set_payload_type (&rtp, payload_type);
  gst_rtp_buffer_set_seq (&rtp, seqnum);
  gst_rtp_buffer_unmap (&rtp);

  gst_buffer_append_memory (buf, gst_memory_new_wrapped
      (GST_MEMORY_FLAG_READONLY, payload, payload_size, 0, payload_size, NULL,
          NULL));

  return buf;
}

/* Checks that the payload of @rtxbuf after the OSN is @payload itself, not a
 * copy of it. */
static void
check_rtx_payload_shared (GstBuffer * rtxbuf, const guint8 * payload,
    gsize payload_size)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstMemory *mem;
  GstMapInfo map;
  guint idx, length;
  gsize offset, skip;

  /* doesn't map the payload, which would merge its memories */
  fail_unless (gst_rtp_buffer_map (rtxbuf, GST_MAP_READ, &rtp));
  fail_unless_equals_uint64 (gst_rtp_buffer_get_payload_len (&rtp),
      2 + payload_size);
  offset = gst_rtp_buffer_get_header_len (&rtp) + 2;
  gst_rtp_buffer_unmap (&rtp);

  fail_unless (gst_buffer_find_memory (rtxbuf, offset, payload_size, &idx,
          &length, &skip));
  fail_unless_equals_int (length, 1);
  mem = gst_buffer_peek_memory (rtxbuf, idx);
  fail_unless (gst_memory_map (mem, &map, GST_MAP_READ));
  fail_unless (map.data + skip == payload);
  gst_memory_unmap (mem, &map);
}

GST_START_TEST (test_rtxsend_shares_payload)
{
  const guint32 main_ssrc = 1234567;
  const guint main_pt = 96;
  const guint32 rtx_ssrc = 7654321;
  const guint rtx_pt = 106;
  static guint8 payload[100];
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf;
  gpointer ext_data;
  guint ext_size;
  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstStructure *ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", main_ssrc, rtx_ssrc);
  GstStructure *pt_map =
      create_rtx_map ("application/x-rtp-pt-map", main_pt, rtx_pt);

  g_object_set (h->element, "ssrc-map", ssrc_map, NULL);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  memset (payload, 0x29, sizeof (payload));
  buf = create_rtp_buffer_with_payload_memory (main_ssrc, main_pt, 5, 1,
      payload, sizeof (payload));
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  gst_rtp_buffer_set_timestamp (&rtp, 0x11223344);
  gst_rtp_buffer_set_marker (&rtp, TRUE);
  gst_rtp_buffer_set_csrc (&rtp, 0, 0xc5c5c5c5);
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1, "ext", 3));
  gst_rtp_buffer_unmap (&rtp);

  push_pull_and_verify (h, buf, FALSE, main_ssrc, main_pt, 5, 0, 0);

  gst_harness_push_upstream_event (h, create_rtx_event (main_ssrc, main_pt, 5));
  buf = gst_harness_pull (h);

  check_rtx_payload_shared (buf, payload, sizeof (payload));

  /* only the SSRC, sequence number and payload type are rewritten */
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless_equals_uint64 (gst_rtp_buffer_get_timestamp (&rtp), 0x11223344);
  fail_unless (gst_rtp_buffer_get_marker (&rtp));
  fail_if (gst_rtp_buffer_get_padding (&rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_csrc_count (&rtp), 1);
  fail_unless_equals_uint64 (gst_rtp_buffer_get_csrc (&rtp, 0), 0xc5c5c5c5);
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 1, 0,
          &ext_data, &ext_size));
  fail_unless_equals_int (ext_size, 3);
  fail_unless_equals_int (memcmp (ext_data, "ext", 3), 0);
  gst_rtp_buffer_unmap (&rtp);

  verify_buf (buf, TRUE, rtx_ssrc, rtx_pt, 5, main_ssrc, 5);
  gst_buffer_unref (buf);

  gst_structure_free (ssrc_map);
  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsend_stuffing_shares_payload)
{
  const guint32 main_ssrc = 1234567;
  const guint main_pt = 96;
  const guint32 rtx_ssrc = 7654321;
  const guint rtx_pt = 106;
  static guint8 payload[20];
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf;
  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstStructure *ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", main_ssrc, rtx_ssrc);
  GstStructure *pt_map =
      create_rtx_map ("application/x-rtp-pt-map", main_pt, rtx_pt);

  g_object_set (h->element, "ssrc-map", ssrc_map, "payload-type-map", pt_map,
      "stuffing-kbps", 2000, "stuffing-max-burst-packets", 1, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  memset (payload, 0x29, sizeof (payload));
  gst_harness_set_time (h, 0);
  push_pull_and_verify (h, create_rtp_buffer_with_payload_memory (main_ssrc,
          main_pt, 0, 0, payload, sizeof (payload)), FALSE, main_ssrc, main_pt,
      0, 0, 0);

  /* a second later, the budget is spent on stuffing: a padded RTX packet */
  gst_harness_set_time (h, GST_SECOND);
  push_pull_and_verify (h, create_rtp_buffer_with_payload_memory (main_ssrc,
          main_pt, 1, 0, payload, sizeof (payload)), FALSE, main_ssrc, main_pt,
      1, 0, 0);
  buf = gst_harness_pull (h);

  check_rtx_payload_shared (buf, payload, sizeof (payload));

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless (gst_rtp_buffer_get_padding (&rtp));
  fail_unless_equals_uint64 (gst_buffer_get_size (buf),
      gst_rtp_buffer_get_header_len (&rtp) + 2 + sizeof (payload) + 255);
  gst_rtp_buffer_unmap (&rtp);

  verify_buf (buf, TRUE, rtx_ssrc, rtx_pt, 0, -1, -1);
  gst_buffer_unref (buf);

  gst_structure_free (ssrc_map);
  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsend_original_with_padding)
{
  const guint32 main_ssrc = 1234567;
  const guint main_pt = 96;
  const guint32 rtx_ssrc = 7654321;
  const guint rtx_pt = 106;
  static guint8 packet[12 + 29 + 4];
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf = gst_rtp_buffer_new_allocate (29, 4, 0);
  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstStructure *ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", main_ssrc, rtx_ssrc);
  GstStructure *pt_map =
      create_rtx_map ("application/x-rtp-pt-map", main_pt, rtx_pt);

  g_object_set (h->element, "ssrc-map", ssrc_map, NULL);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  gst_rtp_buffer_set_ssrc (&rtp, main_ssrc);
  gst_rtp_buffer_set_payload_type (&rtp, main_pt);
  gst_rtp_buffer_set_seq (&rtp, 0);
  memset (gst_rtp_buffer_get_payload (&rtp), 0x29, 29);
  gst_rtp_buffer_unmap (&rtp);

  /* in one memory, as packets received from the network are */
  gst_buffer_extract (buf, 0, packet, sizeof (packet));
  gst_buffer_unref (buf);
  buf = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY, packet,
      sizeof (packet), 0, sizeof (packet), NULL, NULL);

  push_pull_and_verify (h, buf, FALSE, main_ssrc, main_pt, 0, 0, 0);

  gst_harness_push_upstream_event (h, create_rtx_event (main_ssrc, main_pt, 0));
  buf = gst_harness_pull (h);

  /* the payload is shared, but the padding of the original packet is not
   * retransmitted */
  check_rtx_payload_shared (buf, packet + 12, 29);
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_if (gst_rtp_buffer_get_padding (&rtp));
  gst_rtp_buffer_unmap (&rtp);

  verify_buf (buf, TRUE, rtx_ssrc, rtx_pt, 0, main_ssrc, 0);
  gst_buffer_unref (buf);

  gst_structure_free (ssrc_map);
  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;


GST_START_TEST (test_rtxreceive_empty_rtx_packet)
{
  guint rtx_ssrc = 7654321;
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  GstStructure *pt_map;
  GstRTPBuffer *rtp;
  GstBuffer *rtp_buf;
  GstHarness *h = gst_harness_new ("rtprtxreceive");
  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* Assosiating master stream & rtx stream */
  gst_harness_push_upstream_event (h,
      create_rtx_event (master_ssrc, master_pt, 100));
  /* RTX packet with seqnum=200 containing master stream buffer with seqnum=100 */
  rtp = create_rtp_buffer_ex (rtx_ssrc, rtx_pt, 200, 0, 2);
  rtp_buf = rtp->buffer;
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (rtp), 100);
  gst_rtp_buffer_unmap (rtp);
  g_free (rtp);
  gst_buffer_unref (gst_harness_push_and_pull (h, rtp_buf));

  /* Creating empty RTX packet */
  rtp = create_rtp_buffer_ex (rtx_ssrc, rtx_pt, 201, 0, 0);
  rtp_buf = rtp->buffer;
  gst_rtp_buffer_unmap (rtp);
  g_free (rtp);
  gst_harness_push (h, rtp_buf);

  /* Empty RTX packet should be ignored */
  fail_unless_equals_int (gst_harness_buffers_in_queue (h), 0);
  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_chain_list_passthrough)
{
  /* Test that a buffer list of normal (non-RTX) packets passes through
   * rtprtxreceive as a buffer list */
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  const guint num_buffers = 5;
  GstStructure *pt_map;
  GstBufferList *in_list, *out_list;
  GstHarness *h = gst_harness_new ("rtprtxreceive");
  guint i;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  in_list = gst_buffer_list_new_sized (num_buffers);
  for (i = 0; i < num_buffers; i++) {
    gst_buffer_list_add (in_list,
        create_rtp_buffer (master_ssrc, master_pt, 100 + i));
  }

  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push_list (h, in_list));

  /* All buffers should come out as a single buffer list */
  out_list = gst_harness_pull_list (h);
  fail_unless (out_list != NULL);
  fail_unless_equals_int (gst_buffer_list_length (out_list), num_buffers);

  for (i = 0; i < num_buffers; i++) {
    GstBuffer *buf = gst_buffer_list_get (out_list, i);
    verify_buf (buf, FALSE, master_ssrc, master_pt, 100 + i, 0, 0);
  }

  gst_buffer_list_unref (out_list);
  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_chain_list_with_rtx)
{
  /* Test that a buffer list containing both normal and RTX packets
   * is correctly processed: RTX packets are restored with original SSRC/PT,
   * normal packets pass through unchanged */
  guint master_ssrc = 1234567;
  guint rtx_ssrc = 7654321;
  guint master_pt = 96;
  guint rtx_pt = 99;
  GstStructure *pt_map;
  GstStructure *ssrc_map;
  GstBufferList *in_list, *out_list;
  GstRTPBuffer *rtp;
  GstBuffer *rtp_buf;
  GstHarness *h = gst_harness_new ("rtprtxreceive");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = create_rtx_map ("application/x-rtp-ssrc-map",
      master_ssrc, rtx_ssrc);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);
  g_object_set (h->element, "ssrc-map", ssrc_map, NULL);
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* Build a buffer list with: normal, rtx, normal, rtx */
  in_list = gst_buffer_list_new_sized (4);

  /* normal packet seqnum=100 */
  gst_buffer_list_add (in_list,
      create_rtp_buffer (master_ssrc, master_pt, 100));

  /* RTX packet for orig seqnum=50: first we need to request it */
  gst_harness_push_upstream_event (h,
      create_rtx_event (master_ssrc, master_pt, 50));
  rtp = create_rtp_buffer_ex (rtx_ssrc, rtx_pt, 200, 0, 2);
  rtp_buf = rtp->buffer;
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (rtp), 50);
  gst_rtp_buffer_unmap (rtp);
  g_free (rtp);
  gst_buffer_list_add (in_list, rtp_buf);

  /* normal packet seqnum=101 */
  gst_buffer_list_add (in_list,
      create_rtp_buffer (master_ssrc, master_pt, 101));

  /* RTX packet for orig seqnum=51 */
  gst_harness_push_upstream_event (h,
      create_rtx_event (master_ssrc, master_pt, 51));
  rtp = create_rtp_buffer_ex (rtx_ssrc, rtx_pt, 201, 0, 2);
  rtp_buf = rtp->buffer;
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (rtp), 51);
  gst_rtp_buffer_unmap (rtp);
  g_free (rtp);
  gst_buffer_list_add (in_list, rtp_buf);

  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push_list (h, in_list));

  out_list = gst_harness_pull_list (h);
  fail_unless (out_list != NULL);
  fail_unless_equals_int (gst_buffer_list_length (out_list), 4);

  /* Verify normal packet 100 */
  verify_buf (gst_buffer_list_get (out_list, 0), FALSE,
      master_ssrc, master_pt, 100, 0, 0);

  /* Verify restored RTX packet with orig seqnum 50.
   * The output of rtxreceive looks like a normal packet (SSRC and PT
   * restored, OSN set as seqnum) with the retransmission flag set. */
  {
    GstBuffer *buf = gst_buffer_list_get (out_list, 1);
    GstRTPBuffer rtpbuf = GST_RTP_BUFFER_INIT;
    fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtpbuf));
    fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtpbuf), master_ssrc);
    fail_unless_equals_int (gst_rtp_buffer_get_payload_type (&rtpbuf),
        master_pt);
    fail_unless_equals_int (gst_rtp_buffer_get_seq (&rtpbuf), 50);
    gst_rtp_buffer_unmap (&rtpbuf);
    fail_unless (GST_BUFFER_FLAG_IS_SET (buf,
        GST_RTP_BUFFER_FLAG_RETRANSMISSION));
  }

  /* Verify normal packet 101 */
  verify_buf (gst_buffer_list_get (out_list, 2), FALSE,
      master_ssrc, master_pt, 101, 0, 0);

  /* Verify restored RTX packet with orig seqnum 51 */
  {
    GstBuffer *buf = gst_buffer_list_get (out_list, 3);
    GstRTPBuffer rtpbuf = GST_RTP_BUFFER_INIT;
    fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtpbuf));
    fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtpbuf), master_ssrc);
    fail_unless_equals_int (gst_rtp_buffer_get_payload_type (&rtpbuf),
        master_pt);
    fail_unless_equals_int (gst_rtp_buffer_get_seq (&rtpbuf), 51);
    gst_rtp_buffer_unmap (&rtpbuf);
    fail_unless (GST_BUFFER_FLAG_IS_SET (buf,
        GST_RTP_BUFFER_FLAG_RETRANSMISSION));
  }

  /* Check RTX stats */
  {
    guint rtx_packets, rtx_assoc_packets;
    g_object_get (G_OBJECT (h->element),
        "num-rtx-packets", &rtx_packets,
        "num-rtx-assoc-packets", &rtx_assoc_packets, NULL);
    fail_unless_equals_int (rtx_packets, 2);
    fail_unless_equals_int (rtx_assoc_packets, 2);
  }

  gst_buffer_list_unref (out_list);
  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_chain_list_all_dropped)
{
  /* Test that when all RTX packets in a buffer list are dropped
   * (unassociated), no output is produced */
  guint rtx_ssrc = 7654321;
  guint rtx_pt = 99;
  GstStructure *pt_map;
  GstRTPBuffer *rtp;
  GstBuffer *rtp_buf;
  GstBufferList *in_list;
  GstHarness *h = gst_harness_new ("rtprtxreceive");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* Push RTX packets without any retransmission requests, so they
   * cannot be associated and should be dropped */
  in_list = gst_buffer_list_new_sized (3);
  for (guint i = 0; i < 3; i++) {
    rtp = create_rtp_buffer_ex (rtx_ssrc, rtx_pt, 200 + i, 0, 2);
    rtp_buf = rtp->buffer;
    GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (rtp), 50 + i);
    gst_rtp_buffer_unmap (rtp);
    g_free (rtp);
    gst_buffer_list_add (in_list, rtp_buf);
  }

  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push_list (h, in_list));

  /* All packets should have been dropped */
  fail_unless_equals_int (gst_harness_buffers_in_queue (h), 0);

  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_chain_list_no_map_passthrough)
{
  /* Test that a buffer list passes through unmodified when no
   * payload-type-map is set */
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  const guint num_buffers = 3;
  GstBufferList *in_list, *out_list;
  GstHarness *h = gst_harness_new ("rtprtxreceive");
  guint i;

  /* Don't set any payload-type-map */
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  in_list = gst_buffer_list_new_sized (num_buffers);
  for (i = 0; i < num_buffers; i++) {
    gst_buffer_list_add (in_list,
        create_rtp_buffer (master_ssrc, master_pt, 100 + i));
  }

  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push_list (h, in_list));

  out_list = gst_harness_pull_list (h);
  fail_unless (out_list != NULL);
  fail_unless_equals_int (gst_buffer_list_length (out_list), num_buffers);

  for (i = 0; i < num_buffers; i++) {
    GstBuffer *buf = gst_buffer_list_get (out_list, i);
    verify_buf (buf, FALSE, master_ssrc, master_pt, 100 + i, 0, 0);
  }

  gst_buffer_list_unref (out_list);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_chain_list_empty_rtx_packet)
{
  /* Test that empty RTX packets in a buffer list are dropped while
   * valid packets pass through */
  guint rtx_ssrc = 7654321;
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  GstStructure *pt_map;
  GstRTPBuffer *rtp;
  GstBuffer *rtp_buf;
  GstBufferList *in_list, *out_list;
  GstHarness *h = gst_harness_new ("rtprtxreceive");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  g_object_set (h->element, "payload-type-map", pt_map, NULL);
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* Associate the master stream and rtx stream first */
  gst_harness_push_upstream_event (h,
      create_rtx_event (master_ssrc, master_pt, 100));
  rtp = create_rtp_buffer_ex (rtx_ssrc, rtx_pt, 200, 0, 2);
  rtp_buf = rtp->buffer;
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (rtp), 100);
  gst_rtp_buffer_unmap (rtp);
  g_free (rtp);
  gst_buffer_unref (gst_harness_push_and_pull (h, rtp_buf));

  /* Now push a buffer list with: normal, empty-rtx, normal */
  in_list = gst_buffer_list_new_sized (3);

  /* normal packet */
  gst_buffer_list_add (in_list,
      create_rtp_buffer (master_ssrc, master_pt, 101));

  /* empty RTX packet (payload_size=0) */
  rtp = create_rtp_buffer_ex (rtx_ssrc, rtx_pt, 202, 0, 0);
  rtp_buf = rtp->buffer;
  gst_rtp_buffer_unmap (rtp);
  g_free (rtp);
  gst_buffer_list_add (in_list, rtp_buf);

  /* normal packet */
  gst_buffer_list_add (in_list,
      create_rtp_buffer (master_ssrc, master_pt, 102));

  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_push_list (h, in_list));

  /* Only the 2 normal packets should come out, empty RTX dropped */
  out_list = gst_harness_pull_list (h);
  fail_unless (out_list != NULL);
  fail_unless_equals_int (gst_buffer_list_length (out_list), 2);

  verify_buf (gst_buffer_list_get (out_list, 0), FALSE,
      master_ssrc, master_pt, 101, 0, 0);
  verify_buf (gst_buffer_list_get (out_list, 1), FALSE,
      master_ssrc, master_pt, 102, 0, 0);

  gst_buffer_list_unref (out_list);
  gst_structure_free (pt_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

/* Creates an rtprtxreceive harness, with RTX payload type 99 for
 * @master_pt, that has requested the retransmission of packet #@seqnum. */
static GstHarness *
create_rtxreceive_harness (guint32 master_ssrc, guint master_pt, guint16 seqnum)
{
  GstHarness *h = gst_harness_new ("rtprtxreceive");
  GstStructure *pt_map =
      create_rtx_map ("application/x-rtp-pt-map", master_pt, 99);

  g_object_set (h->element, "payload-type-map", pt_map, NULL);
  gst_structure_free (pt_map);
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");

  gst_harness_push_upstream_event (h,
      create_rtx_event (master_ssrc, master_pt, seqnum));

  return h;
}

/* Checks that the payload of @buf is @payload itself, not a copy of it. */
static void
check_payload_shared (GstBuffer * buf, const guint8 * payload,
    gsize payload_size)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstMemory *mem;
  GstMapInfo map;
  guint idx, length;
  gsize offset, skip;

  /* doesn't map the payload, which would merge its memories */
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless_equals_uint64 (gst_rtp_buffer_get_payload_len (&rtp),
      payload_size);
  offset = gst_rtp_buffer_get_header_len (&rtp);
  gst_rtp_buffer_unmap (&rtp);

  fail_unless (gst_buffer_find_memory (buf, offset, payload_size, &idx,
          &length, &skip));
  fail_unless_equals_int (length, 1);
  mem = gst_buffer_peek_memory (buf, idx);
  fail_unless (gst_memory_map (mem, &map, GST_MAP_READ));
  fail_unless (map.data + skip == payload);
  gst_memory_unmap (mem, &map);
}

GST_START_TEST (test_rtxreceive_shares_payload)
{
  const guint32 master_ssrc = 1234567;
  const guint master_pt = 96;
  /* header with a CSRC and a header extension, OSN and payload */
  static guint8 packet[12 + 4 + 8 + 2 + 29];
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf = gst_rtp_buffer_new_allocate (2 + 29, 0, 1);
  gpointer ext_data;
  guint ext_size;
  GstHarness *h = create_rtxreceive_harness (master_ssrc, master_pt, 100);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  gst_rtp_buffer_set_ssrc (&rtp, 7654321);
  gst_rtp_buffer_set_payload_type (&rtp, 99);
  gst_rtp_buffer_set_seq (&rtp, 200);
  gst_rtp_buffer_set_timestamp (&rtp, 0x11223344);
  gst_rtp_buffer_set_marker (&rtp, TRUE);
  gst_rtp_buffer_set_csrc (&rtp, 0, 0xc5c5c5c5);
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1, "ext", 3));
  memset (gst_rtp_buffer_get_payload (&rtp), 0x29, 2 + 29);
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (&rtp), 100);
  gst_rtp_buffer_unmap (&rtp);

  /* in one memory, as packets received from the network are */
  fail_unless_equals_uint64 (gst_buffer_get_size (buf), sizeof (packet));
  gst_buffer_extract (buf, 0, packet, sizeof (packet));
  gst_buffer_unref (buf);
  buf = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY, packet,
      sizeof (packet), 0, sizeof (packet), NULL, NULL);
  GST_BUFFER_PTS (buf) = 10 * GST_MSECOND;

  buf = gst_harness_push_and_pull (h, buf);

  check_payload_shared (buf, packet + sizeof (packet) - 29, 29);

  /* only the SSRC, sequence number and payload type are restored */
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless_equals_uint64 (gst_rtp_buffer_get_timestamp (&rtp), 0x11223344);
  fail_unless (gst_rtp_buffer_get_marker (&rtp));
  fail_if (gst_rtp_buffer_get_padding (&rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_csrc_count (&rtp), 1);
  fail_unless_equals_uint64 (gst_rtp_buffer_get_csrc (&rtp, 0), 0xc5c5c5c5);
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 1, 0,
          &ext_data, &ext_size));
  fail_unless_equals_int (ext_size, 3);
  fail_unless_equals_int (memcmp (ext_data, "ext", 3), 0);
  gst_rtp_buffer_unmap (&rtp);
  fail_unless_equals_uint64 (GST_BUFFER_PTS (buf), 10 * GST_MSECOND);
  fail_unless (GST_BUFFER_FLAG_IS_SET (buf,
          GST_RTP_BUFFER_FLAG_RETRANSMISSION));

  verify_buf (buf, FALSE, master_ssrc, master_pt, 100, 0, 0);
  gst_buffer_unref (buf);

  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_shares_payload_memory)
{
  const guint32 master_ssrc = 1234567;
  const guint master_pt = 96;
  static guint8 payload[100];
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf = gst_rtp_buffer_new_allocate (2, 0, 0);
  GstHarness *h = create_rtxreceive_harness (master_ssrc, master_pt, 100);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  gst_rtp_buffer_set_ssrc (&rtp, 7654321);
  gst_rtp_buffer_set_payload_type (&rtp, 99);
  gst_rtp_buffer_set_seq (&rtp, 200);
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (&rtp), 100);
  gst_rtp_buffer_unmap (&rtp);

  /* the payload after the OSN in its own memory */
  memset (payload, 0x29, sizeof (payload));
  gst_buffer_append_memory (buf, gst_memory_new_wrapped
      (GST_MEMORY_FLAG_READONLY, payload, sizeof (payload), 0,
          sizeof (payload), NULL, NULL));

  buf = gst_harness_push_and_pull (h, buf);

  check_payload_shared (buf, payload, sizeof (payload));
  verify_buf (buf, FALSE, master_ssrc, master_pt, 100, 0, 0);
  gst_buffer_unref (buf);

  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_drops_padding)
{
  const guint32 master_ssrc = 1234567;
  const guint master_pt = 96;
  /* its last byte is its length */
  const guint8 padding[] = { 0xaa, 0xbb, 0xcc, 0x04 };
  /* header, OSN, payload and padding */
  static guint8 packet[12 + 2 + 29 + sizeof (padding)];
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf = gst_rtp_buffer_new_allocate (2 + 29, sizeof (padding), 0);
  GstHarness *h = create_rtxreceive_harness (master_ssrc, master_pt, 100);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  gst_rtp_buffer_set_ssrc (&rtp, 7654321);
  gst_rtp_buffer_set_payload_type (&rtp, 99);
  gst_rtp_buffer_set_seq (&rtp, 200);
  memset (gst_rtp_buffer_get_payload (&rtp), 0x29, 2 + 29);
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (&rtp), 100);
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_fill (buf, sizeof (packet) - sizeof (padding), padding,
      sizeof (padding));

  /* in one memory, as packets received from the network are */
  gst_buffer_extract (buf, 0, packet, sizeof (packet));
  gst_buffer_unref (buf);
  buf = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY, packet,
      sizeof (packet), 0, sizeof (packet), NULL, NULL);

  buf = gst_harness_push_and_pull (h, buf);

  /* the padding is that of the RTX packet, not of the original packet */
  fail_unless_equals_uint64 (gst_buffer_get_size (buf), 12 + 29);
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_if (gst_rtp_buffer_get_padding (&rtp));
  gst_rtp_buffer_unmap (&rtp);
  check_payload_shared (buf, packet + 12 + 2, 29);

  verify_buf (buf, FALSE, master_ssrc, master_pt, 100, 0, 0);
  gst_buffer_unref (buf);

  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsend_rtxreceive)
{
  /* use the largest SSRC possible */
  guint master_ssrc = G_MAXUINT32;
  guint rtx_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  const guint packets_num = 5;
  GstStructure *ssrc_map;
  GstStructure *pt_map;
  GstBuffer *inbufs[5];
  GstHarness *hrecv = gst_harness_new ("rtprtxreceive");
  GstHarness *hsend = gst_harness_new ("rtprtxsend");
  guint i;

  pt_map = create_rtx_map ("application/x-rtp-pt-map", master_pt, rtx_pt);
  g_object_set (hrecv->element, "payload-type-map", pt_map, NULL);
  g_object_set (hsend->element, "payload-type-map", pt_map, NULL);

  ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", master_ssrc, rtx_ssrc);
  g_object_set (hrecv->element, "ssrc-map", ssrc_map, NULL);
  g_object_set (hsend->element, "ssrc-map", ssrc_map, NULL);

  gst_harness_set_src_caps_str (hsend, "application/x-rtp, "
      "clock-rate = (int)90000");
  gst_harness_set_src_caps_str (hrecv, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* Push 'packets_num' packets through rtxsend to rtxreceive */
  for (i = 0; i < packets_num; i++) {
    inbufs[i] = create_rtp_buffer (master_ssrc, master_pt, 100 + i);
    gst_harness_push (hsend, gst_buffer_ref (inbufs[i]));
    gst_harness_push (hrecv, gst_harness_pull (hsend));
    pull_and_verify (hrecv, FALSE, master_ssrc, master_pt, 100 + i, 0, 0);
  }

  /* Getting rid of reconfigure event. Preparation before the next step */
  gst_event_unref (gst_harness_pull_upstream_event (hrecv));
  fail_unless_equals_int (gst_harness_upstream_events_in_queue (hrecv), 0);

  /* Push 'packets_num' RTX events through rtxreceive to rtxsend.
     Push RTX packets from rtxsend to rtxreceive and
     check that the packet produced out of RTX packet is the same
     as an original packet */
  for (i = 0; i < packets_num; i++) {
    GstBuffer *outbuf, *sentbuf;
    gst_harness_push_upstream_event (hrecv,
        create_rtx_event (master_ssrc, master_pt, 100 + i));
    gst_harness_push_upstream_event (hsend,
        gst_harness_pull_upstream_event (hrecv));
    sentbuf = gst_harness_pull (hsend);
    check_repairmeta (sentbuf, master_ssrc, 100 + i);
    gst_harness_push (hrecv, sentbuf);

    outbuf = gst_harness_pull (hrecv);
    compare_rtp_packets (inbufs[i], outbuf);
    gst_buffer_unref (inbufs[i]);
    gst_buffer_unref (outbuf);
  }

  /* Check RTX stats */
  {
    guint rtx_requests;
    guint rtx_packets;
    guint rtx_assoc_packets;
    g_object_get (G_OBJECT (hsend->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets, NULL);
    fail_unless_equals_int (rtx_packets, packets_num);
    fail_unless_equals_int (rtx_requests, packets_num);

    g_object_get (G_OBJECT (hrecv->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets,
        "num-rtx-assoc-packets", &rtx_assoc_packets, NULL);
    fail_unless_equals_int (rtx_packets, packets_num);
    fail_unless_equals_int (rtx_requests, packets_num);
    fail_unless_equals_int (rtx_assoc_packets, packets_num);
  }

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (hrecv);
  gst_harness_teardown (hsend);
}

GST_END_TEST;

GST_START_TEST (test_rtxsend_rtxreceive_with_packet_loss)
{
  guint packets_num = 20;
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  guint seqnum = 100;
  guint expected_rtx_packets = 0;
  GstStructure *pt_map;
  GstHarness *hrecv = gst_harness_new ("rtprtxreceive");
  GstHarness *hsend = gst_harness_new ("rtprtxsend");
  guint drop_nth_packet, i;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  g_object_set (hrecv->element, "payload-type-map", pt_map, NULL);
  g_object_set (hsend->element, "payload-type-map", pt_map, NULL);

  gst_harness_set_src_caps_str (hsend, "application/x-rtp, "
      "clock-rate = (int)90000");
  gst_harness_set_src_caps_str (hrecv, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* Getting rid of reconfigure event. Making sure there is no upstream
     events in the queue. Preparation step before the test. */
  gst_event_unref (gst_harness_pull_upstream_event (hrecv));
  fail_unless_equals_int (gst_harness_upstream_events_in_queue (hrecv), 0);

  /* Push 'packets_num' packets through rtxsend to rtxreceive losing every
     'drop_every_n_packets' packet. When we loose the packet we send RTX event
     through rtxreceive to rtxsend, and verify the packet was retransmitted */
  for (drop_nth_packet = 2; drop_nth_packet < 10; drop_nth_packet++) {
    for (i = 0; i < packets_num; i++, seqnum++) {
      GstBuffer *outbuf, *sentbuf;
      GstBuffer *inbuf = create_rtp_buffer (master_ssrc, master_pt, seqnum);
      gboolean drop_this_packet = ((i + 1) % drop_nth_packet) == 0;

      gst_harness_push (hsend, gst_buffer_ref (inbuf));
      if (drop_this_packet) {
        /* Dropping original packet */
        gst_buffer_unref (gst_harness_pull (hsend));
        /* Requesting retransmission */
        gst_harness_push_upstream_event (hrecv,
            create_rtx_event (master_ssrc, master_pt, seqnum));
        gst_harness_push_upstream_event (hsend,
            gst_harness_pull_upstream_event (hrecv));
        /* Pushing RTX packet to rtxreceive */
        sentbuf = gst_harness_pull (hsend);
        check_repairmeta (sentbuf, master_ssrc, seqnum);
        gst_harness_push (hrecv, sentbuf);
        expected_rtx_packets++;
      } else {
        gst_harness_push (hrecv, gst_harness_pull (hsend));
      }

      /* We making sure every buffer we pull is the same as original input
         buffer */
      outbuf = gst_harness_pull (hrecv);
      compare_rtp_packets (inbuf, outbuf);
      gst_buffer_unref (inbuf);
      gst_buffer_unref (outbuf);

      /*
         We should not have any packets in the harness queue by this point. It
         means rtxsend didn't send more packets than RTX events and rtxreceive
         didn't produce more than one packet per RTX packet.
       */
      fail_unless_equals_int (gst_harness_buffers_in_queue (hsend), 0);
      fail_unless_equals_int (gst_harness_buffers_in_queue (hrecv), 0);
    }
  }

  /* Check RTX stats */
  {
    guint rtx_requests;
    guint rtx_packets;
    guint rtx_assoc_packets;
    g_object_get (G_OBJECT (hsend->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets, NULL);
    fail_unless_equals_int (rtx_packets, expected_rtx_packets);
    fail_unless_equals_int (rtx_requests, expected_rtx_packets);

    g_object_get (G_OBJECT (hrecv->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets,
        "num-rtx-assoc-packets", &rtx_assoc_packets, NULL);
    fail_unless_equals_int (rtx_packets, expected_rtx_packets);
    fail_unless_equals_int (rtx_requests, expected_rtx_packets);
    fail_unless_equals_int (rtx_assoc_packets, expected_rtx_packets);
  }

  gst_structure_free (pt_map);
  gst_harness_teardown (hrecv);
  gst_harness_teardown (hsend);
}

GST_END_TEST;

typedef struct
{
  GstHarness *h;
  guint master_ssrc;
  guint master_pt;
  guint rtx_ssrc;
  guint rtx_pt;
  guint seqnum;
  guint expected_rtx_packets;
} RtxSender;

static GstStructure *
create_rtxsenders (RtxSender * senders, guint senders_num)
{
  GstStructure *recv_pt_map =
      gst_structure_new_empty ("application/x-rtp-pt-map");
  guint i;

  for (i = 0; i < senders_num; i++) {
    gchar *master_pt_str;
    gchar *master_caps_str;
    GstStructure *send_pt_map;

    senders[i].h = gst_harness_new ("rtprtxsend");
    senders[i].master_ssrc = 1234567 + i;
    senders[i].rtx_ssrc = 7654321 + i;
    senders[i].master_pt = 80 + i;
    senders[i].rtx_pt = 20 + i;
    senders[i].seqnum = i * 1000;
    senders[i].expected_rtx_packets = 0;

    master_pt_str = g_strdup_printf ("%u", senders[i].master_pt);
    master_caps_str = g_strdup_printf ("application/x-rtp, "
        "media = (string)video, payload = (int)%u, "
        "ssrc = (uint)%u, clock-rate = (int)90000, "
        "encoding-name = (string)RAW",
        senders[i].master_pt, senders[i].master_ssrc);

    send_pt_map = gst_structure_new ("application/x-rtp-pt-map",
        master_pt_str, G_TYPE_UINT, senders[i].rtx_pt, NULL);
    gst_structure_set (recv_pt_map,
        master_pt_str, G_TYPE_UINT, senders[i].rtx_pt, NULL);

    g_object_set (senders[i].h->element, "payload-type-map", send_pt_map, NULL);
    gst_harness_set_src_caps_str (senders[i].h, master_caps_str);

    gst_structure_free (send_pt_map);
    g_free (master_pt_str);
    g_free (master_caps_str);
  }
  return recv_pt_map;
}

static guint
check_rtxsenders_stats_and_teardown (RtxSender * senders, guint senders_num)
{
  guint total_pakets_num = 0;
  guint i;

  for (i = 0; i < senders_num; i++) {
    guint rtx_requests;
    guint rtx_packets;
    g_object_get (G_OBJECT (senders[i].h->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets, NULL);
    fail_unless_equals_int (rtx_packets, senders[i].expected_rtx_packets);
    fail_unless_equals_int (rtx_requests, senders[i].expected_rtx_packets);
    total_pakets_num += rtx_packets;

    gst_harness_teardown (senders[i].h);
  }
  return total_pakets_num;
}

GST_START_TEST (test_multi_rtxsend_rtxreceive_with_packet_loss)
{
  guint senders_num = 5;
  guint packets_num = 10;
  guint total_pakets_num = senders_num * packets_num;
  guint total_dropped_packets = 0;
  RtxSender senders[5];
  GstStructure *pt_map;
  GstHarness *hrecv = gst_harness_new ("rtprtxreceive");
  guint drop_nth_packet, i, j;

  pt_map = create_rtxsenders (senders, 5);
  g_object_set (hrecv->element, "payload-type-map", pt_map, NULL);
  gst_harness_set_src_caps_str (hrecv, "application/x-rtp, "
      "clock-rate = (int)90000");

  /* Getting rid of reconfigure event. Making sure there is no upstream
     events in the queue. Preparation step before the test. */
  gst_event_unref (gst_harness_pull_upstream_event (hrecv));
  fail_unless_equals_int (gst_harness_upstream_events_in_queue (hrecv), 0);

  /* We are going to push the 1st packet from the 1st sender, 2nd from the 2nd,
     3rd from the 3rd, etc. until all the senders will push 'packets_num' packets.
     We will drop every 'drop_nth_packet' packet and request its retransmission
     from all the senders. Because only one of them can produce RTX packet.
     We need to make sure that all other senders will ignore the RTX event they
     can't act upon.
   */
  for (drop_nth_packet = 2; drop_nth_packet < 5; drop_nth_packet++) {
    for (i = 0; i < total_pakets_num; i++) {
      RtxSender *sender = &senders[i % senders_num];
      gboolean drop_this_packet = ((i + 1) % drop_nth_packet) == 0;
      GstBuffer *outbuf, *inbuf, *sentbuf;
      inbuf =
          create_rtp_buffer (sender->master_ssrc, sender->master_pt,
          sender->seqnum);

      gst_harness_push (sender->h, gst_buffer_ref (inbuf));
      if (drop_this_packet) {
        GstEvent *rtxevent;
        /* Dropping original packet */
        gst_buffer_unref (gst_harness_pull (sender->h));

        /* Pushing RTX event through rtxreceive to all the senders */
        gst_harness_push_upstream_event (hrecv,
            create_rtx_event (sender->master_ssrc, sender->master_pt,
                sender->seqnum));
        rtxevent = gst_harness_pull_upstream_event (hrecv);

        /* ... to all the senders */
        for (j = 0; j < senders_num; j++)
          gst_harness_push_upstream_event (senders[j].h,
              gst_event_ref (rtxevent));
        gst_event_unref (rtxevent);

        /* Pushing RTX packet to rtxreceive */
        sentbuf = gst_harness_pull (sender->h);
        check_repairmeta (sentbuf, sender->master_ssrc, sender->seqnum);
        gst_harness_push (hrecv, sentbuf);
        sender->expected_rtx_packets++;
        total_dropped_packets++;
      } else {
        gst_harness_push (hrecv, gst_harness_pull (sender->h));
      }

      /* It should not matter whether the buffer was dropped (and retransmitted)
         or it went straight through rtxsend to rtxreceive. We should always pull
         the same buffer that was pushed */
      outbuf = gst_harness_pull (hrecv);
      compare_rtp_packets (inbuf, outbuf);
      gst_buffer_unref (inbuf);
      gst_buffer_unref (outbuf);

      /*
         We should not have any packets in the harness queue by this point. It
         means our senders didn't produce the packets for the unknown RTX event.
       */
      for (j = 0; j < senders_num; j++)
        fail_unless_equals_int (gst_harness_buffers_in_queue (senders[j].h), 0);

      sender->seqnum++;
    }
  }

  /* Check RTX stats */
  {
    guint total_rtx_packets;
    guint rtx_requests;
    guint rtx_packets;
    guint rtx_assoc_packets;

    total_rtx_packets =
        check_rtxsenders_stats_and_teardown (senders, senders_num);
    fail_unless_equals_int (total_rtx_packets, total_dropped_packets);

    g_object_get (G_OBJECT (hrecv->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets,
        "num-rtx-assoc-packets", &rtx_assoc_packets, NULL);
    fail_unless_equals_int (rtx_packets, total_rtx_packets);
    fail_unless_equals_int (rtx_requests, total_rtx_packets);
    fail_unless_equals_int (rtx_assoc_packets, total_rtx_packets);
  }

  gst_structure_free (pt_map);
  gst_harness_teardown (hrecv);
}

GST_END_TEST;

static void
test_rtxsender_packet_retention (gboolean test_with_time,
    gboolean clock_rate_in_caps)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7654321;
  guint rtx_pt = 99;
  gint num_buffers = test_with_time ? 30 : 10;
  gint half_buffers = num_buffers / 2;
  guint timestamp_delta = 90000 / 30;
  guint timestamp = G_MAXUINT32 - half_buffers * timestamp_delta;
  GstHarness *h;
  GstStructure *pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  GstStructure *ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  gint i, j;
  GstClockTime pts = 0;

  h = gst_harness_new ("rtprtxsend");

  /* In both cases we want the rtxsend queue to store 'half_buffers'
     amount of buffers at most. In max-size-packets mode, it's trivial.
     In max-size-time mode, we specify almost half a second, which is
     the equivalent of 15 frames in a 30fps video stream.
   */
  g_object_set (h->element,
      "max-size-packets", test_with_time ? 0 : half_buffers,
      "max-size-time", test_with_time ? 499 : 0,
      "payload-type-map", pt_map, "ssrc-map", ssrc_map, NULL);

  if (clock_rate_in_caps) {
    gst_harness_set_src_caps_str (h, "application/x-rtp, "
        "clock-rate = (int)90000");
  } else {
    gst_harness_set_src_caps_str (h, "application/x-rtp");
  }

  /* Now push all buffers and request retransmission every time for all of them */
  for (i = 0; i < num_buffers; i++) {
    pts += GST_SECOND / 30;
    timestamp += timestamp_delta;
    /* Request to retransmit all the previous ones */
    for (j = 0; j < i; j++) {
      guint rtx_seqnum = 0x100 + j;
      gst_harness_push_upstream_event (h,
          create_rtx_event (master_ssrc, master_pt, rtx_seqnum));

      /* Pull only the ones supposed to be retransmitted */
      if (j >= i - half_buffers)
        pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, rtx_seqnum, master_ssrc,
            rtx_seqnum);
    }
    /* Check there no extra buffers in the harness queue */
    fail_unless_equals_int (gst_harness_buffers_in_queue (h), 0);

    /* We create RTP buffers with timestamps that will eventually wrap around 0
       to be sure, rtprtxsend can handle it properly */
    push_pull_and_verify (h,
        create_rtp_buffer_with_timestamp (master_ssrc, master_pt, 0x100 + i,
            timestamp, pts), FALSE, master_ssrc, master_pt, 0x100 + i, 0, 0);
  }

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_START_TEST (test_rtxsender_max_size_packets)
{
  test_rtxsender_packet_retention (FALSE, TRUE);
}

GST_END_TEST;

GST_START_TEST (test_rtxsender_max_size_time)
{
  test_rtxsender_packet_retention (TRUE, TRUE);
}

GST_END_TEST;

GST_START_TEST (test_rtxsender_max_size_time_no_clock_rate)
{
  test_rtxsender_packet_retention (TRUE, FALSE);
}

GST_END_TEST;

static void
test_rtxqueue_packet_retention (gboolean test_with_time)
{
  guint ssrc = 1234567;
  guint pt = 96;
  gint num_buffers = test_with_time ? 30 : 10;
  gint half_buffers = num_buffers / 2;
  GstClockTime timestamp_delta = GST_SECOND / 30;
  GstClockTime timestamp = 0;
  GstBuffer *buf;
  GstHarness *h;
  gint i, j;

  h = gst_harness_new ("rtprtxqueue");

  /* In both cases we want the rtxqueue to store 'half_buffers'
     amount of buffers at most. In max-size-packets mode, it's trivial.
     In max-size-time mode, we specify almost half a second, which is
     the equivalent of 15 frames in a 30fps video stream.
   */
  g_object_set (h->element,
      "max-size-packets", test_with_time ? 0 : half_buffers,
      "max-size-time", test_with_time ? 498 : 0, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "media = (string)video, payload = (int)96, "
      "ssrc = (uint)1234567, clock-rate = (int)90000, "
      "encoding-name = (string)RAW");

  /* Now push all buffers and request retransmission every time for all of them.
   * Note that rtprtxqueue sends retransmissions in chain(), just before
   * pushing out the chained buffer, a differentiation from rtprtxsend above
   */
  for (i = 0; i < num_buffers; i++, timestamp += timestamp_delta) {
    /* Request to retransmit all the previous ones */
    for (j = 0; j < i; j++) {
      guint rtx_seqnum = 0x100 + j;
      gst_harness_push_upstream_event (h,
          create_rtx_event (ssrc, pt, rtx_seqnum));
    }

    /* push one packet */
    buf = create_rtp_buffer (ssrc, pt, 0x100 + i);
    GST_BUFFER_TIMESTAMP (buf) = timestamp;
    gst_harness_push (h, buf);

    /* Pull the ones supposed to be retransmitted */
    for (j = 0; j < i; j++) {
      guint rtx_seqnum = 0x100 + j;
      if (j >= i - half_buffers)
        pull_and_verify (h, FALSE, ssrc, pt, rtx_seqnum, 0, 0);
    }

    /* There should be only one packet remaining in the queue now */
    fail_unless_equals_int (gst_harness_buffers_in_queue (h), 1);

    /* pull the one that we just pushed (comes after the retransmitted ones) */
    pull_and_verify (h, FALSE, ssrc, pt, 0x100 + i, 0, 0);

    /* Check there no extra buffers in the harness queue */
    fail_unless_equals_int (gst_harness_buffers_in_queue (h), 0);
  }

  gst_harness_teardown (h);
}

GST_START_TEST (test_rtxqueue_max_size_packets)
{
  test_rtxqueue_packet_retention (FALSE);
}

GST_END_TEST;

GST_START_TEST (test_rtxqueue_max_size_time)
{
  test_rtxqueue_packet_retention (TRUE);
}

GST_END_TEST;

/* In this test, we verify the behaviour of rtprtxsend when
 * generic caps are provided to its sink pad, this is useful
 * when connected to an rtp funnel.
 */
GST_START_TEST (test_rtxsender_clock_rate_map)
{
  GstBuffer *inbuf, *outbuf;
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  guint master_clock_rate = 90000;
  GstStructure *pt_map;
  GstStructure *clock_rate_map;
  GstHarness *hsend = gst_harness_new ("rtprtxsend");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  clock_rate_map = gst_structure_new ("application/x-rtp-clock-rate-map",
      "96", G_TYPE_UINT, master_clock_rate, NULL);
  g_object_set (hsend->element, "payload-type-map", pt_map,
      "clock-rate-map", clock_rate_map, "max-size-time", 1000, NULL);
  gst_structure_free (pt_map);
  gst_structure_free (clock_rate_map);

  gst_harness_set_src_caps_str (hsend, "application/x-rtp");

  inbuf = create_rtp_buffer (master_ssrc, master_pt, 100);
  gst_harness_push (hsend, inbuf);

  outbuf = gst_harness_pull (hsend);
  fail_unless (outbuf == inbuf);
  gst_buffer_unref (outbuf);

  gst_harness_push_upstream_event (hsend, create_rtx_event (master_ssrc,
          master_pt, 100));

  outbuf = gst_harness_pull (hsend);
  fail_unless (outbuf);
  gst_buffer_unref (outbuf);

  fail_unless_equals_int (gst_harness_buffers_in_queue (hsend), 0);

  /* Thanks to the provided clock rate, rtprtxsend should be able to
   * determine that the previously pushed buffer should be cleared from
   * its rtx queue */
  inbuf = create_rtp_buffer (master_ssrc, master_pt, 131);
  gst_harness_push (hsend, inbuf);

  outbuf = gst_harness_pull (hsend);
  fail_unless (outbuf == inbuf);
  gst_buffer_unref (outbuf);

  fail_unless_equals_int (gst_harness_buffers_in_queue (hsend), 0);

  gst_harness_push_upstream_event (hsend, create_rtx_event (master_ssrc,
          master_pt, 100));

  fail_unless_equals_int (gst_harness_buffers_in_queue (hsend), 0);

  gst_harness_teardown (hsend);
}

GST_END_TEST;

#define TWCC_EXTMAP_STR "http://www.ietf.org/id/draft-holmer-rmcat-transport-wide-cc-extensions-01"
GST_START_TEST (test_rtxsend_header_extensions_copy)
{
  const guint packets_num = 5;
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  GstStructure *pt_map;
  GstBuffer *inbufs[5];
  GstHarness *hrecv = gst_harness_new ("rtprtxreceive");
  GstHarness *hsend = gst_harness_new ("rtprtxsend");
  GstRTPHeaderExtension *twcc;
  guint twcc_hdr_id = 7;
  guint i;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  g_object_set (hrecv->element, "payload-type-map", pt_map, NULL);
  g_object_set (hsend->element, "payload-type-map", pt_map, NULL);

  gst_harness_set_src_caps_str (hsend, "application/x-rtp, "
      "media = (string)video, payload = (int)96, "
      "ssrc = (uint)1234567, clock-rate = (int)90000, "
      "encoding-name = (string)RAW");
  gst_harness_set_src_caps_str (hrecv, "application/x-rtp, "
      "media = (string)video, payload = (int)96, "
      "ssrc = (uint)1234567, clock-rate = (int)90000, "
      "encoding-name = (string)RAW");

  twcc = gst_rtp_header_extension_create_from_uri (TWCC_EXTMAP_STR);
  gst_rtp_header_extension_set_id (twcc, twcc_hdr_id);

  /* Push 'packets_num' packets through rtxsend to rtxreceive */
  guint8 twcc_seq[2] = { 0, };
  for (i = 0; i < packets_num; ++i) {
    GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

    twcc_seq[0] = i;
    inbufs[i] = create_rtp_buffer (master_ssrc, master_pt, 100 + i);

    fail_unless (gst_rtp_buffer_map (inbufs[i], GST_MAP_READWRITE, &rtp));
    fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp,
            twcc_hdr_id, "100", 2));
    gst_rtp_buffer_unmap (&rtp);

    fail_unless (gst_rtp_header_extension_write (twcc, inbufs[i],
            GST_RTP_HEADER_EXTENSION_ONE_BYTE, inbufs[i], twcc_seq,
            sizeof (twcc_seq)) >= 0);

    gst_harness_push (hsend, gst_buffer_ref (inbufs[i]));
    gst_harness_push (hrecv, gst_harness_pull (hsend));
    pull_and_verify (hrecv, FALSE, master_ssrc, master_pt, 100 + i, 0, 0);
  }
  gst_clear_object (&twcc);

  /* Getting rid of reconfigure event. Preparation before the next step */
  gst_event_unref (gst_harness_pull_upstream_event (hrecv));
  fail_unless_equals_int (gst_harness_upstream_events_in_queue (hrecv), 0);

  /* Push 'packets_num' RTX events through rtxreceive to rtxsend.
     Push RTX packets from rtxsend to rtxreceive and
     check that the packet produced out of RTX packet is the same
     as an original packet */
  for (i = 0; i < packets_num; ++i) {
    GstBuffer *outbuf;

    gst_harness_push_upstream_event (hrecv,
        create_rtx_event (master_ssrc, master_pt, 100 + i));
    gst_harness_push_upstream_event (hsend,
        gst_harness_pull_upstream_event (hrecv));
    gst_harness_push (hrecv, gst_harness_pull (hsend));

    outbuf = gst_harness_pull (hrecv);

    compare_rtp_packets (inbufs[i], outbuf);
    gst_buffer_unref (inbufs[i]);
    gst_buffer_unref (outbuf);
  }

  /* Check RTX stats */
  {
    guint rtx_requests;
    guint rtx_packets;
    guint rtx_assoc_packets;
    g_object_get (G_OBJECT (hsend->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets, NULL);
    fail_unless_equals_int (rtx_packets, packets_num);
    fail_unless_equals_int (rtx_requests, packets_num);

    g_object_get (G_OBJECT (hrecv->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets,
        "num-rtx-assoc-packets", &rtx_assoc_packets, NULL);
    fail_unless_equals_int (rtx_packets, packets_num);
    fail_unless_equals_int (rtx_requests, packets_num);
    fail_unless_equals_int (rtx_assoc_packets, packets_num);
  }

  gst_structure_free (pt_map);
  gst_harness_teardown (hrecv);
  gst_harness_teardown (hsend);
}

GST_END_TEST;

GST_START_TEST (test_rtxsender_copy_twcc_exthdr)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstBuffer *rtx_buf;
  guint8 twcc_ext_id = 5;
  GstHarness *h = gst_harness_new ("rtprtxsend");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 800, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  gst_harness_set_time (h, 0 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_twcc_ext (master_ssrc, master_pt, 0, 20,
          twcc_ext_id, 33));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 0, 0, 0);

  gst_harness_push_upstream_event (h, create_rtx_event (master_ssrc,
          master_pt, 0));

  rtx_buf = gst_harness_pull (h);
  verify_buf (rtx_buf, TRUE, rtx_ssrc, rtx_pt, 0, master_ssrc, 0);
  fail_unless (read_twcc_seqnum (rtx_buf, twcc_ext_id) == 33);
  gst_buffer_unref (rtx_buf);

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

static GstBuffer *
create_rtp_buffer_with_roi_ext (guint32 ssrc, guint8 payload_type,
    guint16 seqnum, guint payload_size, guint8 ext_id,
    guint16 x, guint16 y, guint16 w, guint16 h, guint8 id, guint16 num_faces)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf =
      create_rtp_buffer_with_payload_size (ssrc, payload_type, seqnum,
      payload_size);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  if (ext_id > 0) {
    guint8 data[11];
    GST_WRITE_UINT16_BE (&data[0], x);
    GST_WRITE_UINT16_BE (&data[2], y);
    GST_WRITE_UINT16_BE (&data[4], w);
    GST_WRITE_UINT16_BE (&data[6], h);
    GST_WRITE_UINT16_BE (&data[9], num_faces);
    GST_WRITE_UINT8 (&data[8], id);
    gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, ext_id,
        data, sizeof (data));
  }

  gst_rtp_buffer_unmap (&rtp);

  return buf;
}

static void
read_roi (GstBuffer * buf, guint8 ext_id,
    guint16 * x, guint16 * y, guint16 * w, guint16 * h,
    guint8 * id, guint16 * num_faces)
{
  gpointer ext_data;
  guint ext_size;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  if (!gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp))
    return;

  if (!gst_rtp_buffer_get_extension_twobytes_header (&rtp, NULL, ext_id, 0,
          &ext_data, &ext_size)) {
    gst_rtp_buffer_unmap (&rtp);
    return;
  }

  fail_unless (ext_data != NULL);
  fail_unless (ext_size == 11);

  {
    const guint8 *bytes = (const guint8 *) ext_data;
    *x = GST_READ_UINT16_BE (&bytes[0]);
    *y = GST_READ_UINT16_BE (&bytes[2]);
    *w = GST_READ_UINT16_BE (&bytes[4]);
    *h = GST_READ_UINT16_BE (&bytes[6]);
    *id = GST_READ_UINT8 (&bytes[8]);
    *num_faces = GST_READ_UINT16_BE (&bytes[9]);
  }
  gst_rtp_buffer_unmap (&rtp);
}

GST_START_TEST (test_rtxsender_copy_roi_exthdr)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstBuffer *inbuf, *outbuf, *rtxbuf;
  guint8 ext_id = 5;
  GstHarness *hsend = gst_harness_new ("rtprtxsend");
  GstHarness *hrecv = gst_harness_new ("rtprtxreceive");
  guint16 expected_x = 2, actual_x = 0;
  guint16 expected_y = 3, actual_y = 0;
  guint16 expected_w = 5, actual_w = 0;
  guint16 expected_h = 7, actual_h = 0;
  guint8 expected_id = 11, actual_id = 0;
  guint16 expected_num_faces = 13, actual_num_faces = 0;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (hsend->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 800, NULL);
  g_object_set (hrecv->element,
      "payload-type-map", pt_map, "ssrc-map", ssrc_map, NULL);

  gst_harness_set_src_caps_str (hsend, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");
  gst_harness_set_src_caps_str (hrecv, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  gst_harness_set_time (hsend, 0 * GST_MSECOND);
  gst_harness_set_time (hrecv, 0 * GST_MSECOND);

  /* create buffer with RoI extension on it */
  inbuf = create_rtp_buffer_with_roi_ext (master_ssrc, master_pt, 0, 20,
      ext_id, expected_x, expected_y, expected_w, expected_h,
      expected_id, expected_num_faces);

  /* push packets through rtxsend to rtxreceive */
  gst_harness_push (hsend, gst_buffer_ref (inbuf));
  gst_harness_push (hrecv, gst_harness_pull (hsend));
  pull_and_verify (hrecv, FALSE, master_ssrc, master_pt, 0, 0, 0);

  /* get rid of reconfigure event in preparation for next step */
  gst_event_unref (gst_harness_pull_upstream_event (hrecv));
  fail_unless_equals_int (gst_harness_upstream_events_in_queue (hrecv), 0);

  /* push RTX events through rtxsend to rtxreceive */
  gst_harness_push_upstream_event (hrecv,
      create_rtx_event (master_ssrc, master_pt, 0));
  gst_harness_push_upstream_event (hsend,
      gst_harness_pull_upstream_event (hrecv));

  rtxbuf = gst_harness_pull (hsend);
  verify_buf (rtxbuf, TRUE, rtx_ssrc, rtx_pt, 0, master_ssrc, 0);
  read_roi (rtxbuf, ext_id, &actual_x, &actual_y, &actual_w, &actual_h,
      &actual_id, &actual_num_faces);
  fail_unless_equals_int (expected_x, actual_x);
  fail_unless_equals_int (expected_y, actual_y);
  fail_unless_equals_int (expected_w, actual_w);
  fail_unless_equals_int (expected_h, actual_h);
  fail_unless_equals_int (expected_id, actual_id);
  fail_unless_equals_int (expected_num_faces, actual_num_faces);
  gst_harness_push (hrecv, rtxbuf);

  outbuf = gst_harness_pull (hrecv);
  compare_rtp_packets (inbuf, outbuf);
  gst_buffer_unref (inbuf);
  gst_buffer_unref (outbuf);

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (hsend);
  gst_harness_teardown (hrecv);
}

GST_END_TEST;

#define RTPHDREXT_STREAM_ID GST_RTP_HDREXT_BASE "sdes:rtp-stream-id"
#define RTPHDREXT_REPAIRED_STREAM_ID GST_RTP_HDREXT_BASE "sdes:repaired-rtp-stream-id"

GST_START_TEST (test_rtxsend_header_extensions)
{
  const guint packets_num = 5;
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_pt = 99;
  GstStructure *pt_map;
  GstBuffer *inbufs[5];
  GstHarness *hrecv = gst_harness_new ("rtprtxreceive");
  GstHarness *hsend = gst_harness_new ("rtprtxsend");
  GstRTPHeaderExtension *send_stream_id, *send_repaired_stream_id;
  GstRTPHeaderExtension *recv_stream_id, *recv_repaired_stream_id;
  guint stream_hdr_id = 1, repaired_hdr_id = 2;
  guint i;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  g_object_set (hrecv->element, "payload-type-map", pt_map, NULL);
  g_object_set (hsend->element, "payload-type-map", pt_map, NULL);

  gst_harness_set_src_caps_str (hsend, "application/x-rtp, "
      "media = (string)video, payload = (int)96, "
      "ssrc = (uint)1234567, clock-rate = (int)90000, "
      "encoding-name = (string)RAW");
  gst_harness_set_src_caps_str (hrecv, "application/x-rtp, "
      "media = (string)video, payload = (int)96, "
      "ssrc = (uint)1234567, clock-rate = (int)90000, "
      "encoding-name = (string)RAW");

  send_stream_id =
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_STREAM_ID);
  gst_rtp_header_extension_set_id (send_stream_id, stream_hdr_id);
  g_object_set (send_stream_id, "rid", "0", NULL);
  fail_unless (send_stream_id != NULL);
  g_signal_emit_by_name (hsend->element, "add-extension", send_stream_id);
  gst_clear_object (&send_stream_id);

  send_repaired_stream_id =
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_REPAIRED_STREAM_ID);
  g_object_set (send_repaired_stream_id, "rid", "0", NULL);
  gst_rtp_header_extension_set_id (send_repaired_stream_id, repaired_hdr_id);
  fail_unless (send_repaired_stream_id != NULL);
  g_signal_emit_by_name (hsend->element, "add-extension",
      send_repaired_stream_id);
  gst_clear_object (&send_repaired_stream_id);

  recv_stream_id =
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_STREAM_ID);
  gst_rtp_header_extension_set_id (recv_stream_id, stream_hdr_id);
  fail_unless (recv_stream_id != NULL);
  g_signal_emit_by_name (hrecv->element, "add-extension", recv_stream_id);
  gst_clear_object (&recv_stream_id);

  recv_repaired_stream_id =
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_REPAIRED_STREAM_ID);
  gst_rtp_header_extension_set_id (recv_repaired_stream_id, repaired_hdr_id);
  fail_unless (recv_repaired_stream_id != NULL);
  g_signal_emit_by_name (hrecv->element, "add-extension",
      recv_repaired_stream_id);
  gst_clear_object (&recv_repaired_stream_id);

  /* Push 'packets_num' packets through rtxsend to rtxreceive */
  for (i = 0; i < packets_num; ++i) {
    GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
    inbufs[i] = create_rtp_buffer (master_ssrc, master_pt, 100 + i);
    fail_unless (gst_rtp_buffer_map (inbufs[i], GST_MAP_READWRITE, &rtp));
    fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp,
            stream_hdr_id, "0", 1));
    gst_rtp_buffer_unmap (&rtp);
    gst_harness_push (hsend, gst_buffer_ref (inbufs[i]));
    gst_harness_push (hrecv, gst_harness_pull (hsend));
    pull_and_verify (hrecv, FALSE, master_ssrc, master_pt, 100 + i, 0, 0);
  }

  /* Getting rid of reconfigure event. Preparation before the next step */
  gst_event_unref (gst_harness_pull_upstream_event (hrecv));
  fail_unless_equals_int (gst_harness_upstream_events_in_queue (hrecv), 0);

  /* Push 'packets_num' RTX events through rtxreceive to rtxsend.
     Push RTX packets from rtxsend to rtxreceive and
     check that the packet produced out of RTX packet is the same
     as an original packet */
  for (i = 0; i < packets_num; ++i) {
    GstBuffer *outbuf;
    gst_harness_push_upstream_event (hrecv,
        create_rtx_event (master_ssrc, master_pt, 100 + i));
    gst_harness_push_upstream_event (hsend,
        gst_harness_pull_upstream_event (hrecv));
    gst_harness_push (hrecv, gst_harness_pull (hsend));

    outbuf = gst_harness_pull (hrecv);
    compare_rtp_packets (inbufs[i], outbuf);
    gst_buffer_unref (inbufs[i]);
    gst_buffer_unref (outbuf);
  }

  /* Check RTX stats */
  {
    guint rtx_requests;
    guint rtx_packets;
    guint rtx_assoc_packets;
    g_object_get (G_OBJECT (hsend->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets, NULL);
    fail_unless_equals_int (rtx_packets, packets_num);
    fail_unless_equals_int (rtx_requests, packets_num);

    g_object_get (G_OBJECT (hrecv->element),
        "num-rtx-requests", &rtx_requests,
        "num-rtx-packets", &rtx_packets,
        "num-rtx-assoc-packets", &rtx_assoc_packets, NULL);
    fail_unless_equals_int (rtx_packets, packets_num);
    fail_unless_equals_int (rtx_requests, packets_num);
    fail_unless_equals_int (rtx_assoc_packets, packets_num);
  }

  gst_structure_free (pt_map);
  gst_harness_teardown (hrecv);
  gst_harness_teardown (hsend);
}

GST_END_TEST;

static gssize
failing_write (G_GNUC_UNUSED GstRTPHeaderExtension * ext,
    G_GNUC_UNUSED const GstBuffer * input_meta,
    G_GNUC_UNUSED GstRTPHeaderExtensionFlags write_flags,
    G_GNUC_UNUSED GstBuffer * output, G_GNUC_UNUSED guint8 * data,
    G_GNUC_UNUSED gsize size)
{
  return -1;
}

static void
failing_ext_class_init (gpointer klass, G_GNUC_UNUSED gpointer class_data)
{
  GST_RTP_HEADER_EXTENSION_CLASS (klass)->write = failing_write;
}

/* Creates the header extension for @uri, failing to write, as
 * gst_rtp_header_extension_write() does on errors. */
static GstRTPHeaderExtension *
create_failing_ext (const gchar * uri)
{
  GstRTPHeaderExtension *ext = gst_rtp_header_extension_create_from_uri (uri);
  gchar *name = g_strconcat ("Failing", G_OBJECT_TYPE_NAME (ext), NULL);
  GType type = g_type_from_name (name);

  if (!type) {
    GTypeQuery query;

    g_type_query (G_OBJECT_TYPE (ext), &query);
    type = g_type_register_static_simple (G_OBJECT_TYPE (ext), name,
        query.class_size, failing_ext_class_init, query.instance_size, NULL, 0);
  }
  g_free (name);
  gst_object_unref (ext);

  return g_object_new (type, NULL);
}

/* Adds the header extension @ext, as id @id, to the element of @h. */
static void
add_extension (GstHarness * h, GstRTPHeaderExtension * ext, guint8 id)
{
  gst_rtp_header_extension_set_id (ext, id);
  g_signal_emit_by_name (h->element, "add-extension", ext);
  gst_object_unref (ext);
}

/* Adds a one or two byte header extension with element @id holding @data to
 * @buf, which is returned. */
static GstBuffer *
add_ext_element (GstBuffer * buf, gboolean two_byte, guint8 id,
    const gchar * data)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  guint size = (guint) strlen (data);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  if (two_byte)
    fail_unless (gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, id,
            data, size));
  else
    fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, id, data,
            size));
  gst_rtp_buffer_unmap (&rtp);

  return buf;
}

/* Checks that the header extension of @buf is that of @orig, as is. */
static void
check_ext_copied_as_is (GstBuffer * buf, GstBuffer * orig)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstRTPBuffer orig_rtp = GST_RTP_BUFFER_INIT;

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless (gst_rtp_buffer_map (orig, GST_MAP_READ, &orig_rtp));
  fail_unless_equals_uint64 (rtp.size[1], orig_rtp.size[1]);
  fail_unless_equals_int (memcmp (rtp.data[1], orig_rtp.data[1],
          orig_rtp.size[1]), 0);
  gst_rtp_buffer_unmap (&orig_rtp);
  gst_rtp_buffer_unmap (&rtp);
}

GST_START_TEST (test_rtxsend_rid_write_failure)
{
  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstStructure *ssrc_map =
      create_rtx_map ("application/x-rtp-ssrc-map", 1234567, 7654321);
  GstStructure *pt_map = create_rtx_map ("application/x-rtp-pt-map", 96, 99);
  guint16 seqnum;

  g_object_set (h->element, "ssrc-map", ssrc_map, "payload-type-map", pt_map,
      NULL);
  gst_structure_free (ssrc_map);
  gst_structure_free (pt_map);
  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "clock-rate = (int)90000");
  add_extension (h,
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_STREAM_ID), 1);
  add_extension (h, create_failing_ext (RTPHDREXT_REPAIRED_STREAM_ID), 2);

  /* the rid in a one byte extension, then in a two byte one */
  for (seqnum = 100; seqnum <= 101; seqnum++) {
    GstBuffer *buf = add_ext_element (create_rtp_buffer (1234567, 96, seqnum),
        seqnum == 101, 1, "0");
    GstBuffer *rtxbuf;

    push_pull_and_verify (h, gst_buffer_ref (buf), FALSE, 1234567, 96, seqnum,
        0, 0);
    gst_harness_push_upstream_event (h, create_rtx_event (1234567, 96, seqnum));
    rtxbuf = gst_harness_pull (h);
    verify_buf (rtxbuf, TRUE, 7654321, 99, seqnum, 1234567, seqnum);
    check_ext_copied_as_is (rtxbuf, buf);
    gst_buffer_unref (rtxbuf);
    gst_buffer_unref (buf);
  }

  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxreceive_rid_write_failure)
{
  GstHarness *h = create_rtxreceive_harness (1234567, 96, 100);
  guint16 osn;

  add_extension (h, create_failing_ext (RTPHDREXT_STREAM_ID), 1);
  add_extension (h,
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_REPAIRED_STREAM_ID),
      2);

  /* the rid in a one byte extension, then in a two byte one; the RTX stream
   * is associated with the original one by the first packet */
  for (osn = 100; osn <= 101; osn++) {
    GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
    GstBuffer *buf = gst_rtp_buffer_new_allocate (2 + 29, 0, 0);
    GstBuffer *outbuf;

    fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
    gst_rtp_buffer_set_ssrc (&rtp, 7654321);
    gst_rtp_buffer_set_payload_type (&rtp, 99);
    gst_rtp_buffer_set_seq (&rtp, osn + 100);
    memset (gst_rtp_buffer_get_payload (&rtp), 0x29, 2 + 29);
    GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (&rtp), osn);
    gst_rtp_buffer_unmap (&rtp);
    add_ext_element (buf, osn == 101, 2, "0");

    outbuf = gst_harness_push_and_pull (h, gst_buffer_ref (buf));
    verify_buf (outbuf, FALSE, 1234567, 96, osn, 0, 0);
    check_ext_copied_as_is (outbuf, buf);
    gst_buffer_unref (outbuf);
    gst_buffer_unref (buf);
  }

  gst_harness_teardown (h);
}

GST_END_TEST;

/* Creates an RTX packet of OSN @osn with, in a one or two byte header
 * extension, the element @rid_id holding @long_rid, then @n_short elements
 * @rid_id holding @short_rid and then @n_other elements of id 3. */
static GstBuffer *
create_rtx_with_rids (guint16 osn, gboolean two_byte, guint8 rid_id,
    const gchar * long_rid, const gchar * short_rid, guint n_short,
    guint n_other)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf = gst_rtp_buffer_new_allocate (2 + 29, 0, 0);
  guint i;

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  gst_rtp_buffer_set_ssrc (&rtp, 7654321);
  gst_rtp_buffer_set_payload_type (&rtp, 99);
  gst_rtp_buffer_set_seq (&rtp, osn + 100);
  memset (gst_rtp_buffer_get_payload (&rtp), 0x29, 2 + 29);
  GST_WRITE_UINT16_BE (gst_rtp_buffer_get_payload (&rtp), osn);
  gst_rtp_buffer_unmap (&rtp);

  add_ext_element (buf, two_byte, rid_id, long_rid);
  for (i = 0; i < n_short; i++)
    add_ext_element (buf, two_byte, rid_id, short_rid);
  for (i = 0; i < n_other; i++)
    add_ext_element (buf, two_byte, 3, "zzzz");

  return buf;
}

GST_START_TEST (test_rtxreceive_rid_rewrite_bounded)
{
  GstHarness *h = create_rtxreceive_harness (1234567, 96, 100);
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf, *expected, *outbuf;
  guint8 *data;
  guint i;

  add_extension (h,
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_STREAM_ID), 1);
  add_extension (h,
      gst_rtp_header_extension_create_from_uri (RTPHDREXT_REPAIRED_STREAM_ID),
      2);

  /* repaired-rids that are prefixes of the previous one are rewritten as
   * themselves, not as the previous, longer rid */
  buf = create_rtx_with_rids (100, FALSE, 2, "abcdefghijklmnop", "a", 4, 16);
  expected = create_rtx_with_rids (100, FALSE, 1, "abcdefghijklmnop", "a", 4,
      16);
  outbuf = gst_harness_push_and_pull (h, buf);
  verify_buf (outbuf, FALSE, 1234567, 96, 100, 0, 0);
  check_ext_copied_as_is (outbuf, expected);
  gst_buffer_unref (outbuf);
  gst_buffer_unref (expected);

  /* empty repaired-rids can't be read: the extension is copied as is. The
   * empty elements are written by hand, as gst_rtp_buffer_add_extension_*()
   * overwrites them */
  buf = create_rtx_with_rids (101, TRUE, 2, "abcdefghijklmnop", NULL, 0, 0);
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_WRITE, &rtp));
  fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 0x1000, 22));
  fail_unless (gst_rtp_buffer_get_extension_data (&rtp, NULL,
          (gpointer *) & data, NULL));
  memset (data, 0, 22 * 4);
  data[0] = 2;
  data[1] = 16;
  memcpy (&data[2], "abcdefghijklmnop", 16);
  for (i = 0; i < 4; i++)
    data[18 + 2 * i] = 2;
  for (i = 0; i < 10; i++) {
    data[26 + 6 * i] = 3;
    data[27 + 6 * i] = 4;
    memcpy (&data[28 + 6 * i], "zzzz", 4);
  }
  gst_rtp_buffer_unmap (&rtp);
  outbuf = gst_harness_push_and_pull (h, gst_buffer_ref (buf));
  verify_buf (outbuf, FALSE, 1234567, 96, 101, 0, 0);
  check_ext_copied_as_is (outbuf, buf);
  gst_buffer_unref (outbuf);
  gst_buffer_unref (buf);

  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsender_stuffing)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 800, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  /* 800 kbps = 100 kBps. 10 ms distance between each packet means 100 packets
   * per second and 1000 bytes per packet to hit target kbps.
   * We stuff considering the payload length. */
  gst_harness_set_time (h, 0 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 0, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 0, 0, 0);

  gst_harness_set_time (h, 10 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 1, 580));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 1, 0, 0);
  /* budget 1000, sent 600, no stuffing (stuff with 580 will exceed budget) */

  gst_harness_set_time (h, 20 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 2, 600));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 2, 0, 0);
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 2, -1, -1);

  gst_harness_set_time (h, 30 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 3, 200));
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 2, -1, -1);
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 3, 0, 0);

  gst_harness_set_time (h, 40 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 4, 600));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 4, 0, 0);
  g_usleep (G_USEC_PER_SEC / 100);
  fail_if (gst_harness_try_pull (h));

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

/*
* This tests verify that the element doesn't generate stuffing buffers, unless
* the property is set to non zero.
*/
GST_START_TEST (test_rtxsender_stuffing_toggle)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 0, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  gst_harness_set_time (h, 0 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 0, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 0, 0, 0);

  gst_harness_set_time (h, 10 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 1, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 1, 0, 0);

  gst_harness_set_time (h, 20 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 2, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 2, 0, 0);

  /* 80 kbps = 10 kBps. 10 ms distance between each packet means 10 packets
   * per second and 100 bytes per packet to hit target kbps.
   * We stuff considering the payload length. */
  g_object_set (h->element, "stuffing-kbps", 245, NULL);

  gst_harness_set_time (h, 30 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 3, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 3, 0, 0);

  gst_harness_set_time (h, 40 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 4, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 4, 0, 0);

  /* budget 100, sent 40, so stuff with #2, 3 and 4, total of 60 bytes */
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 2, -1, -1);
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 3, -1, -1);
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 4, -1, -1);

  /* disable stuffing */
  g_object_set (h->element, "stuffing-kbps", 0, NULL);

  gst_harness_set_time (h, 50 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 5, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 5, 0, 0);

  g_usleep (G_USEC_PER_SEC / 100);
  fail_if (gst_harness_try_pull (h));

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

/*
* This tests verify that buffers with payload types that are not marked for
* RTX, also generate stuffing.
*/
GST_START_TEST (test_rtxsender_stuffing_non_rtx_packets)
{
  guint video_ssrc = 1234567;
  guint video_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  guint audio_ssrc = 6789123;
  guint audio_pt = 111;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 800, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  /* 800 kbps = 100 kBps. 10 ms distance between each packet means 100 packets
   * per second and 1000 bytes per packet to hit target kbps.
   * We stuff considering the payload length. */
  gst_harness_set_time (h, 0 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (video_ssrc, video_pt, 0, 20));
  pull_and_verify (h, FALSE, video_ssrc, video_pt, 0, 0, 0);

  gst_harness_set_time (h, 10 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (video_ssrc, video_pt, 1, 580));
  pull_and_verify (h, FALSE, video_ssrc, video_pt, 1, 0, 0);
  /* budget 1000, sent 600, no stuffing (stuff with 580 will exceed budget) */

  gst_harness_set_time (h, 20 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (video_ssrc, video_pt, 2, 600));
  pull_and_verify (h, FALSE, video_ssrc, video_pt, 2, 0, 0);
  /* budget 2000, sent 1200, stuff with #2, 600 bytes */
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 2, -1, -1);

  gst_harness_set_time (h, 30 * GST_MSECOND);
  /* audio packet comes in.. */
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (audio_ssrc, audio_pt, 0, 200));
  /* budget 3000, sent 2000, stuff with #2, 600 bytes */
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 2, -1, -1);
  pull_and_verify (h, FALSE, audio_ssrc, audio_pt, 0, 0, 0);

  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (video_ssrc, video_pt, 4, 600));
  pull_and_verify (h, FALSE, video_ssrc, video_pt, 4, 0, 0);
  /* budget 4000, sent 2600, no more stuffing */
  g_usleep (G_USEC_PER_SEC / 100);
  fail_if (gst_harness_try_pull (h));

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

/*
* This tests verify that buffers over the window size time are not included for stuffing.
*/
GST_START_TEST (test_rtxsender_stuffing_window)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstBuffer *buf;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 80, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  /* 80 kbps = 10 kBps. 10 ms distance between each packet means 10 packets
   * per second and 100 bytes per packet to hit target kbps.
   * We stuff considering the payload length. */
  gst_harness_set_time (h, 0 * GST_MSECOND);
  buf = create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 0, 80);
  GST_BUFFER_PTS (buf) = 0;
  gst_harness_push (h, buf);

  pull_and_verify (h, FALSE, master_ssrc, master_pt, 0, 0, 0);
  /* budget 100, sent 80 */

  gst_harness_set_time (h, 10 * GST_MSECOND);
  buf = create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 1, 80);
  GST_BUFFER_PTS (buf) = 10 * GST_MSECOND;
  gst_harness_push (h, buf);

  pull_and_verify (h, FALSE, master_ssrc, master_pt, 1, 0, 0);
  /* budget 200, sent 160, no stuffing */

  gst_harness_set_time (h, 110 * GST_MSECOND);
  buf = create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 2, 80);
  GST_BUFFER_PTS (buf) = 110 * GST_MSECOND;
  gst_harness_push (h, buf);
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 2, 0, 0);

  /* we have budget, so stuff with #1 and #2, but #0 is too old */
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 1, -1, -1);
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 2, -1, -1);

  g_usleep (G_USEC_PER_SEC / 100);
  fail_if (gst_harness_try_pull (h));

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

/*
* This tests verify that even though there is no packets under the stuffing
* window, the element still produces stuffing.
*/
GST_START_TEST (test_rtxsender_stuffing_no_packets_under_window)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");
  GstBuffer *buf;
  gint i;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 80, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  /* 80 kbps = 10 kBps. 10 ms distance between each packet means 10 packets
   * per second and 100 bytes per packet to hit target kbps.
   * We stuff considering the payload length. */
  gst_harness_set_time (h, 0 * GST_MSECOND);
  buf = create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 0, 80);
  GST_BUFFER_PTS (buf) = 0;
  gst_harness_push (h, buf);
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 0, 0, 0);
  /* budget 100, sent 80 */

  gst_harness_set_time (h, 10 * GST_MSECOND);
  buf = create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 1, 80);
  GST_BUFFER_PTS (buf) = 10 * GST_MSECOND;
  gst_harness_push (h, buf);
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 1, 0, 0);
  /* budget 200, sent 160, no stuffing */

  /* advance far ahead, so the buffers are out of the window */
  gst_harness_set_time (h, 150 * GST_MSECOND);
  buf = create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 2, 80);
  GST_BUFFER_PTS (buf) = 20 * GST_MSECOND;
  gst_harness_push (h, buf);
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 2, 0, 0);

  /* we have budget, non of the above are under the window, so we stuff
     repeatedly with the latest buffer */
  for (i = 0; i < 4; i++) {
    pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 2, -1, -1);
  }

  g_usleep (G_USEC_PER_SEC / 100);
  fail_if (gst_harness_try_pull (h));

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsender_stuffing_sanity_when_input_rate_is_extreme)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");
  gint i;

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 1, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  /* Produce an insane amount of data so that variables may overflow (more
   * than G_MAXINT bits). No stuffing should be produced. */
  for (i = 0; i < 300; i++) {
    gst_harness_set_time (h, i * GST_NSECOND);
    gst_harness_push (h,
        create_rtp_buffer_with_payload_size (master_ssrc, master_pt, i,
            1000000));
    pull_and_verify (h, FALSE, master_ssrc, master_pt, i, 0, 0);
  }
  fail_if (gst_harness_try_pull (h));

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_rtxsender_stuffing_does_not_interfer_with_rtx)
{
  /* Stuffing packets should be considered a part of the original data in
   * terms of counting bits and should not interfer with rtx-kbps */
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map, "stuffing-kbps", 800, "max-kbps", 400, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  gst_harness_set_time (h, 0 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 0, 100));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 0, 0, 0);

  gst_harness_set_time (h, 10 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 1, 500));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 1, 0, 0);
  /* budget 1000, sent 600 */

  /* Request and send RTX packet. Not calculated in budget */
  gst_harness_push_upstream_event (h,
      create_rtx_event (master_ssrc, master_pt, 1));
  pull_and_verify (h, TRUE, rtx_ssrc, rtx_pt, 1, master_ssrc, 1);

  /* Send media packet. Budget should still be untouched for before.  */
  gst_harness_set_time (h, 20 * GST_MSECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 2, 400));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 2, 0, 0);

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

static guint MAX_BURST_PACKETS[] = {
  5, 10, 100, 500, 777,
};

GST_START_TEST (test_rtxsender_stuffing_max_burst_packets)
{
  guint master_ssrc = 1234567;
  guint master_pt = 96;
  guint rtx_ssrc = 7777777;
  guint rtx_pt = 99;
  GstStructure *pt_map, *ssrc_map;
  GstHarness *h = gst_harness_new ("rtprtxsend");
  guint max_burst_packets = MAX_BURST_PACKETS[__i__];

  pt_map = gst_structure_new ("application/x-rtp-pt-map",
      "96", G_TYPE_UINT, rtx_pt, NULL);
  ssrc_map = gst_structure_new ("application/x-rtp-ssrc-map",
      "1234567", G_TYPE_UINT, rtx_ssrc, NULL);
  g_object_set (h->element,
      "payload-type-map", pt_map,
      "ssrc-map", ssrc_map,
      "stuffing-kbps", 2000,
      "stuffing-max-burst-packets", max_burst_packets, NULL);

  gst_harness_set_src_caps_str (h, "application/x-rtp, "
      "payload = (int)96, " "ssrc = (uint)1234567, " "clock-rate = (int)90000");

  gst_harness_set_time (h, 0 * GST_MSECOND);
  /* push only a very small buffer to force the creation of a lot of stuffing */
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 0, 20));
  pull_and_verify (h, FALSE, master_ssrc, master_pt, 0, master_ssrc, 0);

  /* set the time 1 second in the future, to create a huge deficit on stuffing */
  gst_harness_set_time (h, 1 * GST_SECOND);
  gst_harness_push (h,
      create_rtp_buffer_with_payload_size (master_ssrc, master_pt, 0, 20));

  /* verify we don't burst out more than the configured max-burst, plus the
     one packet we pushed */
  fail_unless_equals_int (gst_harness_buffers_in_queue (h),
      max_burst_packets + 1);

  gst_structure_free (pt_map);
  gst_structure_free (ssrc_map);
  gst_harness_teardown (h);
}

GST_END_TEST;

static Suite *
rtprtx_suite (void)
{
  Suite *s = suite_create ("rtprtx");
  TCase *tc_chain = tcase_create ("general");

  tcase_set_timeout (tc_chain, 120);

  suite_add_tcase (s, tc_chain);

  tcase_add_test (tc_chain, test_rtxsend_basic);
  tcase_add_test (tc_chain, test_rtxsend_disabled_enabled_disabled);
  tcase_add_test (tc_chain, test_rtxsend_configured_not_playing_cleans_up);
  tcase_add_test (tc_chain, test_rtxsend_shares_payload);
  tcase_add_test (tc_chain, test_rtxsend_stuffing_shares_payload);
  tcase_add_test (tc_chain, test_rtxsend_original_with_padding);

  tcase_add_test (tc_chain, test_rtxreceive_empty_rtx_packet);
  tcase_add_test (tc_chain, test_rtxreceive_chain_list_passthrough);
  tcase_add_test (tc_chain, test_rtxreceive_chain_list_with_rtx);
  tcase_add_test (tc_chain, test_rtxreceive_chain_list_all_dropped);
  tcase_add_test (tc_chain, test_rtxreceive_chain_list_no_map_passthrough);
  tcase_add_test (tc_chain, test_rtxreceive_chain_list_empty_rtx_packet);
  tcase_add_test (tc_chain, test_rtxreceive_shares_payload);
  tcase_add_test (tc_chain, test_rtxreceive_shares_payload_memory);
  tcase_add_test (tc_chain, test_rtxreceive_drops_padding);
  tcase_add_test (tc_chain, test_rtxsend_rtxreceive);
  tcase_add_test (tc_chain, test_rtxsend_rtxreceive_with_packet_loss);
  tcase_add_test (tc_chain, test_multi_rtxsend_rtxreceive_with_packet_loss);
  tcase_add_test (tc_chain, test_rtxsender_max_size_packets);
  tcase_add_test (tc_chain, test_rtxsender_max_size_time);
  tcase_add_test (tc_chain, test_rtxsender_max_size_time_no_clock_rate);

  tcase_add_test (tc_chain, test_rtxqueue_max_size_packets);
  tcase_add_test (tc_chain, test_rtxqueue_max_size_time);
  tcase_add_test (tc_chain, test_rtxsender_clock_rate_map);
  tcase_add_test (tc_chain, test_rtxsend_header_extensions);
  tcase_add_test (tc_chain, test_rtxsend_rid_write_failure);
  tcase_add_test (tc_chain, test_rtxreceive_rid_write_failure);
  tcase_add_test (tc_chain, test_rtxreceive_rid_rewrite_bounded);
  tcase_add_test (tc_chain, test_rtxsend_header_extensions_copy);
  tcase_add_test (tc_chain, test_rtxsender_copy_twcc_exthdr);
  tcase_add_test (tc_chain, test_rtxsender_copy_roi_exthdr);

  tcase_add_test (tc_chain, test_rtxsender_stuffing);
  tcase_add_test (tc_chain, test_rtxsender_stuffing_toggle);
  tcase_add_test (tc_chain, test_rtxsender_stuffing_non_rtx_packets);
  tcase_add_test (tc_chain, test_rtxsender_stuffing_window);
  tcase_add_test (tc_chain, test_rtxsender_stuffing_no_packets_under_window);
  tcase_add_test (tc_chain,
      test_rtxsender_stuffing_sanity_when_input_rate_is_extreme);
  tcase_add_test (tc_chain, test_rtxsender_stuffing_does_not_interfer_with_rtx);

  tcase_add_loop_test (tc_chain, test_rtxsender_stuffing_max_burst_packets,
      0, G_N_ELEMENTS (MAX_BURST_PACKETS));


  return s;
}

GST_CHECK_MAIN (rtprtx);
