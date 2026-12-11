/*
 * annunciator - resource manager for /dev/annunciator: the audible traffic alert.
 *
 * devctl(DCMD_WT_ANN_SET) from the alerter only (checked by secpol type, or uid
 * without a policy) sets the level. A new TA starts the Wingtip chime: two notes,
 * high then low, played twice, on the x86 PC speaker (PIT channel 2 + port 0x61).
 * The chime runs on its own thread, so the devctl returns at once and the alerter
 * never waits for sound. Without -s, or if I/O privilege is refused, each chime is
 * a tone event line on stdout instead.
 *
 * read() gives one text line with the current state.
 */
#include <errno.h>
#include <getopt.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <hw/inout.h>
struct _iofunc_ocb;
#define RESMGR_OCB_T struct _iofunc_ocb
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>

#include "wt_rt.h"

#define WHO "annunciator"

#define PIT_HZ 1193182u
#define PORT_PIT_CH2 0x42
#define PORT_PIT_CMD 0x43
#define PORT_SPEAKER 0x61

/* The Wingtip chime: high-low twice. */
static const struct {
    unsigned hz, ms;
} chime[] = {{1320, 170}, {880, 170}, {0, 110}, {1320, 170}, {880, 230}};

static struct {
    pthread_mutex_t mx;
    pthread_cond_t cv;
    unsigned pending; /* chimes requested, not yet started */
    wt_ann_cmd last;
    wt_ann_stats st;
} ann = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, {0, 0, 0, 0, 0.0, 0}, {0}};

static bool want_speaker;
static wt_peer_rule from_alert;
static iofunc_attr_t attr;
static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;

static void sleep_ms(unsigned ms)
{
    struct timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    while (clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, &ts) == EINTR) {
    }
}

static void speaker_note(unsigned hz)
{
    if (hz == 0) {
        out8(PORT_SPEAKER, (uint8_t)(in8(PORT_SPEAKER) & ~0x03u));
        return;
    }
    unsigned div = PIT_HZ / hz;
    out8(PORT_PIT_CMD, 0xB6); /* channel 2, lobyte/hibyte, mode 3 (square wave) */
    out8(PORT_PIT_CH2, (uint8_t)(div & 0xFFu));
    out8(PORT_PIT_CH2, (uint8_t)(div >> 8));
    out8(PORT_SPEAKER, (uint8_t)(in8(PORT_SPEAKER) | 0x03u)); /* gate + speaker data */
}

static void *chime_thread(void *arg)
{
    (void)arg;
    bool speaker = false;
    if (want_speaker) {
        if (ThreadCtl(_NTO_TCTL_IO, 0) == -1 || mmap_device_io(2, PORT_PIT_CH2) == MAP_DEVICE_FAILED ||
            mmap_device_io(1, PORT_SPEAKER) == MAP_DEVICE_FAILED)
            wt_log(WHO, "no I/O privilege (%s): tone events only", strerror(errno));
        else
            speaker = true;
    }
    pthread_mutex_lock(&ann.mx);
    ann.st.speaker = speaker;
    for (;;) {
        while (ann.pending == 0)
            pthread_cond_wait(&ann.cv, &ann.mx);
        ann.pending = 0;
        ann.st.chimes++;
        wt_ann_cmd cmd = ann.last;
        pthread_mutex_unlock(&ann.mx);

        printf("TONE TA %06x src=%.3f seq=%u n_ta=%u %s\n", (unsigned)cmd.icao, cmd.src_s,
               (unsigned)cmd.seq, (unsigned)cmd.n_ta, speaker ? "speaker" : "event");
        fflush(stdout);
        if (speaker) {
            for (unsigned i = 0; i < sizeof chime / sizeof chime[0]; i++) {
                speaker_note(chime[i].hz);
                sleep_ms(chime[i].ms);
            }
            speaker_note(0);
        }
        pthread_mutex_lock(&ann.mx);
    }
    return NULL;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT)
        return status;

    if (msg->i.dcmd == DCMD_WT_ANN_STATS) {
        wt_ann_stats *out = _DEVCTL_DATA(msg->o);
        pthread_mutex_lock(&ann.mx);
        *out = ann.st;
        pthread_mutex_unlock(&ann.mx);
        memset(&msg->o, 0, sizeof msg->o);
        msg->o.nbytes = sizeof *out;
        return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + sizeof *out);
    }
    if (msg->i.dcmd != DCMD_WT_ANN_SET)
        return ENOSYS;
    if (msg->i.nbytes < sizeof(wt_ann_cmd))
        return EINVAL;
    if (!wt_peer_ok(&from_alert, &ctp->info)) {
        pthread_mutex_lock(&ann.mx);
        ann.st.refused++;
        pthread_mutex_unlock(&ann.mx);
        return EPERM;
    }
    const wt_ann_cmd *cmd = _DEVCTL_DATA(msg->i);
    if (cmd->level > WT_LEVEL_NODATA)
        return EINVAL;

    pthread_mutex_lock(&ann.mx);
    ann.st.commands++;
    bool new_ta = cmd->level == WT_LEVEL_TA && cmd->icao != 0;
    ann.last = *cmd;
    ann.st.level = cmd->level;
    ann.st.icao = cmd->icao;
    if (new_ta) {
        ann.pending = 1;
        pthread_cond_signal(&ann.cv);
    }
    pthread_mutex_unlock(&ann.mx);
    if (new_ta)
        wt_trace(WT_EV_ANNUNCIATED, cmd->seq, cmd->icao);

    memset(&msg->o, 0, sizeof msg->o);
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    static const char *names[] = {"NONE", "PROXIMATE", "TA", "NODATA"};
    char line[160];
    pthread_mutex_lock(&ann.mx);
    int len = snprintf(line, sizeof line, "%s %06x src=%.3f n_ta=%u chimes=%u speaker=%s\n",
                       names[ann.st.level & 3u], (unsigned)ann.st.icao, ann.last.src_s,
                       (unsigned)ann.last.n_ta, (unsigned)ann.st.chimes,
                       ann.st.speaker ? "yes" : "no");
    pthread_mutex_unlock(&ann.mx);
    size_t off = (size_t)ocb->offset;
    size_t n = off < (size_t)len ? (size_t)len - off : 0;
    size_t want = _IO_READ_GET_NBYTES(msg);
    if (n > want)
        n = want;
    ocb->offset += (off_t)n;
    MsgReply(ctp->rcvid, (long)n, line + off, n);
    return _RESMGR_NOREPLY;
}

static void usage(void)
{
    fprintf(stderr,
            "usage: annunciator [-s] [-p prio] [-A alert_type] [-u uid] [-o uid] [-g gid]\n"
            "                   [-m mode] [-T secpol_type]\n"
            "  -s  sound the PC speaker (needs the io ability)\n"
            "  -A  secpol type allowed to set the level; -u: uid, without a policy\n"
            "  -o/-g/-m  owner, group and octal mode of %s (default 0:0 0660)\n",
            WT_DEV_ANN);
    exit(2);
}

int main(int argc, char **argv)
{
    int prio = 29, uid = -1, c;
    uid_t owner = 0;
    gid_t gid = 0;
    mode_t mode = 0660;
    const char *type = NULL, *alert_type = NULL;
    while ((c = getopt(argc, argv, "sp:A:u:o:g:m:T:")) != -1) {
        switch (c) {
        case 's': want_speaker = true; break;
        case 'p': prio = atoi(optarg); break;
        case 'A': alert_type = optarg; break;
        case 'u': uid = atoi(optarg); break;
        case 'o': owner = (uid_t)atoi(optarg); break;
        case 'g': gid = (gid_t)atoi(optarg); break;
        case 'm': mode = (mode_t)strtoul(optarg, NULL, 8); break;
        case 'T': type = optarg; break;
        default: usage();
        }
    }

    dispatch_t *dpp = dispatch_create();
    if (!dpp)
        return 1;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.devctl = io_devctl;
    io_funcs.read = io_read;
    iofunc_attr_init(&attr, S_IFCHR | mode, NULL, NULL);
    attr.uid = owner;
    attr.gid = gid;
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 1024;
    if (resmgr_attach(dpp, &rattr, WT_DEV_ANN, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) ==
        -1) {
        wt_log(WHO, "resmgr_attach %s: %s", WT_DEV_ANN, strerror(errno));
        return 1;
    }
    wt_enter_type(WHO, type);
    wt_peer_init(&from_alert, WHO, alert_type, uid);
    if (wt_lock_memory() == -1)
        wt_log(WHO, "mlockall: %s", strerror(errno));
    if (wt_sched_fifo(prio) == -1)
        wt_log(WHO, "SCHED_FIFO %d refused", prio);

    pthread_t th;
    pthread_attr_t ta;
    pthread_attr_init(&ta);
    pthread_attr_setinheritsched(&ta, PTHREAD_INHERIT_SCHED);
    if (pthread_create(&th, &ta, chime_thread, NULL) != 0) {
        wt_log(WHO, "chime thread: %s", strerror(errno));
        return 1;
    }

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    wt_log(WHO, "serving %s (speaker %s)", WT_DEV_ANN, want_speaker ? "requested" : "off");
    for (;;) {
        if (!dispatch_block(ctp)) {
            if (errno == EINTR)
                continue;
            return 1;
        }
        dispatch_handler(ctp);
    }
}
