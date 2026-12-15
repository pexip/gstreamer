#include <gst/check/gstharness.h>
#include <gst/check/gstcheck.h>

GST_START_TEST (netsim_stress)
{
  GstHarness *h = gst_harness_new ("netsim");
  GstCaps *caps = gst_caps_from_string ("mycaps");
  GstBuffer *buf = gst_harness_create_buffer (h, 100);
  GstHarnessThread *state, *push;
  GstSegment segment;

  gst_check_add_log_filter ("GStreamer", G_LOG_LEVEL_WARNING,
      g_regex_new ("Got data flow before (stream-start|segment) event",
          (GRegexCompileFlags) 0, (GRegexMatchFlags) 0, NULL),
      NULL, NULL, NULL);
  gst_check_add_log_filter ("GStreamer", G_LOG_LEVEL_WARNING,
      g_regex_new ("Sticky event misordering",
          (GRegexCompileFlags) 0, (GRegexMatchFlags) 0, NULL),
      NULL, NULL, NULL);

  gst_segment_init (&segment, GST_FORMAT_TIME);
  state = gst_harness_stress_statechange_start (h);
  push = gst_harness_stress_push_buffer_start (h, caps, &segment, buf);

  g_usleep (G_USEC_PER_SEC * 1);

  gst_harness_stress_thread_stop (state);
  gst_harness_stress_thread_stop (push);

  gst_caps_unref (caps);
  gst_buffer_unref (buf);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (netsim_stress_delayed)
{
  GstHarness *h = gst_harness_new_parse ("netsim delay-probability=0.5");
  GstCaps *caps = gst_caps_from_string ("mycaps");
  GstBuffer *buf;
  GstHarnessThread *state, *push;
  GstSegment segment;

  gst_check_add_log_filter ("GStreamer", G_LOG_LEVEL_WARNING,
      g_regex_new ("Got data flow before (stream-start|segment) event",
          (GRegexCompileFlags) 0, (GRegexMatchFlags) 0, NULL),
      NULL, NULL, NULL);
  gst_check_add_log_filter ("GStreamer", G_LOG_LEVEL_WARNING,
      g_regex_new ("Sticky event misordering",
          (GRegexCompileFlags) 0, (GRegexMatchFlags) 0, NULL),
      NULL, NULL, NULL);

  gst_harness_set_src_caps (h, gst_caps_ref (caps));
  buf = gst_harness_create_buffer (h, 100);
  gst_segment_init (&segment, GST_FORMAT_TIME);
  state = gst_harness_stress_statechange_start (h);
  push = gst_harness_stress_push_buffer_start (h, caps, &segment, buf);

  g_usleep (G_USEC_PER_SEC * 1);

  gst_harness_stress_thread_stop (state);
  gst_harness_stress_thread_stop (push);

  gst_caps_unref (caps);
  gst_buffer_unref (buf);
  gst_harness_teardown (h);
}

GST_END_TEST;

GST_START_TEST (netsim_max_buffer_size)
{
  GstHarness *h = gst_harness_new_parse ("netsim max-buffer-size=1000");
  GstCaps *caps = gst_caps_from_string ("mycaps");
  gst_harness_use_systemclock (h);
  gst_harness_set_src_caps (h, gst_caps_ref (caps));
  /* Push a buffer larger than the max buffer size */
  for (int i = 0; i < 100; i++) {
    gst_harness_push (h, gst_harness_create_buffer (h, 1001));
  }

  g_usleep (G_USEC_PER_SEC / 100);

  guint count = gst_harness_buffers_received (h);
  GST_INFO ("Buffers passed through netsim: %u", count);
  g_assert_cmpuint (count, ==, 0);

  for (int i = 0; i < 100; i++) {
    /* Push a buffer smaller than the max buffer size */
    gst_harness_push (h, gst_harness_create_buffer (h, 999));
  }
  g_usleep (G_USEC_PER_SEC / 100);

  count = gst_harness_buffers_in_queue (h);
  GST_INFO ("Buffers passed through netsim: %u", count);
  g_assert_cmpuint (count, ==, 100);

  gst_caps_unref (caps);
  gst_harness_teardown (h);
}

GST_END_TEST;

typedef struct
{
  GstElement *netsim;
  gint running;
} PropertyChangerCtx;

static gpointer
netsim_property_changer (gpointer data)
{
  PropertyChangerCtx *ctx = data;
  guint i = 0;

  while (g_atomic_int_get (&ctx->running)) {
    gint kbps = (i % 3 == 0) ? -1 : (gint) (100 * (1 + i % 10));
    gint bucket = (i % 4 == 0) ? -1 : (gint) (1 + i % 20);

    g_object_set (ctx->netsim,
        "max-kbps", kbps,
        "max-bucket-size", bucket,
        "max-queue-delay", (gint) (i % 50),
        "queue-size", (i % 5 == 0) ? -1 : (gint) (10 + i % 100),
        "max-delay", (gint) (1 + i % 5),
        "drop-probability", (gfloat) (i % 10) / 100.0f,
        "duplicate-probability", (gfloat) (i % 7) / 100.0f,
        "drop-packets", (guint) (i % 3), NULL);
    i++;
    g_usleep (100);
  }

  return NULL;
}

GST_START_TEST (netsim_change_properties_while_streaming)
{
  GstHarness *h = gst_harness_new_parse ("netsim min-delay=0 max-delay=1 "
      "delay-probability=0.5 max-kbps=1000 max-bucket-size=10");
  GstCaps *caps = gst_caps_from_string ("mycaps");
  GstBuffer *buf;
  GstHarnessThread *push;
  GstSegment segment;
  PropertyChangerCtx ctx;
  GThread *changer;

  gst_harness_use_systemclock (h);
  gst_harness_set_src_caps (h, gst_caps_ref (caps));
  buf = gst_harness_create_buffer (h, 100);
  gst_segment_init (&segment, GST_FORMAT_TIME);

  ctx.netsim = gst_harness_find_element (h, "netsim");
  ctx.running = 1;
  changer = g_thread_new ("netsim-props", netsim_property_changer, &ctx);
  push = gst_harness_stress_push_buffer_start_full (h, caps, &segment, buf,
      100);

  g_usleep (G_USEC_PER_SEC / 2);

  gst_harness_stress_thread_stop (push);
  g_atomic_int_set (&ctx.running, 0);
  g_thread_join (changer);
  gst_object_unref (ctx.netsim);

  fail_unless (gst_harness_buffers_received (h) > 0);

  gst_caps_unref (caps);
  gst_buffer_unref (buf);
  gst_harness_teardown (h);
}

GST_END_TEST;

/* A throttle holds back every buffer until it ends and then lets them go in a
 * burst, in the order they came in, also with allow-reordering (the default).
 * The buffers arrive at different points of a millisecond, which is what
 * scrambled them when the throttle delay was rounded to milliseconds. */
GST_START_TEST (netsim_throttle_keeps_order)
{
  GstHarness *h = gst_harness_new_parse ("netsim throttle-frequency=1 "
      "throttle-delay=500");
  const guint num_held = 20;
  GstBuffer *buf;

  gst_harness_set_src_caps_str (h, "mycaps");

  /* The first buffer starts the clock of the throttle: it holds back what
   * arrives from 500 ms to 1 s. This one goes through at once. */
  buf = gst_harness_create_buffer (h, 100);
  GST_BUFFER_OFFSET (buf) = 0;
  fail_unless_equals_int (GST_FLOW_OK, gst_harness_push (h, buf));
  fail_unless (gst_harness_crank_single_clock_wait (h));
  buf = gst_harness_pull (h);
  fail_unless_equals_uint64 (0, GST_BUFFER_OFFSET (buf));
  gst_buffer_unref (buf);

  for (guint i = 1; i <= num_held; i++) {
    /* 10 ms apart, each at another point of its millisecond */
    GstClockTime t = 500 * GST_MSECOND + i * 10 * GST_MSECOND +
        ((i * 37) % 100) * 10 * GST_USECOND;
    gst_harness_set_time (h, t);
    buf = gst_harness_create_buffer (h, 100);
    GST_BUFFER_OFFSET (buf) = i;
    fail_unless_equals_int (GST_FLOW_OK, gst_harness_push (h, buf));
  }
  fail_unless_equals_int (0, gst_harness_buffers_in_queue (h));

  /* netsim waits on the clock for each buffer it sends */
  for (guint i = 1; i <= num_held; i++)
    fail_unless (gst_harness_crank_single_clock_wait (h));
  /* and sends them all when the throttle ends */
  fail_unless_equals_uint64 (GST_SECOND,
      gst_clock_get_time (GST_ELEMENT_CLOCK (h->element)));

  for (guint i = 1; i <= num_held; i++) {
    buf = gst_harness_pull (h);
    fail_unless_equals_uint64 (i, GST_BUFFER_OFFSET (buf));
    gst_buffer_unref (buf);
  }

  gst_harness_teardown (h);
}

GST_END_TEST;

/* Push two buffers 1 ms apart, the first delayed by @first_delay_ms and the
 * second by 10 ms, and check which one netsim sends first. The sending
 * thread is already waiting for the first buffer when the second arrives. */
static void
check_order_of_two_delayed_buffers (gboolean allow_reordering,
    gint first_delay_ms, guint64 expected_first)
{
  GstHarness *h = gst_harness_new ("netsim");
  GstBuffer *buf;

  g_object_set (h->element, "delay-probability", 1.0,
      "allow-reordering", allow_reordering,
      "min-delay", first_delay_ms, "max-delay", first_delay_ms, NULL);
  gst_harness_set_src_caps_str (h, "mycaps");

  buf = gst_harness_create_buffer (h, 100);
  GST_BUFFER_OFFSET (buf) = 0;
  fail_unless_equals_int (GST_FLOW_OK, gst_harness_push (h, buf));
  fail_unless (gst_harness_wait_for_clock_id_waits (h, 1, 60));

  g_object_set (h->element, "min-delay", 10, "max-delay", 10, NULL);
  gst_harness_set_time (h, GST_MSECOND);
  buf = gst_harness_create_buffer (h, 100);
  GST_BUFFER_OFFSET (buf) = 1;
  fail_unless_equals_int (GST_FLOW_OK, gst_harness_push (h, buf));

  /* netsim waits on the clock for each buffer it sends */
  fail_unless (gst_harness_crank_single_clock_wait (h));
  fail_unless (gst_harness_crank_single_clock_wait (h));

  buf = gst_harness_pull (h);
  fail_unless_equals_uint64 (expected_first, GST_BUFFER_OFFSET (buf));
  gst_buffer_unref (buf);
  buf = gst_harness_pull (h);
  fail_unless_equals_uint64 (1 - expected_first, GST_BUFFER_OFFSET (buf));
  gst_buffer_unref (buf);

  gst_harness_teardown (h);
}

/* With allow-reordering (the default) a buffer that is due earlier is sent
 * earlier, also when it arrived later. Without it, buffers keep their order
 * and a buffer due earlier waits for the ones before it. */
GST_START_TEST (netsim_reorders_by_due_time)
{
  check_order_of_two_delayed_buffers (TRUE, 100, 1);
  check_order_of_two_delayed_buffers (FALSE, 100, 0);

  /* Due times more than 2^31 ns (about 2.1 s) apart: their difference
   * does not fit in the gint the queue is sorted by */
  check_order_of_two_delayed_buffers (TRUE, 3000, 1);
  check_order_of_two_delayed_buffers (FALSE, 3000, 0);
}

GST_END_TEST;

/* Buffers due at the same time leave in the order they came in, also with
 * allow-reordering: reordering comes from different delays only. */
GST_START_TEST (netsim_keeps_order_of_buffers_due_together)
{
  GstHarness *h = gst_harness_new ("netsim");
  const guint num_bufs = 5;
  GstBuffer *buf;

  g_object_set (h->element, "delay-probability", 1.0,
      "min-delay", 10, "max-delay", 10, NULL);
  gst_harness_set_src_caps_str (h, "mycaps");

  for (guint i = 0; i < num_bufs; i++) {
    buf = gst_harness_create_buffer (h, 100);
    GST_BUFFER_OFFSET (buf) = i;
    fail_unless_equals_int (GST_FLOW_OK, gst_harness_push (h, buf));
  }

  for (guint i = 0; i < num_bufs; i++)
    fail_unless (gst_harness_crank_single_clock_wait (h));
  fail_unless_equals_uint64 (10 * GST_MSECOND,
      gst_clock_get_time (GST_ELEMENT_CLOCK (h->element)));

  for (guint i = 0; i < num_bufs; i++) {
    buf = gst_harness_pull (h);
    fail_unless_equals_uint64 (i, GST_BUFFER_OFFSET (buf));
    gst_buffer_unref (buf);
  }

  gst_harness_teardown (h);
}

GST_END_TEST;

static Suite *
netsim_suite (void)
{
  Suite *s = suite_create ("netsim");
  TCase *tc_chain;

  suite_add_tcase (s, (tc_chain = tcase_create ("general")));
  tcase_add_test (tc_chain, netsim_stress);
  tcase_add_test (tc_chain, netsim_stress_delayed);
  tcase_add_test (tc_chain, netsim_max_buffer_size);
  tcase_add_test (tc_chain, netsim_change_properties_while_streaming);
  tcase_add_test (tc_chain, netsim_throttle_keeps_order);
  tcase_add_test (tc_chain, netsim_reorders_by_due_time);
  tcase_add_test (tc_chain, netsim_keeps_order_of_buffers_due_together);

  return s;
}

GST_CHECK_MAIN (netsim)
