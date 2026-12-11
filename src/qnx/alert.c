/*
 * alert - the traffic-advisory loop, paced by a 100 ms kernel timer pulse.
 *
 * Every tick it asks the tracker for every target extrapolated to now (MsgSend
 * bounded by TimerTimeout), runs the TA tests from the FAA's published TCAS II
 * thresholds, writes TA/CLR lines to the alert log, and tells /dev/annunciator.
 * It measures each tick against its deadline: how late the pulse was, how long the
 * decision took, how many ticks the timer had to drop.
 *
 * The panel asks for the picture with WT_MSG_ALERT_PICTURE; the alerter only ever
 * replies, so a stopped or slow panel cannot hold the loop up.
 */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <math.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <time.h>
#include <unistd.h>

#include "wt_cpr.h"
#include "wt_log.h"
#include "wt_rt.h"

#define WHO "alert"
#define EV_MAX 32
#define NODATA_TICKS 20 /* 2 s without a snapshot: advisories withdrawn */

static struct {
    unsigned period_ms, deadline_ms, snap_timeout_ms;
    uint32_t own;
    double elev_ft;
    wt_alert_mode mode;
    FILE *log;
} cfg = {100, 50, 20, 0, 0.0, WT_MODE_COMBINED, NULL};

static wt_alerter al;
static wt_snapshot snap;
static wt_picture pic;
static wt_ta_geom geo[WT_TRACK_MAX];
static int track_coid = -1, ann_fd = -1;
static wt_level level_sent = WT_LEVEL_NONE;
static bool level_known;
static uint32_t ended_at_tick;

static struct {
    uint32_t ticks, misses, overruns, snap_fail, ann_fail, fail_run;
    uint32_t late_max_us, decide_max_us;     /* this report window */
    uint32_t late_max_all, decide_max_all;   /* since start */
} dl;

static union {
    wt_msg_hdr hdr;
    struct _pulse pulse;
} rx;

static bool get_snapshot(void)
{
    if (track_coid == -1) {
        track_coid = name_open(WT_NAME_TRACK, 0);
        if (track_coid == -1)
            return false;
    }
    wt_msg_hdr req = {WT_MSG_TRACK_SNAPSHOT, WT_IPC_VERSION, 0};
    uint64_t to = (uint64_t)cfg.snap_timeout_ms * 1000000ull;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
    long got = MsgSend(track_coid, &req, sizeof req, &snap, sizeof snap);
    if (got == -1) {
        if (errno != ETIMEDOUT) { /* tracker gone: reconnect next tick */
            name_close(track_coid);
            track_coid = -1;
        }
        return false;
    }
    if (snap.hdr.type != WT_MSG_TRACK_SNAPSHOT || snap.hdr.version != WT_IPC_VERSION ||
        snap.hdr.count > WT_TRACK_MAX)
        return false;
    return true;
}

static void annunciate(wt_level level, const wt_adv_event *newest_ta)
{
    if (ann_fd == -1) {
        ann_fd = open(WT_DEV_ANN, O_WRONLY);
        if (ann_fd == -1) {
            dl.ann_fail++;
            return;
        }
    }
    wt_ann_cmd cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.level = level;
    cmd.n_ta = al.n_ta;
    cmd.src_s = snap.t_src_newest;
    if (newest_ta) {
        cmd.icao = newest_ta->icao;
        cmd.seq = newest_ta->seq;
        cmd.rx_cycles = snap.newest_rx_cycles;
    }
    uint64_t to = 10000000ull;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
    int rc = devctl(ann_fd, DCMD_WT_ANN_SET, &cmd, sizeof cmd, NULL);
    if (rc != EOK) {
        dl.ann_fail++;
        if (rc != ETIMEDOUT) {
            close(ann_fd);
            ann_fd = -1;
        }
        return;
    }
    level_sent = level;
    level_known = true;
}

static void log_events(const wt_adv_event *ev, unsigned nev)
{
    for (unsigned i = 0; i < nev; i++) {
        wt_log_event(cfg.log, &ev[i], snap.t_src_newest, cfg.own, al.sl);
        if (ev[i].kind == WT_EVT_TA_ON)
            wt_trace(WT_EV_TA_ON, ev[i].seq, ev[i].icao);
    }
    if (nev)
        fflush(cfg.log);
}

static void build_picture(unsigned n, wt_level level)
{
    const wt_target_state *own = NULL;
    for (unsigned i = 0; i < n; i++)
        if (snap.s[i].icao == cfg.own)
            own = &snap.s[i];
    pic.hdr.type = WT_MSG_ALERT_PICTURE;
    pic.hdr.version = WT_IPC_VERSION;
    pic.tick = dl.ticks;
    pic.level = level;
    pic.sl = al.sl;
    pic.own_icao = cfg.own;
    pic.own_valid = al.own_valid;
    pic.mode = (uint8_t)al.mode;
    pic.src_s = snap.t_src_newest;
    if (own) {
        pic.own_lat = own->lat;
        pic.own_lon = own->lon;
        pic.own_alt_ft = own->alt_ft;
        double trk = atan2(own->ve_kt, own->vn_kt) * 180.0 / WT_PI;
        pic.own_trk_deg = trk < 0 ? trk + 360.0 : trk;
        pic.own_gs_kt = sqrt(own->ve_kt * own->ve_kt + own->vn_kt * own->vn_kt);
        pic.own_vr_fpm = own->vr_fpm;
    }
    pic.deadline_misses = dl.misses;
    pic.snapshot_failures = dl.snap_fail;
    pic.decide_max_us = dl.decide_max_all;
    pic.late_max_us = dl.late_max_all;

    /* TAs first, then nearest. Simple selection: n <= 256. */
    unsigned m = 0;
    for (int pass = 0; pass < 2 && m < WT_PIC_MAX; pass++) {
        for (unsigned i = 0; i < n && m < WT_PIC_MAX; i++) {
            const wt_target_state *s = &snap.s[i];
            if (s == own || !own)
                continue;
            bool ta = wt_alerter_is_ta(&al, s->icao);
            if ((pass == 0) != ta)
                continue;
            wt_pic_target *p = &pic.t[m++];
            memset(p, 0, sizeof *p);
            p->icao = s->icao;
            memcpy(p->callsign, s->callsign, sizeof p->callsign);
            p->category = s->category;
            p->ta = ta;
            p->proximate = geo[i].proximate;
            p->g = geo[i];
            p->alt_ft = s->alt_ft;
            p->vr_fpm = s->vr_fpm;
        }
    }
    pic.hdr.count = m;
}

static void on_tick(uint64_t expected_ns, int overrun)
{
    uint64_t now = wt_mono_ns();
    uint32_t late_us = now > expected_ns ? (uint32_t)((now - expected_ns) / 1000u) : 0;
    dl.ticks++;
    if (overrun > 0)
        dl.overruns += (uint32_t)overrun;
    wt_trace(WT_EV_TICK, dl.ticks, late_us);

    wt_adv_event ev[EV_MAX];
    unsigned nev = 0, n = 0;
    wt_level level;
    if (get_snapshot()) {
        dl.fail_run = 0;
        n = snap.hdr.count;
        al.data_ended = snap.data_ended != 0;
        /* Hold timers keep running on the alerter's own clock after the stream ends. */
        double t_eval = snap.t_eval;
        if (al.data_ended) {
            if (!ended_at_tick)
                ended_at_tick = dl.ticks;
            t_eval += (double)(dl.ticks - ended_at_tick) * cfg.period_ms / 1000.0;
        } else {
            ended_at_tick = 0;
        }
        nev = wt_alerter_step(&al, snap.s, n, t_eval, ev, EV_MAX, geo);
        level = al.n_ta ? WT_LEVEL_TA : WT_LEVEL_NONE;
        if (level == WT_LEVEL_NONE)
            for (unsigned i = 0; i < n; i++)
                if (geo[i].proximate)
                    level = WT_LEVEL_PROXIMATE;
    } else {
        dl.snap_fail++;
        if (++dl.fail_run < NODATA_TICKS)
            goto done; /* keep the current advisories through a short gap */
        nev = wt_alerter_step(&al, NULL, 0, snap.t_eval, ev, EV_MAX, NULL);
        level = WT_LEVEL_NODATA;
    }
    log_events(ev, nev);

    const wt_adv_event *newest_ta = NULL;
    for (unsigned i = 0; i < nev; i++)
        if (ev[i].kind == WT_EVT_TA_ON)
            newest_ta = &ev[i];
    if (!level_known || level != level_sent || newest_ta)
        annunciate(level, newest_ta);
    build_picture(n, level);

done:;
    uint32_t decide_us = (uint32_t)((wt_mono_ns() - expected_ns) / 1000u);
    wt_trace(WT_EV_DECIDED, dl.ticks, al.n_ta);
    if (decide_us > cfg.deadline_ms * 1000u)
        dl.misses++;
    if (late_us > dl.late_max_us)
        dl.late_max_us = late_us;
    if (decide_us > dl.decide_max_us)
        dl.decide_max_us = decide_us;
    if (late_us > dl.late_max_all)
        dl.late_max_all = late_us;
    if (decide_us > dl.decide_max_all)
        dl.decide_max_all = decide_us;

    if (dl.ticks % (10000u / cfg.period_ms) == 0) {
        fprintf(cfg.log,
                "# alert ticks=%u late_max_us=%u decide_max_us=%u deadline_ms=%u misses=%u "
                "overruns=%u snap_fail=%u ann_fail=%u sl=%d n_ta=%u targets=%u src=%.3f\n",
                dl.ticks, dl.late_max_us, dl.decide_max_us, cfg.deadline_ms, dl.misses,
                dl.overruns, dl.snap_fail, dl.ann_fail, al.sl, al.n_ta, snap.hdr.count,
                snap.t_src_newest);
        fflush(cfg.log);
        dl.late_max_us = dl.decide_max_us = 0;
    }
}

static void usage(void)
{
    fprintf(stderr,
            "usage: alert -o ownship_icao [-m combined|lowalt|tcas] [-e field_elev_ft] [-p prio]\n"
            "             [-i period_ms] [-d deadline_ms] [-l logfile] [-P panel_type] [-u uid]\n"
            "             [-T type]\n"
            "  -m  alert logic: combined (default: lowalt OR tcas thresholds, no ground\n"
            "      inhibit), lowalt (30 s projection zone), tcas (TCAS II v7.1 TA thresholds)\n"
            "  defaults: -m combined -e 0 -p 30 -i 100 -d 50, log to stdout\n");
    exit(2);
}

int main(int argc, char **argv)
{
    int prio = 30, uid = -1, c;
    const char *type = NULL, *panel_type = NULL, *logfile = NULL;
    bool own_set = false;
    while ((c = getopt(argc, argv, "o:m:e:p:i:d:l:P:u:T:")) != -1) {
        switch (c) {
        case 'm':
            if (!wt_mode_parse(optarg, &cfg.mode))
                usage();
            break;
        case 'o': own_set = wt_parse_icao(optarg, &cfg.own); break;
        case 'e': cfg.elev_ft = atof(optarg); break;
        case 'p': prio = atoi(optarg); break;
        case 'i': cfg.period_ms = (unsigned)atoi(optarg); break;
        case 'd': cfg.deadline_ms = (unsigned)atoi(optarg); break;
        case 'l': logfile = optarg; break;
        case 'P': panel_type = optarg; break;
        case 'u': uid = atoi(optarg); break;
        case 'T': type = optarg; break;
        default: usage();
        }
    }
    if (!own_set || cfg.period_ms < 10 || cfg.period_ms > 1000 || cfg.deadline_ms == 0)
        usage();
    cfg.log = stdout;
    if (logfile && !(cfg.log = fopen(logfile, "a"))) {
        wt_log(WHO, "%s: %s", logfile, strerror(errno));
        return 1;
    }
    wt_alerter_init(&al, cfg.own, cfg.elev_ft);
    wt_alerter_set_mode(&al, cfg.mode);

    name_attach_t *att = name_attach(NULL, WT_NAME_ALERT, 0);
    if (!att) {
        wt_log(WHO, "name_attach %s: %s", WT_NAME_ALERT, strerror(errno));
        return 1;
    }
    int self = ConnectAttach(0, 0, att->chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent sev;
    SIGEV_PULSE_INIT(&sev, self, prio, WT_PULSE_TICK, 0);
    timer_t tid;
    if (self == -1 || timer_create(CLOCK_MONOTONIC, &sev, &tid) == -1) {
        wt_log(WHO, "timer: %s", strerror(errno));
        return 1;
    }
    wt_enter_type(WHO, type);
    wt_peer_rule from_panel;
    wt_peer_init(&from_panel, WHO, panel_type, uid);
    if (wt_lock_memory() == -1)
        wt_log(WHO, "mlockall: %s", strerror(errno));
    if (wt_sched_fifo(prio) == -1)
        wt_log(WHO, "SCHED_FIFO %d refused", prio);

    uint64_t period_ns = (uint64_t)cfg.period_ms * 1000000ull;
    uint64_t first = wt_mono_ns() + period_ns;
    struct itimerspec its;
    its.it_value.tv_sec = (time_t)(first / 1000000000ull);
    its.it_value.tv_nsec = (long)(first % 1000000000ull);
    its.it_interval.tv_sec = (time_t)(period_ns / 1000000000ull);
    its.it_interval.tv_nsec = (long)(period_ns % 1000000000ull);
    if (timer_settime(tid, TIMER_ABSTIME, &its, NULL) == -1) {
        wt_log(WHO, "timer_settime: %s", strerror(errno));
        return 1;
    }
    fprintf(cfg.log, "# alert mode %s ownship %06x elev_ft %.0f period_ms %u deadline_ms %u prio %d\n",
            wt_mode_name(cfg.mode), (unsigned)cfg.own, cfg.elev_ft, cfg.period_ms, cfg.deadline_ms,
            prio);
    fflush(cfg.log);

    wt_ham_start(WHO, "alert");
    uint64_t k = 0; /* expiries seen, including overruns */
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
            if (rx.pulse.code == WT_PULSE_TICK) {
                int over = timer_getoverrun(tid);
                if (over < 0)
                    over = 0;
                k += (uint64_t)over;
                on_tick(first + k * period_ns, over);
                k++;
                wt_ham_beat(); /* only the tick path beats: a stuck alert loop is killed */
            } else if (rx.pulse.code == _PULSE_CODE_DISCONNECT) {
                wt_peer_forget(&from_panel, rx.pulse.scoid);
                ConnectDetach(rx.pulse.scoid);
            }
            continue;
        }
        if (rx.hdr.type == _IO_CONNECT) {
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (rx.hdr.type == WT_MSG_ALERT_PICTURE && rx.hdr.version == WT_IPC_VERSION &&
            (size_t)info.msglen == sizeof(wt_msg_hdr)) {
            if (!wt_peer_ok(&from_panel, &info)) {
                MsgError(rcvid, EPERM);
                continue;
            }
            MsgReply(rcvid, EOK, &pic, offsetof(wt_picture, t) + pic.hdr.count * sizeof pic.t[0]);
            continue;
        }
        MsgError(rcvid, rx.hdr.type > _IO_BASE && rx.hdr.type <= _IO_MAX ? ENOSYS : EBADMSG);
    }
}
