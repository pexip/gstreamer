/*
 * RTP Demux element
 *
 * Copyright (C) 2005 Nokia Corporation.
 * @author Kai Vehmanen <kai.vehmanen@nokia.com>
 *
 * Loosely based on GStreamer gstdecodebin
 * Copyright (C) <2004> Wim Taymans <wim.taymans@gmail.com>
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

/**
 * SECTION:element-rtpptdemux
 * @title: rtpptdemux
 *
 * rtpptdemux acts as a demuxer for RTP packets based on the payload type of
 * the packets. Its main purpose is to allow an application to easily receive
 * and decode an RTP stream with multiple payload types.
 *
 * For each payload type that is detected, a new pad will be created and the
 * #GstRtpPtDemux::new-payload-type signal will be emitted. When the payload for
 * the RTP stream changes, the #GstRtpPtDemux::payload-type-change signal will be
 * emitted.
 *
 * The element will try to set complete and unique application/x-rtp caps
 * on the output pads based on the result of the #GstRtpPtDemux::request-pt-map
 * signal.
 *
 * ## Example pipelines
 * |[
 * gst-launch-1.0 udpsrc caps="application/x-rtp" ! rtpptdemux ! fakesink
 * ]| Takes an RTP stream and send the RTP packets with the first detected
 * payload type to fakesink, discarding the other payload types.
 *
 */

/*
 * Contributors:
 * Andre Moreira Magalhaes <andre.magalhaes@indt.org.br>
 */
/*
 * Status:
 *  - works with the test_rtpdemux.c tool
 *
 * Check:
 *  - is emitting a signal enough, or should we
 *    use GstEvent to notify downstream elements
 *    of the new packet... no?
 *
 * Notes:
 *  - emits event both for new PTs, and whenever
 *    a PT is changed
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <string.h>
#include <gst/gst.h>
#include <gst/rtp/gstrtpbuffer.h>

#include "gstrtpptdemux.h"

/* generic templates */
static GstStaticPadTemplate rtp_pt_demux_sink_template =
GST_STATIC_PAD_TEMPLATE ("sink",
    GST_PAD_SINK,
    GST_PAD_ALWAYS,
    GST_STATIC_CAPS ("application/x-rtp")
    );

static GstStaticPadTemplate rtp_pt_demux_src_template =
GST_STATIC_PAD_TEMPLATE ("src_%u",
    GST_PAD_SRC,
    GST_PAD_SOMETIMES,
    GST_STATIC_CAPS ("application/x-rtp, " "payload = (int) [ 0, 255 ]")
    );

GST_DEBUG_CATEGORY_STATIC (gst_rtp_pt_demux_debug);
#define GST_CAT_DEFAULT gst_rtp_pt_demux_debug

/*
 * Item for storing GstPad<->pt pairs.
 */
struct _GstRtpPtDemuxPad
{
  GstPad *pad;                  /*< pointer to the actual pad */
  gint pt;                      /*< RTP payload-type attached to pad */
  gboolean newcaps;
};

/* signals */
enum
{
  SIGNAL_REQUEST_PT_MAP,
  SIGNAL_NEW_PAYLOAD_TYPE,
  SIGNAL_PAYLOAD_TYPE_CHANGE,
  SIGNAL_CLEAR_PT_MAP,
  LAST_SIGNAL
};

enum
{
  PROP_0,
  PROP_IGNORED_PTS,
};

#define gst_rtp_pt_demux_parent_class parent_class
G_DEFINE_TYPE (GstRtpPtDemux, gst_rtp_pt_demux, GST_TYPE_ELEMENT);
GST_ELEMENT_REGISTER_DEFINE (rtpptdemux, "rtpptdemux", GST_RANK_NONE,
    GST_TYPE_RTP_PT_DEMUX);

static void gst_rtp_pt_demux_finalize (GObject * object);

static void gst_rtp_pt_demux_release (GstRtpPtDemux * ptdemux);
static gboolean gst_rtp_pt_demux_setup (GstRtpPtDemux * ptdemux);

static gboolean gst_rtp_pt_demux_sink_event (GstPad * pad, GstObject * parent,
    GstEvent * event);
static GstFlowReturn gst_rtp_pt_demux_chain (GstPad * pad, GstObject * parent,
    GstBuffer * buf);
static GstFlowReturn gst_rtp_pt_demux_chain_list (GstPad * pad,
    GstObject * parent, GstBufferList * list);
static GstStateChangeReturn gst_rtp_pt_demux_change_state (GstElement * element,
    GstStateChange transition);
static void gst_rtp_pt_demux_clear_pt_map (GstRtpPtDemux * rtpdemux);

static GstPad *find_pad_for_pt (GstRtpPtDemux * rtpdemux, guint8 pt);

static gboolean gst_rtp_pt_demux_src_event (GstPad * pad, GstObject * parent,
    GstEvent * event);


static guint gst_rtp_pt_demux_signals[LAST_SIGNAL] = { 0 };

static void
gst_rtp_pt_demux_set_property (GObject * object, guint prop_id,
    const GValue * value, GParamSpec * pspec)
{
  GstRtpPtDemux *rtpptdemux = GST_RTP_PT_DEMUX (object);

  switch (prop_id) {
    case PROP_IGNORED_PTS:
      g_value_copy (value, &rtpptdemux->ignored_pts);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
}

static void
gst_rtp_pt_demux_get_property (GObject * object, guint prop_id,
    GValue * value, GParamSpec * pspec)
{
  GstRtpPtDemux *rtpptdemux = GST_RTP_PT_DEMUX (object);

  switch (prop_id) {
    case PROP_IGNORED_PTS:
      g_value_copy (&rtpptdemux->ignored_pts, value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
  }
}

static void
gst_rtp_pt_demux_class_init (GstRtpPtDemuxClass * klass)
{
  GObjectClass *gobject_klass;
  GstElementClass *gstelement_klass;

  gobject_klass = (GObjectClass *) klass;
  gstelement_klass = (GstElementClass *) klass;

  /**
   * GstRtpPtDemux::request-pt-map:
   * @demux: the object which received the signal
   * @pt: the payload type
   *
   * Request the payload type as #GstCaps for @pt.
   */
  gst_rtp_pt_demux_signals[SIGNAL_REQUEST_PT_MAP] =
      g_signal_new ("request-pt-map", G_TYPE_FROM_CLASS (klass),
      G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET (GstRtpPtDemuxClass, request_pt_map),
      NULL, NULL, NULL, GST_TYPE_CAPS, 1, G_TYPE_UINT);

  /**
   * GstRtpPtDemux::new-payload-type:
   * @demux: the object which received the signal
   * @pt: the payload type
   * @pad: the pad with the new payload
   *
   * Emitted when a new payload type pad has been created in @demux.
   */
  gst_rtp_pt_demux_signals[SIGNAL_NEW_PAYLOAD_TYPE] =
      g_signal_new ("new-payload-type", G_TYPE_FROM_CLASS (klass),
      G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET (GstRtpPtDemuxClass, new_payload_type),
      NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, GST_TYPE_PAD);

  /**
   * GstRtpPtDemux::payload-type-change:
   * @demux: the object which received the signal
   * @pt: the new payload type
   *
   * Emitted when the payload type changed.
   */
  gst_rtp_pt_demux_signals[SIGNAL_PAYLOAD_TYPE_CHANGE] =
      g_signal_new ("payload-type-change", G_TYPE_FROM_CLASS (klass),
      G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET (GstRtpPtDemuxClass,
          payload_type_change), NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);

  /**
   * GstRtpPtDemux::clear-pt-map:
   * @demux: the object which received the signal
   *
   * The application can call this signal to instruct the element to discard the
   * currently cached payload type map.
   */
  gst_rtp_pt_demux_signals[SIGNAL_CLEAR_PT_MAP] =
      g_signal_new ("clear-pt-map", G_TYPE_FROM_CLASS (klass),
      G_SIGNAL_ACTION | G_SIGNAL_RUN_LAST, G_STRUCT_OFFSET (GstRtpPtDemuxClass,
          clear_pt_map), NULL, NULL, NULL, G_TYPE_NONE, 0, G_TYPE_NONE);

  gobject_klass->set_property = gst_rtp_pt_demux_set_property;
  gobject_klass->get_property = gst_rtp_pt_demux_get_property;

  /**
   * GstRtpPtDemux:ignored-payload-types:
   *
   * If specified, packets with an ignored payload type will be dropped,
   * instead of causing a new pad to be exposed for these to be pushed on.
   *
   * This is for example useful to drop FEC protection packets, as they
   * need to go through the #GstRtpJitterBuffer, but cease to be useful
   * past that point, #GstRtpBin will make use of this property for that
   * purpose.
   *
   * Since: 1.14
   */
  g_object_class_install_property (gobject_klass, PROP_IGNORED_PTS,
      gst_param_spec_array ("ignored-payload-types",
          "Ignored payload types",
          "Packets with these payload types will be dropped",
          g_param_spec_int ("payload-types", "payload-types", "Payload types",
              0, G_MAXINT, 0,
              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS),
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS));

  gobject_klass->finalize = gst_rtp_pt_demux_finalize;

  gstelement_klass->change_state =
      GST_DEBUG_FUNCPTR (gst_rtp_pt_demux_change_state);

  klass->clear_pt_map = GST_DEBUG_FUNCPTR (gst_rtp_pt_demux_clear_pt_map);

  gst_element_class_add_static_pad_template (gstelement_klass,
      &rtp_pt_demux_sink_template);
  gst_element_class_add_static_pad_template (gstelement_klass,
      &rtp_pt_demux_src_template);

  gst_element_class_set_static_metadata (gstelement_klass, "RTP Demux",
      "Demuxer/Network/RTP",
      "Parses codec streams transmitted in the same RTP session",
      "Kai Vehmanen <kai.vehmanen@nokia.com>");

  GST_DEBUG_CATEGORY_INIT (gst_rtp_pt_demux_debug,
      "rtpptdemux", 0, "RTP codec demuxer");

  GST_DEBUG_REGISTER_FUNCPTR (gst_rtp_pt_demux_chain);
}

static void
gst_rtp_pt_demux_init (GstRtpPtDemux * ptdemux)
{
  GstElementClass *klass = GST_ELEMENT_GET_CLASS (ptdemux);

  ptdemux->sink =
      gst_pad_new_from_template (gst_element_class_get_pad_template (klass,
          "sink"), "sink");
  g_assert (ptdemux->sink != NULL);

  gst_pad_set_chain_function (ptdemux->sink, gst_rtp_pt_demux_chain);
  gst_pad_set_chain_list_function (ptdemux->sink,
      gst_rtp_pt_demux_chain_list);
  gst_pad_set_event_function (ptdemux->sink, gst_rtp_pt_demux_sink_event);

  gst_element_add_pad (GST_ELEMENT (ptdemux), ptdemux->sink);

  g_value_init (&ptdemux->ignored_pts, GST_TYPE_ARRAY);
}

static void
gst_rtp_pt_demux_finalize (GObject * object)
{
  gst_rtp_pt_demux_release (GST_RTP_PT_DEMUX (object));

  g_value_unset (&GST_RTP_PT_DEMUX (object)->ignored_pts);

  G_OBJECT_CLASS (parent_class)->finalize (object);
}

/* Removes "ssrc-*" attributes matching other SSRCs. */
static gboolean
_filter_ssrc (const GstIdStr * fieldname, GValue * value, gpointer ssrc)
{
  if (!g_str_has_prefix (gst_id_str_as_str (fieldname), "ssrc-"))
    return TRUE;

  gchar *endptr;
  guint32 field_ssrc =
      g_ascii_strtoll (gst_id_str_as_str (fieldname) + 5, &endptr, 10);

  if (!endptr || *endptr != '-')
    return TRUE;

  /* Found a valid "ssrc-*" */
  if (field_ssrc != *(guint32 *) ssrc)
    /* Not the expected SSRC => remove this field */
    return FALSE;

  return TRUE;
}

static GstCaps *
gst_rtp_pt_demux_get_caps (GstRtpPtDemux * rtpdemux, guint pt)
{
  guint32 ssrc = 0;
  gboolean have_ssrc = FALSE;
  GstCaps *caps, *sink_caps;
  GValue ret = { 0 };
  GValue args[2] = { {0}, {0} };

  /* figure out the caps */
  g_value_init (&args[0], GST_TYPE_ELEMENT);
  g_value_set_object (&args[0], rtpdemux);
  g_value_init (&args[1], G_TYPE_UINT);
  g_value_set_uint (&args[1], pt);

  g_value_init (&ret, GST_TYPE_CAPS);
  g_value_set_boxed (&ret, NULL);

  g_signal_emitv (args, gst_rtp_pt_demux_signals[SIGNAL_REQUEST_PT_MAP], 0,
      &ret);

  g_value_unset (&args[0]);
  g_value_unset (&args[1]);
  caps = g_value_dup_boxed (&ret);
  sink_caps = gst_pad_get_current_caps (rtpdemux->sink);
  g_value_unset (&ret);

  if (caps == NULL) {
    caps = sink_caps;
  } else if (sink_caps) {
    have_ssrc =
        gst_structure_get_uint (gst_caps_get_structure (sink_caps, 0), "ssrc",
        &ssrc);
    gst_caps_unref (sink_caps);
  }

  if (caps != NULL) {
    GstStructure *s;

    caps = gst_caps_make_writable (caps);
    s = gst_caps_get_structure (caps, 0);
    gst_structure_filter_and_map_in_place_id_str (s, _filter_ssrc, &ssrc);

    gst_caps_set_simple (caps, "payload", G_TYPE_INT, pt, NULL);
    if (have_ssrc)
      gst_caps_set_simple (caps, "ssrc", G_TYPE_UINT, ssrc, NULL);
  }

  GST_DEBUG_OBJECT (rtpdemux, "pt %d, got caps %" GST_PTR_FORMAT, pt, caps);

  return caps;
}

static void
gst_rtp_pt_demux_clear_pt_map (GstRtpPtDemux * rtpdemux)
{
  GSList *walk;

  GST_OBJECT_LOCK (rtpdemux);
  GST_DEBUG_OBJECT (rtpdemux, "clearing pt map");
  for (walk = rtpdemux->srcpads; walk; walk = g_slist_next (walk)) {
    GstRtpPtDemuxPad *pad = walk->data;

    pad->newcaps = TRUE;
  }
  GST_OBJECT_UNLOCK (rtpdemux);
}

static gboolean
need_caps_for_pt (GstRtpPtDemux * rtpdemux, guint8 pt)
{
  GSList *walk;
  gboolean ret = FALSE;

  GST_OBJECT_LOCK (rtpdemux);
  for (walk = rtpdemux->srcpads; walk; walk = g_slist_next (walk)) {
    GstRtpPtDemuxPad *pad = walk->data;

    if (pad->pt == pt) {
      ret = pad->newcaps;
    }
  }
  GST_OBJECT_UNLOCK (rtpdemux);

  return ret;
}


static void
clear_newcaps_for_pt (GstRtpPtDemux * rtpdemux, guint8 pt)
{
  GSList *walk;

  GST_OBJECT_LOCK (rtpdemux);
  for (walk = rtpdemux->srcpads; walk; walk = g_slist_next (walk)) {
    GstRtpPtDemuxPad *pad = walk->data;

    if (pad->pt == pt) {
      pad->newcaps = FALSE;
      break;
    }
  }
  GST_OBJECT_UNLOCK (rtpdemux);
}

static gboolean
forward_sticky_events (GstPad * pad, GstEvent ** event, gpointer user_data)
{
  GstPad *srcpad = GST_PAD_CAST (user_data);

  /* Stream start and caps have already been pushed */
  if (GST_EVENT_TYPE (*event) >= GST_EVENT_SEGMENT)
    gst_pad_push_event (srcpad, gst_event_ref (*event));

  return TRUE;
}

static gboolean
gst_rtp_pt_demux_pt_is_ignored (GstRtpPtDemux * ptdemux, guint8 pt)
{
  gboolean ret = FALSE;
  guint i;

  for (i = 0; i < gst_value_array_get_size (&ptdemux->ignored_pts); i++) {
    const GValue *tmp = gst_value_array_get_value (&ptdemux->ignored_pts, i);

    if (g_value_get_int (tmp) == pt) {
      ret = TRUE;
      break;
    }
  }

  return ret;
}

/* Outcome of resolving the src pad for a payload type. */
typedef enum
{
  PT_DEMUX_PAD_OK,
  PT_DEMUX_PAD_IGNORED,
  PT_DEMUX_PAD_NO_CAPS
} GstRtpPtDemuxPadResult;

/* Finds (or creates) the src pad for @pt, emits the signals that go with a
 * new or changed payload type, and sends the caps the pad still needs.
 *
 * Everything the chain functions do apart from the push itself lives here, so
 * the per-buffer and the list path cannot drift apart: a second copy of this
 * would have to keep the pad creation, the two signals and the caps in step
 * with each other forever.
 *
 * On success returns a reference to the pad in @srcpad. */
static GstRtpPtDemuxPadResult
gst_rtp_pt_demux_get_srcpad_for_pt (GstRtpPtDemux * rtpdemux, guint8 pt,
    GstPad ** srcpad)
{
  GstCaps *caps;
  GstPad *pad;

  *srcpad = NULL;

  if (gst_rtp_pt_demux_pt_is_ignored (rtpdemux, pt))
    return PT_DEMUX_PAD_IGNORED;

  GST_DEBUG_OBJECT (rtpdemux, "received buffer for pt %d", pt);

  pad = find_pad_for_pt (rtpdemux, pt);
  if (pad == NULL) {
    /* new PT, create a src pad */
    GstRtpPtDemuxPad *rtpdemuxpad;
    GstElementClass *klass;
    GstPadTemplate *templ;
    gchar *padname;

    caps = gst_rtp_pt_demux_get_caps (rtpdemux, pt);
    if (!caps)
      return PT_DEMUX_PAD_NO_CAPS;

    /* must be after the get_caps() call as get_caps() may cause external code
     * (e.g. rtpbin) to update the ignored-pt list */
    if (gst_rtp_pt_demux_pt_is_ignored (rtpdemux, pt)) {
      gst_clear_caps (&caps);
      return PT_DEMUX_PAD_IGNORED;
    }

    klass = GST_ELEMENT_GET_CLASS (rtpdemux);
    templ = gst_element_class_get_pad_template (klass, "src_%u");
    padname = g_strdup_printf ("src_%u", pt);
    pad = gst_pad_new_from_template (templ, padname);
    gst_pad_use_fixed_caps (pad);
    g_free (padname);
    gst_pad_set_event_function (pad, gst_rtp_pt_demux_src_event);

    GST_DEBUG_OBJECT (rtpdemux, "Adding pt=%d to the list.", pt);
    rtpdemuxpad = g_new0 (GstRtpPtDemuxPad, 1);
    rtpdemuxpad->pt = pt;
    rtpdemuxpad->newcaps = FALSE;
    rtpdemuxpad->pad = pad;
    gst_object_ref (pad);
    GST_OBJECT_LOCK (rtpdemux);
    rtpdemux->srcpads = g_slist_append (rtpdemux->srcpads, rtpdemuxpad);
    GST_OBJECT_UNLOCK (rtpdemux);

    gst_pad_set_active (pad, TRUE);

    /* First push the stream-start event, it must always come first */
    {
      gchar *stream_id;
      GstEvent *sink_event, *event;
      guint group_id;
      GstStreamFlags flags;

      sink_event =
          gst_pad_get_sticky_event (rtpdemux->sink, GST_EVENT_STREAM_START, 0);

      stream_id =
          gst_pad_create_stream_id_printf (pad, GST_ELEMENT_CAST (rtpdemux),
          "%u", pt);

      event = gst_event_new_stream_start (stream_id);
      if (gst_event_parse_group_id (sink_event, &group_id)) {
        gst_event_set_group_id (event, group_id);
      }
      gst_event_parse_stream_flags (sink_event, &flags);
      gst_event_set_stream_flags (event, flags);

      gst_pad_push_event (pad, event);

      gst_event_unref (sink_event);
      g_free (stream_id);
    }

    /* Then caps event is sent */
    gst_pad_set_caps (pad, caps);
    gst_caps_unref (caps);

    /* First sticky events on sink pad are forwarded to the new src pad */
    gst_pad_sticky_events_foreach (rtpdemux->sink, forward_sticky_events, pad);

    gst_element_add_pad (GST_ELEMENT_CAST (rtpdemux), pad);

    GST_DEBUG_OBJECT (rtpdemux, "emitting new-payload-type for pt %d", pt);
    g_signal_emit (G_OBJECT (rtpdemux),
        gst_rtp_pt_demux_signals[SIGNAL_NEW_PAYLOAD_TYPE], 0, pt, pad);
  }

  if (pt != rtpdemux->last_pt) {
    gint emit_pt = pt;

    /* our own signal with an extra flag that this is the only pad */
    rtpdemux->last_pt = pt;
    GST_DEBUG_OBJECT (rtpdemux, "emitting payload-type-changed for pt %d",
        emit_pt);
    g_signal_emit (G_OBJECT (rtpdemux),
        gst_rtp_pt_demux_signals[SIGNAL_PAYLOAD_TYPE_CHANGE], 0, emit_pt);
  }

  /* The caps carry the payload type, so they have to reach the pad before the
   * first buffer that needs them -- including after a clear-pt-map in the
   * middle of the stream. */
  while (need_caps_for_pt (rtpdemux, pt)) {
    GST_DEBUG_OBJECT (rtpdemux, "need new caps for %d", pt);
    caps = gst_rtp_pt_demux_get_caps (rtpdemux, pt);
    if (!caps) {
      gst_object_unref (pad);
      return PT_DEMUX_PAD_NO_CAPS;
    }

    clear_newcaps_for_pt (rtpdemux, pt);

    gst_pad_set_caps (pad, caps);
    gst_caps_unref (caps);
  }

  *srcpad = pad;

  return PT_DEMUX_PAD_OK;
}

/* Reads the payload type of @buf. Returns FALSE when the buffer is not a
 * valid RTP packet. */
static gboolean
gst_rtp_pt_demux_buffer_pt (GstBuffer * buf, guint8 * pt)
{
  GstRTPBuffer rtp = { NULL };

  if (!gst_rtp_buffer_map (buf, GST_MAP_READ, &rtp))
    return FALSE;

  *pt = gst_rtp_buffer_get_payload_type (&rtp);
  gst_rtp_buffer_unmap (&rtp);

  return TRUE;
}

static GstFlowReturn
gst_rtp_pt_demux_chain (GstPad * pad, GstObject * parent, GstBuffer * buf)
{
  GstFlowReturn ret = GST_FLOW_OK;
  GstRtpPtDemux *rtpdemux;
  guint8 pt;
  GstPad *srcpad;

  rtpdemux = GST_RTP_PT_DEMUX (parent);

  if (!gst_rtp_pt_demux_buffer_pt (buf, &pt))
    goto invalid_buffer;

  switch (gst_rtp_pt_demux_get_srcpad_for_pt (rtpdemux, pt, &srcpad)) {
    case PT_DEMUX_PAD_IGNORED:
      goto ignored;
    case PT_DEMUX_PAD_NO_CAPS:
      goto no_caps;
    case PT_DEMUX_PAD_OK:
      break;
  }

  /* push to srcpad */
  ret = gst_pad_push (srcpad, buf);

  gst_object_unref (srcpad);

  return ret;

ignored:
  {
    GST_DEBUG_OBJECT (rtpdemux, "Dropped buffer for pt %d", pt);
    gst_buffer_unref (buf);
    return GST_FLOW_OK;
  }

  /* ERRORS */
invalid_buffer:
  {
    /* this should not be fatal */
    GST_ELEMENT_WARNING (rtpdemux, STREAM, DEMUX, (NULL),
        ("Dropping invalid RTP payload"));
    gst_buffer_unref (buf);
    return GST_FLOW_OK;
  }
no_caps:
  {
    GST_ELEMENT_ERROR (rtpdemux, STREAM, DECODE, (NULL),
        ("Could not get caps for payload"));
    gst_buffer_unref (buf);
    return GST_FLOW_ERROR;
  }
}

/* Pushes the buffers collected for one payload type. Takes ownership of the
 * @run buffers at @bufs.
 *
 * A run of one goes out as a plain buffer rather than as a one-element list.
 * That is the common shape whenever media is interleaved with FEC or RED, and
 * wrapping it would cost an allocation here and put everything downstream on
 * the list path for the sake of a single packet. */
static GstFlowReturn
gst_rtp_pt_demux_push_run (GstRtpPtDemux * rtpdemux, GstBuffer ** bufs,
    guint run, guint8 pt)
{
  GstBufferList *group;
  GstPad *srcpad;
  GstFlowReturn ret;
  guint i;

  if (run == 0)
    return GST_FLOW_OK;

  switch (gst_rtp_pt_demux_get_srcpad_for_pt (rtpdemux, pt, &srcpad)) {
    case PT_DEMUX_PAD_IGNORED:
      GST_DEBUG_OBJECT (rtpdemux, "Dropped %u buffers for pt %d", run, pt);
      for (i = 0; i < run; i++)
        gst_buffer_unref (bufs[i]);
      return GST_FLOW_OK;
    case PT_DEMUX_PAD_NO_CAPS:
      GST_ELEMENT_ERROR (rtpdemux, STREAM, DECODE, (NULL),
          ("Could not get caps for payload"));
      for (i = 0; i < run; i++)
        gst_buffer_unref (bufs[i]);
      return GST_FLOW_ERROR;
    case PT_DEMUX_PAD_OK:
      break;
  }

  if (run == 1) {
    ret = gst_pad_push (srcpad, bufs[0]);
  } else {
    group = gst_buffer_list_new_sized (run);
    for (i = 0; i < run; i++)
      gst_buffer_list_add (group, bufs[i]);
    ret = gst_pad_push_list (srcpad, group);
  }

  gst_object_unref (srcpad);

  return ret;
}

/* Packets a list has to exceed before the pass below reaches for the heap. A
 * burst of RTP from one socket read stays well inside this. */
#define PT_DEMUX_LIST_STACK_PACKETS 128

/* Not a valid RTP payload type (7 bits), so it marks a packet whose payload
 * type could not be read and separates the runs around it. */
#define PT_DEMUX_PT_INVALID 0xff

/* Splits the list into runs of the same payload type and pushes each run as a
 * list of its own. Since a run is uniform by construction, the caps for its
 * payload type are sent exactly once before it, which is what the per-buffer
 * path does too.
 *
 * Buffers are moved out of the incoming list rather than shared with it: the
 * per-buffer path hands downstream the only reference, and keeping a second
 * one here would turn every gst_buffer_make_writable() downstream (the FEC
 * decoder clearing DISCONT, for one) into a copy.
 *
 * The move is done in one pass, before any grouping: taking the buffers one
 * at a time off the front would shift the remainder of the array on every
 * step, which is quadratic in the length of the list. Payload types are read
 * in the same pass, so each run's length -- and with it the exact size of the
 * list it goes into -- is known before the list is allocated. */
static GstFlowReturn
gst_rtp_pt_demux_chain_list (GstPad * pad, GstObject * parent,
    GstBufferList * list)
{
  GstRtpPtDemux *rtpdemux = GST_RTP_PT_DEMUX (parent);
  GstFlowReturn ret = GST_FLOW_OK;
  GstBuffer *stack_bufs[PT_DEMUX_LIST_STACK_PACKETS];
  guint8 stack_pts[PT_DEMUX_LIST_STACK_PACKETS];
  GstBuffer **bufs = stack_bufs;
  GstBuffer **heap_bufs = NULL;
  guint8 *pts = stack_pts;
  guint8 *heap_pts = NULL;
  guint len, i;
  (void) pad;

  len = gst_buffer_list_length (list);
  GST_LOG_OBJECT (rtpdemux, "received buffer list with %u buffers", len);

  if (len == 0) {
    gst_buffer_list_unref (list);
    return GST_FLOW_OK;
  }

  if (len > PT_DEMUX_LIST_STACK_PACKETS) {
    bufs = heap_bufs = g_new (GstBuffer *, len);
    pts = heap_pts = g_new (guint8, len);
  }

  for (i = 0; i < len; i++) {
    bufs[i] = gst_buffer_ref (gst_buffer_list_get (list, i));
    if (!gst_rtp_pt_demux_buffer_pt (bufs[i], &pts[i]))
      pts[i] = PT_DEMUX_PT_INVALID;
  }
  gst_buffer_list_unref (list);

  i = 0;
  while (i < len) {
    guint run;

    if (pts[i] == PT_DEMUX_PT_INVALID) {
      /* this should not be fatal, and it ends the run: the packets after it
       * may well belong to another payload type */
      GST_ELEMENT_WARNING (rtpdemux, STREAM, DEMUX, (NULL),
          ("Dropping invalid RTP payload"));
      gst_buffer_unref (bufs[i]);
      i++;
      continue;
    }

    run = 1;
    while (i + run < len && pts[i + run] == pts[i])
      run++;

    ret = gst_rtp_pt_demux_push_run (rtpdemux, &bufs[i], run, pts[i]);
    i += run;

    if (ret != GST_FLOW_OK)
      break;
  }

  /* whatever the failed push did not take */
  for (; i < len; i++)
    gst_buffer_unref (bufs[i]);

  g_free (heap_bufs);
  g_free (heap_pts);

  return ret;
}

static GstPad *
find_pad_for_pt (GstRtpPtDemux * rtpdemux, guint8 pt)
{
  GstPad *respad = NULL;
  GSList *walk;

  GST_OBJECT_LOCK (rtpdemux);
  for (walk = rtpdemux->srcpads; walk; walk = g_slist_next (walk)) {
    GstRtpPtDemuxPad *pad = walk->data;

    if (pad->pt == pt) {
      respad = gst_object_ref (pad->pad);
      break;
    }
  }
  GST_OBJECT_UNLOCK (rtpdemux);

  return respad;
}

static gboolean
gst_rtp_pt_demux_sink_event (GstPad * pad, GstObject * parent, GstEvent * event)
{
  GstRtpPtDemux *rtpdemux;
  gboolean res = FALSE;

  rtpdemux = GST_RTP_PT_DEMUX (parent);

  switch (GST_EVENT_TYPE (event)) {
    case GST_EVENT_CAPS:
    {
      gst_rtp_pt_demux_clear_pt_map (rtpdemux);
      /* don't forward the event, we cleared the ptmap and on the next buffer we
       * will add the pt to the caps and push a new caps event */
      gst_event_unref (event);
      res = TRUE;
      break;
    }
    default:
      res = gst_pad_event_default (pad, parent, event);
      break;
  }

  return res;
}


static gboolean
gst_rtp_pt_demux_src_event (GstPad * pad, GstObject * parent, GstEvent * event)
{
  GstRtpPtDemux *demux;
  const GstStructure *s;

  demux = GST_RTP_PT_DEMUX (parent);

  switch (GST_EVENT_TYPE (event)) {
    case GST_EVENT_CUSTOM_UPSTREAM:
    case GST_EVENT_CUSTOM_BOTH:
    case GST_EVENT_CUSTOM_BOTH_OOB:
      s = gst_event_get_structure (event);
      if (s && !gst_structure_has_field (s, "payload")) {
        GSList *walk;

        GST_OBJECT_LOCK (demux);
        for (walk = demux->srcpads; walk; walk = g_slist_next (walk)) {
          GstRtpPtDemuxPad *dpad = (GstRtpPtDemuxPad *) walk->data;

          if (dpad->pad == pad) {
            GstStructure *ws;

            event =
                GST_EVENT_CAST (gst_mini_object_make_writable
                (GST_MINI_OBJECT_CAST (event)));
            ws = gst_event_writable_structure (event);
            gst_structure_set (ws, "payload", G_TYPE_UINT, dpad->pt, NULL);
            break;
          }
        }
        GST_OBJECT_UNLOCK (demux);
      }
      break;
    default:
      break;
  }

  return gst_pad_event_default (pad, parent, event);
}

/*
 * Reserves resources for the object.
 */
static gboolean
gst_rtp_pt_demux_setup (GstRtpPtDemux * ptdemux)
{
  ptdemux->srcpads = NULL;
  ptdemux->last_pt = 0xFFFF;

  return TRUE;
}

/*
 * Free resources for the object.
 */
static void
gst_rtp_pt_demux_release (GstRtpPtDemux * ptdemux)
{
  GSList *tmppads;
  GSList *walk;

  GST_OBJECT_LOCK (ptdemux);
  tmppads = ptdemux->srcpads;
  ptdemux->srcpads = NULL;
  GST_OBJECT_UNLOCK (ptdemux);

  for (walk = tmppads; walk; walk = g_slist_next (walk)) {
    GstRtpPtDemuxPad *pad = walk->data;

    gst_pad_set_active (pad->pad, FALSE);
    gst_element_remove_pad (GST_ELEMENT_CAST (ptdemux), pad->pad);
    g_free (pad);
  }
  g_slist_free (tmppads);
}

static GstStateChangeReturn
gst_rtp_pt_demux_change_state (GstElement * element, GstStateChange transition)
{
  GstStateChangeReturn ret;
  GstRtpPtDemux *ptdemux;

  ptdemux = GST_RTP_PT_DEMUX (element);

  switch (transition) {
    case GST_STATE_CHANGE_NULL_TO_READY:
      if (gst_rtp_pt_demux_setup (ptdemux) != TRUE)
        ret = GST_STATE_CHANGE_FAILURE;
      break;
    case GST_STATE_CHANGE_READY_TO_PAUSED:
    case GST_STATE_CHANGE_PAUSED_TO_PLAYING:
    default:
      break;
  }

  ret = GST_ELEMENT_CLASS (parent_class)->change_state (element, transition);

  switch (transition) {
    case GST_STATE_CHANGE_PLAYING_TO_PAUSED:
      break;
    case GST_STATE_CHANGE_PAUSED_TO_READY:
    case GST_STATE_CHANGE_READY_TO_NULL:
      gst_rtp_pt_demux_release (ptdemux);
      break;
    default:
      break;
  }

  return ret;
}
