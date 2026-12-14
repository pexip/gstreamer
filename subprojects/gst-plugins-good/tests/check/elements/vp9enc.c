/* GStreamer
 *
 * Copyright (c) 2016 Stian Selnes <stian@pexip.com>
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

#define GLIB_DISABLE_DEPRECATION_WARNINGS

#include <gst/check/gstharness.h>
#include <gst/check/gstcheck.h>
#include <gst/video/video.h>

#include "vpxenc_probe.h"

#define gst_caps_new_i420(w, h) gst_caps_new_i420_full (w, h, 30, 1, 1, 1)
static GstCaps *
gst_caps_new_i420_full (gint width, gint height, gint fps_n, gint fps_d,
    gint par_n, gint par_d)
{
  GstVideoInfo info;
  gst_video_info_init (&info);
  gst_video_info_set_format (&info, GST_VIDEO_FORMAT_I420, width, height);
  GST_VIDEO_INFO_FPS_N (&info) = fps_n;
  GST_VIDEO_INFO_FPS_D (&info) = fps_d;
  GST_VIDEO_INFO_PAR_N (&info) = par_n;
  GST_VIDEO_INFO_PAR_D (&info) = par_d;
  return gst_video_info_to_caps (&info);
}

GST_START_TEST (test_encode_lag_in_frames)
{
  GstHarness *h = gst_harness_new_parse ("vp9enc lag-in-frames=5 cpu-used=8 "
      "deadline=1");
  gint i;

  gst_harness_add_src_parse (h, "videotestsrc is-live=true pattern=black ! "
      "capsfilter caps=\"video/x-raw,format=I420,width=320,height=240,framerate=25/1\"",
      TRUE);

  /* Push 20 buffers into the encoder */
  fail_unless_equals_int (GST_FLOW_OK,
      gst_harness_src_crank_and_push_many (h, 20, 20));

  /* Only 5 buffers are allowed to be queued now */
  fail_unless (gst_harness_buffers_received (h) > 15);

  /* EOS will cause the remaining buffers to be drained */
  fail_unless (gst_harness_push_event (h, gst_event_new_eos ()));
  fail_unless_equals_int (gst_harness_buffers_received (h), 20);

  for (i = 0; i < 20; i++) {
    GstBuffer *buffer = gst_harness_pull (h);

    if (i == 0)
      fail_if (GST_BUFFER_FLAG_IS_SET (buffer, GST_BUFFER_FLAG_DELTA_UNIT));

    fail_unless_equals_uint64 (GST_BUFFER_TIMESTAMP (buffer),
        gst_util_uint64_scale (i, GST_SECOND, 25));
    fail_unless_equals_uint64 (GST_BUFFER_DURATION (buffer),
        gst_util_uint64_scale (1, GST_SECOND, 25));

    gst_buffer_unref (buffer);
  }

  gst_harness_teardown (h);
}

GST_END_TEST;


GST_START_TEST (test_autobitrate_changes_with_caps)
{
  gint bitrate = 0;
  GstHarness *h = gst_harness_new ("vp9enc");
  gst_harness_set_src_caps (h, gst_caps_new_i420_full (1280, 720, 30, 1, 1, 1));

  /* Default settings for 720p @ 30fps ~0.8Mbps */
  g_object_get (h->element, "target-bitrate", &bitrate, NULL);
  fail_unless_equals_int (bitrate, 799000);

  /* Change bits-per-pixel 0.036 to give us ~1Mbps */
  g_object_set (h->element, "bits-per-pixel", 0.037, NULL);
  g_object_get (h->element, "target-bitrate", &bitrate, NULL);
  fail_unless_equals_int (bitrate, 1022000);

  /* Halving the framerate should halve the auto bitrate */
  gst_harness_set_src_caps (h, gst_caps_new_i420_full (1280, 720, 15, 1, 1, 1));
  g_object_get (h->element, "target-bitrate", &bitrate, NULL);
  fail_unless_equals_int (bitrate, 511000);

  /* Halving the resolution should quarter the auto bitrate */
  gst_harness_set_src_caps (h, gst_caps_new_i420_full (640, 360, 15, 1, 1, 1));
  g_object_get (h->element, "target-bitrate", &bitrate, NULL);
  fail_unless_equals_int (bitrate, 127000);

  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (test_get_property_while_encoder_locked)
{
  vpxenc_check_property_read_while_encoder_locked ("vp9enc", "tile-columns");
}

GST_END_TEST;

/* Frames to encode. A round of the writer and one of the reader go by for
 * each. */
#define N_STRESS_ROUNDS 20
/* How long the writer waits after setting a property, in microseconds. A
 * setter that skips props_lock races with the reader for that long. */
#define STRESS_WRITE_PAUSE 250

static void
set_array_property (GstElement * element, const gchar * name, GType type,
    const gint * values, guint n_values)
{
  GValueArray *va = g_value_array_new (n_values);
  guint i;

  for (i = 0; i < n_values; i++) {
    GValue v = G_VALUE_INIT;

    g_value_init (&v, type);
    if (type == G_TYPE_BOOLEAN)
      g_value_set_boolean (&v, values[i]);
    else
      g_value_set_int (&v, values[i]);
    g_value_array_append (va, &v);
    g_value_unset (&v);
  }

  g_object_set (element, name, va, NULL);
  g_value_array_free (va);
}

/* Gives the properties that the setters keep on the heap a value */
static void
set_heap_properties (GstElement * element)
{
  const gint bitrates[] = { 100000, 200000, 300000 };
  const gint decimators[] = { 4, 2, 1 };
  const gint layer_ids[] = { 0, 2, 1, 2 };
  const gint layer_flags[] = { 0, 0, 0 };
  const gint layer_sync_flags[] = { FALSE, TRUE, TRUE };

  set_array_property (element, "temporal-scalability-target-bitrate",
      G_TYPE_INT, bitrates, G_N_ELEMENTS (bitrates));
  set_array_property (element, "temporal-scalability-rate-decimator",
      G_TYPE_INT, decimators, G_N_ELEMENTS (decimators));
  set_array_property (element, "temporal-scalability-layer-id",
      G_TYPE_INT, layer_ids, G_N_ELEMENTS (layer_ids));
  set_array_property (element, "temporal-scalability-layer-flags",
      G_TYPE_INT, layer_flags, G_N_ELEMENTS (layer_flags));
  set_array_property (element, "temporal-scalability-layer-sync-flags",
      G_TYPE_BOOLEAN, layer_sync_flags, G_N_ELEMENTS (layer_sync_flags));
  g_object_set (element, "multipass-cache-file", "vp9enc-test.cache", NULL);
}

typedef struct
{
  gchar *name;
  GParamSpec *pspec;
  /* What the property holds when the test starts */
  GValue value;
} StressProp;

typedef struct
{
  GstElement *element;
  GArray *props;
  GValue auto_bitrate;

  gint writes;
  gint reads;
  gint mismatches;
} PropsStress;

/* Adds the properties that @type declares. They are reached by a name with
 * the type in front, as vp9enc hides tile-columns and tile-rows of its base
 * class by name. */
static void
props_stress_add_properties (PropsStress * s, GType type)
{
  GObjectClass *klass = g_type_class_ref (type);
  GParamSpec **all;
  guint n_all, i;

  all = g_object_class_list_properties (klass, &n_all);
  for (i = 0; i < n_all; i++) {
    StressProp p = { 0, };

    if (all[i]->owner_type != type || !(all[i]->flags & G_PARAM_READABLE))
      continue;

    p.name = g_strdup_printf ("%s::%s", g_type_name (type), all[i]->name);
    p.pspec = all[i];
    g_value_init (&p.value, all[i]->value_type);
    g_object_get_property (G_OBJECT (s->element), p.name, &p.value);
    g_array_append_val (s->props, p);
  }
  g_free (all);
  g_type_class_unref (klass);
}

static void
props_stress_init (PropsStress * s, GstElement * element)
{
  s->element = element;
  s->props = g_array_new (FALSE, TRUE, sizeof (StressProp));
  props_stress_add_properties (s, g_type_parent (G_OBJECT_TYPE (element)));
  props_stress_add_properties (s, G_OBJECT_TYPE (element));

  g_value_init (&s->auto_bitrate, G_TYPE_INT);
  g_value_set_int (&s->auto_bitrate, 0);
}

static void
props_stress_clear (PropsStress * s)
{
  guint i;

  for (i = 0; i < s->props->len; i++) {
    StressProp *p = &g_array_index (s->props, StressProp, i);

    g_free (p->name);
    g_value_unset (&p->value);
  }
  g_array_free (s->props, TRUE);
  g_value_unset (&s->auto_bitrate);
}

static void
props_stress_write (G_GNUC_UNUSED gpointer thread, gpointer data)
{
  PropsStress *s = data;
  guint i;

  for (i = 0; i < s->props->len; i++) {
    StressProp *p = &g_array_index (s->props, StressProp, i);

    if (!(p->pspec->flags & G_PARAM_WRITABLE))
      continue;

    g_object_set_property (G_OBJECT (s->element), p->name, &p->value);
    g_usleep (STRESS_WRITE_PAUSE);
  }

  /* A bitrate of 0 is the automatic one, derived from the caps and
   * bits-per-pixel by set_auto_bitrate(), and it comes out as the bitrate the
   * encoder has already. It goes last: while it is on, setting bits-per-pixel
   * calls set_auto_bitrate() right after storing it, which leaves the reader
   * no time to race with the store. */
  g_object_set_property (G_OBJECT (s->element), "target-bitrate",
      &s->auto_bitrate);
  g_usleep (STRESS_WRITE_PAUSE);
  g_atomic_int_inc (&s->writes);
}

static void
props_stress_read (G_GNUC_UNUSED gpointer thread, gpointer data)
{
  PropsStress *s = data;
  guint i;

  for (i = 0; i < s->props->len; i++) {
    StressProp *p = &g_array_index (s->props, StressProp, i);
    GValue value = G_VALUE_INIT;

    g_value_init (&value, p->pspec->value_type);
    g_object_get_property (G_OBJECT (s->element), p->name, &value);
    /* The writer only stores what the property holds, so an array whose
     * count and elements are out of step shows up as a different value */
    if (g_param_values_cmp (p->pspec, &value, &p->value) != 0)
      g_atomic_int_inc (&s->mismatches);
    g_value_unset (&value);
  }
  g_atomic_int_inc (&s->reads);
}

/* One thread writes every property of the encoder back to its current value
 * while another reads them all, and frames are encoded. The writer takes the
 * encoder lock like any setter, so what the reader sees is only consistent if
 * the setters also take props_lock, and ThreadSanitizer flags a setter that
 * does not. A frame goes in for each round of the writer. */
GST_START_TEST (test_set_get_all_properties_while_encoding)
{
  GstHarness *h = gst_harness_new ("vp9enc");
  GstCheckLogFilter *filter;
  GstHarnessThread *writer, *reader;
  PropsStress s = { 0, };
  gsize size = 320 * 240 * 3 / 2;
  gint i;

  g_object_set (h->element, "target-bitrate", 0, "cpu-used", 8, "deadline",
      G_GINT64_CONSTANT (1), NULL);
  set_heap_properties (h->element);
  gst_harness_set_src_caps (h, gst_caps_new_i420 (320, 240));
  gst_harness_set_drop_buffers (h, TRUE);
  props_stress_init (&s, h->element);

  /* Setting arnr-type warns that the property does nothing */
  filter = gst_check_add_log_filter (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
      g_regex_new ("arnr-type is a no-op", 0, 0, NULL), NULL, NULL, NULL);

  writer = gst_harness_stress_custom_start (h, NULL, props_stress_write, &s, 0);
  reader = gst_harness_stress_custom_start (h, NULL, props_stress_read, &s, 0);

  for (i = 0; i < N_STRESS_ROUNDS; i++) {
    GstBuffer *buf = gst_harness_create_buffer (h, size);

    gst_buffer_memset (buf, 0, 0x80, size);
    GST_BUFFER_PTS (buf) = gst_util_uint64_scale (i, GST_SECOND, 30);
    GST_BUFFER_DURATION (buf) = gst_util_uint64_scale (1, GST_SECOND, 30);
    fail_unless_equals_int (GST_FLOW_OK, gst_harness_push (h, buf));

    while (g_atomic_int_get (&s.writes) <= i
        || g_atomic_int_get (&s.reads) <= i)
      g_usleep (G_TIME_SPAN_MILLISECOND);
  }

  gst_harness_stress_thread_stop (writer);
  gst_harness_stress_thread_stop (reader);
  gst_check_remove_log_filter (filter);

  fail_unless_equals_int (0, g_atomic_int_get (&s.mismatches));

  props_stress_clear (&s);
  gst_harness_teardown (h);
}

GST_END_TEST;

static Suite *
vp9enc_suite (void)
{
  Suite *s = suite_create ("vp9enc");
  TCase *tc_chain = tcase_create ("general");

  suite_add_tcase (s, tc_chain);

  tcase_add_test (tc_chain, test_encode_lag_in_frames);
  tcase_add_test (tc_chain, test_autobitrate_changes_with_caps);
  tcase_add_test (tc_chain, test_get_property_while_encoder_locked);
  tcase_add_test (tc_chain, test_set_get_all_properties_while_encoding);

  return s;
}

GST_CHECK_MAIN (vp9enc);
