/* GStreamer
 *
 * Unit tests for the dispatch of GstTracer hooks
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

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <gst/check/gstcheck.h>
#include <gst/gsttracer.h>

/* Hooks stay registered for the life of the process, so the tests only look
 * at the tracers they create, and hooks of earlier tests may still be called
 * while a test runs when the tests share a process (CK_FORK=no). */

typedef struct
{
  GstTracer parent;

  gint calls;                   /* atomic */
  /* below: only used by record(), under record_lock */
  gint valid_ts;                /* calls that got a valid timestamp */
  GstClockTime first_ts, last_ts;
  gint first_seq, last_seq;     /* rank of the calls among those of all tracers */
} GstTestTracer;

typedef struct
{
  GstTracerClass parent_class;
} GstTestTracerClass;

GType gst_test_tracer_get_type (void);

G_DEFINE_TYPE (GstTestTracer, gst_test_tracer, GST_TYPE_TRACER);

static void
gst_test_tracer_class_init (GstTestTracerClass * klass)
{
}

static void
gst_test_tracer_init (GstTestTracer * self)
{
}

#define GST_TEST_TRACER(obj) ((GstTestTracer *) (obj))

static GMutex record_lock;
static gint seq;

static GstTestTracer *
test_tracer_new (void)
{
  /* the tracing subsystem refs the tracers it has hooks of for good, ours is
   * only for looking at the results */
  return gst_object_ref_sink (g_object_new (gst_test_tracer_get_type (), NULL));
}

static void
test_tracer_reset (GstTestTracer * tracer)
{
  g_mutex_lock (&record_lock);
  g_atomic_int_set (&tracer->calls, 0);
  tracer->valid_ts = 0;
  tracer->first_ts = tracer->last_ts = GST_CLOCK_TIME_NONE;
  tracer->first_seq = tracer->last_seq = 0;
  g_mutex_unlock (&record_lock);
}

static void
record (GObject * self, GstClockTime ts)
{
  GstTestTracer *tracer = GST_TEST_TRACER (self);

  g_mutex_lock (&record_lock);
  seq++;
  if (g_atomic_int_add (&tracer->calls, 1) == 0) {
    tracer->first_seq = seq;
    tracer->first_ts = ts;
  }
  tracer->last_seq = seq;
  tracer->last_ts = ts;
  if (GST_CLOCK_TIME_IS_VALID (ts))
    tracer->valid_ts++;
  g_mutex_unlock (&record_lock);
}

/* pad-push-pre and pad-chain-pre */
static void
buffer_cb (GObject * self, GstClockTime ts, GstPad * pad, GstBuffer * buffer)
{
  record (self, ts);
}

/* pad-push-post and pad-chain-post */
static void
result_cb (GObject * self, GstClockTime ts, GstPad * pad, GstFlowReturn res)
{
  record (self, ts);
}

static void
buffer_list_cb (GObject * self, GstClockTime ts, GstPad * pad,
    GstBufferList * list)
{
  record (self, ts);
}

/* Registered for all hooks, it only looks at the arguments they have in
 * common, like the tracers that do this */
static void
any_hook_cb (GObject * self, GstClockTime ts)
{
  record (self, ts);
}

typedef struct
{
  GstPad *src, *sink;
} Pads;

static GstFlowReturn
chain_func (GstPad * pad, GstObject * parent, GstBuffer * buffer)
{
  gst_buffer_unref (buffer);
  return GST_FLOW_OK;
}

static gboolean
event_func (GstPad * pad, GstObject * parent, GstEvent * event)
{
  gst_event_unref (event);
  return TRUE;
}

/* a linked and active pair of pads without parents */
static void
pads_setup (Pads * pads)
{
  GstSegment segment;

  pads->src = gst_pad_new ("src", GST_PAD_SRC);
  pads->sink = gst_pad_new ("sink", GST_PAD_SINK);
  gst_pad_set_chain_function (pads->sink, chain_func);
  gst_pad_set_event_function (pads->sink, event_func);

  fail_unless (gst_pad_set_active (pads->src, TRUE));
  fail_unless (gst_pad_set_active (pads->sink, TRUE));
  fail_unless_equals_int (gst_pad_link (pads->src, pads->sink),
      GST_PAD_LINK_OK);

  gst_segment_init (&segment, GST_FORMAT_TIME);
  fail_unless (gst_pad_push_event (pads->src,
          gst_event_new_stream_start ("test")));
  fail_unless (gst_pad_push_event (pads->src,
          gst_event_new_segment (&segment)));
}

static void
pads_teardown (Pads * pads)
{
  gst_object_unref (pads->src);
  gst_object_unref (pads->sink);
}

/* One push dispatches pad-push-pre, pad-chain-pre, pad-chain-post and
 * pad-push-post, in this order */
static void
push_buffer (Pads * pads, GstBuffer * buffer)
{
  fail_unless_equals_int (gst_pad_push (pads->src, buffer), GST_FLOW_OK);
}

GST_START_TEST (test_default_hook_gets_timestamp)
{
  Pads pads;
  GstTestTracer *plain, *flagged;
  GstClockTime ts1, ts2;
  GList *tracers;

  plain = test_tracer_new ();
  flagged = test_tracer_new ();
  gst_tracing_register_hook (GST_TRACER (plain), "pad-push-pre",
      G_CALLBACK (buffer_cb));
  gst_tracing_register_hook_full (GST_TRACER (flagged), "pad-push-pre",
      G_CALLBACK (buffer_cb), GST_TRACER_HOOK_FLAG_NONE);
  pads_setup (&pads);

  push_buffer (&pads, gst_buffer_new ());
  ts1 = plain->last_ts;
  g_usleep (5000);
  push_buffer (&pads, gst_buffer_new ());
  ts2 = plain->last_ts;

  fail_unless_equals_int (plain->calls, 2);
  fail_unless_equals_int (plain->valid_ts, 2);
  fail_unless (GST_CLOCK_TIME_IS_VALID (ts1));
  fail_unless (ts2 >= ts1 + 4 * GST_MSECOND);

  /* no flag is the same as no flags */
  fail_unless_equals_int (flagged->calls, 2);
  fail_unless_equals_int (flagged->valid_ts, 2);
  fail_unless_equals_uint64 (flagged->last_ts, ts2);

  tracers = gst_tracing_get_active_tracers ();
  fail_unless (g_list_find (tracers, plain));
  fail_unless (g_list_find (tracers, flagged));
  g_list_free_full (tracers, gst_object_unref);

  pads_teardown (&pads);
  gst_object_unref (plain);
  gst_object_unref (flagged);
}

GST_END_TEST;

GST_START_TEST (test_no_timestamp_hook_gets_none)
{
  Pads pads;
  GstTestTracer *tracer;
  GList *tracers;

  tracer = test_tracer_new ();
  gst_tracing_register_hook_full (GST_TRACER (tracer), "pad-push-pre",
      G_CALLBACK (buffer_cb), GST_TRACER_HOOK_FLAG_NO_TIMESTAMP);
  pads_setup (&pads);

  push_buffer (&pads, gst_buffer_new ());
  push_buffer (&pads, gst_buffer_new ());

  fail_unless_equals_int (tracer->calls, 2);
  fail_unless_equals_int (tracer->valid_ts, 0);
  fail_unless_equals_uint64 (tracer->last_ts, GST_CLOCK_TIME_NONE);

  /* it is a tracer like any other */
  tracers = gst_tracing_get_active_tracers ();
  fail_unless (g_list_find (tracers, tracer));
  g_list_free_full (tracers, gst_object_unref);

  pads_teardown (&pads);
  gst_object_unref (tracer);
}

GST_END_TEST;

/* The hooks of one hook point share the timestamp of the dispatch, the ones
 * that opted out get none */
GST_START_TEST (test_mixed_hooks_in_one_dispatch)
{
  Pads pads;
  GstTestTracer *a, *b, *c;

  a = test_tracer_new ();
  b = test_tracer_new ();
  c = test_tracer_new ();
  gst_tracing_register_hook (GST_TRACER (a), "pad-push-pre",
      G_CALLBACK (buffer_cb));
  gst_tracing_register_hook_full (GST_TRACER (b), "pad-push-pre",
      G_CALLBACK (buffer_cb), GST_TRACER_HOOK_FLAG_NO_TIMESTAMP);
  gst_tracing_register_hook (GST_TRACER (c), "pad-push-pre",
      G_CALLBACK (buffer_cb));
  pads_setup (&pads);

  push_buffer (&pads, gst_buffer_new ());

  fail_unless_equals_int (a->calls, 1);
  fail_unless_equals_int (b->calls, 1);
  fail_unless_equals_int (c->calls, 1);
  fail_unless_equals_int (a->valid_ts, 1);
  fail_unless_equals_int (b->valid_ts, 0);
  fail_unless_equals_int (c->valid_ts, 1);
  fail_unless_equals_uint64 (b->last_ts, GST_CLOCK_TIME_NONE);
  fail_unless_equals_uint64 (a->last_ts, c->last_ts);

  pads_teardown (&pads);
  gst_object_unref (a);
  gst_object_unref (b);
  gst_object_unref (c);
}

GST_END_TEST;

/* Every hook point calls the hooks of its own, and only those */
GST_START_TEST (test_hooks_of_other_hook_points_are_not_called)
{
  Pads pads;
  GstTestTracer *push_pre, *chain_pre, *chain_post, *push_post;
  GstTestTracer *push_list_pre, *pull_range_pre;

  push_pre = test_tracer_new ();
  chain_pre = test_tracer_new ();
  chain_post = test_tracer_new ();
  push_post = test_tracer_new ();
  push_list_pre = test_tracer_new ();
  pull_range_pre = test_tracer_new ();
  gst_tracing_register_hook (GST_TRACER (push_pre), "pad-push-pre",
      G_CALLBACK (buffer_cb));
  gst_tracing_register_hook (GST_TRACER (chain_pre), "pad-chain-pre",
      G_CALLBACK (buffer_cb));
  gst_tracing_register_hook (GST_TRACER (chain_post), "pad-chain-post",
      G_CALLBACK (result_cb));
  gst_tracing_register_hook (GST_TRACER (push_post), "pad-push-post",
      G_CALLBACK (result_cb));
  gst_tracing_register_hook (GST_TRACER (push_list_pre), "pad-push-list-pre",
      G_CALLBACK (buffer_list_cb));
  gst_tracing_register_hook (GST_TRACER (pull_range_pre), "pad-pull-range-pre",
      G_CALLBACK (any_hook_cb));
  pads_setup (&pads);

  push_buffer (&pads, gst_buffer_new ());

  fail_unless_equals_int (push_pre->calls, 1);
  fail_unless_equals_int (chain_pre->calls, 1);
  fail_unless_equals_int (chain_post->calls, 1);
  fail_unless_equals_int (push_post->calls, 1);
  fail_unless_equals_int (push_list_pre->calls, 0);
  fail_unless_equals_int (pull_range_pre->calls, 0);
  fail_unless (push_pre->first_seq < chain_pre->first_seq);
  fail_unless (chain_pre->first_seq < chain_post->first_seq);
  fail_unless (chain_post->first_seq < push_post->first_seq);

  pads_teardown (&pads);
  gst_object_unref (push_pre);
  gst_object_unref (chain_pre);
  gst_object_unref (chain_post);
  gst_object_unref (push_post);
  gst_object_unref (push_list_pre);
  gst_object_unref (pull_range_pre);
}

GST_END_TEST;

/* The hooks of the hook point come first, the newest one first, then the hooks
 * registered for all hook points, the newest one first */
GST_START_TEST (test_specific_hooks_before_wildcard_hooks)
{
  Pads pads;
  GstBuffer *buffer;
  GstTestTracer *s1, *s2, *w1, *w2;

  s1 = test_tracer_new ();
  s2 = test_tracer_new ();
  w1 = test_tracer_new ();
  w2 = test_tracer_new ();
  gst_tracing_register_hook (GST_TRACER (s1), "pad-push-pre",
      G_CALLBACK (buffer_cb));
  gst_tracing_register_hook_full (GST_TRACER (w1), NULL,
      G_CALLBACK (any_hook_cb), GST_TRACER_HOOK_FLAG_NO_TIMESTAMP);
  gst_tracing_register_hook_full (GST_TRACER (s2), "pad-push-pre",
      G_CALLBACK (buffer_cb), GST_TRACER_HOOK_FLAG_NO_TIMESTAMP);
  gst_tracing_register_hook (GST_TRACER (w2), NULL, G_CALLBACK (any_hook_cb));
  pads_setup (&pads);
  buffer = gst_buffer_new ();

  /* the wildcard hooks have been called for all that happened above */
  test_tracer_reset (s1);
  test_tracer_reset (s2);
  test_tracer_reset (w1);
  test_tracer_reset (w2);
  push_buffer (&pads, buffer);

  fail_unless_equals_int (s1->calls, 1);
  fail_unless_equals_int (s2->calls, 1);
  fail_unless (s2->first_seq < s1->first_seq);
  fail_unless (s1->first_seq < w2->first_seq);
  fail_unless (w2->first_seq < w1->first_seq);

  /* the wildcard hooks are called for the other hook points of the push too */
  fail_unless (w1->calls >= 4);
  fail_unless (w2->calls >= 4);

  /* the timestamp is the one of the dispatch, or none for the hooks that do
   * not want it */
  fail_unless (GST_CLOCK_TIME_IS_VALID (s1->first_ts));
  fail_unless_equals_uint64 (s1->first_ts, w2->first_ts);
  fail_unless_equals_uint64 (s2->first_ts, GST_CLOCK_TIME_NONE);
  fail_unless_equals_uint64 (w1->first_ts, GST_CLOCK_TIME_NONE);
  fail_unless_equals_int (w1->valid_ts, 0);
  fail_unless_equals_int (w2->valid_ts, w2->calls);

  pads_teardown (&pads);
  gst_object_unref (s1);
  gst_object_unref (s2);
  gst_object_unref (w1);
  gst_object_unref (w2);
}

GST_END_TEST;

/* a hook that does not want the timestamp, and is the only one for all hook
 * points, is called for all of them with none */
GST_START_TEST (test_wildcard_hook_without_timestamp)
{
  Pads pads;
  GstTestTracer *w;

  w = test_tracer_new ();
  gst_tracing_register_hook_full (GST_TRACER (w), NULL,
      G_CALLBACK (any_hook_cb), GST_TRACER_HOOK_FLAG_NO_TIMESTAMP);
  pads_setup (&pads);

  push_buffer (&pads, gst_buffer_new ());

  fail_unless (w->calls >= 4);
  fail_unless_equals_int (w->valid_ts, 0);
  fail_unless_equals_uint64 (w->last_ts, GST_CLOCK_TIME_NONE);

  pads_teardown (&pads);
  gst_object_unref (w);
}

GST_END_TEST;

static GstTestTracer *late_tracer;
static gint late_registered;

/* registers another hook on the first call */
static void
register_cb (GObject * self, GstClockTime ts, GstPad * pad, GstBuffer * buffer)
{
  record (self, ts);
  if (g_atomic_int_compare_and_exchange (&late_registered, 0, 1))
    gst_tracing_register_hook (GST_TRACER (late_tracer), "pad-push-pre",
        G_CALLBACK (buffer_cb));
}

/* A hook that registers a hook of the same hook point does not wait for a
 * lock it holds, and the new hook is called from the next dispatch on */
GST_START_TEST (test_register_from_hook)
{
  Pads pads;
  GstTestTracer *registrar;

  registrar = test_tracer_new ();
  late_tracer = test_tracer_new ();
  late_registered = 0;
  gst_tracing_register_hook (GST_TRACER (registrar), "pad-push-pre",
      G_CALLBACK (register_cb));
  pads_setup (&pads);

  push_buffer (&pads, gst_buffer_new ());
  fail_unless_equals_int (late_registered, 1);
  fail_unless_equals_int (registrar->calls, 1);
  fail_unless_equals_int (late_tracer->calls, 0);

  push_buffer (&pads, gst_buffer_new ());
  fail_unless_equals_int (registrar->calls, 2);
  fail_unless_equals_int (late_tracer->calls, 1);
  fail_unless (late_tracer->first_seq < registrar->last_seq);

  pads_teardown (&pads);
  gst_object_unref (registrar);
  gst_object_unref (late_tracer);
}

GST_END_TEST;

#define N_PUSHERS 4
#define N_REGISTRARS 2
#define N_HOOKS 64              /* registered by each registrar */

typedef struct
{
  Pads pads;
  gint *stop;
  guint pushes;
  guint errors;
} Pusher;

static gpointer
pusher_thread (gpointer data)
{
  Pusher *pusher = data;

  while (!g_atomic_int_get (pusher->stop)) {
    if (gst_pad_push (pusher->pads.src, gst_buffer_new ()) != GST_FLOW_OK)
      pusher->errors++;
    pusher->pushes++;
  }
  return NULL;
}

/* Only counts the calls. The tracers of this test are called from several
 * threads, and keep being called by the tests that follow */
static void
count_buffer_cb (GObject * self, GstClockTime ts, GstPad * pad,
    GstBuffer * buffer)
{
  g_atomic_int_inc (&GST_TEST_TRACER (self)->calls);
}

static void
count_result_cb (GObject * self, GstClockTime ts, GstPad * pad,
    GstFlowReturn res)
{
  g_atomic_int_inc (&GST_TEST_TRACER (self)->calls);
}

static void
count_any_hook_cb (GObject * self, GstClockTime ts)
{
  g_atomic_int_inc (&GST_TEST_TRACER (self)->calls);
}

/* the hook points of a push, with the callback that matches them */
static const struct
{
  const gchar *name;
  GCallback func;
} hook_points[] = {
  {"pad-push-pre", G_CALLBACK (count_buffer_cb)},
  {"pad-chain-pre", G_CALLBACK (count_buffer_cb)},
  {"pad-chain-post", G_CALLBACK (count_result_cb)},
  {"pad-push-post", G_CALLBACK (count_result_cb)},
};

typedef struct
{
  GstTestTracer *tracers[N_HOOKS];
} Registrar;

/* every 16th hook of a registrar is registered for all hook points */
static gboolean
is_wildcard_hook (guint idx)
{
  return idx % 16 == 15;
}

/* Registers a hook for each of the hook points of a push in turn, and one for
 * all hook points every 16 hooks. A third of them do not want the timestamp.
 * The tracers are created by the caller: nothing else should tie the
 * registrars together here, a registration must not rely on other threads
 * being slow or on creating an object being a barrier. */
static gpointer
registrar_thread (gpointer data)
{
  Registrar *registrar = data;
  guint i;

  for (i = 0; i < N_HOOKS; i++) {
    GstTracer *tracer = GST_TRACER (registrar->tracers[i]);
    guint point = i % G_N_ELEMENTS (hook_points);
    GstTracerHookFlags flags = (i % 3 == 0) ? GST_TRACER_HOOK_FLAG_NO_TIMESTAMP
        : GST_TRACER_HOOK_FLAG_NONE;

    if (is_wildcard_hook (i))
      gst_tracing_register_hook_full (tracer, NULL,
          G_CALLBACK (count_any_hook_cb), flags);
    else
      gst_tracing_register_hook_full (tracer, hook_points[point].name,
          hook_points[point].func, flags);
    g_usleep (100);
  }
  return NULL;
}

/* After one push that started with the counter at 0: a hook of one hook point
 * was called once, a hook of all hook points was called for each of the hook
 * points of the push, at least. @registrar and @idx tell which hook it is. */
static void
check_called_by_one_push (GstTestTracer * tracer, guint registrar, guint idx)
{
  gint calls = g_atomic_int_get (&tracer->calls);

  if (is_wildcard_hook (idx))
    fail_unless (calls >= (gint) G_N_ELEMENTS (hook_points),
        "registrar %u, hook %u (all hook points): called %d times by the push, "
        "expected at least %u", registrar, idx, calls,
        (guint) G_N_ELEMENTS (hook_points));
  else
    fail_unless (calls == 1, "registrar %u, hook %u (%s): called %d times by "
        "the push, expected once", registrar, idx,
        hook_points[idx % G_N_ELEMENTS (hook_points)].name, calls);
}

/* Hooks registered from several threads while others push buffers are called
 * while the pushers run, and nothing crashes meanwhile. Once the pushers have
 * stopped, a push from this thread calls every one of the hooks: the final
 * snapshots lost none of them. */
GST_START_TEST (test_register_while_pushing)
{
  Pusher pushers[N_PUSHERS];
  Registrar registrars[N_REGISTRARS];
  GThread *pusher_threads[N_PUSHERS], *registrar_threads[N_REGISTRARS];
  gint stop = 0;
  gint64 deadline;
  gboolean all_called = FALSE;
  guint i, j, errors = 0, pushes = 0;

  memset (pushers, 0, sizeof (pushers));
  memset (registrars, 0, sizeof (registrars));
  for (i = 0; i < N_REGISTRARS; i++)
    for (j = 0; j < N_HOOKS; j++)
      registrars[i].tracers[j] = test_tracer_new ();
  for (i = 0; i < N_PUSHERS; i++) {
    pads_setup (&pushers[i].pads);
    pushers[i].stop = &stop;
    pusher_threads[i] = g_thread_new ("pusher", pusher_thread, &pushers[i]);
  }

  for (i = 0; i < N_REGISTRARS; i++)
    registrar_threads[i] =
        g_thread_new ("registrar", registrar_thread, &registrars[i]);
  for (i = 0; i < N_REGISTRARS; i++)
    g_thread_join (registrar_threads[i]);

  /* All of them have been registered, so each of them is called from now on.
   * This is the liveness check while pushing: a hook that was called once and
   * then lost by a later snapshot passes it, and so does a hook that a
   * dispatch called from an older snapshot. The push below is what checks the
   * final snapshots. */
  deadline = g_get_monotonic_time () + 5 * G_TIME_SPAN_SECOND;
  while (!all_called && g_get_monotonic_time () < deadline) {
    all_called = TRUE;
    for (i = 0; i < N_REGISTRARS; i++)
      for (j = 0; j < N_HOOKS; j++)
        all_called = all_called
            && g_atomic_int_get (&registrars[i].tracers[j]->calls) > 0;
    g_usleep (1000);
  }

  g_atomic_int_set (&stop, 1);
  for (i = 0; i < N_PUSHERS; i++) {
    g_thread_join (pusher_threads[i]);
    errors += pushers[i].errors;
    pushes += pushers[i].pushes;
  }

  fail_unless (all_called);
  fail_unless_equals_int (errors, 0);
  fail_unless (pushes > 0);

  /* No dispatch is in flight anymore, so a push from this thread reads the
   * final snapshots. Count from 0: it has to call every hook. */
  for (i = 0; i < N_REGISTRARS; i++)
    for (j = 0; j < N_HOOKS; j++)
      test_tracer_reset (registrars[i].tracers[j]);
  push_buffer (&pushers[0].pads, gst_buffer_new ());
  for (i = 0; i < N_REGISTRARS; i++)
    for (j = 0; j < N_HOOKS; j++)
      check_called_by_one_push (registrars[i].tracers[j], i, j);

  for (i = 0; i < N_PUSHERS; i++)
    pads_teardown (&pushers[i].pads);
  for (i = 0; i < N_REGISTRARS; i++)
    for (j = 0; j < N_HOOKS; j++)
      gst_object_unref (registrars[i].tracers[j]);
}

GST_END_TEST;

static Suite *
gst_tracer_hooks_suite (void)
{
  Suite *s = suite_create ("GstTracerHooks");
  TCase *tc_chain = tcase_create ("dispatch");

  suite_add_tcase (s, tc_chain);
  tcase_add_test (tc_chain, test_default_hook_gets_timestamp);
  tcase_add_test (tc_chain, test_no_timestamp_hook_gets_none);
  tcase_add_test (tc_chain, test_mixed_hooks_in_one_dispatch);
  tcase_add_test (tc_chain, test_hooks_of_other_hook_points_are_not_called);
  tcase_add_test (tc_chain, test_specific_hooks_before_wildcard_hooks);
  tcase_add_test (tc_chain, test_wildcard_hook_without_timestamp);
  tcase_add_test (tc_chain, test_register_from_hook);
  /* last, it leaves wildcard hooks that are called a lot */
  tcase_add_test (tc_chain, test_register_while_pushing);

  return s;
}

GST_CHECK_MAIN (gst_tracer_hooks);
