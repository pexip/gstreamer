/* GStreamer
 *
 * Benchmark for the cost of dispatching tracer hooks on gst_pad_push()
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

/* Pushes a buffer from a source pad into a sink pad with a trivial chain
 * function and prints the time of one gst_pad_push() for a given tracer
 * setup. One push dispatches four hooks: pad-push-pre and pad-push-post on
 * the source pad, pad-chain-pre and pad-chain-post on the sink pad.
 *
 * Registered tracer hooks stay for the life of the process, so every setup
 * runs in its own process:
 *
 *   tracerdispatch none             no tracer
 *   tracerdispatch unlistened       a tracer on a hook the push never reaches
 *   tracerdispatch pad-hooks        a tracer on the 8 pad push and chain
 *                                   hooks, with callbacks that do nothing
 *   tracerdispatch pad-hooks-no-ts  the same hooks, registered with
 *                                   GST_TRACER_HOOK_FLAG_NO_TIMESTAMP
 *
 * Optional arguments after the setup: pushes per round (default 2000000) and
 * rounds (default 7). The numbers are directional, they depend on the build
 * type, the machine and its clock. Compare builds of the same machine only.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <stdlib.h>
#include <string.h>
#include <gst/gst.h>

#define DEFAULT_PUSHES 2000000
#define DEFAULT_ROUNDS 7
#define HOOKS_PER_PUSH 4

/* g_assert() is compiled out without glib_assert, and these have side effects */
#define CHECK(cond) G_STMT_START { \
  if (!(cond)) \
    g_error ("%s:%d: %s failed", __FILE__, __LINE__, #cond); \
} G_STMT_END

typedef struct
{
  GstTracer parent;
} BenchTracer;

typedef struct
{
  GstTracerClass parent_class;
} BenchTracerClass;

GType bench_tracer_get_type (void);

G_DEFINE_TYPE (BenchTracer, bench_tracer, GST_TYPE_TRACER);

static void
bench_tracer_class_init (BenchTracerClass * klass)
{
}

static void
bench_tracer_init (BenchTracer * self)
{
}

/* The benchmark is single threaded, a plain counter is enough to prove that
 * the hooks ran without adding atomic operations to what is measured */
static guint64 n_calls;

static void
hook_buffer (GObject * self, GstClockTime ts, GstPad * pad, GstBuffer * buffer)
{
  n_calls++;
}

static void
hook_buffer_list (GObject * self, GstClockTime ts, GstPad * pad,
    GstBufferList * list)
{
  n_calls++;
}

static void
hook_result (GObject * self, GstClockTime ts, GstPad * pad, GstFlowReturn res)
{
  n_calls++;
}

static void
hook_pull_range (GObject * self, GstClockTime ts, GstPad * pad, guint64 offset,
    guint size)
{
  n_calls++;
}

static void
register_pad_hooks (GstTracer * tracer, GstTracerHookFlags flags)
{
  /* *INDENT-OFF* */
  static const struct
  {
    const gchar *name;
    GCallback func;
  } hooks[] = {
    {"pad-push-pre", G_CALLBACK (hook_buffer)},
    {"pad-push-list-pre", G_CALLBACK (hook_buffer_list)},
    {"pad-push-post", G_CALLBACK (hook_result)},
    {"pad-push-list-post", G_CALLBACK (hook_result)},
    {"pad-chain-pre", G_CALLBACK (hook_buffer)},
    {"pad-chain-list-pre", G_CALLBACK (hook_buffer_list)},
    {"pad-chain-post", G_CALLBACK (hook_result)},
    {"pad-chain-list-post", G_CALLBACK (hook_result)},
  };
  /* *INDENT-ON* */
  guint i;

  for (i = 0; i < G_N_ELEMENTS (hooks); i++)
    gst_tracing_register_hook_full (tracer, hooks[i].name, hooks[i].func,
        flags);
}

static GstFlowReturn
chain_func (GstPad * pad, GstObject * parent, GstBuffer * buffer)
{
  /* The caller holds the references that gst_pad_push() hands over, so that
   * the timed loop has no atomic operation of its own */
  return GST_FLOW_OK;
}

static gboolean
event_func (GstPad * pad, GstObject * parent, GstEvent * event)
{
  gst_event_unref (event);
  return TRUE;
}

static GstPad *
setup_pads (GstPad ** sinkpad)
{
  GstPad *srcpad = gst_pad_new ("src", GST_PAD_SRC);
  GstSegment segment;

  *sinkpad = gst_pad_new ("sink", GST_PAD_SINK);
  gst_pad_set_chain_function (*sinkpad, chain_func);
  gst_pad_set_event_function (*sinkpad, event_func);

  CHECK (gst_pad_set_active (srcpad, TRUE));
  CHECK (gst_pad_set_active (*sinkpad, TRUE));
  CHECK (gst_pad_link (srcpad, *sinkpad) == GST_PAD_LINK_OK);

  gst_segment_init (&segment, GST_FORMAT_TIME);
  CHECK (gst_pad_push_event (srcpad, gst_event_new_stream_start ("bench")));
  CHECK (gst_pad_push_event (srcpad, gst_event_new_segment (&segment)));

  return srcpad;
}

static gint
compare_double (gconstpointer a, gconstpointer b)
{
  gdouble da = *(const gdouble *) a, db = *(const gdouble *) b;

  return (da > db) - (da < db);
}

/* Returns the time of one push in nanoseconds */
static gdouble
run_round (GstPad * srcpad, GstBuffer * buffer, guint pushes)
{
  GstClockTime start, end;
  guint i;

  for (i = 0; i < pushes; i++)
    gst_buffer_ref (buffer);

  start = gst_util_get_timestamp ();
  for (i = 0; i < pushes; i++)
    gst_pad_push (srcpad, buffer);
  end = gst_util_get_timestamp ();

  for (i = 0; i < pushes; i++)
    gst_buffer_unref (buffer);

  return (gdouble) (end - start) / pushes;
}

static void
usage (const gchar * prog)
{
  g_printerr ("Usage: %s none|unlistened|pad-hooks|pad-hooks-no-ts "
      "[pushes-per-round [rounds]]\n", prog);
}

int
main (int argc, char **argv)
{
  const gchar *mode;
  guint pushes = DEFAULT_PUSHES, rounds = DEFAULT_ROUNDS, i;
  guint64 expected_calls = 0;
  GstTracer *tracer = NULL;
  GstPad *srcpad, *sinkpad;
  GstBuffer *buffer;
  gdouble *times;

  if (argc < 2 || argc > 4) {
    usage (argv[0]);
    return 2;
  }
  mode = argv[1];
  if (argc > 2)
    pushes = strtoul (argv[2], NULL, 10);
  if (argc > 3)
    rounds = strtoul (argv[3], NULL, 10);
  if (pushes == 0 || rounds == 0) {
    usage (argv[0]);
    return 2;
  }

  g_unsetenv ("GST_TRACERS");
  gst_init (NULL, NULL);

  if (g_str_equal (mode, "none")) {
    /* nothing registered, the hooks are never dispatched */
  } else if (g_str_equal (mode, "unlistened")) {
    tracer = g_object_new (bench_tracer_get_type (), NULL);
    gst_tracing_register_hook (tracer, "pad-pull-range-pre",
        G_CALLBACK (hook_pull_range));
  } else if (g_str_equal (mode, "pad-hooks")) {
    tracer = g_object_new (bench_tracer_get_type (), NULL);
    register_pad_hooks (tracer, GST_TRACER_HOOK_FLAG_NONE);
    expected_calls = HOOKS_PER_PUSH;
  } else if (g_str_equal (mode, "pad-hooks-no-ts")) {
    tracer = g_object_new (bench_tracer_get_type (), NULL);
    register_pad_hooks (tracer, GST_TRACER_HOOK_FLAG_NO_TIMESTAMP);
    expected_calls = HOOKS_PER_PUSH;
  } else {
    usage (argv[0]);
    return 2;
  }
  /* the tracing subsystem keeps its own reference */
  if (tracer)
    gst_object_unref (tracer);

  srcpad = setup_pads (&sinkpad);
  buffer = gst_buffer_new ();

  /* warm up, and check that the hooks ran as often as the mode says, or the
   * numbers would be for something else (hooks compiled out, for instance) */
  n_calls = 0;
  run_round (srcpad, buffer, pushes / 10 + 1);
  if (n_calls != expected_calls * (pushes / 10 + 1)) {
    g_printerr ("%s: %" G_GUINT64_FORMAT " hook calls for %u pushes, expected "
        "%" G_GUINT64_FORMAT " per push (hooks compiled out?)\n", mode,
        n_calls, pushes / 10 + 1, expected_calls);
    return 1;
  }

  times = g_new (gdouble, rounds);
  for (i = 0; i < rounds; i++)
    times[i] = run_round (srcpad, buffer, pushes);
  qsort (times, rounds, sizeof (gdouble), compare_double);

  g_print ("tracerdispatch %-16s ns/push: min %6.1f  median %6.1f  max %6.1f"
      "  (%u pushes x %u rounds)\n", mode, times[0], times[rounds / 2],
      times[rounds - 1], pushes, rounds);

  g_free (times);
  gst_buffer_unref (buffer);
  gst_object_unref (srcpad);
  gst_object_unref (sinkpad);
  gst_deinit ();

  return 0;
}
