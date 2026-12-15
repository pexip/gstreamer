/* GStreamer
 * Copyright (C) 2024 Pexip (http://pexip.com/)
 *   @author: Mikhail Baranov <mikhail.baranov@pexip.com>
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

#ifndef __RTP_TWCC_STATS_H__
#define __RTP_TWCC_STATS_H__

#include <gst/gst.h>
#include <gst/rtp/rtp.h>
#include "rtpstats.h"

typedef enum
{
  RTP_TWCC_FECBLOCK_PKT_UNKNOWN,
  RTP_TWCC_FECBLOCK_PKT_LOST,
  RTP_TWCC_FECBLOCK_PKT_RECOVERED,
  RTP_TWCC_FECBLOCK_PKT_RECEIVED,
} TWCCPktState;

struct _TWCCStatsManager;
typedef struct _TWCCStatsManager TWCCStatsManager;

/* TWCC seqnums [first, last], in wrapping seqnum space. */
typedef struct
{
  guint16 first;
  guint16 last;
} TWCCSeqnumRange;

TWCCStatsManager *rtp_twcc_stats_manager_new (GObject * parent);
void rtp_twcc_stats_manager_free (TWCCStatsManager * stats_manager);

void rtp_twcc_stats_sent_pkt (TWCCStatsManager * stats_manager,
    RTPPacketInfo * pinfo, GstRTPBuffer * rtp, guint16 twcc_seqnum, guint size);

void rtp_twcc_stats_set_sock_ts (TWCCStatsManager * stats_manager,
    guint16 seqnum, GstClockTime sock_ts);

void rtp_twcc_manager_tx_start_feedback (TWCCStatsManager * stats_manager);
gboolean rtp_twcc_stats_pkt_feedback (TWCCStatsManager * stats_manager,
    guint16 seqnum, GstClockTime remote_ts, GstClockTime current_time,
    TWCCPktState status);
void rtp_twcc_manager_tx_end_feedback (TWCCStatsManager * stats_manager);

GstStructure *rtp_twcc_stats_do_stats (TWCCStatsManager * stats_manager,
    GstClockTime stats_window_size, GstClockTime stats_window_delay);

/* Look for packets lost in the gap between the previous feedback and this
   one, and set what the next feedback is expected to start with.
   trusted_count: the number of statuses from base_seqnum on that the caller
   believes; the next feedback is expected at base_seqnum + trusted_count.
   history: the send history range the caller based trusted_count on, or
   NULL when nothing is in the send history (no losses can be marked). */
void rtp_twcc_stats_check_for_lost_packets (TWCCStatsManager * statsman,
    guint16 base_seqnum, guint16 trusted_count, guint8 fb_pkt_count,
    const TWCCSeqnumRange * history);

/* Account for a feedback that covers none of the packets in the send
   history: it is counted, so the next feedback is seen as consecutive, but
   no losses are inferred from it and the seqnum expectation is kept. */
void rtp_twcc_stats_skip_feedback (TWCCStatsManager * statsman,
    guint8 fb_pkt_count);

guint rtp_twcc_stats_queue_len (TWCCStatsManager * stats_manager);

/* Returns FALSE when nothing has been sent (or everything was evicted),
   otherwise fills range with the first and last TWCC seqnum still in the
   send history. */
gboolean rtp_twcc_stats_history_seqnum_range (TWCCStatsManager * stats_manager,
    TWCCSeqnumRange * range);

/* Whether seqnum is in [first, last], in wrapping TWCC seqnum space. */
gboolean rtp_twcc_stats_seqnum_in_range (guint16 seqnum, guint16 first,
    guint16 last);

#endif /* __RTP_TWCC_STATS_H__ */
