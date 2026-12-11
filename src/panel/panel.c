/*
 * panel - Wingtip's cockpit traffic display on QNX Screen.
 *
 * Every period (100 ms by default) the panel asks the alerter for the advisory picture
 * (MsgSend of WT_MSG_ALERT_PICTURE to wingtip/alert, bounded by TimerTimeout), reads the
 * annunciator's state (devctl DCMD_WT_ANN_STATS on /dev/annunciator, read-only), draws the
 * display into a Screen window buffer and posts it.
 *
 * The panel is a client only. The alerter never waits for it, so a stopped, slow or
 * crashed panel cannot delay an alert; the annunciator sounds without it. If the alerter
 * stops answering, the panel says so in red (TFC FAIL) instead of showing old traffic.
 *
 * Screenshots come from Screen itself: screen_read_window() copies what is on the
 * window into a pixmap, which is written as a PPM. -S <dir> takes one when a traffic
 * advisory appears and another 3 s later; SIGUSR1 takes one on demand.
 */
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <inttypes.h>
#include <math.h>
#include <screen/screen.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include "pn_qnx.h"
#include "pn_scene.h"
#include "wt_rt.h"

#define WHO "panel"
#define SHOT_DELAY_NS 3000000000ull

static volatile sig_atomic_t stop_now, shot_wanted;

static void on_signal(int sig)
{
    if (sig == SIGUSR1)
        shot_wanted = 1;
    else
        stop_now = 1;
}

static struct {
    int prio;
    unsigned period_ms;
    unsigned timeout_ms;
    const char *type;
    const char *shot_dir;
    unsigned max_shots;
} cfg = {17, 100, 80, NULL, NULL, 6};

/* ------------------------------------------------------------------------- Screen */

static screen_context_t ctx;
static screen_window_t win;
static int disp_w, disp_h;

static int screen_up(void)
{
    if (screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT) != 0) {
        wt_log(WHO, "screen_create_context: %s", strerror(errno));
        return -1;
    }
    int ndisp = 0;
    if (screen_get_context_property_iv(ctx, SCREEN_PROPERTY_DISPLAY_COUNT, &ndisp) != 0 ||
        ndisp < 1) {
        wt_log(WHO, "no display");
        return -1;
    }
    screen_display_t *disps = calloc((size_t)ndisp, sizeof *disps);
    if (!disps)
        return -1;
    screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DISPLAYS, (void **)disps);
    int size[2] = {0, 0};
    screen_get_display_property_iv(disps[0], SCREEN_PROPERTY_SIZE, size);
    free(disps);
    if (size[0] <= 0 || size[1] <= 0) {
        wt_log(WHO, "display has no size");
        return -1;
    }
    disp_w = size[0];
    disp_h = size[1];

    if (screen_create_window(&win, ctx) != 0) {
        wt_log(WHO, "screen_create_window: %s", strerror(errno));
        return -1;
    }
    int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    int format = SCREEN_FORMAT_RGBX8888;
    int z = 10;
    const char *id = "wingtip-panel";
    if (screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage) != 0 ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &format) != 0 ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, size) != 0 ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, size) != 0 ||
        screen_set_window_property_iv(win, SCREEN_PROPERTY_ZORDER, &z) != 0) {
        wt_log(WHO, "window properties: %s", strerror(errno));
        return -1;
    }
    screen_set_window_property_cv(win, SCREEN_PROPERTY_ID_STRING, (int)strlen(id), id);
    if (screen_create_window_buffers(win, 2) != 0) {
        wt_log(WHO, "screen_create_window_buffers: %s", strerror(errno));
        return -1;
    }
    wt_log(WHO, "window %dx%d RGBX8888, 2 buffers", disp_w, disp_h);
    return 0;
}

static int canvas_of(screen_buffer_t buf, pn_canvas *c)
{
    void *ptr = NULL;
    int stride = 0, size[2] = {0, 0};
    if (screen_get_buffer_property_pv(buf, SCREEN_PROPERTY_POINTER, &ptr) != 0 ||
        screen_get_buffer_property_iv(buf, SCREEN_PROPERTY_STRIDE, &stride) != 0 ||
        screen_get_buffer_property_iv(buf, SCREEN_PROPERTY_BUFFER_SIZE, size) != 0 || !ptr)
        return -1;
    c->px = ptr;
    c->w = size[0];
    c->h = size[1];
    c->stride = stride / 4;
    return 0;
}

/* Screen's own copy of what is on the window, written as a binary PPM. */
static int screenshot(const char *path)
{
    screen_pixmap_t pix = NULL;
    screen_buffer_t pbuf = NULL;
    int rc = -1;
    int usage = SCREEN_USAGE_READ | SCREEN_USAGE_NATIVE;
    int format = SCREEN_FORMAT_RGBX8888;
    int size[2] = {disp_w, disp_h};
    pn_canvas c;
    FILE *f = NULL;

    if (screen_create_pixmap(&pix, ctx) != 0)
        goto out;
    if (screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_USAGE, &usage) != 0 ||
        screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_FORMAT, &format) != 0 ||
        screen_set_pixmap_property_iv(pix, SCREEN_PROPERTY_BUFFER_SIZE, size) != 0 ||
        screen_create_pixmap_buffer(pix) != 0 ||
        screen_get_pixmap_property_pv(pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&pbuf) != 0)
        goto out;
    if (screen_read_window(win, pbuf, 0, NULL, 0) != 0)
        goto out;
    if (canvas_of(pbuf, &c) != 0)
        goto out;
    f = fopen(path, "wb");
    if (!f)
        goto out;
    fprintf(f, "P6\n%d %d\n255\n", c.w, c.h);
    unsigned char *row = malloc((size_t)c.w * 3);
    if (!row)
        goto out;
    for (int y = 0; y < c.h; y++) {
        const uint32_t *src = c.px + (size_t)y * (size_t)c.stride;
        for (int x = 0; x < c.w; x++) {
            row[3 * x] = (unsigned char)(src[x] >> 16);
            row[3 * x + 1] = (unsigned char)(src[x] >> 8);
            row[3 * x + 2] = (unsigned char)src[x];
        }
        fwrite(row, 1, (size_t)c.w * 3, f);
    }
    free(row);
    rc = ferror(f) ? -1 : 0;
out:
    if (rc != 0)
        wt_log(WHO, "screenshot %s failed: %s", path, strerror(errno));
    if (f && fclose(f) != 0)
        rc = -1;
    if (pix)
        screen_destroy_pixmap(pix);
    return rc;
}

/* ------------------------------------------------------------------------ the links */

static int alert_coid = -1;
static bool alert_ever_up;
static uint64_t last_good_ns;
static wt_picture pic;

/* One picture from the alerter, bounded by cfg.timeout_ms. */
static pn_link fetch_picture(pn_view *v, uint64_t now)
{
    if (alert_coid < 0) {
        alert_coid = name_open(WT_NAME_ALERT, 0);
        if (alert_coid < 0)
            return alert_ever_up ? PN_LINK_LOST : PN_LINK_WAIT;
        wt_log(WHO, "connected to %s", WT_NAME_ALERT);
    }
    wt_msg_hdr ask = {WT_MSG_ALERT_PICTURE, WT_IPC_VERSION, 0};
    uint64_t to = (uint64_t)cfg.timeout_ms * 1000000ull;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
    long got = MsgSend(alert_coid, &ask, sizeof ask, &pic, sizeof pic);
    if (got < 0) {
        int e = errno;
        static int last_err;
        if (e != last_err)
            wt_log(WHO, "picture from %s: %s", WT_NAME_ALERT, strerror(e));
        last_err = e;
        if (e != ETIMEDOUT) { /* gone, refused or broken: reconnect next time */
            name_close(alert_coid);
            alert_coid = -1;
        }
        return alert_ever_up ? PN_LINK_LOST : PN_LINK_WAIT;
    }
    /* MsgSend returns the reply status (EOK); the reply length is what the alerter sent,
     * at most sizeof pic. Check the header and the item count before using it. */
    size_t len = offsetof(wt_picture, t) + (size_t)pic.hdr.count * sizeof pic.t[0];
    if (!pn_picture_ok(&pic, len > sizeof pic ? 0 : len)) {
        wt_log(WHO, "bad picture (type %u version %u count %u)", pic.hdr.type, pic.hdr.version,
               pic.hdr.count);
        return alert_ever_up ? PN_LINK_LOST : PN_LINK_WAIT;
    }
    pn_from_picture(&pic, v);
    alert_ever_up = true;
    last_good_ns = now;
    return PN_LINK_UP;
}

static int ann_fd = -1;

static void fetch_audio(pn_view *v)
{
    if (ann_fd < 0) {
        ann_fd = open(WT_DEV_ANN, O_RDONLY);
        if (ann_fd < 0) {
            v->audio = PN_AUDIO_UNKNOWN;
            return;
        }
    }
    wt_ann_stats st;
    int rc = devctl(ann_fd, DCMD_WT_ANN_STATS, &st, sizeof st, NULL);
    if (rc != EOK) {
        close(ann_fd);
        ann_fd = -1;
        v->audio = PN_AUDIO_UNKNOWN;
        return;
    }
    v->audio = st.speaker ? PN_AUDIO_SPEAKER : PN_AUDIO_EVENT;
    v->chimes = st.chimes;
    v->ann_level = st.level;
}

/* ------------------------------------------------------------------------- main */

static void usage(void)
{
    fprintf(stderr,
            "usage: panel [-T type] [-p prio] [-r period_ms] [-t timeout_ms] [-S shot_dir]\n"
            "             [-n max_shots]\n"
            "  -T  secpol type to enter (default: stay in the launch type)\n"
            "  -p  SCHED_FIFO priority (default 17)\n"
            "  -r  redraw period in ms (default 100)\n"
            "  -t  how long to wait for the alerter's reply, ms (default 80)\n"
            "  -S  write Screen screenshots (PPM) here: at each new traffic advisory and 3 s\n"
            "      later, and on SIGUSR1\n"
            "  -n  at most this many automatic screenshots (default 6)\n");
}

static void describe(const pn_view *v, char *out, size_t len)
{
    int lead = pn_lead_ta(v);
    if (lead < 0) {
        snprintf(out, len, "level=%u targets=%u", v->level, v->n);
        return;
    }
    char name[16], co[48], why[32];
    pn_target_name(&v->t[lead], name, sizeof name);
    pn_callout(&v->t[lead], v->own_trk_deg, co, sizeof co);
    pn_reason(&v->t[lead], why, sizeof why);
    snprintf(out, len, "level=%u TA %s %s rel_alt=%+.0fft %s trip=%s", v->level, name, co,
             v->t[lead].rel_alt_ft, why, pn_trip_name(&v->t[lead]));
}

static void take_shot(const pn_view *v, const char *why, unsigned *seq)
{
    char path[512], txt[512], d[160];
    (*seq)++;
    snprintf(path, sizeof path, "%s/panel-%02u-%s-src%.1f.ppm", cfg.shot_dir, *seq, why,
             v->src_s);
    if (screenshot(path) != 0)
        return;
    describe(v, d, sizeof d);
    snprintf(txt, sizeof txt, "%.*s.txt", (int)(strlen(path) - 4), path);
    FILE *f = fopen(txt, "w");
    if (f) {
        fprintf(f, "screenshot %s\nsource screen_read_window() on the panel window, %dx%d\n",
                path, disp_w, disp_h);
        fprintf(f, "src_s %.3f tick %u mode %s sl %d\n%s\n", v->src_s, v->tick,
                pn_mode_name(v->mode), v->sl, d);
        fclose(f);
    }
    wt_log(WHO, "screenshot %s (%s)", path, d);
}

int main(int argc, char **argv)
{
    int opt;
    while ((opt = getopt(argc, argv, "T:p:r:t:S:n:h")) != -1) {
        switch (opt) {
        case 'T': cfg.type = optarg; break;
        case 'p': cfg.prio = atoi(optarg); break;
        case 'r': cfg.period_ms = (unsigned)strtoul(optarg, NULL, 10); break;
        case 't': cfg.timeout_ms = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'S': cfg.shot_dir = optarg; break;
        case 'n': cfg.max_shots = (unsigned)strtoul(optarg, NULL, 10); break;
        default: usage(); return opt == 'h' ? 0 : 2;
        }
    }
    if (cfg.period_ms < 20 || cfg.period_ms > 2000 || cfg.timeout_ms < 5 ||
        cfg.timeout_ms >= cfg.period_ms) {
        wt_log(WHO, "period 20-2000 ms, timeout shorter than the period");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    wt_enter_type(WHO, cfg.type);

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);

    if (screen_up() != 0)
        return 1;
    if (wt_lock_memory() != 0)
        wt_log(WHO, "mlockall refused: %s (continuing)", strerror(errno));
    if (wt_sched_fifo(cfg.prio) != 0)
        wt_log(WHO, "SCHED_FIFO %d refused: %s (continuing at the launch priority)", cfg.prio,
               strerror(errno));
    /* A panel that is alive but stuck (a hung Screen call, say) shows a frozen picture:
     * HAM kills it after 3 missed 1 s beats and SLM starts it again. */
    wt_ham_start(WHO, "panel");

    static pn_view v;
    memset(&v, 0, sizeof v);
    double scale = 0;
    uint32_t prev_level = 0;
    pn_link prev_link = PN_LINK_WAIT;
    uint32_t prev_lead = 0;
    unsigned shots = 0, auto_shots = 0;
    uint64_t follow_shot_at = 0;
    uint64_t frames = 0, draw_max_us = 0, post_max_us = 0, draw_sum_us = 0;
    uint64_t period = (uint64_t)cfg.period_ms * 1000000ull;
    uint64_t next = wt_mono_ns(), report_at = next + 10000000000ull;

    wt_log(WHO, "drawing every %u ms at FIFO %d%s%s", cfg.period_ms, cfg.prio,
           cfg.shot_dir ? ", screenshots to " : "", cfg.shot_dir ? cfg.shot_dir : "");

    while (!stop_now) {
        wt_ham_beat();
        uint64_t t0 = wt_mono_ns();
        v.link = fetch_picture(&v, t0);
        v.link_age_s = alert_ever_up ? (double)(t0 - last_good_ns) / 1e9 : 0;
        fetch_audio(&v);
        if (v.link != PN_LINK_UP)
            v.n = 0; /* never draw traffic the alerter has not just confirmed */
        scale = pn_range_pick(&v, scale);

        screen_buffer_t bufs[2] = {NULL, NULL};
        pn_canvas c;
        if (screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS,
                                          (void **)bufs) != 0 ||
            canvas_of(bufs[0], &c) != 0) {
            wt_log(WHO, "no render buffer: %s", strerror(errno));
            break;
        }
        pn_draw(&c, &v, scale);
        uint64_t t1 = wt_mono_ns();
        int rect[4] = {0, 0, c.w, c.h};
        if (screen_post_window(win, bufs[0], 1, rect, SCREEN_WAIT_IDLE) != 0) {
            wt_log(WHO, "screen_post_window: %s", strerror(errno));
            break;
        }
        uint64_t t2 = wt_mono_ns();
        uint64_t draw_us = (t1 - t0) / 1000u, post_us = (t2 - t1) / 1000u;
        frames++;
        draw_sum_us += draw_us;
        if (draw_us > draw_max_us)
            draw_max_us = draw_us;
        if (post_us > post_max_us)
            post_max_us = post_us;

        /* What changed on the glass, for the log. */
        int lead = pn_lead_ta(&v);
        uint32_t lead_icao = lead >= 0 ? v.t[lead].icao : 0;
        if (v.link != prev_link)
            wt_log(WHO, "alerter link %s",
                   v.link == PN_LINK_UP ? "up" : v.link == PN_LINK_WAIT ? "waiting" : "LOST");
        if (v.link == PN_LINK_UP && (v.level != prev_level || lead_icao != prev_lead)) {
            char d[160];
            describe(&v, d, sizeof d);
            wt_log(WHO, "on glass src=%.3f tick=%u %s (fetch+draw %.1f ms, post %.1f ms)",
                   v.src_s, v.tick, d, draw_us / 1000.0, post_us / 1000.0);
        }

        if (cfg.shot_dir) {
            bool new_ta = v.link == PN_LINK_UP && v.level == 2 && lead_icao != 0 &&
                          (prev_level != 2 || lead_icao != prev_lead);
            if (new_ta && auto_shots < cfg.max_shots) {
                take_shot(&v, "ta", &shots);
                auto_shots++;
                follow_shot_at = t2 + SHOT_DELAY_NS;
            } else if (follow_shot_at && t2 >= follow_shot_at) {
                follow_shot_at = 0;
                if (v.level == 2 && auto_shots < cfg.max_shots) {
                    take_shot(&v, "ta3s", &shots);
                    auto_shots++;
                }
            }
            if (shot_wanted) {
                shot_wanted = 0;
                take_shot(&v, "req", &shots);
            }
        }
        prev_level = v.link == PN_LINK_UP ? v.level : 0;
        prev_lead = lead_icao;
        prev_link = v.link;

        if (t2 >= report_at) {
            wt_log(WHO, "frames=%" PRIu64 " draw_mean=%.1fms draw_max=%.1fms post_max=%.1fms",
                   frames, draw_sum_us / 1000.0 / (double)frames, draw_max_us / 1000.0,
                   post_max_us / 1000.0);
            report_at += 10000000000ull;
        }

        next += period;
        uint64_t now = wt_mono_ns();
        if (next < now) /* a frame ran long: skip ahead, never burst */
            next = now + period - (now - next) % period;
        struct timespec ts = {(time_t)(next / 1000000000ull), (long)(next % 1000000000ull)};
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR && !stop_now)
            ;
    }

    wt_log(WHO, "stopping after %" PRIu64 " frames", frames);
    if (alert_coid >= 0)
        name_close(alert_coid);
    if (ann_fd >= 0)
        close(ann_fd);
    screen_destroy_window(win);
    screen_destroy_context(ctx);
    return 0;
}
