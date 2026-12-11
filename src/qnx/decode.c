/*
 * decode - turns raw 1090 MHz frames from /dev/rf1090 into typed ADS-B messages
 * for the tracker.
 *
 * This is the process that parses untrusted radio input, so it is fenced in two
 * ways: it runs in its own secpol type (it may open /dev/rf1090 and send to
 * wingtip/track, nothing else), and it runs under SCHED_SPORADIC, so a frame flood
 * (dense airspace or a spoofer) spends a fixed budget per period at its normal
 * priority and the rest at a low background priority, where it cannot delay the
 * alerter.
 */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <unistd.h>

#include "wt_rt.h"

#define WHO "decode"
#define READ_FRAMES 64

typedef struct {
    uint64_t frames, decoded, crc_bad, not_es, sends, send_fail;
} decode_stats;

static decode_stats ds;

static int connect_track(const char *name)
{
    for (;;) {
        int coid = name_open(name, 0);
        if (coid != -1)
            return coid;
        usleep(200000);
    }
}

static void usage(void)
{
    fprintf(stderr,
            "usage: decode [-d dev] [-p prio] [-l low_prio] [-b budget_ms] [-r period_ms]\n"
            "              [-T secpol_type] [-q]\n"
            "  defaults: -d %s -p 18 -l 8 -b 20 -r 100 (SCHED_SPORADIC)\n"
            "  -q  no periodic statistics line\n",
            WT_DEV_RF);
    exit(2);
}

int main(int argc, char **argv)
{
    const char *dev = WT_DEV_RF, *type = NULL;
    int prio = 18, low = 8, c;
    unsigned budget = 20, period = 100;
    bool quiet = false;
    while ((c = getopt(argc, argv, "d:p:l:b:r:T:q")) != -1) {
        switch (c) {
        case 'd': dev = optarg; break;
        case 'p': prio = atoi(optarg); break;
        case 'l': low = atoi(optarg); break;
        case 'b': budget = (unsigned)atoi(optarg); break;
        case 'r': period = (unsigned)atoi(optarg); break;
        case 'T': type = optarg; break;
        case 'q': quiet = true; break;
        default: usage();
        }
    }
    if (budget == 0 || period == 0 || budget > period || low >= prio)
        usage();

    int fd = open(dev, O_RDONLY);
    if (fd == -1) {
        wt_log(WHO, "open %s: %s", dev, strerror(errno));
        return 1;
    }
    int coid = connect_track(WT_NAME_TRACK);
    /* Drop into the decoder's own type only after the two connections it needs. */
    wt_enter_type(WHO, type);
    if (wt_lock_memory() == -1)
        wt_log(WHO, "mlockall: %s", strerror(errno));
    if (wt_sched_sporadic(prio, low, budget, period, 8) == -1)
        wt_log(WHO, "SCHED_SPORADIC %d/%d %u/%u ms refused: %s", prio, low, budget, period,
               strerror(errno));
    else
        wt_log(WHO, "SCHED_SPORADIC prio %d (low %d), budget %u ms every %u ms", prio, low,
               budget, period);

    static wt_rf_frame in[READ_FRAMES];
    static wt_feed_msg out;
    uint64_t next_report = wt_mono_ns() + 10000000000ull;

    wt_ham_start(WHO, "decode");
    for (;;) {
        /* The read waits at most 500 ms so the heartbeat keeps going when the air is
         * quiet; rf1090 answers the timed-out read with EINTR. */
        wt_ham_beat();
        uint64_t wait_ns = 500000000ull;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_REPLY | _NTO_TIMEOUT_SEND, NULL, &wait_ns,
                     NULL);
        ssize_t got = read(fd, in, sizeof in);
        if (got == -1) {
            if (errno == EINTR || errno == ETIMEDOUT)
                continue;
            wt_log(WHO, "read %s: %s", dev, strerror(errno));
            return 1;
        }
        unsigned n = (unsigned)((size_t)got / sizeof in[0]);
        unsigned k = 0;
        for (unsigned i = 0; i < n; i++) {
            wt_feed_item *it = &out.item[k];
            if (in[i].flags & WT_RF_FLAG_EOS) {
                memset(it, 0, sizeof *it);
                it->seq = in[i].seq;
                it->flags = WT_RF_FLAG_EOS;
                it->rx_ns = in[i].rx_ns;
                k++;
                continue;
            }
            ds.frames++;
            wt_dec_status s = wt_adsb_decode(&in[i].frame, &it->m);
            if (s == WT_DEC_BAD_CRC) {
                ds.crc_bad++;
                continue;
            }
            if (s != WT_DEC_OK) {
                ds.not_es++;
                continue;
            }
            ds.decoded++;
            it->seq = in[i].seq;
            it->flags = 0;
            it->src_ticks = in[i].src_ticks;
            it->rx_cycles = in[i].rx_cycles;
            it->rx_ns = in[i].rx_ns;
            wt_trace(WT_EV_DECODED, it->seq, it->m.icao);
            k++;
        }
        if (k > 0) {
            out.hdr.type = WT_MSG_TRACK_FEED;
            out.hdr.version = WT_IPC_VERSION;
            out.hdr.count = k;
            size_t len = sizeof out.hdr + k * sizeof out.item[0];
            ds.sends++;
            if (MsgSend(coid, &out, len, NULL, 0) == -1) {
                /* Tracker restarted (HAM/SLM) or refused us: reconnect, drop this batch. */
                ds.send_fail++;
                wt_log(WHO, "send to %s: %s; reconnecting", WT_NAME_TRACK, strerror(errno));
                name_close(coid);
                coid = connect_track(WT_NAME_TRACK);
            }
        }
        if (!quiet && wt_mono_ns() >= next_report) {
            next_report += 10000000000ull;
            printf("# decode frames=%llu decoded=%llu crc_bad=%llu not_es=%llu sends=%llu "
                   "send_fail=%llu\n",
                   (unsigned long long)ds.frames, (unsigned long long)ds.decoded,
                   (unsigned long long)ds.crc_bad, (unsigned long long)ds.not_es,
                   (unsigned long long)ds.sends, (unsigned long long)ds.send_fail);
            fflush(stdout);
        }
    }
}
