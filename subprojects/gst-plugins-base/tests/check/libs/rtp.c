/* GStreamer unit tests for the RTP support library
 *
 * Copyright (C) 2007 Tim-Philipp Müller <tim centricular net>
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

#include <gst/check/gstcheck.h>

#include <gst/rtp/gstrtpbuffer.h>
#include <gst/rtp/gstrtphdrext.h>
#include <gst/rtp/gstrtcpbuffer.h>
#include <gst/video/gstvideometa.h>
#include <string.h>

#define RTP_HEADER_LEN 12

static GstBuffer *create_feedback_buffer (gboolean with_padding);

GST_START_TEST (test_rtp_buffer)
{
  GstBuffer *buf;
  GstMapInfo map;
  guint8 *data;
  gsize size;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  /* check GstRTPHeader structure alignment and packing */
  buf = gst_rtp_buffer_new_allocate (16, 4, 0);
  fail_unless (buf != NULL);
  gst_buffer_map (buf, &map, GST_MAP_READWRITE);
  data = map.data;
  size = map.size;
  fail_unless_equals_int (size, RTP_HEADER_LEN + 16 + 4);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  /* check defaults */
  fail_unless_equals_int (gst_rtp_buffer_get_version (&rtp), 2);
  fail_unless (gst_rtp_buffer_get_padding (&rtp));
  fail_if (gst_rtp_buffer_get_extension (&rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_csrc_count (&rtp), 0);
  fail_if (gst_rtp_buffer_get_marker (&rtp));
  fail_unless (gst_rtp_buffer_get_payload_type (&rtp) == 0);
  fail_unless_equals_int (GST_READ_UINT16_BE (data), 0xa000);

  /* check version in bitfield */
  gst_rtp_buffer_set_version (&rtp, 3);
  fail_unless_equals_int (gst_rtp_buffer_get_version (&rtp), 3);
  fail_unless_equals_int ((data[0] & 0xC0) >> 6, 3);
  gst_rtp_buffer_set_version (&rtp, 2);
  fail_unless_equals_int (gst_rtp_buffer_get_version (&rtp), 2);
  fail_unless_equals_int ((data[0] & 0xC0) >> 6, 2);

  /* check padding bit */
  gst_rtp_buffer_set_padding (&rtp, TRUE);
  fail_unless (gst_rtp_buffer_get_padding (&rtp));
  fail_unless_equals_int ((data[0] & 0x20) >> 5, 1);
  gst_rtp_buffer_set_padding (&rtp, FALSE);
  fail_if (gst_rtp_buffer_get_padding (&rtp));
  fail_unless_equals_int ((data[0] & 0x20) >> 5, 0);

  /* check marker bit */
  gst_rtp_buffer_set_marker (&rtp, TRUE);
  fail_unless (gst_rtp_buffer_get_marker (&rtp));
  fail_unless_equals_int ((data[1] & 0x80) >> 7, 1);
  gst_rtp_buffer_set_marker (&rtp, FALSE);
  fail_if (gst_rtp_buffer_get_marker (&rtp));
  fail_unless_equals_int ((data[1] & 0x80) >> 7, 0);

  /* check sequence offset */
  gst_rtp_buffer_set_seq (&rtp, 0xF2C9);
  fail_unless_equals_int (gst_rtp_buffer_get_seq (&rtp), 0xF2C9);
  fail_unless_equals_int (GST_READ_UINT16_BE (data + 2), 0xF2C9);
  gst_rtp_buffer_set_seq (&rtp, 0);
  fail_unless_equals_int (gst_rtp_buffer_get_seq (&rtp), 0);
  fail_unless_equals_int (GST_READ_UINT16_BE (data + 2), 0);

  /* check timestamp offset */
  gst_rtp_buffer_set_timestamp (&rtp, 432191);
  fail_unless_equals_int (GST_READ_UINT32_BE (data + 4), 432191);
  fail_unless_equals_int (gst_rtp_buffer_get_timestamp (&rtp), 432191);
  gst_rtp_buffer_set_timestamp (&rtp, 0);
  fail_unless_equals_int (gst_rtp_buffer_get_timestamp (&rtp), 0);
  fail_unless_equals_int (GST_READ_UINT32_BE (data + 4), 0);

  /* check ssrc offset */
  gst_rtp_buffer_set_ssrc (&rtp, 0xf04043C2);
  fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtp), (gint) 0xf04043c2);
  fail_unless_equals_int (GST_READ_UINT32_BE (data + 4 + 4), (gint) 0xf04043c2);
  gst_rtp_buffer_set_ssrc (&rtp, 0);
  fail_unless_equals_int (gst_rtp_buffer_get_ssrc (&rtp), 0);
  fail_unless_equals_int (GST_READ_UINT32_BE (data + 4 + 4), 0);

  /* check csrc bits */
  fail_unless_equals_int (gst_rtp_buffer_get_csrc_count (&rtp), 0);
  GST_FIXME
      ("Unable to check CSRC. ASSERT_CRITICAL is broken. See MCU issue 21304");
  // ASSERT_CRITICAL (gst_rtp_buffer_get_csrc (&rtp, 0));
  fail_unless_equals_int (data[0] & 0xf, 0);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unmap (buf, &map);
  gst_buffer_unref (buf);

  /* and again, this time with CSRCs */
  buf = gst_rtp_buffer_new_allocate (16, 4, 3);
  fail_unless (buf != NULL);
  gst_buffer_map (buf, &map, GST_MAP_READWRITE);
  data = map.data;
  size = map.size;
  fail_unless_equals_int (size, RTP_HEADER_LEN + 16 + 4 + 4 * 3);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  fail_unless_equals_int (gst_rtp_buffer_get_csrc_count (&rtp), 3);
  GST_FIXME
      ("Unable to check CSRC. ASSERT_CRITICAL is broken. See MCU issue 21304");
  // ASSERT_CRITICAL (gst_rtp_buffer_get_csrc (&rtp, 3));
  fail_unless_equals_int (data[0] & 0xf, 3);
  fail_unless_equals_int (gst_rtp_buffer_get_csrc (&rtp, 0), 0);
  fail_unless_equals_int (gst_rtp_buffer_get_csrc (&rtp, 1), 0);
  fail_unless_equals_int (gst_rtp_buffer_get_csrc (&rtp, 2), 0);
  fail_unless_equals_int (gst_rtp_buffer_get_header_len (&rtp),
      RTP_HEADER_LEN + 4 * 3);
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp), 16);

  data += RTP_HEADER_LEN;       /* skip the other header stuff */
  gst_rtp_buffer_set_csrc (&rtp, 0, 0xf7c0);
  fail_unless_equals_int (GST_READ_UINT32_BE (data + 0 * 4), 0xf7c0);
  gst_rtp_buffer_set_csrc (&rtp, 1, 0xf7c1);
  fail_unless_equals_int (GST_READ_UINT32_BE (data + 1 * 4), 0xf7c1);
  gst_rtp_buffer_set_csrc (&rtp, 2, 0xf7c2);
  fail_unless_equals_int (GST_READ_UINT32_BE (data + 2 * 4), 0xf7c2);
  GST_FIXME
      ("Unable to check CSRC. ASSERT_CRITICAL is broken. See MCU issue 21304");
  // ASSERT_CRITICAL (gst_rtp_buffer_set_csrc (&rtp, 3, 0xf123));

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unmap (buf, &map);
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_validate_corrupt)
{
  GstBuffer *buf;
  guint8 corrupt_rtp_packet[58] = {
    0x90, 0x7a, 0xbf, 0x28, 0x3a, 0x8a, 0x0a, 0xf4, 0x69, 0x6b, 0x76, 0xc0,
    0x21, 0xe0, 0xe0, 0x60, 0x81, 0x10, 0x84, 0x30, 0x21, 0x52, 0x06, 0xc2,
    0xb8, 0x30, 0x10, 0x4c, 0x08, 0x62, 0x67, 0xc2, 0x6e, 0x1a, 0x53, 0x3f,
    0xaf, 0xd6, 0x1b, 0x29, 0x40, 0xe0, 0xa5, 0x83, 0x01, 0x4b, 0x04, 0x02,
    0xb0, 0x97, 0x63, 0x08, 0x10, 0x4b, 0x43, 0x85, 0x37, 0x2c
  };
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  buf = gst_buffer_new_and_alloc (sizeof (corrupt_rtp_packet));
  gst_buffer_fill (buf, 0, corrupt_rtp_packet, sizeof (corrupt_rtp_packet));
  fail_if (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_csrc_overflow)
{
  GstBuffer *buf;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  /* RTP packet with CSRC count of 15 but only 12 bytes total
   * Version=2, Padding=0, Extension=0, CC=15 (0x8F), Marker=0, PT=0
   * This should be rejected as the CSRC list would extend beyond packet */
  guint8 invalid_packet[] = {
    0x8F, 0x00, 0x00, 0x00,     /* V=2, CC=15, M=0, PT=0, seq=0 */
    0x00, 0x00, 0x00, 0x00,     /* timestamp = 0 */
    0x00, 0x00, 0x00, 0x00      /* ssrc = 0 */
        /* CSRC list missing - only 12 bytes but needs 12 + 15*4 = 72 bytes */
  };

  buf = gst_buffer_new_and_alloc (sizeof (invalid_packet));
  gst_buffer_fill (buf, 0, invalid_packet, sizeof (invalid_packet));

  /* This should fail due to CSRC list extending beyond packet boundary */
  fail_if (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_validate_padding)
{
  GstBuffer *buf;
  guint8 packet_with_padding[] = {
    0xa0, 0x60, 0x6c, 0x49, 0x58, 0xab, 0xaa, 0x65, 0x65, 0x2e, 0xaf, 0xce,
    0x68, 0xce, 0x3c, 0x80, 0x00, 0x00, 0x00, 0x04
  };
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  buf = gst_buffer_new_and_alloc (sizeof (packet_with_padding));
  gst_buffer_fill (buf, 0, packet_with_padding, sizeof (packet_with_padding));
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);

  /* Set the padding to something invalid */
  buf = gst_buffer_new_and_alloc (sizeof (packet_with_padding));
  gst_buffer_fill (buf, 0, packet_with_padding, sizeof (packet_with_padding));
  gst_buffer_memset (buf, gst_buffer_get_size (buf) - 1, 0xff, 1);
  fail_if (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));

  memset (&rtp, 0, sizeof (rtp));
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ |
          GST_RTP_BUFFER_MAP_FLAG_SKIP_PADDING, &rtp));
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);
}

GST_END_TEST;

#if 0
GST_START_TEST (test_rtp_buffer_list)
{
  GstBuffer *rtp_header;
  GstBuffer *rtp_payload;
  GstBufferList *list = NULL;
  GstBufferListIterator *it;
  guint i;

  list = gst_buffer_list_new ();
  it = gst_buffer_list_iterate (list);

  /* Creating a list of two RTP packages */

  /* Create first group to hold the rtp header and the payload */
  gst_buffer_list_iterator_add_group (it);
  rtp_header = gst_rtp_buffer_new_allocate (0, 0, 0);
  gst_buffer_list_iterator_add (it, rtp_header);
  rtp_payload = gst_buffer_new_and_alloc (42);
  gst_buffer_list_iterator_add (it, rtp_payload);

  /* Create second group to hold an rtp header and a payload */
  gst_buffer_list_iterator_add_group (it);
  rtp_header = gst_rtp_buffer_new_allocate (0, 0, 0);
  gst_buffer_list_iterator_add (it, rtp_header);
  rtp_payload = gst_buffer_new_and_alloc (42);
  gst_buffer_list_iterator_add (it, rtp_payload);

  gst_buffer_list_iterator_free (it);

  /* Test SEQ number */
  i = gst_rtp_buffer_list_set_seq (list, 1024);
  fail_if (1026 != i);
  fail_if (!gst_rtp_buffer_list_validate (list));

  /* Timestamp */
  gst_rtp_buffer_list_set_timestamp (list, 432191);
  fail_unless_equals_int (gst_rtp_buffer_list_get_timestamp (list), 432191);

  /* SSRC */
  gst_rtp_buffer_list_set_ssrc (list, 0xf04043C2);
  fail_unless_equals_int (gst_rtp_buffer_list_get_ssrc (list),
      (gint) 0xf04043c2);

  /* Payload type */
  gst_rtp_buffer_list_set_payload_type (list, 127);
  fail_unless_equals_int (gst_rtp_buffer_list_get_payload_type (list), 127);

  gst_buffer_list_unref (list);
}

GST_END_TEST;
#endif

GST_START_TEST (test_rtp_buffer_set_extension_data)
{
  GstBuffer *buf;
  guint8 *data;
  guint16 bits;
  guint size;
  guint8 misc_data[4] = { 1, 2, 3, 4 };
  gpointer pointer;
  guint8 appbits;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  /* check GstRTPHeader structure alignment and packing */
  buf = gst_rtp_buffer_new_allocate (4, 0, 0);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  /* should be possible to set the extension data */
  fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 270, 4));
  fail_unless (gst_rtp_buffer_get_extension (&rtp));
  gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer, &size);
  fail_unless (bits == 270);
  fail_unless (size == 4);
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);

  buf = gst_rtp_buffer_new_allocate (20, 0, 0);
  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  fail_if (gst_rtp_buffer_get_extension (&rtp));
  fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 333, 2));
  fail_unless (gst_rtp_buffer_get_extension (&rtp));
  gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer, &size);
  fail_unless (bits == 333);
  fail_unless (size == 2);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);

  /* Test header extensions with a one byte header */
  buf = gst_rtp_buffer_new_allocate (20, 0, 0);
  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  fail_if (gst_rtp_buffer_get_extension (&rtp));

  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 5,
          misc_data, 2));
  fail_unless (gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer,
          &size));
  fail_unless (bits == 0xBEDE);
  fail_unless (size == 1);
  data = (guint8 *) pointer;
  fail_unless (data[0] == ((5 << 4) | 1));
  fail_if (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 2,
          1, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          1, &pointer, &size));
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);

  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 5,
          misc_data, 4));
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          2, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 2,
          1, &pointer, &size));

  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 6,
          misc_data, 2));
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          3, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 2,
          1, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 6,
          2, &pointer, &size));
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);

  /* Test header extensions with a two bytes header */
  buf = gst_rtp_buffer_new_allocate (20, 0, 0);
  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  fail_if (gst_rtp_buffer_get_extension (&rtp));

  fail_unless (gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, 5,
          misc_data, 2));
  fail_unless (gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer,
          &size));
  fail_unless (bits == 0x100 << 4);
  fail_unless (size == 1);
  data = (guint8 *) pointer;
  fail_unless (data[0] == 5);
  fail_unless (data[1] == 2);
  fail_if (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 2,
          0, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          1, &pointer, &size));
  fail_unless (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);

  fail_unless (gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, 5,
          misc_data, 4));
  fail_unless (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          2, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 2,
          0, &pointer, &size));

  fail_unless (gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, 6,
          misc_data, 2));
  fail_unless (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          2, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 2,
          0, &pointer, &size));
  fail_if (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 6,
          1, &pointer, &size));
  fail_unless (gst_rtp_buffer_get_extension_twobytes_header (&rtp, &appbits, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_set_extension_data_shrink_data)
{
  GstBuffer *buf;
  guint16 bits;
  guint size;
  gpointer pointer;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  guint8 scratch_cmp[4 * 4] = { 0, };
  GstMapInfo info = GST_MAP_INFO_INIT;
  gsize i;

  buf = gst_rtp_buffer_new_allocate (20, 0, 0);
  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 270, 4));
  fail_unless (gst_rtp_buffer_get_extension (&rtp));
  gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer, &size);
  GST_MEMDUMP ("", pointer, size * 4);
  fail_unless (bits == 270);
  fail_unless (size == 4);
  for (i = 0; i < size * 4; i++) {
    guint8 *bytes = pointer;
    bytes[i] = i;
  }
  memcpy (scratch_cmp, pointer, size * 4);
  fail_unless_equals_int64 ((guint64) gst_buffer_get_size (buf), 52);
  gst_rtp_buffer_unmap (&rtp);

  /* ensure that the mapped buffer size matches */
  gst_buffer_map (buf, &info, GST_MAP_READ);
  GST_MEMDUMP ("", info.data, info.size);
  fail_unless_equals_int64 ((guint64) info.size, 52);
  gst_buffer_unmap (buf, &info);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);
  /* shrinking the extension data should still succeed and only output the
   * relevant data */
  fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 180, 2));
  gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer, &size);
  GST_MEMDUMP ("", pointer, size * 4);
  fail_unless (bits == 180);
  fail_unless (size == 2);
  fail_unless_equals_int64 ((guint64) gst_buffer_get_size (buf), 44);
  for (i = 0; i < 8; i++) {
    guint8 *ext_data = pointer;
    fail_unless_equals_int_hex (ext_data[i], scratch_cmp[i]);
  }
  gst_rtp_buffer_unmap (&rtp);

  gst_buffer_map (buf, &info, GST_MAP_READ);
  GST_MEMDUMP ("", info.data, info.size);
  fail_unless_equals_int64 ((guint64) info.size, 44);
  gst_buffer_unmap (buf, &info);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);
  fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 308, 3));
  gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer, &size);
  GST_MEMDUMP ("", pointer, size * 4);
  fail_unless (bits == 308);
  fail_unless (size == 3);
  for (i = 0; i < 8; i++) {
    guint8 *ext_data = pointer;
    fail_unless_equals_int_hex (ext_data[i], scratch_cmp[i]);
  }
  /* new data will be zero-initialized */
  for (i = 8; i < size * 4; i++) {
    guint8 *ext_data = pointer;
    fail_unless_equals_int_hex (ext_data[i], 0);
  }
  fail_unless_equals_int64 ((guint64) gst_buffer_get_size (buf), 48);
  gst_rtp_buffer_unmap (&rtp);

  gst_buffer_map (buf, &info, GST_MAP_READ);
  GST_MEMDUMP ("", info.data, info.size);
  fail_unless_equals_int64 ((guint64) info.size, 48);
  gst_buffer_unmap (buf, &info);
  gst_buffer_unref (buf);
}

GST_END_TEST;

#if 0
GST_START_TEST (test_rtp_buffer_list_set_extension)
{
  GstBufferList *list;
  GstBuffer *buf;
  guint8 *data;
  guint16 bits;
  guint size;
  guint8 misc_data[4] = { 1, 2, 3, 4 };
  gpointer pointer;
  guint8 appbits;
  GstBufferListIterator *it;

  buf = gst_rtp_buffer_new_allocate (20, 0, 0);
  list = gst_rtp_buffer_list_from_buffer (buf);
  gst_buffer_unref (buf);

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  buf = gst_buffer_list_iterator_next (it);
  fail_unless (buf != NULL);
  fail_unless (GST_BUFFER_SIZE (buf) == 12);
  buf = gst_buffer_list_iterator_next (it);
  fail_unless (buf != NULL);
  fail_unless (GST_BUFFER_SIZE (buf) == 20);
  gst_buffer_list_iterator_free (it);

  /* Test header extensions with a one byte header */
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 2,
          1, &pointer, &size));

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  fail_unless (gst_buffer_list_iterator_next (it) != NULL);
  fail_unless (gst_rtp_buffer_list_add_extension_onebyte_header (it, 5,
          misc_data, 2));
  gst_buffer_list_iterator_free (it);
  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  buf = gst_buffer_list_iterator_next (it);
  fail_unless (gst_rtp_buffer_get_extension_data (buf, &bits, &pointer, &size));
  fail_unless (bits == 0xBEDE);
  fail_unless (size == 1);
  data = (guint8 *) pointer;
  fail_unless (data[0] == ((5 << 4) | 1));
  gst_buffer_list_iterator_free (it);
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 2,
          0, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          1, &pointer, &size));
  fail_unless (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  fail_unless (gst_buffer_list_iterator_next (it) != NULL);
  fail_unless (gst_rtp_buffer_list_add_extension_onebyte_header (it, 5,
          misc_data, 4));
  gst_buffer_list_iterator_free (it);
  fail_unless (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          2, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 2,
          0, &pointer, &size));

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  fail_unless (gst_buffer_list_iterator_next (it) != NULL);
  fail_unless (gst_rtp_buffer_list_add_extension_onebyte_header (it, 6,
          misc_data, 2));
  gst_buffer_list_iterator_free (it);
  fail_unless (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          2, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 2,
          0, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 6,
          1, &pointer, &size));
  fail_unless (gst_rtp_buffer_list_get_extension_onebyte_header (list, 0, 5,
          0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  gst_buffer_list_unref (list);


  /* Test header extensions with a two bytes header */
  buf = gst_rtp_buffer_new_allocate (20, 0, 0);
  list = gst_rtp_buffer_list_from_buffer (buf);
  gst_buffer_unref (buf);

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  fail_unless (gst_buffer_list_iterator_next (it) != NULL);
  fail_unless (gst_rtp_buffer_list_add_extension_twobytes_header (it, 0, 5,
          misc_data, 2));
  gst_buffer_list_iterator_free (it);

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  buf = gst_buffer_list_iterator_next (it);
  fail_unless (gst_rtp_buffer_get_extension_data (buf, &bits, &pointer, &size));
  fail_unless (bits == 0x100 << 4);
  fail_unless (size == 1);
  data = (guint8 *) pointer;
  fail_unless (data[0] == 5);
  fail_unless (data[1] == 2);
  gst_buffer_list_iterator_free (it);
  fail_if (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 2, 0, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 1, &pointer, &size));
  fail_unless (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  fail_unless (gst_buffer_list_iterator_next (it) != NULL);
  fail_unless (gst_rtp_buffer_list_add_extension_twobytes_header (it, 0, 5,
          misc_data, 4));
  gst_buffer_list_iterator_free (it);
  fail_unless (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 2, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 2, 0, &pointer, &size));

  it = gst_buffer_list_iterate (list);
  fail_unless (gst_buffer_list_iterator_next_group (it));
  fail_unless (gst_buffer_list_iterator_next (it) != NULL);
  fail_unless (gst_rtp_buffer_list_add_extension_twobytes_header (it, 0, 6,
          misc_data, 2));
  gst_buffer_list_iterator_free (it);
  fail_unless (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);
  fail_unless (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 1, &pointer, &size));
  fail_unless (size == 4);
  fail_unless (memcmp (pointer, misc_data, 4) == 0);
  fail_if (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 2, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 2, 0, &pointer, &size));
  fail_if (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 6, 1, &pointer, &size));
  fail_unless (gst_rtp_buffer_list_get_extension_twobytes_header (list, 0,
          &appbits, 5, 0, &pointer, &size));
  fail_unless (size == 2);
  fail_unless (memcmp (pointer, misc_data, 2) == 0);

  gst_buffer_list_unref (list);
}

GST_END_TEST;
#endif

GST_START_TEST (test_rtp_seqnum_compare)
{
#define ASSERT_COMP(a,b,c) fail_unless (gst_rtp_buffer_compare_seqnum ((guint16)a,(guint16)b) == c);
  ASSERT_COMP (0xfffe, 0xfffd, -1);
  ASSERT_COMP (0xffff, 0xfffe, -1);
  ASSERT_COMP (0x0000, 0xffff, -1);
  ASSERT_COMP (0x0001, 0x0000, -1);
  ASSERT_COMP (0x0002, 0x0001, -1);

  ASSERT_COMP (0xffff, 0xfffd, -2);
  ASSERT_COMP (0x0000, 0xfffd, -3);
  ASSERT_COMP (0x0001, 0xfffd, -4);
  ASSERT_COMP (0x0002, 0xfffd, -5);

  ASSERT_COMP (0x7ffe, 0x7ffd, -1);
  ASSERT_COMP (0x7fff, 0x7ffe, -1);
  ASSERT_COMP (0x8000, 0x7fff, -1);
  ASSERT_COMP (0x8001, 0x8000, -1);
  ASSERT_COMP (0x8002, 0x8001, -1);

  ASSERT_COMP (0x7fff, 0x7ffd, -2);
  ASSERT_COMP (0x8000, 0x7ffd, -3);
  ASSERT_COMP (0x8001, 0x7ffd, -4);
  ASSERT_COMP (0x8002, 0x7ffd, -5);

  ASSERT_COMP (0x7ffd, 0xffff, -0x7ffe);
  ASSERT_COMP (0x7ffe, 0x0000, -0x7ffe);
  ASSERT_COMP (0x7fff, 0x0001, -0x7ffe);
  ASSERT_COMP (0x7fff, 0x0000, -0x7fff);
  ASSERT_COMP (0x8000, 0x0001, -0x7fff);
  ASSERT_COMP (0x8001, 0x0002, -0x7fff);

  ASSERT_COMP (0xfffd, 0x7ffe, -0x7fff);
  ASSERT_COMP (0xfffe, 0x7fff, -0x7fff);
  ASSERT_COMP (0xffff, 0x8000, -0x7fff);
  ASSERT_COMP (0x0000, 0x8001, -0x7fff);
  ASSERT_COMP (0x0001, 0x8002, -0x7fff);

  ASSERT_COMP (0xfffe, 0x7ffe, -0x8000);
  ASSERT_COMP (0xffff, 0x7fff, -0x8000);
  ASSERT_COMP (0x0000, 0x8000, -0x8000);
  ASSERT_COMP (0x0001, 0x8001, -0x8000);

  ASSERT_COMP (0x7ffe, 0xfffe, -0x8000);
  ASSERT_COMP (0x7fff, 0xffff, -0x8000);
  ASSERT_COMP (0x8000, 0x0000, -0x8000);
  ASSERT_COMP (0x8001, 0x0001, -0x8000);

  ASSERT_COMP (0x0001, 0x0002, 1);
  ASSERT_COMP (0x0000, 0x0001, 1);
  ASSERT_COMP (0xffff, 0x0000, 1);
  ASSERT_COMP (0xfffe, 0xffff, 1);
  ASSERT_COMP (0xfffd, 0xfffe, 1);

  ASSERT_COMP (0x0000, 0x0002, 2);
  ASSERT_COMP (0xffff, 0x0002, 3);
  ASSERT_COMP (0xfffe, 0x0002, 4);
  ASSERT_COMP (0xfffd, 0x0002, 5);

  ASSERT_COMP (0x8001, 0x8002, 1);
  ASSERT_COMP (0x8000, 0x8001, 1);
  ASSERT_COMP (0x7fff, 0x8000, 1);
  ASSERT_COMP (0x7ffe, 0x7fff, 1);
  ASSERT_COMP (0x7ffd, 0x7ffe, 1);

  ASSERT_COMP (0x8000, 0x8002, 2);
  ASSERT_COMP (0x7fff, 0x8002, 3);
  ASSERT_COMP (0x7ffe, 0x8002, 4);
  ASSERT_COMP (0x7ffd, 0x8002, 5);

  ASSERT_COMP (0xfffe, 0x7ffd, 0x7fff);
  ASSERT_COMP (0xffff, 0x7ffe, 0x7fff);
  ASSERT_COMP (0x0000, 0x7fff, 0x7fff);
  ASSERT_COMP (0x0001, 0x8000, 0x7fff);
  ASSERT_COMP (0x0002, 0x8001, 0x7fff);

  ASSERT_COMP (0x7ffe, 0xfffd, 0x7fff);
  ASSERT_COMP (0x7fff, 0xfffe, 0x7fff);
  ASSERT_COMP (0x8000, 0xffff, 0x7fff);
  ASSERT_COMP (0x8001, 0x0000, 0x7fff);
  ASSERT_COMP (0x8002, 0x0001, 0x7fff);
#undef ASSERT_COMP
}

GST_END_TEST;

GST_START_TEST (test_rtcp_sdes_type)
{
  GstRTCPSDESType i;

  for (i = 1; i < GST_RTCP_SDES_MID; i++) {
    GstRTCPSDESType sdes_type;
    const char *sdes_name;

    sdes_name = gst_rtcp_sdes_type_to_name (i);
    GST_DEBUG ("%u (0x%x) -> \'%s\'", i, i, sdes_name);
    fail_unless (sdes_name != NULL);
    sdes_type = gst_rtcp_sdes_name_to_type (sdes_name);

    fail_unless_equals_int (sdes_type, i);
  }
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer)
{
  GstBuffer *buf;
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  gsize offset;
  gsize maxsize;

  buf = gst_rtcp_buffer_new (1400);
  fail_unless (buf != NULL);
  fail_unless_equals_int (gst_buffer_get_sizes (buf, &offset, &maxsize), 0);
  fail_unless_equals_int (offset, 0);
  fail_unless_equals_int (maxsize, 1400);

  gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp);

  fail_if (gst_rtcp_buffer_validate (buf));
  fail_if (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_buffer_get_packet_count (&rtcp) == 0);

  /* add an SR packet */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_SR, &packet));

  fail_unless (gst_rtcp_packet_get_padding (&packet) == 0);
  fail_unless (gst_rtcp_packet_get_count (&packet) == 0);
  fail_unless (gst_rtcp_packet_get_type (&packet) == GST_RTCP_TYPE_SR);
  fail_unless (gst_rtcp_packet_get_length (&packet) == 6);

  gst_rtcp_packet_sr_set_sender_info (&packet, 0x44556677,
      G_GUINT64_CONSTANT (1), 0x11111111, 101, 123456);
  {
    guint32 ssrc;
    guint64 ntptime;
    guint32 rtptime;
    guint32 packet_count;
    guint32 octet_count;

    gst_rtcp_packet_sr_get_sender_info (&packet, &ssrc, &ntptime, &rtptime,
        &packet_count, &octet_count);

    fail_unless (ssrc == 0x44556677);
    fail_unless (ntptime == G_GUINT64_CONSTANT (1));
    fail_unless (rtptime == 0x11111111);
    fail_unless (packet_count == 101);
    fail_unless (octet_count == 123456);
  }

  /* go to first packet, this should be the packet we just added */
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_get_padding (&packet) == 0);
  fail_unless (gst_rtcp_packet_get_count (&packet) == 0);
  fail_unless (gst_rtcp_packet_get_type (&packet) == GST_RTCP_TYPE_SR);
  fail_unless (gst_rtcp_packet_get_length (&packet) == 6);

  fail_if (gst_rtcp_packet_move_to_next (&packet));

  /* add some SDES */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_SDES, &packet));
  fail_unless (gst_rtcp_packet_sdes_add_item (&packet, 0xff658743));
  fail_unless (gst_rtcp_packet_sdes_add_entry (&packet, GST_RTCP_SDES_CNAME,
          sizeof ("test@foo.bar"), (guint8 *) "test@foo.bar"));

  /* add some BYE */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_BYE, &packet));
  fail_unless (gst_rtcp_packet_bye_add_ssrc (&packet, 0x5613212f));
  fail_unless (gst_rtcp_packet_bye_add_ssrc (&packet, 0x00112233));
  fail_unless (gst_rtcp_packet_bye_get_ssrc_count (&packet) == 2);

  fail_unless (gst_rtcp_packet_get_padding (&packet) == 0);
  fail_unless (gst_rtcp_packet_get_count (&packet) == 2);
  fail_unless (gst_rtcp_packet_get_type (&packet) == GST_RTCP_TYPE_BYE);
  fail_unless (gst_rtcp_packet_get_length (&packet) == 2);

  /* move to SDES */
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_packet_move_to_next (&packet));

  fail_unless (gst_rtcp_packet_get_padding (&packet) == 0);
  fail_unless (gst_rtcp_packet_get_count (&packet) == 1);
  fail_unless (gst_rtcp_packet_get_type (&packet) == GST_RTCP_TYPE_SDES);
  fail_unless (gst_rtcp_packet_get_length (&packet) == 5);

  /* remove the SDES */
  fail_unless (gst_rtcp_packet_remove (&packet));

  /* we are now at the BYE packet */
  fail_unless (gst_rtcp_packet_get_padding (&packet) == 0);
  fail_unless (gst_rtcp_packet_get_count (&packet) == 2);
  fail_unless (gst_rtcp_packet_get_type (&packet) == GST_RTCP_TYPE_BYE);
  fail_unless (gst_rtcp_packet_get_length (&packet) == 2);

  /* close and validate */
  gst_rtcp_buffer_unmap (&rtcp);
  fail_unless (gst_rtcp_buffer_validate (buf));
  fail_unless (gst_rtcp_buffer_validate_reduced (buf));
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_reduced_buffer)
{
  GstBuffer *buf;
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  gsize offset;
  gsize maxsize;

  buf = gst_rtcp_buffer_new (1400);
  fail_unless (buf != NULL);
  fail_unless_equals_int (gst_buffer_get_sizes (buf, &offset, &maxsize), 0);
  fail_unless_equals_int (offset, 0);
  fail_unless_equals_int (maxsize, 1400);

  gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp);

  fail_if (gst_rtcp_buffer_validate (buf));
  fail_if (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_buffer_get_packet_count (&rtcp) == 0);

  /* add an SR packet */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_PSFB, &packet));

  /* close and validate */
  gst_rtcp_buffer_unmap (&rtcp);
  fail_if (gst_rtcp_buffer_validate (buf));
  fail_unless (gst_rtcp_buffer_validate_reduced (buf));
  gst_buffer_unref (buf);
}

GST_END_TEST;


GST_START_TEST (test_rtcp_validate_with_padding)
{
  /* Compound packet with padding in the last packet. Padding is included in
   * the length of the last packet. */
  guint8 rtcp_pkt[] = {
    0x80, 0xc9, 0x00, 0x07,     /* Type RR, length = 7 */
    0x97, 0x6d, 0x21, 0x6a,
    0x4d, 0x16, 0xaf, 0x14,
    0x10, 0x1f, 0xd9, 0x91,
    0x0f, 0xb7, 0x50, 0x88,
    0x3b, 0x79, 0x31, 0x50,
    0xbe, 0x19, 0x12, 0xa8,
    0xbb, 0xce, 0x9e, 0x3e,
    0xA0, 0xCA, 0x00, 0x0A,     /* P=1, Type SDES, length = 10 (includes padding) */
    0x97, 0x6d, 0x21, 0x6a,
    0x01, 0x0F, 0x00, 0x00,     /* Type 1 (CNAME), length 15 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0x09, 0x00,     /* Type 2 (NAME), length 9 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,     /* Type 0 (no length, 2 unused bytes) */
    0x00, 0x00, 0x00, 0x04      /* RTCP padding */
  };

  fail_unless (gst_rtcp_buffer_validate_data (rtcp_pkt, sizeof (rtcp_pkt)));
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_with_padding_wrong_padlength)
{
  /* Compound packet with padding in the last packet. Padding is included in
   * the length of the last packet. */
  guint8 rtcp_pkt[] = {
    0x80, 0xc9, 0x00, 0x07,     /* Type RR, length = 7 */
    0x97, 0x6d, 0x21, 0x6a,
    0x4d, 0x16, 0xaf, 0x14,
    0x10, 0x1f, 0xd9, 0x91,
    0x0f, 0xb7, 0x50, 0x88,
    0x3b, 0x79, 0x31, 0x50,
    0xbe, 0x19, 0x12, 0xa8,
    0xbb, 0xce, 0x9e, 0x3e,
    0xA0, 0xCA, 0x00, 0x0A,     /* P=1, Type SDES, length = 10 (includes padding) */
    0x97, 0x6d, 0x21, 0x6a,
    0x01, 0x0F, 0x00, 0x00,     /* Type 1 (CNAME), length 15 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0x09, 0x00,     /* Type 2 (NAME), length 9 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,     /* Type 0 (no length, 2 unused bytes) */
    0x00, 0x00, 0x00, 0x03      /* RTCP padding (wrong length) */
  };

  fail_if (gst_rtcp_buffer_validate_data (rtcp_pkt, sizeof (rtcp_pkt)));
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_with_padding_excluded_from_length)
{
  /* Compound packet with padding in the last packet. Padding is not included
   * in the length. */
  guint8 rtcp_pkt[] = {
    0x80, 0xc9, 0x00, 0x07,     /* Type RR, length = 7 */
    0x97, 0x6d, 0x21, 0x6a,
    0x4d, 0x16, 0xaf, 0x14,
    0x10, 0x1f, 0xd9, 0x91,
    0x0f, 0xb7, 0x50, 0x88,
    0x3b, 0x79, 0x31, 0x50,
    0xbe, 0x19, 0x12, 0xa8,
    0xbb, 0xce, 0x9e, 0x3e,
    0xA0, 0xCA, 0x00, 0x09,     /* P=1, Type SDES, length = 9 (excludes padding) */
    0x97, 0x6d, 0x21, 0x6a,
    0x01, 0x0F, 0x00, 0x00,     /* Type 1 (CNAME), length 15 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0x09, 0x00,     /* Type 2 (NAME), length 9 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,     /* Type 0 (no length, 2 unused bytes) */
    0x00, 0x00, 0x00, 0x04      /* RTCP padding */
  };

  fail_if (gst_rtcp_buffer_validate_data (rtcp_pkt, sizeof (rtcp_pkt)));
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_with_padding_set_in_first_packet)
{
  /* Compound packet with padding in the last packet but with the pad
     bit set on first packet */
  guint8 rtcp_pkt[] = {
    0xa0, 0xc9, 0x00, 0x07,     /* P=1, Type RR, length = 7 */
    0x97, 0x6d, 0x21, 0x6a,
    0x4d, 0x16, 0xaf, 0x14,
    0x10, 0x1f, 0xd9, 0x91,
    0x0f, 0xb7, 0x50, 0x88,
    0x3b, 0x79, 0x31, 0x50,
    0xbe, 0x19, 0x12, 0xa8,
    0xbb, 0xce, 0x9e, 0x3e,
    0x80, 0xCA, 0x00, 0x0a,     /* Type SDES, length = 10 (include padding) */
    0x97, 0x6d, 0x21, 0x6a,
    0x01, 0x0F, 0x00, 0x00,     /* Type 1 (CNAME), length 15 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0x09, 0x00,     /* Type 2 (NAME), length 9 */
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,     /* Type 0 (no length, 2 unused bytes) */
    0x00, 0x00, 0x00, 0x04      /* RTCP padding */
  };

  fail_if (gst_rtcp_buffer_validate_data (rtcp_pkt, sizeof (rtcp_pkt)));
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_reduced_without_padding)
{
  /* Reduced size packet without padding */
  guint8 rtcp_pkt[] = {
    0x80, 0xcd, 0x00, 0x07,     /* Type FB, length = 8 */
    0x97, 0x6d, 0x21, 0x6a,
    0x4d, 0x16, 0xaf, 0x14,
    0x10, 0x1f, 0xd9, 0x91,
    0x0f, 0xb7, 0x50, 0x88,
    0x3b, 0x79, 0x31, 0x50,
    0xbe, 0x19, 0x12, 0xa8,
    0xbb, 0xce, 0x9e, 0x3e,
  };

  fail_unless (gst_rtcp_buffer_validate_data_reduced (rtcp_pkt,
          sizeof (rtcp_pkt)));
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_reduced_with_padding)
{
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstBuffer *buffer = create_feedback_buffer (TRUE);

  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_packet_get_padding (&packet));
  gst_rtcp_buffer_unmap (&rtcp);

  fail_unless (gst_rtcp_buffer_validate_reduced (buffer));
  fail_if (gst_rtcp_buffer_validate (buffer));

  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_reduced_with_invalid_padding)
{
  /* Reduced size packet with padding. */
  guint8 rtcp_pkt[] = {
    0xa0, 0xcd, 0x00, 0x01,     /* P=1, PT=205(FB), length=1 (x4 = 4 bytes) */
    0x00, 0x00, 0x00, 0x05      /* 5x padding bytes, more than total */
  };

  fail_if (gst_rtcp_buffer_validate_data_reduced (rtcp_pkt, sizeof (rtcp_pkt)));
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_reduced_with_invalid_padding_and_length)
{
  /* Reduced size packet with padding. */
  guint8 rtcp_pkt0[] = {
    0xa0, 0xcd, 0x00, 0x00,     /* P=1, PT=205(FB), length=0 */
  };
  guint8 rtcp_pkt1[] = {
    0xa0, 0xcd, 0x00, 0x01,     /* P=1, PT=205(FB), length=1 */
  };

  fail_if (gst_rtcp_buffer_validate_data_reduced (rtcp_pkt0,
          sizeof (rtcp_pkt0)));
  fail_if (gst_rtcp_buffer_validate_data_reduced (rtcp_pkt1,
          sizeof (rtcp_pkt1)));
}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_and_parse_chrome_twcc)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint fci_length;

  guint8 rtcp_pkt[] = {
    0x8f, 0xcd, 0x00, 0x05,     /* P=0, FMT=15, PT=205(FB), length=5 (x4 = 20 bytes) */
    0xce, 0x0d, 0xc2, 0xb3,     /* SSRC of packet sender  */
    0x53, 0xf6, 0x11, 0x3b,     /* SSRC of media source  */
    0x00, 0x37, 0x00, 0x02,     /* start of FCI */
    0x00, 0xce, 0x40, 0x02,
    0x20, 0x02, 0x84, 0x50      /* no padding */
  };
  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);

  fail_unless (gst_rtcp_buffer_validate_reduced (buffer));

  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_TWCC,
      gst_rtcp_packet_fb_get_type (&packet));

  fail_unless_equals_int (3, gst_rtcp_packet_fb_get_fci_length (&packet));
  fail_unless_equals_int (12,
      gst_rtcp_packet_fb_get_fci_length_bytes (&packet));
  fail_unless (gst_rtcp_packet_fb_get_fci_length_bytes_full (&packet,
          &fci_length));
  fail_unless_equals_int (12, fci_length);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

}

GST_END_TEST;

GST_START_TEST (test_rtcp_validate_and_parse_padded_chrome_twcc)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint fci_length;

  guint8 rtcp_pkt[] = {
    0xaf, 0xcd, 0x00, 0x06,     /* P=1, FMT=15, FTPT=205(FB), length=6 (x4 = 24 bytes) */
    0xce, 0x0d, 0xc2, 0xb3,     /* SSRC of packet sender  */
    0x53, 0xf6, 0x11, 0x3b,     /* SSRC of media source  */
    0x00, 0x34, 0x00, 0x03,     /* start of FCI */
    0x00, 0xce, 0x3f, 0x01,
    0x20, 0x03, 0x94, 0x50,
    0x50, 0x00, 0x00, 0x03      /* 3x padding bytes */
  };

  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);

  fail_unless (gst_rtcp_buffer_validate_reduced (buffer));

  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless_equals_int (GST_RTCP_TYPE_RTPFB,
      gst_rtcp_packet_get_type (&packet));
  fail_unless_equals_int (GST_RTCP_RTPFB_TYPE_TWCC,
      gst_rtcp_packet_fb_get_type (&packet));

  /* This is actually "wrong", but the resolution for fci_length is in 32bits */
  fail_unless_equals_int (4, gst_rtcp_packet_fb_get_fci_length (&packet));
  /* hence the introduction of this API: */
  fail_unless_equals_int (13,
      gst_rtcp_packet_fb_get_fci_length_bytes (&packet));
  fail_unless (gst_rtcp_packet_fb_get_fci_length_bytes_full (&packet,
          &fci_length));
  fail_unless_equals_int (13, fci_length);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

/* A FB packet with 4 bytes of FCI, which end with the padding count */
static const struct
{
  guint8 pad_count;
  gboolean valid;
  guint fci_length;
} fb_fci_padding_cases[] = {
  {1, TRUE, 3},
  {4, TRUE, 0},
  {0, FALSE, 0},
  /* the padding must not reach into the feedback header */
  {5, FALSE, 0},
  {12, FALSE, 0},
};

GST_START_TEST (test_rtcp_fb_fci_length_bytes_padding)
{
  gboolean valid = fb_fci_padding_cases[__i__].valid;
  guint8 rtcp_pkt[] = {
    0xa1, 0xcd, 0x00, 0x03,     /* P=1, FMT=1, PT=205(FB), length=3 */
    0xce, 0x0d, 0xc2, 0xb3,     /* SSRC of packet sender */
    0x53, 0xf6, 0x11, 0x3b,     /* SSRC of media source */
    0x00, 0x00, 0x00, 0x00      /* FCI, the padding count is set below */
  };
  GstBuffer *buffer;
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint fci_length = G_MAXUINT;

  rtcp_pkt[sizeof (rtcp_pkt) - 1] = fb_fci_padding_cases[__i__].pad_count;
  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);

  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_packet_get_padding (&packet));

  fail_unless_equals_int (gst_rtcp_packet_fb_get_fci_length_bytes_full (&packet,
          &fci_length), valid);
  if (valid)
    fail_unless_equals_int (fci_length, fb_fci_padding_cases[__i__].fci_length);
  fail_unless_equals_int (gst_rtcp_packet_fb_get_fci_length_bytes_full (&packet,
          NULL), valid);
  fail_unless_equals_int (gst_rtcp_packet_fb_get_fci_length_bytes (&packet),
      valid ? fb_fci_padding_cases[__i__].fci_length : 0);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_fb_fci_length_bytes_limits)
{
  guint16 (*legacy_get_length) (GstRTCPPacket *) =
      gst_rtcp_packet_fb_get_fci_length_bytes;
  const struct
  {
    guint wordlen;
    guint8 padding;
  } cases[] = {
    {0, 0},
    {1, 1},
    {16384, 1},
    {16384, 0},
    {G_MAXUINT16 - 2, 0},
  };
  guint case_idx;

  for (case_idx = 0; case_idx < G_N_ELEMENTS (cases); case_idx++) {
    guint padded_length = cases[case_idx].wordlen * 4;
    guint expected_length = padded_length - cases[case_idx].padding;
    guint packet_size = 12 + padded_length;
    GstBuffer *buffer = gst_buffer_new_allocate (NULL, packet_size, NULL);
    GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
    GstRTCPPacket packet;
    guint fci_length = G_MAXUINT;

    gst_buffer_memset (buffer, 0, 0, packet_size);
    fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READWRITE, &rtcp));
    rtcp.map.data[0] = 0x81 | (cases[case_idx].padding ? 0x20 : 0);
    rtcp.map.data[1] = GST_RTCP_TYPE_RTPFB;
    GST_WRITE_UINT16_BE (rtcp.map.data + 2, cases[case_idx].wordlen + 2);
    if (cases[case_idx].padding)
      rtcp.map.data[packet_size - 1] = cases[case_idx].padding;
    fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

    fail_unless (gst_rtcp_packet_fb_get_fci_length_bytes_full (&packet,
            &fci_length));
    fail_unless_equals_int (fci_length, expected_length);
    fail_unless_equals_int (legacy_get_length (&packet),
        expected_length <= G_MAXUINT16 ? expected_length : 0);

    gst_rtcp_buffer_unmap (&rtcp);
    gst_buffer_unref (buffer);
  }
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_profile_specific_extension)
{
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  const guint8 pse[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77 };
  const guint8 pse2[] = { 0x01, 0x23, 0x45, 0x67 };

  fail_unless ((buf = gst_rtcp_buffer_new (1400)) != NULL);
  gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp);

  fail_if (gst_rtcp_buffer_validate (buf));
  fail_if (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_buffer_get_packet_count (&rtcp) == 0);

  /* add an SR packet with sender info */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_SR, &packet));
  gst_rtcp_packet_sr_set_sender_info (&packet, 0x44556677,
      G_GUINT64_CONSTANT (1), 0x11111111, 101, 123456);
  fail_unless_equals_int (0,
      gst_rtcp_packet_get_profile_specific_ext_length (&packet));
  fail_unless_equals_int (6, gst_rtcp_packet_get_length (&packet));

  /* add profile-specific extension */
  fail_unless (gst_rtcp_packet_add_profile_specific_ext (&packet,
          pse, sizeof (pse)));
  {
    guint8 *data = NULL;
    guint len = 0;

    fail_unless_equals_int (8, gst_rtcp_packet_get_length (&packet));
    fail_unless_equals_int (sizeof (pse) / 4,
        gst_rtcp_packet_get_profile_specific_ext_length (&packet));

    /* gst_rtcp_packet_get_profile_specific_ext */
    fail_unless (gst_rtcp_packet_get_profile_specific_ext (&packet, &data,
            &len));
    fail_unless_equals_int (sizeof (pse), len);
    fail_unless (data != NULL);
    fail_unless_equals_int (0, memcmp (pse, data, sizeof (pse)));

    /* gst_rtcp_packet_copy_profile_specific_ext */
    fail_unless (gst_rtcp_packet_copy_profile_specific_ext (&packet, &data,
            &len));
    fail_unless_equals_int (sizeof (pse), len);
    fail_unless (data != NULL);
    fail_unless_equals_int (0, memcmp (pse, data, sizeof (pse)));
    g_free (data);
  }

  /* append more profile-specific extension */
  fail_unless (gst_rtcp_packet_add_profile_specific_ext (&packet,
          pse2, sizeof (pse2)));
  {
    guint8 *data = NULL;
    guint len = 0;
    guint concat_len;
    guint8 *concat_pse;

    /* Expect the second extension to be appended to the first */
    concat_len = sizeof (pse) + sizeof (pse2);
    concat_pse = g_malloc (concat_len);
    memcpy (concat_pse, pse, sizeof (pse));
    memcpy (concat_pse + sizeof (pse), pse2, sizeof (pse2));

    fail_unless_equals_int (9, gst_rtcp_packet_get_length (&packet));
    fail_unless_equals_int (concat_len / 4,
        gst_rtcp_packet_get_profile_specific_ext_length (&packet));

    /* gst_rtcp_packet_get_profile_specific_ext */
    fail_unless (gst_rtcp_packet_get_profile_specific_ext (&packet, &data,
            &len));
    fail_unless_equals_int (concat_len, len);
    fail_unless (data != NULL);
    fail_unless_equals_int (0, memcmp (concat_pse, data, len));

    /* gst_rtcp_packet_copy_profile_specific_ext */
    fail_unless (gst_rtcp_packet_copy_profile_specific_ext (&packet, &data,
            &len));
    fail_unless_equals_int (concat_len, len);
    fail_unless (data != NULL);
    fail_unless_equals_int (0, memcmp (concat_pse, data, len));
    g_free (data);
    g_free (concat_pse);
  }

  /* close and validate */
  gst_rtcp_buffer_unmap (&rtcp);
  fail_unless (gst_rtcp_buffer_validate (buf));
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_app)
{
  GstBuffer *buf;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  guint mtu = 1000;
  const guint8 data[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77 };
  guint max_data_length = (mtu - 12) / 4;
  guint8 *data_ptr;

  fail_unless ((buf = gst_rtcp_buffer_new (mtu)) != NULL);
  gst_rtcp_buffer_map (buf, GST_MAP_READWRITE, &rtcp);

  /* Not a valid packet yet */
  fail_if (gst_rtcp_buffer_validate (buf));
  fail_if (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (gst_rtcp_buffer_get_packet_count (&rtcp), 0);

  /* Add APP packet  */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_APP, &packet));
  gst_rtcp_packet_app_set_subtype (&packet, 0x15);
  gst_rtcp_packet_app_set_ssrc (&packet, 0x01234567);
  gst_rtcp_packet_app_set_name (&packet, "Test");

  /* Check maximum allowed data */
  fail_if (gst_rtcp_packet_app_set_data_length (&packet, max_data_length + 1));
  fail_unless (gst_rtcp_packet_app_set_data_length (&packet, max_data_length));

  /* Add data */
  fail_unless (gst_rtcp_packet_app_set_data_length (&packet,
          (sizeof (data) + 3) / 4));
  fail_unless_equals_int (gst_rtcp_packet_app_get_data_length (&packet), 2);
  fail_unless ((data_ptr = gst_rtcp_packet_app_get_data (&packet)));
  memcpy (data_ptr, data, sizeof (data));

  gst_rtcp_buffer_unmap (&rtcp);

  /* Map again with only the READ flag and check fields */
  gst_rtcp_buffer_map (buf, GST_MAP_READ, &rtcp);
  fail_unless_equals_int (gst_rtcp_packet_app_get_subtype (&packet), 0x15);
  fail_unless_equals_int (gst_rtcp_packet_app_get_ssrc (&packet), 0x01234567);
  fail_unless (memcmp (gst_rtcp_packet_app_get_name (&packet), "Test", 4) == 0);
  fail_unless_equals_int (gst_rtcp_packet_app_get_data_length (&packet), 2);
  fail_unless ((data_ptr = gst_rtcp_packet_app_get_data (&packet)));
  fail_unless (memcmp (data_ptr, data, sizeof (data)) == 0);
  gst_rtcp_buffer_unmap (&rtcp);

  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 rtcp_pkt[] = {
    0x80, 0xCF, 0x00, 0x0e,     /* Type XR, length = 14 */
    0x97, 0x6d, 0x21, 0x6a,
    0x01, 0x00, 0x00, 0x03,     /* Loss RLE, No thining, length = 3 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x02,
    0xcf, 0xb7, 0x8f, 0xb7,
    0x02, 0x00, 0x00, 0x03,     /* Dup RLE, No thining, length = 3 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x02,
    0xcf, 0xb7, 0x8f, 0xb7,
    0x03, 0x00, 0x00, 0x04,     /* Packet Receipt Times, No thining, length = 4 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x02,
    0x59, 0xf9, 0xdd, 0x7e,
    0x59, 0xf9, 0xdd, 0x7e,
  };

  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_packet_get_type (&packet) == GST_RTCP_TYPE_XR);
  fail_unless (gst_rtcp_packet_xr_get_ssrc (&packet) ==
      GST_READ_UINT32_BE (rtcp_pkt + 12));
  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_LRLE);
  fail_unless (gst_rtcp_packet_xr_next_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_DRLE);
  fail_unless (gst_rtcp_packet_xr_next_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_PRT);

  fail_if (gst_rtcp_packet_xr_next_rb (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr_block_bounds)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  /* first block claims 3 words but only 2 are in the packet */
  guint8 rtcp_pkt_first[] = {
    0x80, 0xCF, 0x00, 0x04,     /* Type XR, length = 4 */
    0x97, 0x6d, 0x21, 0x6a,
    0x05, 0x00, 0x00, 0x03,     /* DLRR, length = 3 */
    0x97, 0x6d, 0x21, 0x6a,
    0x00, 0x00, 0x00, 0x01,
  };
  /* second block claims 0xffff words but only 1 is in the packet */
  guint8 rtcp_pkt_next[] = {
    0x80, 0xCF, 0x00, 0x06,     /* Type XR, length = 6 */
    0x97, 0x6d, 0x21, 0x6a,
    0x04, 0x00, 0x00, 0x02,     /* RRT, length = 2 */
    0x01, 0x23, 0x45, 0x67,
    0x89, 0xab, 0xcd, 0xef,
    0x01, 0x00, 0xff, 0xff,     /* Loss RLE, length = 0xffff */
    0x97, 0x6d, 0x21, 0x6a,
  };

  buffer = gst_buffer_new_memdup (rtcp_pkt_first, sizeof (rtcp_pkt_first));
  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_if (gst_rtcp_packet_xr_first_rb (&packet));
  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

  buffer = gst_buffer_new_memdup (rtcp_pkt_next, sizeof (rtcp_pkt_next));
  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_RRT);
  fail_if (gst_rtcp_packet_xr_next_rb (&packet));
  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr_rle)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  guint32 ssrc, chunk_count;
  guint8 thining;
  guint16 begin_seq, end_seq, chunk;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 rtcp_pkt[] = {
    0x80, 0xCF, 0x00, 0x0a,     /* Type XR, length = 10 */
    0x97, 0x6d, 0x21, 0x6a,
    0x01, 0x00, 0x00, 0x03,     /* Loss RLE, No thining, length = 3 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x02,
    0x80, 0x12, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x04,     /* Dup RLE, No thining, length = 4 */
    0x97, 0x6d, 0x21, 0x7b,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x04,
    0x8f, 0x21, 0x8f, 0x22,
    0x8f, 0x23, 0x8f, 0x24
  };
  guint8 rtcp_pkt_invalid_pkt_length[] = {
    0x80, 0xCF, 0x00, 0x04,     /* Type XR, length = 4 */
    0x97, 0x6d, 0x21, 0x6a,
    0x01, 0x00, 0x00, 0x02,     /* Loss RLE, No thining, length = 1 (but really 3) */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x02,
  };

  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  /* check LRLE */
  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_LRLE);
  fail_unless (gst_rtcp_packet_xr_get_rle_info (&packet, &ssrc, &thining,
          &begin_seq, &end_seq, &chunk_count));
  fail_unless_equals_int (ssrc, GST_READ_UINT32_BE (rtcp_pkt + 12));
  fail_unless_equals_int (thining, 0);
  fail_unless_equals_int (begin_seq, 0x0001);
  fail_unless_equals_int (end_seq, 0x0002);
  fail_unless_equals_int (chunk_count, 2);

  gst_rtcp_packet_xr_get_rle_nth_chunk (&packet, 0, &chunk);
  fail_unless_equals_int (chunk, 0x8012);

  gst_rtcp_packet_xr_get_rle_nth_chunk (&packet, 1, &chunk);
  fail_unless_equals_int (chunk, 0x0);

  /* check DRLE */
  fail_unless (gst_rtcp_packet_xr_next_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_DRLE);
  fail_unless (gst_rtcp_packet_xr_get_rle_info (&packet, &ssrc, &thining,
          &begin_seq, &end_seq, &chunk_count));
  fail_unless_equals_int (ssrc, GST_READ_UINT32_BE (rtcp_pkt + 28));
  fail_unless_equals_int (thining, 0);
  fail_unless_equals_int (begin_seq, 0x0001);
  fail_unless_equals_int (end_seq, 0x0004);
  fail_unless_equals_int (chunk_count, 4);

  gst_rtcp_packet_xr_get_rle_nth_chunk (&packet, 1, &chunk);
  fail_unless_equals_int (chunk, 0x8f22);

  gst_rtcp_packet_xr_get_rle_nth_chunk (&packet, 2, &chunk);
  fail_unless_equals_int (chunk, 0x8f23);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

  /* Test invalid length */
  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt_invalid_pkt_length, sizeof (rtcp_pkt_invalid_pkt_length), 0,
      sizeof (rtcp_pkt_invalid_pkt_length), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  /* check LRLE (should fail because length is too short) */
  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_LRLE);
  fail_if (gst_rtcp_packet_xr_get_rle_info (&packet, &ssrc, &thining,
          &begin_seq, &end_seq, &chunk_count));
  /* get_rle_nth_chunk on the same too-short block must fail cleanly */
  fail_if (gst_rtcp_packet_xr_get_rle_nth_chunk (&packet, 0, &chunk));
  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr_prt)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  guint32 ssrc, receipt_time;
  guint8 thining;
  guint16 begin_seq, end_seq;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 rtcp_pkt[] = {
    0x80, 0xCF, 0x00, 0x06,     /* Type XR, length = 6 */
    0x97, 0x6d, 0x21, 0x6a,
    0x03, 0x00, 0x00, 0x04,     /* Packet Receipt Times, No thining, length = 4 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x03,
    0x59, 0xf9, 0xdd, 0x7e,
    0x59, 0xf9, 0xde, 0x00,
  };
  guint8 rtcp_pkt_invalid_pkt_length[] = {
    0x80, 0xCF, 0x00, 0x04,     /* Type XR, length = 4 */
    0x97, 0x6d, 0x21, 0x6a,
    0x03, 0x00, 0x00, 0x02,     /* Packet Receipt Times, No thining, length = 2 (but should be 4) */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x03,
  };
  /* block length = 3 stores a single receipt time (seq 1), but end_seq
   * claims seqs 1..3 */
  guint8 rtcp_pkt_seq_oob[] = {
    0x80, 0xCF, 0x00, 0x05,     /* Type XR, length = 5 */
    0x97, 0x6d, 0x21, 0x6a,
    0x03, 0x00, 0x00, 0x03,     /* Packet Receipt Times, No thining, length = 3 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x04,     /* begin_seq = 1, end_seq = 4 (only seq 1 fits) */
    0x59, 0xf9, 0xdd, 0x7e,     /* receipt time for seq 1 */
  };
  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_PRT);

  fail_unless (gst_rtcp_packet_xr_get_prt_info (&packet, &ssrc, &thining,
          &begin_seq, &end_seq));
  fail_unless (gst_rtcp_packet_xr_get_prt_by_seq (&packet, 2, &receipt_time));
  fail_unless_equals_int_hex (receipt_time, 0x59f9de00L);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

  /* Test for invalid length */
  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt_invalid_pkt_length, sizeof (rtcp_pkt_invalid_pkt_length), 0,
      sizeof (rtcp_pkt_invalid_pkt_length), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_PRT);

  fail_if (gst_rtcp_packet_xr_get_prt_info (&packet, &ssrc, &thining,
          &begin_seq, &end_seq));
  /* get_prt_by_seq on the same too-short block must fail cleanly */
  fail_if (gst_rtcp_packet_xr_get_prt_by_seq (&packet, 1, &receipt_time));
  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

  /* end_seq claims more receipt times than the block carries: an in-range seq
   * reads, a seq past the block data is rejected even though it is < end_seq */
  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt_seq_oob, sizeof (rtcp_pkt_seq_oob), 0,
      sizeof (rtcp_pkt_seq_oob), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_PRT);

  fail_unless (gst_rtcp_packet_xr_get_prt_info (&packet, &ssrc, &thining,
          &begin_seq, &end_seq));
  fail_unless (gst_rtcp_packet_xr_get_prt_by_seq (&packet, 1, &receipt_time));
  fail_unless_equals_int_hex (receipt_time, 0x59f9dd7eL);
  fail_if (gst_rtcp_packet_xr_get_prt_by_seq (&packet, 2, &receipt_time));
  fail_if (gst_rtcp_packet_xr_get_prt_by_seq (&packet, 3, &receipt_time));
  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr_rrt)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  guint64 ntptime;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 rtcp_pkt[] = {
    0x80, 0xCF, 0x00, 0x04,     /* Type XR, length = 4 */
    0x97, 0x6d, 0x21, 0x6a,
    0x04, 0x00, 0x00, 0x02,     /* Receiver Reference Time, length = 2 */
    0x01, 0x23, 0x45, 0x67,
    0x89, 0x01, 0x23, 0x45
  };
  guint8 rtcp_pkt_invalid_pkt_length[] = {
    0x80, 0xCF, 0x00, 0x04,     /* Type XR, length = 4 */
    0x97, 0x6d, 0x21, 0x6a,
    0x04, 0x00, 0x00, 0x01,     /* Receiver Reference Time, length = 1 */
    0x01, 0x23, 0x45, 0x67,
    0x89, 0x01, 0x23, 0x45
  };

  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_RRT);

  fail_unless (gst_rtcp_packet_xr_get_rrt (&packet, &ntptime));
  fail_unless_equals_uint64_hex (ntptime, 0x0123456789012345LL);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

  /* Test invalid length */
  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt_invalid_pkt_length, sizeof (rtcp_pkt_invalid_pkt_length), 0,
      sizeof (rtcp_pkt_invalid_pkt_length), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_RRT);

  fail_if (gst_rtcp_packet_xr_get_rrt (&packet, &ntptime));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr_dlrr)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  guint32 ssrc, last_rr, delay;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 rtcp_pkt[] = {
    0x80, 0xCF, 0x00, 0x08,     /* Type XR, length = 8 */
    0x97, 0x6d, 0x21, 0x6a,
    0x05, 0x00, 0x00, 0x06,     /* DLRR, length = 6 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x01, 0x23, 0x45, 0x67,
    0x89, 0x01, 0x23, 0x45,
    0x97, 0x6d, 0x21, 0x6b,     /* SSRC of source */
    0x01, 0x23, 0x45, 0x67,
    0x89, 0x01, 0x23, 0x45
  };

  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_DLRR);

  fail_unless (gst_rtcp_packet_xr_get_dlrr_block (&packet, 0, &ssrc, &last_rr,
          &delay));
  fail_unless_equals_int_hex (ssrc, GST_READ_UINT32_BE (rtcp_pkt + 12));
  fail_unless (gst_rtcp_packet_xr_get_dlrr_block (&packet, 1, &ssrc, &last_rr,
          &delay));
  fail_unless_equals_int_hex (ssrc, GST_READ_UINT32_BE (rtcp_pkt + 24));

  /* it has only two sub-blocks. */
  fail_if (gst_rtcp_packet_xr_get_dlrr_block (&packet, 2, &ssrc, &last_rr,
          &delay));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

  /* block length = 4 is not a whole number of 3-word sub-blocks: sub-block 0
   * fits, sub-block 1 starts inside the block but runs past it */
  {
    guint8 rtcp_pkt_partial[] = {
      0x80, 0xCF, 0x00, 0x06,   /* Type XR, length = 6 */
      0x97, 0x6d, 0x21, 0x6a,
      0x05, 0x00, 0x00, 0x04,   /* DLRR, length = 4 */
      0x11, 0x11, 0x11, 0x11,   /* sub-block 0: ssrc */
      0x22, 0x22, 0x22, 0x22,   /* last_rr */
      0x33, 0x33, 0x33, 0x33,   /* delay */
      0x44, 0x44, 0x44, 0x44,   /* stray 4th word */
    };

    buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
        rtcp_pkt_partial, sizeof (rtcp_pkt_partial), 0,
        sizeof (rtcp_pkt_partial), NULL, NULL);
    gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

    fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
    fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
    fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
        GST_RTCP_XR_TYPE_DLRR);

    fail_unless (gst_rtcp_packet_xr_get_dlrr_block (&packet, 0, &ssrc, &last_rr,
            &delay));
    /* sub-block 1 would read past the block */
    fail_if (gst_rtcp_packet_xr_get_dlrr_block (&packet, 1, &ssrc, &last_rr,
            &delay));

    gst_rtcp_buffer_unmap (&rtcp);
    gst_buffer_unref (buffer);
  }
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr_ssumm)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  guint32 ssrc, lost_packets, dup_packets;
  guint16 begin_seq, end_seq;
  guint32 min_jitter, max_jitter, mean_jitter, dev_jitter;
  guint8 min_ttl, max_ttl, mean_ttl, dev_ttl;
  gboolean ipv4;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 rtcp_pkt[] = {
    0x80, 0xCF, 0x00, 0x0b,     /* Type XR, length = 11 */
    0x97, 0x6d, 0x21, 0x6a,
    0x06, 0xe8, 0x00, 0x09,     /* Statistics summary, length = 9 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x00, 0x01, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x03,
    0x00, 0x00, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x05,
    0x00, 0x00, 0x00, 0x06,
    0x01, 0x80, 0x0f, 0x8f
  };

  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_SSUMM);

  fail_unless (gst_rtcp_packet_xr_get_summary_info (&packet, &ssrc, &begin_seq,
          &end_seq));
  fail_unless_equals_int_hex (ssrc, GST_READ_UINT32_BE (rtcp_pkt + 12));
  fail_unless_equals_int (begin_seq, GST_READ_UINT16_BE (rtcp_pkt + 16));
  fail_unless_equals_int (end_seq, GST_READ_UINT16_BE (rtcp_pkt + 18));

  fail_unless (gst_rtcp_packet_xr_get_summary_pkt (&packet, &lost_packets,
          &dup_packets));
  fail_unless_equals_int (lost_packets, GST_READ_UINT32_BE (rtcp_pkt + 20));
  fail_unless_equals_int (dup_packets, GST_READ_UINT32_BE (rtcp_pkt + 24));

  fail_unless (gst_rtcp_packet_xr_get_summary_jitter (&packet, &min_jitter,
          &max_jitter, &mean_jitter, &dev_jitter));
  fail_unless_equals_int (min_jitter, GST_READ_UINT32_BE (rtcp_pkt + 28));
  fail_unless_equals_int (max_jitter, GST_READ_UINT32_BE (rtcp_pkt + 32));
  fail_unless_equals_int (mean_jitter, GST_READ_UINT32_BE (rtcp_pkt + 36));
  fail_unless_equals_int (dev_jitter, GST_READ_UINT32_BE (rtcp_pkt + 40));

  fail_unless (gst_rtcp_packet_xr_get_summary_ttl (&packet, &ipv4, &min_ttl,
          &max_ttl, &mean_ttl, &dev_ttl));
  fail_unless (ipv4);
  fail_unless_equals_int (min_ttl, rtcp_pkt[44]);
  fail_unless_equals_int (max_ttl, rtcp_pkt[45]);
  fail_unless_equals_int (mean_ttl, rtcp_pkt[46]);
  fail_unless_equals_int (dev_ttl, rtcp_pkt[47]);

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_buffer_xr_voipmtrx)
{
  GstBuffer *buffer;
  GstRTCPPacket packet;
  guint32 ssrc;
  guint8 loss_rate, discard_rate, burst_density, gap_density;
  guint8 signal_level, noise_level, rerl, gmin;
  guint8 r_factor, ext_r_factor, mos_lq, mos_cq, rx_config;
  guint16 burst_duration, gap_duration;
  guint16 roundtrip_delay, end_system_delay;
  guint16 jb_nominal, jb_maximum, jb_abs_max;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  guint8 rtcp_pkt[] = {
    0x80, 0xCF, 0x00, 0x0a,     /* Type XR, length = 10 */
    0x97, 0x6d, 0x21, 0x6a,
    0x07, 0x00, 0x00, 0x08,     /* VoIP Metrics, length = 8 */
    0x97, 0x6d, 0x21, 0x6a,     /* SSRC of source */
    0x01, 0x02, 0x03, 0x04,
    0x05, 0x06, 0x07, 0x08,
    0x09, 0x0a, 0x0b, 0x0c,
    0x0d, 0x0e, 0x0f, 0x10,
    0x11, 0x12, 0x13, 0x14,
    0x15, 0x00, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b
  };

  buffer = gst_buffer_new_wrapped_full (GST_MEMORY_FLAG_READONLY,
      rtcp_pkt, sizeof (rtcp_pkt), 0, sizeof (rtcp_pkt), NULL, NULL);
  gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_xr_first_rb (&packet));
  fail_unless (gst_rtcp_packet_xr_get_block_type (&packet) ==
      GST_RTCP_XR_TYPE_VOIP_METRICS);
  fail_unless (gst_rtcp_packet_xr_get_voip_metrics_ssrc (&packet, &ssrc));
  fail_unless_equals_int_hex (ssrc, GST_READ_UINT32_BE (rtcp_pkt + 12));

  fail_unless (gst_rtcp_packet_xr_get_voip_packet_metrics (&packet, &loss_rate,
          &discard_rate));
  fail_unless_equals_int (loss_rate, rtcp_pkt[16]);
  fail_unless_equals_int (discard_rate, rtcp_pkt[17]);

  fail_unless (gst_rtcp_packet_xr_get_voip_burst_metrics (&packet,
          &burst_density, &gap_density, &burst_duration, &gap_duration));
  fail_unless_equals_int (burst_density, rtcp_pkt[18]);
  fail_unless_equals_int (gap_density, rtcp_pkt[19]);
  fail_unless_equals_int (burst_duration, GST_READ_UINT16_BE (rtcp_pkt + 20));
  fail_unless_equals_int (gap_duration, GST_READ_UINT16_BE (rtcp_pkt + 22));

  fail_unless (gst_rtcp_packet_xr_get_voip_delay_metrics (&packet,
          &roundtrip_delay, &end_system_delay));
  fail_unless_equals_int (roundtrip_delay, GST_READ_UINT16_BE (rtcp_pkt + 24));
  fail_unless_equals_int (end_system_delay, GST_READ_UINT16_BE (rtcp_pkt + 26));

  fail_unless (gst_rtcp_packet_xr_get_voip_signal_metrics (&packet,
          &signal_level, &noise_level, &rerl, &gmin));
  fail_unless_equals_int (signal_level, rtcp_pkt[28]);
  fail_unless_equals_int (noise_level, rtcp_pkt[29]);
  fail_unless_equals_int (rerl, rtcp_pkt[30]);
  fail_unless_equals_int (gmin, rtcp_pkt[31]);

  fail_unless (gst_rtcp_packet_xr_get_voip_quality_metrics (&packet, &r_factor,
          &ext_r_factor, &mos_lq, &mos_cq));
  fail_unless_equals_int (r_factor, rtcp_pkt[32]);
  fail_unless_equals_int (ext_r_factor, rtcp_pkt[33]);
  fail_unless_equals_int (mos_lq, rtcp_pkt[34]);
  fail_unless_equals_int (mos_cq, rtcp_pkt[35]);

  fail_unless (gst_rtcp_packet_xr_get_voip_configuration_params (&packet, &gmin,
          &rx_config));
  fail_unless_equals_int (gmin, rtcp_pkt[31]);
  fail_unless_equals_int (rx_config, rtcp_pkt[36]);

  fail_unless (gst_rtcp_packet_xr_get_voip_jitter_buffer_params (&packet,
          &jb_nominal, &jb_maximum, &jb_abs_max));
  fail_unless_equals_int (jb_nominal, GST_READ_UINT16_BE (rtcp_pkt + 38));
  fail_unless_equals_int (jb_maximum, GST_READ_UINT16_BE (rtcp_pkt + 40));
  fail_unless_equals_int (jb_abs_max, GST_READ_UINT16_BE (rtcp_pkt + 42));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtcp_utils)
{
  /* Make sure conversion from NTP doesn't incur precision loss */
  GstClockTime orig_ts = gst_util_get_timestamp ();
  guint64 ntp_ts = gst_rtcp_unix_to_ntp (orig_ts);
  GstClockTime new_ts = gst_rtcp_ntp_to_unix (ntp_ts);
  fail_unless_equals_clocktime (orig_ts, new_ts);

  GstClockTime hardcoded_ts = 185774825249347;
  ntp_ts = gst_rtcp_unix_to_ntp (hardcoded_ts);
  new_ts = gst_rtcp_ntp_to_unix (ntp_ts);
  fail_unless_equals_clocktime (hardcoded_ts, new_ts);
}

GST_END_TEST;

GST_START_TEST (test_rtp_ntp64_extension)
{
  GstBuffer *buf;
  gpointer data;
  guint size;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  guint8 bytes[] = { 0x01, 0x23, 0x45, 0x67, 0x89, 0x01, 0x23, 0x45 };
  guint64 ntptime;
  guint8 hdrext_ntp64[GST_RTP_HDREXT_NTP_64_SIZE];

  buf = gst_rtp_buffer_new_allocate (0, 0, 0);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  /* format extension data */
  gst_rtp_hdrext_set_ntp_64 (hdrext_ntp64, GST_RTP_HDREXT_NTP_64_SIZE,
      0x0123456789012345LL);
  fail_unless (memcmp (bytes, hdrext_ntp64, sizeof (bytes)) == 0);

  /* add as 1byte header */
  gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1, hdrext_ntp64,
      GST_RTP_HDREXT_NTP_64_SIZE);

  /* get extension again */
  gst_rtp_buffer_get_extension_onebyte_header (&rtp, 1, 0, &data, &size);

  /* and check */
  fail_unless (size == GST_RTP_HDREXT_NTP_64_SIZE);
  fail_unless (memcmp (data, hdrext_ntp64, size) == 0);

  gst_rtp_hdrext_get_ntp_64 (data, size, &ntptime);
  fail_unless (ntptime == 0x0123456789012345LL);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_ntp56_extension)
{
  GstBuffer *buf;
  gpointer data;
  guint size;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  guint8 bytes[] = { 0x23, 0x45, 0x67, 0x89, 0x01, 0x23, 0x45 };
  guint64 ntptime;
  guint8 hdrext_ntp56[GST_RTP_HDREXT_NTP_56_SIZE];

  buf = gst_rtp_buffer_new_allocate (0, 0, 0);

  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);

  /* format extension data */
  gst_rtp_hdrext_set_ntp_56 (hdrext_ntp56, GST_RTP_HDREXT_NTP_56_SIZE,
      0x0123456789012345LL);
  /* truncates top bits */
  fail_unless (memcmp (bytes, hdrext_ntp56, sizeof (bytes)) == 0);

  /* add as 1byte header */
  gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1, hdrext_ntp56,
      GST_RTP_HDREXT_NTP_56_SIZE);

  /* get extension again */
  gst_rtp_buffer_get_extension_onebyte_header (&rtp, 1, 0, &data, &size);

  /* and check */
  fail_unless (size == GST_RTP_HDREXT_NTP_56_SIZE);
  fail_unless (memcmp (data, hdrext_ntp56, size) == 0);

  gst_rtp_hdrext_get_ntp_56 (data, size, &ntptime);
  fail_unless (ntptime == 0x23456789012345LL);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_get_extension_bytes)
{
  GstBuffer *buf;
  guint16 bits;
  guint size;
  guint8 misc_data[4] = { 1, 2, 3, 4 };
  gpointer pointer;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GBytes *gb;
  gsize gb_size;

  /* create RTP buffer without extension header */
  buf = gst_rtp_buffer_new_allocate (4, 0, 0);
  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);
  fail_if (gst_rtp_buffer_get_extension (&rtp));

  /* verify that obtaining extension data returns NULL and bits are unchanged */
  bits = 0xabcd;
  gb = gst_rtp_buffer_get_extension_bytes (&rtp, &bits);
  fail_unless (gb == NULL);
  fail_unless (bits == 0xabcd);

  g_bytes_unref (gb);

  /* add extension header without data and verify that
   * an empty GBytes is returned */
  fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 270, 0));
  fail_unless (gst_rtp_buffer_get_extension (&rtp));
  gb = gst_rtp_buffer_get_extension_bytes (&rtp, &bits);
  fail_unless (gb != NULL);
  fail_unless_equals_int (g_bytes_get_size (gb), 0);

  g_bytes_unref (gb);
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);

  /* create RTP buffer with extension header and extension data */
  buf = gst_rtp_buffer_new_allocate (4, 0, 0);
  gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp);
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 5,
          misc_data, 2));
  fail_unless (gst_rtp_buffer_get_extension (&rtp));

  /* verify that gst_rtp_buffer_get_extension_bytes returns the same
   * header bits and data as does gst_rtp_buffer_get_extension_data */
  fail_unless (gst_rtp_buffer_get_extension_data (&rtp, &bits, &pointer,
          &size));
  fail_unless (bits == 0xBEDE);
  fail_unless (size == 1);
  gb = gst_rtp_buffer_get_extension_bytes (&rtp, &bits);
  fail_unless (gb != NULL);
  fail_unless (bits == 0xBEDE);
  fail_unless_equals_int (g_bytes_get_size (gb), size * 4);
  fail_unless (memcmp (pointer, g_bytes_get_data (gb, &gb_size),
          size * 4) == 0);
  fail_unless_equals_int (gb_size, size * 4);

  g_bytes_unref (gb);
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_get_payload_bytes)
{
  guint8 rtppacket[] = {
    0x80, 0xe0, 0xdf, 0xd7, 0xef, 0x84, 0xbe, 0xed, 0x9b, 0xc5, 0x29, 0x14,
    'H', 'e', 'l', 'l', 'o', '\0'
  };

  GstBuffer *buf;
  GstMapInfo map;
  gconstpointer data;
  gsize size;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GBytes *gb;

  /* create empty RTP buffer, i.e. no payload */
  buf = gst_rtp_buffer_new_allocate (0, 4, 0);
  fail_unless (buf != NULL);
  gst_buffer_map (buf, &map, GST_MAP_READWRITE);
  fail_unless_equals_int (map.size, RTP_HEADER_LEN + 4);
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));

  /* verify that requesting payload data returns an empty GBytes */
  gb = gst_rtp_buffer_get_payload_bytes (&rtp);
  fail_unless (gb != NULL);
  fail_unless_equals_int (g_bytes_get_size (gb), 0);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unmap (buf, &map);
  gst_buffer_unref (buf);
  g_bytes_unref (gb);

  /* create RTP buffer containing RTP packet */
  buf = gst_buffer_new_and_alloc (sizeof (rtppacket));
  fail_unless (buf != NULL);
  gst_buffer_fill (buf, 0, rtppacket, sizeof (rtppacket));
  gst_buffer_map (buf, &map, GST_MAP_READWRITE);
  fail_unless_equals_int (map.size, sizeof (rtppacket));
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));

  /* verify that the returned GBytes contains the correct payload data */
  gb = gst_rtp_buffer_get_payload_bytes (&rtp);
  fail_unless (gb != NULL);
  data = g_bytes_get_data (gb, &size);
  fail_unless (data != NULL);
  fail_unless (size == (sizeof (rtppacket) - RTP_HEADER_LEN));
  fail_unless_equals_string ("Hello", data);
  g_bytes_unref (gb);

  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unmap (buf, &map);
  gst_buffer_unref (buf);
}

GST_END_TEST;


GST_START_TEST (test_rtp_buffer_empty_payload)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *paybuf, *outbuf;

  paybuf = gst_rtp_buffer_new_allocate (0, 0, 0);

  gst_rtp_buffer_map (paybuf, GST_MAP_READ, &rtp);
  outbuf = gst_rtp_buffer_get_payload_buffer (&rtp);
  gst_rtp_buffer_unmap (&rtp);

  gst_buffer_unref (paybuf);
  gst_buffer_unref (outbuf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_extension_onebyte_header_full_padding)
{
  GstBuffer *buffer;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  guint8 *mem;
  guint size;
  guint8 *data_out;
  guint16 bits;
  guint8 *pdata;
  guint wordlen = 0;
  guint8 hdr_buffer_1[2] = { 0x1, 0x1 };

  guint8 rtp_test_buffer[] = {
    0x90, 0x7c, 0x18, 0xa6,     /* |V=2|P|X|CC|M|PT|sequence number| */
    0x7a, 0x62, 0x17, 0x0f,     /* |timestamp| */
    0x70, 0x23, 0x91, 0x38,     /* |synchronization source (SSRC) identifier| */
    0xbe, 0xde, 0x00, 0x02,     /* |0xBE|0xDE|length=2| */
    0x00, 0x00, 0x00, 0x00,     /* |0 (pad)|0 (pad)|0 (pad)|0 (pad)| */
    0x00, 0x00, 0x00, 0x00,     /* |0 (pad)|0 (pad)|0 (pad)|0 (pad)| */
    0xff, 0xff, 0xff, 0xff      /* |dummy payload| */
  };

  mem = malloc (sizeof (rtp_test_buffer));
  fail_unless (mem != NULL);
  memcpy (mem, rtp_test_buffer, sizeof (rtp_test_buffer));
  fail_unless_equals_int (memcmp (mem, rtp_test_buffer,
          sizeof (rtp_test_buffer)), 0);

  buffer = gst_buffer_new_wrapped (mem, sizeof (rtp_test_buffer));

  fail_unless (gst_rtp_buffer_map (buffer, GST_MAP_READ, &rtp));

  fail_unless (gst_rtp_buffer_get_extension_data (&rtp, &bits,
          (gpointer) & pdata, &wordlen));
  fail_unless_equals_int (bits, 0xBEDE);
  fail_unless_equals_int (wordlen, 2);
  fail_unless_equals_int (pdata[0], 0x0);
  fail_unless_equals_int (pdata[1], 0x0);
  fail_unless_equals_int (pdata[2], 0x0);
  fail_unless_equals_int (pdata[3], 0x0);
  fail_unless_equals_int (pdata[4], 0x0);
  fail_unless_equals_int (pdata[5], 0x0);
  fail_unless_equals_int (pdata[6], 0x0);
  fail_unless_equals_int (pdata[7], 0x0);

  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
          hdr_buffer_1, 2));
  fail_unless (gst_rtp_buffer_get_extension_onebyte_header (&rtp, 1, 0,
          (gpointer *) & data_out, &size));
  fail_unless_equals_int (size, 2);
  fail_unless_equals_int (data_out[0], 0x1);
  fail_unless_equals_int (data_out[1], 0x1);
  fail_unless (gst_rtp_buffer_get_extension_data (&rtp, &bits,
          (gpointer) & pdata, &wordlen));
  fail_unless_equals_int (bits, 0xBEDE);
  fail_unless_equals_int (wordlen, 2);
  fail_unless_equals_int (pdata[0], 0x11);
  fail_unless_equals_int (pdata[1], 0x1);
  fail_unless_equals_int (pdata[2], 0x1);
  fail_unless_equals_int (pdata[3], 0x0);
  fail_unless_equals_int (pdata[4], 0x0);
  fail_unless_equals_int (pdata[5], 0x0);
  fail_unless_equals_int (pdata[6], 0x0);
  fail_unless_equals_int (pdata[7], 0x0);

  gst_rtp_buffer_unmap (&rtp);

  gst_buffer_unref (buffer);
}

GST_END_TEST;


GST_START_TEST (test_ext_timestamp_basic)
{
  guint64 exttimestamp = -1;
  guint64 result = 0;

  /* no wraparound when timestamps are increasing */
  result = gst_rtp_buffer_ext_timestamp (&exttimestamp, 0);
  fail_unless_equals_uint64 (result, (G_GUINT64_CONSTANT (1) << 32) + 0);
  result = gst_rtp_buffer_ext_timestamp (&exttimestamp, 10);
  fail_unless_equals_uint64 (result, (G_GUINT64_CONSTANT (1) << 32) + 10);
  result = gst_rtp_buffer_ext_timestamp (&exttimestamp, 10);
  fail_unless_equals_uint64 (result, (G_GUINT64_CONSTANT (1) << 32) + 10);
  result = gst_rtp_buffer_ext_timestamp (&exttimestamp,
      G_GUINT64_CONSTANT (1) + G_MAXINT32);
  fail_unless_equals_uint64 (result,
      (G_GUINT64_CONSTANT (1) << 32) + G_GUINT64_CONSTANT (1) + G_MAXINT32);

  /* Even big bumps under G_MAXINT32 don't result in wrap-around */
  exttimestamp = -1;
  result = gst_rtp_buffer_ext_timestamp (&exttimestamp, 1087500);
  fail_unless_equals_uint64 (result, (G_GUINT64_CONSTANT (1) << 32) + 1087500);
  result = gst_rtp_buffer_ext_timestamp (&exttimestamp, 24);
  fail_unless_equals_uint64 (result, (G_GUINT64_CONSTANT (1) << 32) + 24);
}

GST_END_TEST;

GST_START_TEST (test_ext_timestamp_wraparound)
{
  guint64 ext_ts = -1;

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts,
          G_MAXUINT32 - 90000 + G_GUINT64_CONSTANT (1)),
      ((G_GUINT64_CONSTANT (1) << 32) + G_MAXUINT32 - 90000 +
          G_GUINT64_CONSTANT (1)));

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts, 0),
      (G_GUINT64_CONSTANT (1) << 32) + G_MAXUINT32 + G_GUINT64_CONSTANT (1));

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts, 90000),
      ((G_GUINT64_CONSTANT (1) << 32) + G_MAXUINT32 + G_GUINT64_CONSTANT (1) +
          90000));
}

GST_END_TEST;


GST_START_TEST (test_ext_timestamp_wraparound_disordered)
{
  guint64 ext_ts = -1;

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts,
          G_MAXUINT32 - 90000 + G_GUINT64_CONSTANT (1)),
      (G_GUINT64_CONSTANT (1) << 32) + G_MAXUINT32 - 90000 +
      G_GUINT64_CONSTANT (1));

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts, 0),
      (G_GUINT64_CONSTANT (1) << 32) + G_MAXUINT32 + G_GUINT64_CONSTANT (1));

  /* Unwrapping around */
  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts,
          G_MAXUINT32 - 90000 + G_GUINT64_CONSTANT (1)),
      (G_GUINT64_CONSTANT (1) << 32) + G_MAXUINT32 - 90000 +
      G_GUINT64_CONSTANT (1));

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts, 90000),
      (G_GUINT64_CONSTANT (1) << 32) + G_MAXUINT32 + G_GUINT64_CONSTANT (1) +
      90000);
}

GST_END_TEST;

GST_START_TEST (test_ext_timestamp_wraparound_disordered_backwards)
{
  guint64 ext_ts = -1;

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts, 90000),
      (G_GUINT64_CONSTANT (1) << 32) + 90000);

  /* Wraps backwards */
  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts,
          G_MAXUINT32 - 90000 + G_GUINT64_CONSTANT (1)),
      G_MAXUINT32 - 90000 + G_GUINT64_CONSTANT (1));

  fail_unless_equals_uint64 (gst_rtp_buffer_ext_timestamp (&ext_ts, 90000),
      (G_GUINT64_CONSTANT (1) << 32) + 90000);
}

GST_END_TEST;

static gboolean
set_rtcp_packet (GstBuffer * buffer, GstRTCPPacket * packet)
{
  GstMapInfo map = GST_MAP_INFO_INIT;
  gboolean ret = FALSE;
  gssize fci_length;

  if (!gst_buffer_map (buffer, &map, GST_MAP_READ)) {
    GST_WARNING_OBJECT (buffer, "Cannot map feedback buffer");
    return FALSE;
  }

  fci_length = (map.size / 4) /* words of 4 bytes */ -3 /* skip RCTP header */ ;
  if (fci_length <= 0) {
    GST_WARNING ("Unexpected FCI length");
    goto end;
  }

  if (!gst_rtcp_packet_fb_set_fci_length (packet, fci_length)) {
    /* No enough space in rtcp packet to add this report */
    GST_WARNING ("Could not set transport feedback FCI length");
    goto end;
  }
  // Copy the rtcp feedback message here
  memcpy (packet->rtcp->map.data + packet->offset, map.data, map.size);

  ret = TRUE;

end:
  gst_buffer_unmap (buffer, &map);

  return ret;
}

static gboolean
add_rtcp_packet (GstBuffer * rtcp_buffer, GstBuffer * buffer, GstRTCPType type)
{
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  gboolean rtcp_mapped = FALSE;
  GstRTCPPacket packet;
  gboolean ret = FALSE;

  rtcp_mapped = gst_rtcp_buffer_map (rtcp_buffer, GST_MAP_READWRITE, &rtcp);
  if (!rtcp_mapped) {
    GST_WARNING_OBJECT (rtcp_buffer, "Cannot map buffer to RTCP");
    return FALSE;
  }

  if (!gst_rtcp_buffer_add_packet (&rtcp, type, &packet)) {
    GST_DEBUG ("Cannot add RTCP packet");
    goto end;
  }

  ret = set_rtcp_packet (buffer, &packet);

end:
  if (rtcp_mapped) {
    gst_rtcp_buffer_unmap (&rtcp);
  }

  return ret;
}

static GstBuffer *
create_feedback_buffer (gboolean with_padding)
{
  if (with_padding) {
    guint8 transport_wide_cc_padding_buffer[72] = {
      0xaf, 0xcd, 0x00, 0x11,
      0x7c, 0xbf, 0x7b, 0x00,
      0x4c, 0xc1, 0xe4, 0x69,
      0x00, 0x24, 0x00, 0x30,
      0x00, 0x00, 0x2c, 0x01,
      0x20, 0x30, 0x65, 0x0c,
      0x09, 0x0c, 0x0d, 0x08,
      0x2a, 0x16, 0x14, 0x14,
      0x16, 0x14, 0xcc, 0x00,
      0x14, 0x14, 0xcc, 0x8e,
      0x01, 0xa3, 0x02, 0x14,
      0x16, 0x50, 0x00, 0x16,
      0x7b, 0x01, 0x17, 0x14,
      0x94, 0x01, 0x15, 0x11,
      0x18, 0x16, 0x15, 0x90,
      0x01, 0x13, 0x15, 0x2a,
      0x00, 0x17, 0x17, 0x4f,
      0x00, 0x14, 0x00, 0x02,
    };

    return gst_buffer_new_memdup (transport_wide_cc_padding_buffer,
        sizeof (transport_wide_cc_padding_buffer));
  } else {
    guint8 transport_wide_cc_buffer[36] = {
      0x8f, 0xcd, 0x00, 0x08,
      0x7c, 0xbf, 0x7b, 0x00,
      0x4c, 0xc1, 0xe4, 0x69,
      0x19, 0xbc, 0x00, 0x0e,
      0x00, 0x02, 0x3c, 0x33,
      0x20, 0x0e, 0x02, 0x28,
      0x15, 0x15, 0x14, 0x17,
      0x14, 0x14, 0x15, 0x29,
      0x18, 0x12, 0x15, 0x16,
    };
    return gst_buffer_new_memdup (transport_wide_cc_buffer,
        sizeof (transport_wide_cc_buffer));
  }
}

static GstBuffer *
create_remb_buffer (void)
{
  guint8 remb_buffer[20] = {
    0x8f, 0xce, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00,
    0x52, 0x45, 0x4d, 0x42,
    0x00, 0x0b, 0xd0, 0x90,
  };

  return gst_buffer_new_memdup (remb_buffer, sizeof (remb_buffer));
}

static gboolean
add_transport_wide_cc (GstBuffer * buffer, gboolean with_padding)
{
  GstBuffer *feedback;
  gboolean ret;

  feedback = create_feedback_buffer (with_padding);
  ret = add_rtcp_packet (buffer, feedback, GST_RTCP_TYPE_RTPFB);
  gst_buffer_unref (feedback);

  return ret;
}

static gboolean
add_remb (GstBuffer * buffer)
{
  GstBuffer *remb;
  gboolean ret;

  remb = create_remb_buffer ();
  ret = add_rtcp_packet (buffer, remb, GST_RTCP_TYPE_PSFB);
  gst_buffer_unref (remb);

  return ret;
}

GST_START_TEST (test_rtcp_compound_padding)
{
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket *rtcp_packet = NULL;
  GstBuffer *rtcp_buffer;

  rtcp_buffer = gst_rtcp_buffer_new (1400);

  fail_unless (gst_rtcp_buffer_map (rtcp_buffer, GST_MAP_READWRITE, &rtcp));
  rtcp_packet = g_new0 (GstRTCPPacket, 1);
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_RR,
          rtcp_packet));
  gst_rtcp_packet_rr_set_ssrc (rtcp_packet, 1);
  g_free (rtcp_packet);
  gst_rtcp_buffer_unmap (&rtcp);

  fail_unless (gst_rtcp_buffer_validate (rtcp_buffer));

  fail_unless (add_remb (rtcp_buffer));
  fail_unless (add_transport_wide_cc (rtcp_buffer, FALSE));
  /* Last packet did not have padding so we can add more packets */
  fail_unless (add_remb (rtcp_buffer));

  fail_unless (add_transport_wide_cc (rtcp_buffer, TRUE));
  /* Last packet has padding so we are not allow to add more */
  fail_if (add_remb (rtcp_buffer));

  gst_buffer_unref (rtcp_buffer);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_extlen_wraparound)
{
  GstBuffer *buf;
  guint8 rtp_test_buffer[] = {
    0x90, 0x7c, 0x18, 0xa6,     /* |V=2|P|X|CC|M|PT|sequence number| */
    0x7a, 0x62, 0x17, 0x0f,     /* |timestamp| */
    0x70, 0x23, 0x91, 0x38,     /* |synchronization source (SSRC) identifier| */
    0xbe, 0xde, 0x40, 0x01,     /* |0xBE|0xDE|length=16385| */
    0x00, 0x00, 0x00, 0x00,     /* |0 (pad)|0 (pad)|0 (pad)|0 (pad)| */
    0x00, 0x00, 0x00, 0x00,     /* |0 (pad)|0 (pad)|0 (pad)|0 (pad)| */
    0xff, 0xff, 0xff, 0xff      /* |dummy payload| */
  };

  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  buf = gst_buffer_new_and_alloc (sizeof (rtp_test_buffer));
  gst_buffer_fill (buf, 0, rtp_test_buffer, sizeof (rtp_test_buffer));
  fail_if (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  gst_buffer_unref (buf);
}

GST_END_TEST;

typedef struct
{
  guint8 csrc_count;
  gboolean with_ext;
  /* size of the first memory, the rest of the packet is in a second one */
  gsize first_mem_size;
  gboolean maps;
} CsrcLayoutCase;

static const CsrcLayoutCase csrc_layout_cases[] = {
  /* the CSRC list is in the second memory */
  {2, FALSE, 12, FALSE},
  /* the CSRC list starts in the first memory and ends in the second */
  {2, FALSE, 16, FALSE},
  /* the extension, looked up from the end of the CSRC list, is found in the
   * second memory as well */
  {2, TRUE, 12, FALSE},
  /* the header and the CSRC list fill the first memory */
  {2, FALSE, 20, TRUE},
  {2, TRUE, 20, TRUE},
  {0, FALSE, 12, TRUE},
};

GST_START_TEST (test_rtp_buffer_map_csrc_in_first_memory)
{
  const CsrcLayoutCase *c = &csrc_layout_cases[__i__];
  static const guint8 ext[] =
      { 0xbe, 0xde, 0x00, 0x01, 0x10, 0x01, 0x00, 0x00 };
  static const guint8 payload[] = { 0xde, 0xad, 0xbe, 0xef };
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  /* fixed header, at most 15 CSRCs, extension and payload */
  guint8 packet[12 + 15 * 4 + sizeof (ext) + sizeof (payload)];
  GstBuffer *buf;
  gsize len = 0;
  guint i;

  packet[len++] = 0x80 | (c->with_ext ? 0x10 : 0) | c->csrc_count;
  packet[len++] = 0x60;
  GST_WRITE_UINT16_BE (packet + len, 1);
  len += 2;
  GST_WRITE_UINT32_BE (packet + len, 0);
  len += 4;
  GST_WRITE_UINT32_BE (packet + len, 0x11111111);
  len += 4;
  for (i = 0; i < c->csrc_count; i++, len += 4)
    GST_WRITE_UINT32_BE (packet + len, 0xaaaaaa00 + i);
  if (c->with_ext) {
    memcpy (packet + len, ext, sizeof (ext));
    len += sizeof (ext);
  }
  memcpy (packet + len, payload, sizeof (payload));
  len += sizeof (payload);

  buf = gst_buffer_append (gst_buffer_new_memdup (packet, c->first_mem_size),
      gst_buffer_new_memdup (packet + c->first_mem_size,
          len - c->first_mem_size));
  fail_unless_equals_int (gst_buffer_n_memory (buf), 2);

  if (!c->maps) {
    fail_if (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
    gst_buffer_unref (buf);
    return;
  }

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_csrc_count (&rtp), c->csrc_count);
  for (i = 0; i < c->csrc_count; i++)
    fail_unless_equals_int (gst_rtp_buffer_get_csrc (&rtp, i), 0xaaaaaa00 + i);
  fail_unless_equals_int (gst_rtp_buffer_get_extension (&rtp), c->with_ext);
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp),
      sizeof (payload));
  gst_rtp_buffer_unmap (&rtp);
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_remove_extension_data)
{
  GstBuffer *buf;
  GstMapInfo info;
  guint8 rtp_test_buffer[] = {
    0x90, 0x7c, 0x18, 0xa6,     /* |V=2|P|X|CC|M|PT|sequence number| */
    0x7a, 0x62, 0x17, 0x0f,     /* |timestamp| */
    0x70, 0x23, 0x91, 0x38,     /* |synchronization source (SSRC) identifier| */
    0xbe, 0xde, 0x00, 0x02,     /* |0xBE|0xDE|length=2| */
    0x00, 0x00, 0x00, 0x00,     /* |0 (pad)|0 (pad)|0 (pad)|0 (pad)| */
    0x00, 0x00, 0x00, 0x00,     /* |0 (pad)|0 (pad)|0 (pad)|0 (pad)| */
    0xff, 0xff, 0xff, 0xff      /* |dummy payload| */
  };

  guint8 expected_result[] = {
    0x80, 0x7c, 0x18, 0xa6,     /* |V=2|P|X|CC|M|PT|sequence number| */
    0x7a, 0x62, 0x17, 0x0f,     /* |timestamp| */
    0x70, 0x23, 0x91, 0x38,     /* |synchronization source (SSRC) identifier| */
    0xff, 0xff, 0xff, 0xff      /* |dummy payload| */
  };

  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;

  buf = gst_buffer_new_and_alloc (sizeof (rtp_test_buffer));
  gst_buffer_fill (buf, 0, rtp_test_buffer, sizeof (rtp_test_buffer));

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));

  gst_rtp_buffer_remove_extension_data (&rtp);
  gst_rtp_buffer_unmap (&rtp);

  gst_buffer_map (buf, &info, GST_MAP_READ);

  fail_unless_equals_int (info.size, sizeof (expected_result));
  fail_unless_equals_int
      (memcmp (info.data, expected_result, sizeof (expected_result)), 0);

  gst_buffer_unmap (buf, &info);
  gst_buffer_unref (buf);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_out_of_bounds)
{
  /* Test case for RTCP SDES packet parsing with out-of-bounds access.
   * This test creates malformed SDES packets that could cause a read
   * beyond the buffer limits and verifies that the parsing function
   * correctly identifies the error and returns FALSE. */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstMapInfo map;
  GstBuffer *buffer;
  guint8 *data;
  gboolean ret;

  /* Packet 1: Truncated packet where length field is missing */
  buffer = gst_buffer_new_and_alloc (4);
  gst_buffer_map (buffer, &map, GST_MAP_WRITE);
  data = map.data;
  /* V=2, P=0, RC=1, PT=202 (SDES), length=0 */
  GST_WRITE_UINT32_BE (data, 0x81ca0000);
  gst_buffer_unmap (buffer, &map);

  ret = gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);
  fail_unless (ret, "Failed to map buffer");

  ret = gst_rtcp_buffer_get_first_packet (&rtcp, &packet);
  fail_unless (ret, "Failed to get first packet");

  /* This should fail because the packet is too short to contain a full SDES item */
  ret = gst_rtcp_packet_sdes_get_entry (&packet, NULL, NULL, NULL);
  fail_if (ret, "sdes_get_entry should fail on truncated packet (case 1)");

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);

  /* Packet 2: Packet where item length field indicates more data than available */
  buffer = gst_buffer_new_and_alloc (10);
  gst_buffer_map (buffer, &map, GST_MAP_WRITE);
  data = map.data;
  /* V=2, P=0, RC=1, PT=202 (SDES), length=1 */
  /* SSRC = 0x12345678 */
  /* CNAME item, length = 5 (but only 0 bytes of text available) */
  GST_WRITE_UINT32_BE (data, 0x81ca0001);
  GST_WRITE_UINT32_BE (data + 4, 0x12345678);
  data[8] = GST_RTCP_SDES_CNAME;
  data[9] = 5;                  /* Malformed length */
  gst_buffer_unmap (buffer, &map);

  ret = gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp);
  fail_unless (ret, "Failed to map buffer");

  ret = gst_rtcp_buffer_get_first_packet (&rtcp, &packet);
  fail_unless (ret, "Failed to get first packet");

  /* This should fail because the item length is out of bounds */
  ret = gst_rtcp_packet_sdes_get_entry (&packet, NULL, NULL, NULL);
  fail_if (ret, "sdes_get_entry should fail on out-of-bounds length (case 2)");

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_valid_single_item)
{
  /* Valid SDES packet with a single item containing CNAME */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x81, 0xca, 0x00, 0x05,     /* V=2, P=0, RC=1, PT=SDES, length=5 (24 bytes) */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    0x01, 0x0a,                 /* CNAME, length=10 */
    't', 'e', 's', 't', '@', 'f', 'o', 'o', '.', 'b',
    0x00,                       /* End of SDES */
    0x00, 0x00, 0x00            /* Padding */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet),
      GST_RTCP_TYPE_SDES);

  /* Get SSRC */
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x12345678);

  /* Iterate items */
  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));

  /* Iterate entries */
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;

    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 10);
    fail_unless (memcmp (data, "test@foo.b", 10) == 0);
  }
  /* END marker is not an entry */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_valid_single_item_multiple_entries)
{
  /* Valid SDES packet with a single item containing CNAME and NOTE */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x81, 0xca, 0x00, 0x06,     /* V=2, P=0, RC=1, PT=SDES, length=6 (28 bytes) */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    0x01, 0x0a,                 /* CNAME, length=10 */
    't', 'e', 's', 't', '@', 'f', 'o', 'o', '.', 'b',
    0x07, 0x02, 'a', 'b',       /* NOTE, length=2 */
    0x00,                       /* End of SDES */
    0x00, 0x00, 0x00            /* Padding */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet),
      GST_RTCP_TYPE_SDES);

  /* Get SSRC */
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x12345678);

  /* Iterate items */
  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));

  /* Iterate entries */
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;

    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 10);
    fail_unless (memcmp (data, "test@foo.b", 10) == 0);

    fail_unless (gst_rtcp_packet_sdes_next_entry (&packet));
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_NOTE);
    fail_unless_equals_int (len, 2);
    fail_unless (memcmp (data, "ab", 2) == 0);
  }
  /* END marker is not an entry */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_valid_multiple_items)
{
  /* Valid SDES packet with two items */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x82, 0xca, 0x00, 0x08,     /* V=2, P=0, RC=2, PT=SDES, length=8 (36 bytes) */
    /* Item 1: SSRC=0x11111111, CNAME="sender1" */
    0x11, 0x11, 0x11, 0x11,     /* SSRC */
    0x01, 0x07, 's', 'e', 'n', 'd', 'e', 'r', '1',      /* CNAME: 9 bytes */
    0x00,                       /* END marker */
    0x00, 0x00,                 /* Pad item 1 to 16 bytes */
    /* Item 2: SSRC=0x22222222, CNAME="sender2" */
    0x22, 0x22, 0x22, 0x22,     /* SSRC */
    0x01, 0x07, 's', 'e', 'n', 'd', 'e', 'r', '2',      /* CNAME: 9 bytes */
    0x00,                       /* END marker */
    0x00, 0x00                  /* Pad to 36 bytes total */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  /* Item 1 */
  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x11111111);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 7);
    fail_unless (memcmp (data, "sender1", 7) == 0);
  }
  /* END marker is not an entry */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));

  /* Item 2 */
  fail_unless (gst_rtcp_packet_sdes_next_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x22222222);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 7);
    fail_unless (memcmp (data, "sender2", 7) == 0);
  }
  /* END marker is not an entry */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));

  /* No more items */
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_valid_multiple_items_multiple_entries)
{
  /* Valid SDES packet with two items */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x82, 0xca, 0x00, 0x0A,     /* V=2, P=0, RC=2, PT=SDES, length=10 (44 bytes) */
    /* Item 1: SSRC=0x11111111, CNAME="sender1" */
    0x11, 0x11, 0x11, 0x11,     /* SSRC */
    0x01, 0x07, 's', 'e', 'n', 'd', 'e', 'r', '1',      /* CNAME: 9 bytes */
    0x07, 0x02, 'a', 'b',       /* NOTE: 2 bytes */
    0x00,                       /* END marker */
    0x00, 0x00,                 /* Pad item 1 to 16 bytes */
    /* Item 2: SSRC=0x22222222, CNAME="sender2" */
    0x22, 0x22, 0x22, 0x22,     /* SSRC */
    0x01, 0x07, 's', 'e', 'n', 'd', 'e', 'r', '2',      /* CNAME: 9 bytes */
    0x07, 0x02, 'a', 'b',       /* NOTE: 2 bytes */
    0x00,                       /* END marker */
    0x00, 0x00                  /* Pad to 36 bytes total */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  /* Item 1 */
  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x11111111);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 7);
    fail_unless (memcmp (data, "sender1", 7) == 0);
  }

  /* Item 2, skip over remaining entry of item 1 */
  fail_unless (gst_rtcp_packet_sdes_next_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x22222222);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 7);
    fail_unless (memcmp (data, "sender2", 7) == 0);

    fail_unless (gst_rtcp_packet_sdes_next_entry (&packet));
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_NOTE);
    fail_unless_equals_int (len, 2);
    fail_unless (memcmp (data, "ab", 2) == 0);
  }
  /* END marker is not an entry */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));

  /* No more items */
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_valid_in_compound_packet)
{
  /* Valid SDES packet as the second packet of an SR+SDES compound packet
   * (RFC 3550 6.1). Its non-zero offset must not affect SDES parsing. */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 compound_data[] = {
    0x80, 0xc8, 0x00, 0x06,     /* V=2, P=0, RC=0, PT=SR, length=6 (28 bytes) */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    0xed, 0xf2, 0xa1, 0x36,     /* NTP timestamp, most significant word */
    0x70, 0x42, 0x90, 0x00,     /* NTP timestamp, least significant word */
    0xcf, 0x35, 0x27, 0x2e,     /* RTP timestamp */
    0x00, 0x00, 0x14, 0xd9,     /* sender's packet count */
    0x00, 0x53, 0x72, 0x27,     /* sender's octet count */
    0x81, 0xca, 0x00, 0x05,     /* V=2, P=0, SC=1, PT=SDES, length=5 (24 bytes) */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    0x01, 0x0a,                 /* CNAME, length=10 */
    't', 'e', 's', 't', '@', 'f', 'o', 'o', '.', 'b',
    0x00,                       /* End of SDES item list */
    0x00, 0x00, 0x00            /* Pad chunk to 32-bit boundary (not RTCP P-bit padding) */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (compound_data));
  gst_buffer_fill (buffer, 0, compound_data, sizeof (compound_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet), GST_RTCP_TYPE_SR);

  /* move to the SDES packet */
  fail_unless (gst_rtcp_packet_move_to_next (&packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet),
      GST_RTCP_TYPE_SDES);

  /* Get SSRC */
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x12345678);

  /* Iterate items */
  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x12345678);

  /* Iterate entries */
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;

    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 10);
    fail_unless (memcmp (data, "test@foo.b", 10) == 0);
  }
  /* END marker is not an entry */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_add_item_bounds_check_in_compound_packet)
{
  /* Compound SR+SDES where SDES starts at non-zero offset (28) and its
   * length field (4) claims room for another item at relative offset
   * 12. Adding that item would write at absolute 28 + 12 + 8 = 48,
   * i.e. exactly maxsize, so the bounds check must use the absolute
   * position; using the relative item_offset would silently let the
   * item be appended past maxsize.
   *
   * gst_buffer_new_and_alloc() rounds maxsize up for alignment,
   * which would mask the bug; gst_buffer_new_wrapped_full() lets us
   * pin maxsize to exactly the requested size. */
  GstBuffer *buffer;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  guint8 *raw_data;
  const gsize buf_size = 48;
  guint8 compound_data[] = {
    /* SR: 7 words = 28 bytes */
    0x80, 0xc8, 0x00, 0x06,     /* V=2, P=0, RC=0, PT=SR, length=6 */
    0xaa, 0xaa, 0xaa, 0xaa,     /* SSRC */
    0x00, 0x00, 0x00, 0x00,     /* NTP timestamp, most significant word */
    0x00, 0x00, 0x00, 0x00,     /* NTP timestamp, least significant word */
    0x00, 0x00, 0x00, 0x00,     /* RTP timestamp */
    0x00, 0x00, 0x00, 0x00,     /* sender's packet count */
    0x00, 0x00, 0x00, 0x00,     /* sender's octet count */

    /* SDES: 5 words = 20 bytes, SC=1, length=4 */
    0x81, 0xca, 0x00, 0x04,     /* V=2, P=0, SC=1, PT=SDES, length=4 */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    0x00, 0x00, 0x00, 0x00,     /* 0 entry (end-of-items) */
    0x00, 0x00, 0x00, 0x00,     /* unused */
    0x00, 0x00, 0x00, 0x00,     /* unused */
  };

  raw_data = g_malloc (buf_size);
  memcpy (raw_data, compound_data, sizeof (compound_data));
  buffer = gst_buffer_new_wrapped_full (0, raw_data, buf_size, 0, buf_size,
      raw_data, g_free);

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READWRITE, &rtcp));

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet), GST_RTCP_TYPE_SR);
  fail_unless (gst_rtcp_packet_move_to_next (&packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet),
      GST_RTCP_TYPE_SDES);
  fail_unless_equals_int (gst_rtcp_packet_get_count (&packet), 1);
  fail_unless_equals_int (gst_rtcp_packet_get_length (&packet), 4);
  fail_unless_equals_int (rtcp.map.maxsize, buf_size);

  /* Adding the item would push the SDES to absolute position 48,
   * i.e. the end of the buffer. Must be rejected, and the packet
   * must remain parseable afterwards. */
  fail_if (gst_rtcp_packet_sdes_add_item (&packet, 0x87654321));
  fail_unless (gst_rtcp_buffer_validate (buffer));

  gst_rtcp_buffer_unmap (&rtcp);
  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet), GST_RTCP_TYPE_SR);
  fail_unless (gst_rtcp_packet_move_to_next (&packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet),
      GST_RTCP_TYPE_SDES);
  fail_unless_equals_int (gst_rtcp_packet_get_count (&packet), 1);
  fail_unless_equals_int (gst_rtcp_packet_get_length (&packet), 4);

  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x12345678);
  fail_if (gst_rtcp_packet_sdes_first_entry (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_add_item_and_parse)
{
  /* Positive test: add multiple SDES items and verify they can be parsed back. */
  GstBuffer *buffer;
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;

  buffer = gst_rtcp_buffer_new (1400);
  fail_unless (buffer != NULL);

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READWRITE, &rtcp));

  /* Add an SR packet first so validation passes */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_SR, &packet));
  gst_rtcp_packet_sr_set_sender_info (&packet, 0x12345678,
      G_GUINT64_CONSTANT (0), 0, 0, 0);

  /* Add an SDES packet */
  fail_unless (gst_rtcp_buffer_add_packet (&rtcp, GST_RTCP_TYPE_SDES, &packet));

  /* Add multiple items with entries */
  fail_unless (gst_rtcp_packet_sdes_add_item (&packet, 0x11111111));
  fail_unless (gst_rtcp_packet_sdes_add_entry (&packet, GST_RTCP_SDES_CNAME,
          sizeof ("sender1") - 1, (guint8 *) "sender1"));

  fail_unless (gst_rtcp_packet_sdes_add_item (&packet, 0x22222222));
  fail_unless (gst_rtcp_packet_sdes_add_entry (&packet, GST_RTCP_SDES_CNAME,
          sizeof ("sender2") - 1, (guint8 *) "sender2"));

  fail_unless (gst_rtcp_packet_sdes_add_item (&packet, 0x33333333));
  fail_unless (gst_rtcp_packet_sdes_add_entry (&packet, GST_RTCP_SDES_CNAME,
          sizeof ("sender3") - 1, (guint8 *) "sender3"));

  gst_rtcp_buffer_unmap (&rtcp);
  /* Truncate buffer to actual size for validation to check the packets */
  gst_buffer_set_size (buffer, rtcp.map.size);
  fail_unless (gst_rtcp_buffer_validate (buffer));

  /* Now parse the packet and verify all items are present */
  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));

  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet), GST_RTCP_TYPE_SR);
  fail_unless (gst_rtcp_packet_move_to_next (&packet));
  fail_unless_equals_int (gst_rtcp_packet_get_type (&packet),
      GST_RTCP_TYPE_SDES);
  fail_unless_equals_int (gst_rtcp_packet_get_count (&packet), 3);

  /* Verify first item */
  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x11111111);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 7);
    fail_unless (memcmp (data, "sender1", 7) == 0);
  }

  /* Verify second item */
  fail_unless (gst_rtcp_packet_sdes_next_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x22222222);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 7);
    fail_unless (memcmp (data, "sender2", 7) == 0);
  }

  /* Verify third item */
  fail_unless (gst_rtcp_packet_sdes_next_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x33333333);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 7);
    fail_unless (memcmp (data, "sender3", 7) == 0);
  }

  /* No more items */
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_truncated_entry)
{
  /* SDES item with only SSRC and no entry data at all */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x81, 0xca, 0x00, 0x01,     /* length=1 (8 bytes payload) */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    /* No entry data - truncated */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  /* first_item should fail, so get_ssrc should also fail */
  fail_if (gst_rtcp_packet_sdes_first_item (&packet));
  /* get_ssrc on a packet without a valid item should return 0 */
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0);
  /* Should fail: no space for entry type + length */
  fail_if (gst_rtcp_packet_sdes_first_entry (&packet));
  fail_if (gst_rtcp_packet_sdes_get_entry (&packet, NULL, NULL, NULL));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_truncated_entry_data)
{
  /* Entry declares length=5 but only 2 bytes of data available */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x81, 0xca, 0x00, 0x02,     /* length=2 (12 bytes payload) */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    0x01, 0x05,                 /* CNAME, length=5 */
    'a', 'b'                    /* Only 2 bytes of data, but length says 5 */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x12345678);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  /* Should fail: entry is truncated */
  fail_if (gst_rtcp_packet_sdes_get_entry (&packet, NULL, NULL, NULL));

  /* No other item */
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_next_item_truncated)
{
  /* Two items where the second is truncated (not enough space for SSRC + entry) */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x82, 0xca, 0x00, 0x04,     /* length=4 (20 bytes payload) */
    /* Item 1: complete */
    0x11, 0x11, 0x11, 0x11,     /* SSRC */
    0x01, 0x05, 'a', 'b', 'c', 'd', 'e',
    0x00,
    /* Item 2: truncated - only SSRC, no entries */
    0x22, 0x22, 0x22, 0x22      /* SSRC only */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  /* Item 1 is valid */
  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x11111111);
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 5);
  }
  /* END marker is not an entry */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));

  /* Should fail: truncated (no entries possible) */
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

GST_START_TEST (test_sdes_parsing_next_entry_truncated)
{
  /* Item with two entries where the second is truncated */
  GstRTCPBuffer rtcp = GST_RTCP_BUFFER_INIT;
  GstRTCPPacket packet;
  GstBuffer *buffer;
  guint8 sdes_data[] = {
    0x81, 0xca, 0x00, 0x03,     /* length=3 (16 bytes payload) */
    0x12, 0x34, 0x56, 0x78,     /* SSRC */
    /* Entry 1: CNAME="a" */
    0x01, 0x01, 'a',
    /* Entry 2: truncated - type=1, length=5 but no data */
    0x01, 0x05,
    0x00, 0x00, 0x00            /* Padding */
  };

  buffer = gst_buffer_new_and_alloc (sizeof (sdes_data));
  gst_buffer_fill (buffer, 0, sdes_data, sizeof (sdes_data));

  fail_unless (gst_rtcp_buffer_map (buffer, GST_MAP_READ, &rtcp));
  fail_unless (gst_rtcp_buffer_get_first_packet (&rtcp, &packet));

  fail_unless (gst_rtcp_packet_sdes_first_item (&packet));
  fail_unless_equals_int (gst_rtcp_packet_sdes_get_ssrc (&packet), 0x12345678);
  /* First entry is valid */
  fail_unless (gst_rtcp_packet_sdes_first_entry (&packet));
  {
    guint8 *data;
    guint8 len;
    GstRTCPSDESType type;
    fail_unless (gst_rtcp_packet_sdes_get_entry (&packet, &type, &len, &data));
    fail_unless_equals_int (type, GST_RTCP_SDES_CNAME);
    fail_unless_equals_int (len, 1);
  }

  /* Should fail: truncated */
  fail_if (gst_rtcp_packet_sdes_next_entry (&packet));
  fail_if (gst_rtcp_packet_sdes_next_item (&packet));

  gst_rtcp_buffer_unmap (&rtcp);
  gst_buffer_unref (buffer);
}

GST_END_TEST;

typedef struct
{
  const gchar *name;
  guint x;
  guint y;
  guint w;
  guint h;
} ROI;

static void
_add_roi (GstBuffer * buf, ROI * roi)
{
  gst_buffer_add_video_region_of_interest_meta (buf,
      roi->name, roi->x, roi->y, roi->w, roi->h);
}

static void
_meta_to_roi (GstVideoRegionOfInterestMeta * meta, ROI * roi)
{
  roi->x = meta->x;
  roi->y = meta->y;
  roi->w = meta->w;
  roi->h = meta->h;
}

static gboolean
_foreach_meta_func (G_GNUC_UNUSED GstBuffer * buf, GstMeta ** meta,
    gpointer user_data)
{
  GArray *array = user_data;
  const GstMetaInfo *info = (*meta)->info;

  if (info->api == GST_VIDEO_REGION_OF_INTEREST_META_API_TYPE) {
    ROI roi;
    _meta_to_roi ((GstVideoRegionOfInterestMeta *) * meta, &roi);
    g_array_append_val (array, roi);
  }

  return TRUE;
}

static GArray *
_get_rois (GstBuffer * buf)
{
  GArray *array = g_array_new (FALSE, FALSE, sizeof (ROI));
  gst_buffer_foreach_meta (buf, _foreach_meta_func, array);
  return array;
}

GST_START_TEST (test_rtp_buffer_roi_meta_as_ext_hdr)
{
  GstBuffer *buf0 = gst_buffer_new ();
  GstBuffer *buf1 = gst_buffer_new ();
  GstBuffer *rtpbuf = gst_rtp_buffer_new_allocate (10, 0, 0);
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GArray *result_rois;
  guint i;
  ROI expected_rois[] = {
    {"test0", 10, 10, 10, 10}
    ,
    {"test1", 20, 20, 20, 20}
    ,
    {"test2", 30, 30, 30, 30}
    ,
  };

  /* add ROI meta to buf0 */
  for (i = 0; i < G_N_ELEMENTS (expected_rois); i++)
    _add_roi (buf0, &expected_rois[i]);

  /* ROI meta -> RTP header extension */
  gst_rtp_buffer_map (rtpbuf, GST_MAP_READWRITE, &rtp);
  gst_rtp_buffer_video_roi_meta_to_one_byte_ext (&rtp, buf0, 10);
  gst_rtp_buffer_unmap (&rtp);

  /* RTP header extension -> ROI meta */
  gst_rtp_buffer_map (rtpbuf, GST_MAP_READWRITE, &rtp);
  gst_rtp_buffer_video_roi_meta_from_one_byte_ext (&rtp, buf1, 10);
  gst_rtp_buffer_unmap (&rtp);

  /* verify the meta survived the conversion */
  result_rois = _get_rois (buf1);
  fail_unless_equals_int (result_rois->len, G_N_ELEMENTS (expected_rois));
  for (i = 0; i < G_N_ELEMENTS (expected_rois); i++) {
    ROI *exp = &expected_rois[i];
    ROI *act = &g_array_index (result_rois, ROI, i);
    fail_unless_equals_int (exp->x, act->x);
    fail_unless_equals_int (exp->y, act->y);
    fail_unless_equals_int (exp->w, act->w);
    fail_unless_equals_int (exp->h, act->h);
  }
  g_array_unref (result_rois);

  gst_buffer_unref (rtpbuf);
  gst_buffer_unref (buf0);
  gst_buffer_unref (buf1);
}

GST_END_TEST;

/* Payloaders put the RTP header, sometimes followed by a payload descriptor,
 * in the first memory and add the payload memory, which can be read-only or
 * shared with other packets. Changing the header extension must never copy,
 * merge, replace or map for writing the memory holding the payload. */

#define PAYLOAD_SIZE 64

typedef enum
{
  PAYLOAD_READONLY,
  PAYLOAD_SHARED,
  PAYLOAD_REFERENCED,
  N_PAYLOAD_KINDS
} PayloadKind;

typedef enum
{
  EXT_NONE,
  EXT_SEPARATE,
  EXT_IN_HEADER,
  N_EXT_LAYOUTS
} ExtLayout;

typedef enum
{
  EXT_OP_SET,
  EXT_OP_REMOVE,
  EXT_OP_ONEBYTE,
  EXT_OP_TWOBYTES,
  N_EXT_OPS
} ExtOp;

static const guint8 old_ext_data[] = { 0x55, 0x66 };
static const guint8 ext1_data[] = { 0x11, 0x12, 0x13 };
static const guint8 ext2_data[] = { 0x21, 0x22, 0x23, 0x24, 0x25 };
static const guint8 descriptor[] = { 0x90, 0x80 };

static void
fill_payload (guint8 * data, gsize size)
{
  gsize i;

  for (i = 0; i < size; i++)
    data[i] = 0xa0 + i;
}

static gboolean
payload_is_intact (const guint8 * data, gsize size)
{
  gsize i;

  for (i = 0; i < size; i++) {
    if (data[i] != (guint8) (0xa0 + i))
      return FALSE;
  }
  return TRUE;
}

static void
check_payload_memory (GstMemory * mem)
{
  GstMapInfo map;

  fail_unless (gst_memory_map (mem, &map, GST_MAP_READ));
  fail_unless_equals_int (map.size, PAYLOAD_SIZE);
  fail_unless (payload_is_intact (map.data, map.size));
  gst_memory_unmap (mem, &map);
}

static void
check_buffer_payload (GstBuffer * buf, gsize offset, gsize size)
{
  guint8 *data = g_malloc (size);

  fail_unless_equals_int (gst_buffer_extract (buf, offset, data, size), size);
  fail_unless (payload_is_intact (data, size));
  g_free (data);
}

/* Checks that @mem is a share of @size bytes at @offset in @parent */
static void
check_share (GstMemory * mem, GstMemory * parent, gsize offset, gsize size)
{
  gsize mem_offset, parent_offset;

  fail_unless (mem->parent == parent);
  fail_unless_equals_int (gst_memory_get_sizes (mem, &mem_offset, NULL), size);
  gst_memory_get_sizes (parent, &parent_offset, NULL);
  fail_unless_equals_int (mem_offset, parent_offset + offset);
}

static void
check_extension_element (GstRTPBuffer * rtp, gboolean twobytes, guint8 id,
    const guint8 * expected, guint expected_size)
{
  gpointer data;
  guint size;
  guint8 appbits;

  if (twobytes)
    fail_unless (gst_rtp_buffer_get_extension_twobytes_header (rtp, &appbits,
            id, 0, &data, &size));
  else
    fail_unless (gst_rtp_buffer_get_extension_onebyte_header (rtp, id, 0,
            &data, &size));
  fail_unless_equals_int (size, expected_size);
  fail_unless_equals_int (memcmp (data, expected, size), 0);
}

/* Returns payload memory that can't be written to without a copy. For
 * PAYLOAD_REFERENCED, @holder is set to another buffer holding it. */
static GstMemory *
create_payload_memory (PayloadKind kind, GstBuffer ** holder)
{
  GstMemory *mem = NULL, *parent;
  GstMapInfo map;
  guint8 *data;

  *holder = NULL;

  switch (kind) {
    case PAYLOAD_READONLY:
      data = g_malloc (PAYLOAD_SIZE);
      fill_payload (data, PAYLOAD_SIZE);
      mem = gst_memory_new_wrapped (GST_MEMORY_FLAG_READONLY, data,
          PAYLOAD_SIZE, 0, PAYLOAD_SIZE, data, g_free);
      break;
    case PAYLOAD_SHARED:
      parent = gst_allocator_alloc (NULL, 4 + PAYLOAD_SIZE + 4, NULL);
      fail_unless (gst_memory_map (parent, &map, GST_MAP_WRITE));
      fill_payload (map.data + 4, PAYLOAD_SIZE);
      gst_memory_unmap (parent, &map);
      mem = gst_memory_share (parent, 4, PAYLOAD_SIZE);
      gst_memory_unref (parent);
      break;
    case PAYLOAD_REFERENCED:
      mem = gst_allocator_alloc (NULL, PAYLOAD_SIZE, NULL);
      fail_unless (gst_memory_map (mem, &map, GST_MAP_WRITE));
      fill_payload (map.data, PAYLOAD_SIZE);
      gst_memory_unmap (mem, &map);
      *holder = gst_buffer_new ();
      gst_buffer_append_memory (*holder, gst_memory_ref (mem));
      break;
    default:
      g_assert_not_reached ();
  }

  return mem;
}

/* Creates an RTP packet without extension, with an extension in its own
 * memory or with an extension in the header memory, followed by @payload */
static GstBuffer *
create_rtp_packet (GstMemory * payload, ExtLayout layout, gboolean twobytes)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf;

  buf = gst_rtp_buffer_new_allocate (0, 0, 0);

  if (layout != EXT_NONE) {
    fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
    if (twobytes)
      fail_unless (gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, 5,
              old_ext_data, sizeof (old_ext_data)));
    else
      fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 5,
              old_ext_data, sizeof (old_ext_data)));
    gst_rtp_buffer_unmap (&rtp);
    fail_unless_equals_int (gst_buffer_n_memory (buf), 2);
  }

  if (layout == EXT_IN_HEADER) {
    GstMemory *mem = gst_buffer_get_all_memory (buf);

    gst_buffer_remove_all_memory (buf);
    gst_buffer_append_memory (buf, mem);
  }

  if (payload)
    gst_buffer_append_memory (buf, gst_memory_ref (payload));

  return buf;
}

/* Creates an RTP packet with a single memory, returned in @mem, holding the
 * header, optionally an extension, the descriptor and @payload_size bytes of
 * payload */
static GstBuffer *
create_single_memory_rtp_packet (gboolean with_ext, gsize payload_size,
    GstMemory ** mem)
{
  GstBuffer *buf;
  GstMemory *payload;
  GstMapInfo map;

  payload = gst_allocator_alloc (NULL, sizeof (descriptor) + payload_size,
      NULL);
  fail_unless (gst_memory_map (payload, &map, GST_MAP_WRITE));
  memcpy (map.data, descriptor, sizeof (descriptor));
  fill_payload (map.data + sizeof (descriptor), payload_size);
  gst_memory_unmap (payload, &map);

  buf = create_rtp_packet (payload, with_ext ? EXT_SEPARATE : EXT_NONE, FALSE);
  gst_memory_unref (payload);

  *mem = gst_buffer_get_all_memory (buf);
  gst_buffer_remove_all_memory (buf);
  gst_buffer_append_memory (buf, gst_memory_ref (*mem));

  return buf;
}

GST_START_TEST (test_rtp_buffer_extension_keeps_payload_memory)
{
  ExtOp op = __i__ / (N_PAYLOAD_KINDS * N_EXT_LAYOUTS);
  PayloadKind kind = (__i__ / N_EXT_LAYOUTS) % N_PAYLOAD_KINDS;
  ExtLayout layout = __i__ % N_EXT_LAYOUTS;
  gboolean twobytes = op == EXT_OP_TWOBYTES;
  static const guint8 set_ext_bytes[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
  static const guint8 set_ext_result[12] = { 1, 2, 3, 4 };
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf, *holder;
  GstMemory *payload;
  GstMapInfo map;
  gpointer data;
  guint16 bits;
  guint wordlen;

  GST_INFO ("operation %d, payload kind %d, extension layout %d", op, kind,
      layout);

  payload = create_payload_memory (kind, &holder);
  buf = create_rtp_packet (payload, layout, twobytes);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  switch (op) {
    case EXT_OP_SET:
      /* grow, shrink and grow again */
      fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 0xabcd, 2));
      fail_unless (gst_rtp_buffer_get_extension_data (&rtp, &bits, &data,
              &wordlen));
      memcpy (data, set_ext_bytes, sizeof (set_ext_bytes));
      fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 0xabcd, 1));
      fail_unless (gst_rtp_buffer_set_extension_data (&rtp, 0xabcd, 3));
      break;
    case EXT_OP_REMOVE:
      gst_rtp_buffer_remove_extension_data (&rtp);
      break;
    case EXT_OP_ONEBYTE:
      fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
              ext1_data, sizeof (ext1_data)));
      fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 2,
              ext2_data, sizeof (ext2_data)));
      break;
    case EXT_OP_TWOBYTES:
      fail_unless (gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, 1,
              ext1_data, sizeof (ext1_data)));
      fail_unless (gst_rtp_buffer_add_extension_twobytes_header (&rtp, 0, 2,
              ext2_data, sizeof (ext2_data)));
      break;
    default:
      g_assert_not_reached ();
  }

  /* the header and the extension are in their own memories, followed by the
   * same payload memory */
  fail_unless_equals_int (gst_buffer_n_memory (buf),
      op == EXT_OP_REMOVE ? 2 : 3);
  fail_unless (gst_buffer_peek_memory (buf, 0)->size == RTP_HEADER_LEN);
  fail_unless (gst_buffer_peek_memory (buf,
          gst_buffer_n_memory (buf) - 1) == payload);
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp), PAYLOAD_SIZE);
  gst_rtp_buffer_unmap (&rtp);

  check_payload_memory (payload);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  switch (op) {
    case EXT_OP_SET:
      fail_unless (gst_rtp_buffer_get_extension_data (&rtp, &bits, &data,
              &wordlen));
      fail_unless_equals_int (bits, 0xabcd);
      fail_unless_equals_int (wordlen, 3);
      fail_unless_equals_int (memcmp (data, set_ext_result,
              sizeof (set_ext_result)), 0);
      break;
    case EXT_OP_REMOVE:
      fail_if (gst_rtp_buffer_get_extension (&rtp));
      fail_unless_equals_int (gst_rtp_buffer_get_header_len (&rtp),
          RTP_HEADER_LEN);
      break;
    default:
      check_extension_element (&rtp, twobytes, 1, ext1_data,
          sizeof (ext1_data));
      check_extension_element (&rtp, twobytes, 2, ext2_data,
          sizeof (ext2_data));
      if (layout != EXT_NONE)
        check_extension_element (&rtp, twobytes, 5, old_ext_data,
            sizeof (old_ext_data));
      break;
  }
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp), PAYLOAD_SIZE);
  fail_unless (gst_memory_map (payload, &map, GST_MAP_READ));
  fail_unless (gst_rtp_buffer_get_payload (&rtp) == map.data);
  gst_memory_unmap (payload, &map);
  gst_rtp_buffer_unmap (&rtp);
  fail_unless (gst_buffer_peek_memory (buf,
          gst_buffer_n_memory (buf) - 1) == payload);

  gst_buffer_unref (buf);
  if (holder)
    gst_buffer_unref (holder);
  gst_memory_unref (payload);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_extension_shares_payload_in_header_memory)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstMemory *mem, *tail;
  GstBuffer *buf;
  GstMapInfo map;

  buf = create_single_memory_rtp_packet (FALSE, PAYLOAD_SIZE, &mem);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
          ext1_data, sizeof (ext1_data)));

  /* only the header was copied, the rest of the memory is shared */
  fail_unless_equals_int (gst_buffer_n_memory (buf), 3);
  fail_unless_equals_int (gst_buffer_peek_memory (buf, 0)->size,
      RTP_HEADER_LEN);
  fail_unless_equals_int (gst_buffer_peek_memory (buf, 1)->size, 8);
  tail = gst_buffer_peek_memory (buf, 2);
  check_share (tail, mem, RTP_HEADER_LEN, sizeof (descriptor) + PAYLOAD_SIZE);
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp),
      sizeof (descriptor) + PAYLOAD_SIZE);

  /* removing and adding the extension again keeps the share */
  gst_rtp_buffer_remove_extension_data (&rtp);
  fail_unless_equals_int (gst_buffer_n_memory (buf), 2);
  fail_unless (gst_buffer_peek_memory (buf, 1) == tail);
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
          ext1_data, sizeof (ext1_data)));
  fail_unless_equals_int (gst_buffer_n_memory (buf), 3);
  fail_unless (gst_buffer_peek_memory (buf, 2) == tail);
  gst_rtp_buffer_unmap (&rtp);

  fail_unless_equals_int (gst_buffer_memcmp (buf, RTP_HEADER_LEN + 8,
          descriptor, sizeof (descriptor)), 0);
  check_buffer_payload (buf, RTP_HEADER_LEN + 8 + sizeof (descriptor),
      PAYLOAD_SIZE);

  /* the payload is read from the original memory */
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  check_extension_element (&rtp, FALSE, 1, ext1_data, sizeof (ext1_data));
  fail_unless (gst_memory_map (mem, &map, GST_MAP_READ));
  fail_unless (gst_rtp_buffer_get_payload (&rtp) == map.data + RTP_HEADER_LEN);
  gst_memory_unmap (mem, &map);
  gst_rtp_buffer_unmap (&rtp);
  fail_unless (gst_buffer_peek_memory (buf, 2) == tail);

  gst_buffer_unref (buf);
  gst_memory_unref (mem);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_extension_shares_descriptor_in_header_memory)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf, *holder;
  GstMemory *mem, *payload;

  /* the header and the descriptor in one memory, followed by the payload */
  buf = create_single_memory_rtp_packet (FALSE, 0, &mem);
  payload = create_payload_memory (PAYLOAD_READONLY, &holder);
  gst_buffer_append_memory (buf, gst_memory_ref (payload));

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
          ext1_data, sizeof (ext1_data)));
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp),
      sizeof (descriptor) + PAYLOAD_SIZE);
  gst_rtp_buffer_unmap (&rtp);

  fail_unless_equals_int (gst_buffer_n_memory (buf), 4);
  fail_unless_equals_int (gst_buffer_peek_memory (buf, 0)->size,
      RTP_HEADER_LEN);
  fail_unless_equals_int (gst_buffer_peek_memory (buf, 1)->size, 8);
  check_share (gst_buffer_peek_memory (buf, 2), mem, RTP_HEADER_LEN,
      sizeof (descriptor));
  fail_unless (gst_buffer_peek_memory (buf, 3) == payload);
  check_payload_memory (payload);
  fail_unless_equals_int (gst_buffer_memcmp (buf, RTP_HEADER_LEN + 8,
          descriptor, sizeof (descriptor)), 0);

  gst_buffer_unref (buf);
  gst_memory_unref (payload);
  gst_memory_unref (mem);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_extension_copies_no_share_header_memory)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  gsize size = RTP_HEADER_LEN + sizeof (descriptor) + PAYLOAD_SIZE;
  GstMemory *mem, *tail;
  GstBuffer *buf;
  guint8 *data;

  data = g_malloc0 (size);
  data[0] = GST_RTP_VERSION << 6;
  memcpy (data + RTP_HEADER_LEN, descriptor, sizeof (descriptor));
  fill_payload (data + RTP_HEADER_LEN + sizeof (descriptor), PAYLOAD_SIZE);
  mem = gst_memory_new_wrapped (GST_MEMORY_FLAG_NO_SHARE, data, size, 0, size,
      data, g_free);
  buf = gst_buffer_new ();
  gst_buffer_append_memory (buf, gst_memory_ref (mem));

  /* the rest of the memory can't be shared, so it is copied */
  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
          ext1_data, sizeof (ext1_data)));
  gst_rtp_buffer_unmap (&rtp);

  fail_unless_equals_int (gst_buffer_n_memory (buf), 3);
  tail = gst_buffer_peek_memory (buf, 2);
  fail_unless (tail != mem);
  fail_unless (tail->parent == NULL);
  fail_unless_equals_int (tail->size, sizeof (descriptor) + PAYLOAD_SIZE);
  fail_unless_equals_int (gst_buffer_memcmp (buf, RTP_HEADER_LEN + 8,
          descriptor, sizeof (descriptor)), 0);
  check_buffer_payload (buf, RTP_HEADER_LEN + 8 + sizeof (descriptor),
      PAYLOAD_SIZE);

  gst_buffer_unref (buf);
  gst_memory_unref (mem);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_remove_extension_shares_payload)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf;
  GstMemory *mem;

  /* the header, the extension, the descriptor and the payload in one memory */
  buf = create_single_memory_rtp_packet (TRUE, PAYLOAD_SIZE, &mem);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  gst_rtp_buffer_remove_extension_data (&rtp);
  fail_if (gst_rtp_buffer_get_extension (&rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp),
      sizeof (descriptor) + PAYLOAD_SIZE);
  gst_rtp_buffer_unmap (&rtp);

  fail_unless_equals_int (gst_buffer_n_memory (buf), 2);
  fail_unless_equals_int (gst_buffer_peek_memory (buf, 0)->size,
      RTP_HEADER_LEN);
  check_share (gst_buffer_peek_memory (buf, 1), mem, RTP_HEADER_LEN + 8,
      sizeof (descriptor) + PAYLOAD_SIZE);
  fail_unless_equals_int (gst_buffer_memcmp (buf, RTP_HEADER_LEN, descriptor,
          sizeof (descriptor)), 0);
  check_buffer_payload (buf, RTP_HEADER_LEN + sizeof (descriptor),
      PAYLOAD_SIZE);

  gst_buffer_unref (buf);
  gst_memory_unref (mem);
}

GST_END_TEST;

static void
check_full_rtp_packet (GstRTPBuffer * rtp, GstMemory ** payloads,
    guint n_payloads, gsize desc_len, gsize extlen)
{
  GstBuffer *buf = rtp->buffer;
  guint i;

  fail_unless_equals_int (gst_buffer_n_memory (buf), 1 + n_payloads);
  for (i = 0; i < n_payloads; i++)
    fail_unless (gst_buffer_peek_memory (buf, 1 + i) == payloads[i]);
  fail_unless_equals_int (gst_rtp_buffer_get_header_len (rtp),
      RTP_HEADER_LEN + extlen);
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (rtp),
      desc_len + n_payloads * PAYLOAD_SIZE);
  fail_unless_equals_int (gst_buffer_memcmp (buf, RTP_HEADER_LEN + extlen,
          descriptor, desc_len), 0);
}

/* Adding memory to a buffer with the maximum number of memories merges all of
 * them, so the extension goes in the header memory instead */
GST_START_TEST (test_rtp_buffer_extension_full_buffer)
{
  gsize desc_len = __i__ ? sizeof (descriptor) : 0;
  guint n_payloads = gst_buffer_get_max_memory () - 1;
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstMemory **payloads, *mem = NULL;
  GstBuffer *buf, *holder;
  guint i;

  if (desc_len > 0)
    buf = create_single_memory_rtp_packet (FALSE, 0, &mem);
  else
    buf = create_rtp_packet (NULL, EXT_NONE, FALSE);

  payloads = g_new (GstMemory *, n_payloads);
  for (i = 0; i < n_payloads; i++) {
    payloads[i] = create_payload_memory (PAYLOAD_READONLY, &holder);
    gst_buffer_append_memory (buf, gst_memory_ref (payloads[i]));
  }

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
          ext1_data, sizeof (ext1_data)));
  check_full_rtp_packet (&rtp, payloads, n_payloads, desc_len, 8);
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 2,
          ext2_data, sizeof (ext2_data)));
  check_full_rtp_packet (&rtp, payloads, n_payloads, desc_len, 16);
  check_extension_element (&rtp, FALSE, 1, ext1_data, sizeof (ext1_data));
  check_extension_element (&rtp, FALSE, 2, ext2_data, sizeof (ext2_data));
  gst_rtp_buffer_remove_extension_data (&rtp);
  check_full_rtp_packet (&rtp, payloads, n_payloads, desc_len, 0);
  fail_if (gst_rtp_buffer_get_extension (&rtp));
  gst_rtp_buffer_unmap (&rtp);

  for (i = 0; i < n_payloads; i++) {
    check_payload_memory (payloads[i]);
    gst_memory_unref (payloads[i]);
  }
  g_free (payloads);
  gst_buffer_unref (buf);
  if (mem)
    gst_memory_unref (mem);
}

GST_END_TEST;

GST_START_TEST (test_rtp_buffer_extension_keeps_padding)
{
  GstRTPBuffer rtp = GST_RTP_BUFFER_INIT;
  GstBuffer *buf;
  GstMemory *mem;
  GstMapInfo map;
  guint8 pad_len;

  /* the header, the payload and 4 bytes of padding in one memory */
  buf = gst_rtp_buffer_new_allocate (PAYLOAD_SIZE, 4, 0);
  mem = gst_buffer_get_all_memory (buf);
  gst_buffer_remove_all_memory (buf);
  gst_buffer_append_memory (buf, gst_memory_ref (mem));
  fail_unless (gst_memory_map (mem, &map, GST_MAP_WRITE));
  fill_payload (map.data + RTP_HEADER_LEN, PAYLOAD_SIZE);
  gst_memory_unmap (mem, &map);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READWRITE, &rtp));
  fail_unless (gst_rtp_buffer_add_extension_onebyte_header (&rtp, 1,
          ext1_data, sizeof (ext1_data)));
  fail_unless (gst_rtp_buffer_get_padding (&rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp), PAYLOAD_SIZE);
  gst_rtp_buffer_unmap (&rtp);

  /* the payload and the padding are shared */
  fail_unless_equals_int (gst_buffer_n_memory (buf), 3);
  check_share (gst_buffer_peek_memory (buf, 2), mem, RTP_HEADER_LEN,
      PAYLOAD_SIZE + 4);
  fail_unless_equals_int (gst_buffer_extract (buf,
          gst_buffer_get_size (buf) - 1, &pad_len, 1), 1);
  fail_unless_equals_int (pad_len, 4);

  fail_unless (gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp));
  fail_unless (gst_rtp_buffer_get_padding (&rtp));
  fail_unless_equals_int (gst_rtp_buffer_get_payload_len (&rtp), PAYLOAD_SIZE);
  fail_unless (gst_memory_map (mem, &map, GST_MAP_READ));
  fail_unless (gst_rtp_buffer_get_payload (&rtp) == map.data + RTP_HEADER_LEN);
  fail_unless (payload_is_intact (map.data + RTP_HEADER_LEN, PAYLOAD_SIZE));
  gst_memory_unmap (mem, &map);
  gst_rtp_buffer_unmap (&rtp);

  gst_buffer_unref (buf);
  gst_memory_unref (mem);
}

GST_END_TEST;

static Suite *
rtp_suite (void)
{
  Suite *s = suite_create ("rtp support library");
  TCase *tc_chain = tcase_create ("general");

  suite_add_tcase (s, tc_chain);
  tcase_add_test (tc_chain, test_rtp_buffer);
  tcase_add_test (tc_chain, test_rtp_buffer_validate_corrupt);
  tcase_add_test (tc_chain, test_rtp_buffer_csrc_overflow);
  tcase_add_test (tc_chain, test_rtp_buffer_validate_padding);
  tcase_add_test (tc_chain, test_rtp_buffer_set_extension_data);
  //tcase_add_test (tc_chain, test_rtp_buffer_list_set_extension);
  tcase_add_test (tc_chain, test_rtp_seqnum_compare);

  tcase_add_test (tc_chain, test_rtcp_sdes_type);
  tcase_add_test (tc_chain, test_rtcp_buffer);
  tcase_add_test (tc_chain, test_rtcp_reduced_buffer);
  tcase_add_test (tc_chain, test_rtcp_validate_with_padding);
  tcase_add_test (tc_chain, test_rtcp_validate_with_padding_wrong_padlength);
  tcase_add_test (tc_chain,
      test_rtcp_validate_with_padding_excluded_from_length);
  tcase_add_test (tc_chain,
      test_rtcp_validate_with_padding_set_in_first_packet);
  tcase_add_test (tc_chain, test_rtcp_validate_reduced_without_padding);
  tcase_add_test (tc_chain, test_rtcp_validate_reduced_with_padding);
  tcase_add_test (tc_chain, test_rtcp_validate_reduced_with_invalid_padding);
  tcase_add_test (tc_chain,
      test_rtcp_validate_reduced_with_invalid_padding_and_length);
  tcase_add_test (tc_chain, test_rtcp_validate_and_parse_chrome_twcc);
  tcase_add_test (tc_chain, test_rtcp_validate_and_parse_padded_chrome_twcc);
  tcase_add_test (tc_chain, test_rtcp_fb_fci_length_bytes_limits);
  tcase_add_loop_test (tc_chain, test_rtcp_fb_fci_length_bytes_padding, 0,
      G_N_ELEMENTS (fb_fci_padding_cases));

  tcase_add_test (tc_chain, test_rtcp_buffer_profile_specific_extension);
  tcase_add_test (tc_chain, test_rtcp_buffer_app);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr_block_bounds);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr_rle);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr_prt);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr_rrt);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr_dlrr);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr_ssumm);
  tcase_add_test (tc_chain, test_rtcp_buffer_xr_voipmtrx);
  tcase_add_test (tc_chain, test_rtcp_utils);

  tcase_add_test (tc_chain, test_rtp_ntp64_extension);
  tcase_add_test (tc_chain, test_rtp_ntp56_extension);

  tcase_add_test (tc_chain, test_rtp_buffer_get_payload_bytes);
  tcase_add_test (tc_chain, test_rtp_buffer_get_extension_bytes);
  tcase_add_test (tc_chain, test_rtp_buffer_empty_payload);

  tcase_add_test (tc_chain,
      test_rtp_buffer_extension_onebyte_header_full_padding);

  //tcase_add_test (tc_chain, test_rtp_buffer_list);

  tcase_add_test (tc_chain, test_ext_timestamp_basic);
  tcase_add_test (tc_chain, test_ext_timestamp_wraparound);
  tcase_add_test (tc_chain, test_ext_timestamp_wraparound_disordered);
  tcase_add_test (tc_chain, test_ext_timestamp_wraparound_disordered_backwards);

  tcase_add_test (tc_chain, test_rtcp_compound_padding);
  tcase_add_test (tc_chain, test_rtp_buffer_extlen_wraparound);
  tcase_add_loop_test (tc_chain, test_rtp_buffer_map_csrc_in_first_memory, 0,
      G_N_ELEMENTS (csrc_layout_cases));
  tcase_add_test (tc_chain, test_rtp_buffer_remove_extension_data);
  tcase_add_test (tc_chain, test_rtp_buffer_set_extension_data_shrink_data);

  tcase_add_test (tc_chain, test_sdes_parsing_out_of_bounds);
  tcase_add_test (tc_chain, test_sdes_parsing_valid_single_item);
  tcase_add_test (tc_chain, test_sdes_parsing_valid_in_compound_packet);
  tcase_add_test (tc_chain, test_sdes_add_item_bounds_check_in_compound_packet);
  tcase_add_test (tc_chain, test_sdes_add_item_and_parse);
  tcase_add_test (tc_chain,
      test_sdes_parsing_valid_single_item_multiple_entries);
  tcase_add_test (tc_chain, test_sdes_parsing_valid_multiple_items);
  tcase_add_test (tc_chain,
      test_sdes_parsing_valid_multiple_items_multiple_entries);
  tcase_add_test (tc_chain, test_sdes_parsing_truncated_entry);
  tcase_add_test (tc_chain, test_sdes_parsing_truncated_entry_data);
  tcase_add_test (tc_chain, test_sdes_parsing_next_item_truncated);
  tcase_add_test (tc_chain, test_sdes_parsing_next_entry_truncated);
  tcase_add_test (tc_chain, test_rtp_buffer_roi_meta_as_ext_hdr);

  tcase_add_loop_test (tc_chain, test_rtp_buffer_extension_keeps_payload_memory,
      0, N_EXT_OPS * N_PAYLOAD_KINDS * N_EXT_LAYOUTS);
  tcase_add_test (tc_chain,
      test_rtp_buffer_extension_shares_payload_in_header_memory);
  tcase_add_test (tc_chain,
      test_rtp_buffer_extension_shares_descriptor_in_header_memory);
  tcase_add_test (tc_chain,
      test_rtp_buffer_extension_copies_no_share_header_memory);
  tcase_add_test (tc_chain, test_rtp_buffer_remove_extension_shares_payload);
  tcase_add_loop_test (tc_chain, test_rtp_buffer_extension_full_buffer, 0, 2);
  tcase_add_test (tc_chain, test_rtp_buffer_extension_keeps_padding);

  return s;
}

GST_CHECK_MAIN (rtp);
