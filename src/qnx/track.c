/*
 * track - the traffic table, served over native message passing.
 *
 *   WT_MSG_TRACK_FEED      from decode only: a batch of decoded frames
 *   WT_MSG_TRACK_SNAPSHOT  from alert only:  every target extrapolated to "now"
 *
 * One thread: QNX priority inheritance runs it at the priority of whoever sent
 * the message, so a feed from the budgeted decoder runs at the decoder's priority
 * and a snapshot request from the alerter at the alerter's.
 *
 * "Now" in source time is the newest frame's source time plus the wall time since
 * it arrived, so tracks keep aging and coasting when frames stop.
 */
#include <errno.h>
#include <getopt.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>

#include "wt_rt.h"

#define WHO "track"

static wt_track_table tt;
static wt_snapshot snap;
static double src_newest = -1.0;
static uint64_t arrival_newest_ns, rx_cycles_newest;
static uint32_t seq_newest;
static bool data_ended;
static uint64_t n_feed, n_snap, n_bad_msg;

static union {
    wt_msg_hdr hdr;
    struct _pulse pulse;
    struct _io_connect conn;
    wt_feed_msg feed;
} rx;

static void apply_feed(int rcvid, const struct _msg_info *info)
{
    size_t want = sizeof rx.feed.hdr + (size_t)rx.feed.hdr.count * sizeof rx.feed.item[0];
    if (rx.feed.hdr.count == 0 || rx.feed.hdr.count > WT_FEED_MAX || (size_t)info->msglen != want) {
        n_bad_msg++;
        MsgError(rcvid, EBADMSG);
        return;
    }
    for (unsigned i = 0; i < rx.feed.hdr.count; i++) {
        const wt_feed_item *it = &rx.feed.item[i];
        if (it->flags & WT_RF_FLAG_EOS) {
            data_ended = true;
            continue;
        }
        data_ended = false;
        double t = (double)it->src_ticks / WT_TICKS_PER_S;
        wt_tt_apply(&tt, &it->m, t, it->seq);
        if (t >= src_newest) {
            src_newest = t;
            arrival_newest_ns = it->rx_ns;
            rx_cycles_newest = it->rx_cycles;
            seq_newest = it->seq;
        }
    }
    n_feed++;
    wt_trace(WT_EV_TRACKED, rx.feed.item[rx.feed.hdr.count - 1].seq, rx.feed.hdr.count);
    MsgReply(rcvid, EOK, NULL, 0);
}

static void send_snapshot(int rcvid, const struct _msg_info *info)
{
    if ((size_t)info->msglen != sizeof(wt_msg_hdr)) {
        n_bad_msg++;
        MsgError(rcvid, EBADMSG);
        return;
    }
    unsigned n = 0;
    double now = 0.0;
    if (src_newest >= 0.0) {
        /* After the stream ended nothing is projected past the newest frame. */
        now = src_newest;
        if (!data_ended)
            now += (double)(wt_mono_ns() - arrival_newest_ns) / 1e9;
        wt_tt_age(&tt, now, WT_TRACK_DROP_S);
        for (unsigned i = 0; i < tt.count; i++)
            if (wt_tt_state(&tt.t[i], now, WT_TRACK_COAST_S, &snap.s[n]))
                n++;
    }
    snap.hdr.type = WT_MSG_TRACK_SNAPSHOT;
    snap.hdr.version = WT_IPC_VERSION;
    snap.hdr.count = n;
    snap.t_eval = now;
    snap.t_src_newest = src_newest;
    snap.newest_rx_cycles = rx_cycles_newest;
    snap.newest_seq = seq_newest;
    snap.data_ended = data_ended;
    snap.st = tt.st;
    n_snap++;
    MsgReply(rcvid, EOK, &snap, offsetof(wt_snapshot, s) + n * sizeof snap.s[0]);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: track [-p prio] [-D decode_type] [-A alert_type] [-u uid] [-T secpol_type]\n"
            "  -p  SCHED_FIFO priority while idle (default 24)\n"
            "  -D/-A  secpol types allowed to feed / to ask for snapshots\n"
            "  -u  without a policy: only this uid may send (default: any)\n");
    exit(2);
}

int main(int argc, char **argv)
{
    int prio = 24, uid = -1, c;
    const char *type = NULL, *decode_type = NULL, *alert_type = NULL;
    while ((c = getopt(argc, argv, "p:D:A:u:T:")) != -1) {
        switch (c) {
        case 'p': prio = atoi(optarg); break;
        case 'D': decode_type = optarg; break;
        case 'A': alert_type = optarg; break;
        case 'u': uid = atoi(optarg); break;
        case 'T': type = optarg; break;
        default: usage();
        }
    }
    wt_tt_init(&tt);
    name_attach_t *att = name_attach(NULL, WT_NAME_TRACK, 0);
    if (!att) {
        wt_log(WHO, "name_attach %s: %s", WT_NAME_TRACK, strerror(errno));
        return 1;
    }
    wt_enter_type(WHO, type);
    wt_peer_rule from_decode, from_alert;
    wt_peer_init(&from_decode, WHO, decode_type, uid);
    wt_peer_init(&from_alert, WHO, alert_type, uid);
    if (wt_lock_memory() == -1)
        wt_log(WHO, "mlockall: %s", strerror(errno));
    if (wt_sched_fifo(prio) == -1)
        wt_log(WHO, "SCHED_FIFO %d refused", prio);
    wt_log(WHO, "serving %s", WT_NAME_TRACK);

    for (;;) {
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, &rx, sizeof rx, &info);
        if (rcvid == -1) {
            if (errno == EINTR)
                continue;
            wt_log(WHO, "MsgReceive: %s", strerror(errno));
            return 1;
        }
        if (rcvid == 0) {
            if (rx.pulse.code == _PULSE_CODE_DISCONNECT) {
                wt_peer_forget(&from_decode, rx.pulse.scoid);
                wt_peer_forget(&from_alert, rx.pulse.scoid);
                ConnectDetach(rx.pulse.scoid);
            }
            continue;
        }
        if (rx.hdr.type == _IO_CONNECT) { /* name_open() */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (rx.hdr.type > _IO_BASE && rx.hdr.type <= _IO_MAX) {
            MsgError(rcvid, ENOSYS);
            continue;
        }
        if ((size_t)info.msglen < sizeof(wt_msg_hdr) || rx.hdr.version != WT_IPC_VERSION) {
            n_bad_msg++;
            MsgError(rcvid, EBADMSG);
            continue;
        }
        switch (rx.hdr.type) {
        case WT_MSG_TRACK_FEED:
            if (!wt_peer_ok(&from_decode, &info)) {
                MsgError(rcvid, EPERM);
                break;
            }
            apply_feed(rcvid, &info);
            break;
        case WT_MSG_TRACK_SNAPSHOT:
            if (!wt_peer_ok(&from_alert, &info)) {
                MsgError(rcvid, EPERM);
                break;
            }
            send_snapshot(rcvid, &info);
            break;
        default:
            n_bad_msg++;
            MsgError(rcvid, ENOSYS);
        }
    }
}
