/*
 * rf1090 - resource manager for /dev/rf1090, the one place 1090 MHz frames enter.
 *
 * write(): ASCII frame lines ("@TS12HEX;" or "*HEX;", docs/replay-format.md) from
 *          the replay player or `dump1090 --raw`. Lines may be split across writes.
 *          Every accepted frame is stamped with ClockCycles() and a sequence number.
 * read():  whole wt_rf_frame records. Each open has its own cursor into a ring of
 *          WT_RING frames; a read with nothing queued blocks (or EAGAIN with
 *          O_NONBLOCK) and is answered by the next write.
 * devctl(): DCMD_WT_RF_STATS.
 *
 * Single-threaded dispatch: no locks, and the order of frames is the order of writes.
 */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct rf_ocb;
#define IOFUNC_OCB_T struct rf_ocb
#define RESMGR_OCB_T struct rf_ocb
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>

#include "wt_rt.h"

#define WHO "rf1090"
#define WT_RING 4096u
#define LINE_MAX_BYTES 64u /* "@" + 12 + 28 + ";" = 42, with room for CR/space */
#define WRITE_CHUNK 4096u

struct rf_ocb {
    iofunc_ocb_t hdr;
    uint64_t cursor;      /* next frame index (absolute) this reader gets */
    int blocked_rcvid;    /* -1 when not blocked */
    size_t blocked_nbytes;
    char carry[LINE_MAX_BYTES]; /* partial line from the previous write */
    size_t ncarry;
    bool skipping;        /* inside a comment or an over-long line, until newline */
    uint64_t wrote;       /* frames this open has written */
    struct rf_ocb *next;  /* list of open OCBs */
};

static wt_rf_frame ring[WT_RING];
static uint64_t head; /* frames ever accepted; ring[i % WT_RING] */
static wt_rf_stats stats;
static uint64_t start_ns;
static struct rf_ocb *ocbs;
static iofunc_attr_t attr;
static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;

static struct rf_ocb *ocb_calloc(resmgr_context_t *ctp, iofunc_attr_t *a)
{
    (void)ctp;
    (void)a;
    struct rf_ocb *o = calloc(1, sizeof *o);
    if (!o)
        return NULL;
    o->cursor = head; /* a new reader starts with what arrives next */
    o->blocked_rcvid = -1;
    o->next = ocbs;
    ocbs = o;
    stats.readers++;
    return o;
}

static void push_eos(void);
static void wake_readers(void);

static void ocb_free(struct rf_ocb *o)
{
    if (o->wrote > 0) {
        /* A feeder (replay player, dump1090 pipe) closed: tell readers the stream ended. */
        push_eos();
        wake_readers();
    }
    for (struct rf_ocb **p = &ocbs; *p; p = &(*p)->next)
        if (*p == o) {
            *p = o->next;
            break;
        }
    if (o->blocked_rcvid != -1) {
        MsgError(o->blocked_rcvid, EBADF);
        stats.blocked_readers--;
    }
    stats.readers--;
    free(o);
}

static iofunc_funcs_t ocb_funcs = {_IOFUNC_NFUNCS, ocb_calloc, ocb_free, NULL, NULL, NULL};
static iofunc_mount_t mountpoint = {.funcs = &ocb_funcs};

/* Reply to a reader with as many queued frames as fit; returns frames sent. */
static unsigned deliver(int rcvid, struct rf_ocb *o, size_t nbytes)
{
    if (head - o->cursor > WT_RING) {
        stats.overruns += head - o->cursor - WT_RING;
        o->cursor = head - WT_RING;
    }
    uint64_t avail = head - o->cursor;
    uint64_t want = nbytes / sizeof(wt_rf_frame);
    unsigned n = (unsigned)(avail < want ? avail : want);
    unsigned first = (unsigned)(o->cursor % WT_RING);
    unsigned n1 = n;
    if (first + n1 > WT_RING)
        n1 = WT_RING - first;
    iov_t iov[2];
    SETIOV(&iov[0], &ring[first], n1 * sizeof(wt_rf_frame));
    SETIOV(&iov[1], &ring[0], (n - n1) * sizeof(wt_rf_frame));
    o->cursor += n;
    MsgReplyv(rcvid, (long)(n * sizeof(wt_rf_frame)), iov, n > n1 ? 2 : 1);
    return n;
}

static void wake_readers(void)
{
    for (struct rf_ocb *o = ocbs; o; o = o->next) {
        if (o->blocked_rcvid == -1 || o->cursor == head)
            continue;
        deliver(o->blocked_rcvid, o, o->blocked_nbytes);
        o->blocked_rcvid = -1;
        stats.blocked_readers--;
    }
}

static struct rf_ocb *cur_writer;

static void push_eos(void)
{
    wt_rf_frame *r = &ring[head % WT_RING];
    memset(r, 0, sizeof *r);
    r->rx_cycles = ClockCycles();
    r->rx_ns = wt_mono_ns();
    r->seq = (uint32_t)(head + 1);
    r->flags = WT_RF_FLAG_EOS;
    head++;
}

static void accept_line(const char *s, size_t n)
{
    wt_frame f;
    bool timed;
    uint64_t ticks;
    if (wt_line_parse(s, n, &f, &timed, &ticks) != 0) {
        stats.bad_lines++;
        return;
    }
    wt_rf_frame *r = &ring[head % WT_RING];
    memset(r, 0, sizeof *r);
    r->rx_cycles = ClockCycles();
    r->rx_ns = wt_mono_ns();
    r->seq = (uint32_t)(head + 1);
    r->flags = timed ? WT_RF_FLAG_TIMED : 0;
    r->src_ticks = timed ? ticks : (r->rx_ns - start_ns) * 12u / 1000u;
    r->frame = f;
    head++;
    stats.frames_in++;
    cur_writer->wrote++;
    wt_trace(WT_EV_RF_IN, r->seq, (uint32_t)r->rx_cycles);
}

/* Split a chunk into lines, carrying an unfinished line to the next chunk/write.
 * A frame ends at ';'; a '#' comment or an over-long line is skipped to the newline. */
static void take_bytes(struct rf_ocb *o, const char *buf, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char c = buf[i];
        if (o->skipping) {
            if (c == '\n')
                o->skipping = false;
            continue;
        }
        if (c == '\n' || c == ';') {
            if (c == ';') {
                o->carry[o->ncarry++] = ';';
                accept_line(o->carry, o->ncarry);
            } else if (o->ncarry > 0) {
                accept_line(o->carry, o->ncarry); /* no ';': counted as a bad line */
            }
            o->ncarry = 0;
            continue;
        }
        if (o->ncarry == 0) {
            if (c == ' ' || c == '\r' || c == '\t')
                continue;
            if (c == '#') {
                o->skipping = true;
                continue;
            }
        }
        if (o->ncarry >= LINE_MAX_BYTES - 1) {
            stats.long_lines++;
            o->ncarry = 0;
            o->skipping = true;
            continue;
        }
        o->carry[o->ncarry++] = c;
    }
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, struct rf_ocb *o)
{
    int status = iofunc_write_verify(ctp, msg, &o->hdr, NULL);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;

    size_t total = _IO_WRITE_GET_NBYTES(msg);
    size_t off = 0;
    cur_writer = o;
    char buf[WRITE_CHUNK];
    while (off < total) {
        size_t want = total - off < sizeof buf ? total - off : sizeof buf;
        ssize_t got = resmgr_msgget(ctp, buf, want, sizeof(msg->i) + off);
        if (got <= 0)
            return errno ? errno : EIO;
        take_bytes(o, buf, (size_t)got);
        off += (size_t)got;
    }
    _IO_SET_WRITE_NBYTES(ctp, total);
    wake_readers();
    return EOK;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, struct rf_ocb *o)
{
    int status = iofunc_read_verify(ctp, msg, &o->hdr, NULL);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    size_t nbytes = _IO_READ_GET_NBYTES(msg);
    if (nbytes < sizeof(wt_rf_frame))
        return EINVAL; /* records are never split */
    if (o->blocked_rcvid != -1)
        return EBUSY; /* one outstanding read per open */
    if (o->cursor != head) {
        deliver(ctp->rcvid, o, nbytes);
        return _RESMGR_NOREPLY;
    }
    if (o->hdr.ioflag & O_NONBLOCK)
        return EAGAIN;
    o->blocked_rcvid = ctp->rcvid;
    o->blocked_nbytes = nbytes;
    stats.blocked_readers++;
    return _RESMGR_NOREPLY;
}

/* A blocked reader was signalled or timed out (the channel has _NTO_CHF_UNBLOCK, so the
 * kernel waits for us): answer it with EINTR so it can leave REPLY-blocked and die or
 * retry. The pulse value carries the rcvid; search every open, not just this one. */
static int io_unblock(resmgr_context_t *ctp, io_pulse_t *msg, struct rf_ocb *o)
{
    (void)o;
    int rcvid = msg->value.sival_int ? msg->value.sival_int : ctp->rcvid;
    for (struct rf_ocb *r = ocbs; r; r = r->next) {
        if (r->blocked_rcvid == rcvid) {
            r->blocked_rcvid = -1;
            stats.blocked_readers--;
            MsgError(rcvid, EINTR);
            break;
        }
    }
    return _RESMGR_NOREPLY;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, struct rf_ocb *o)
{
    int status = iofunc_devctl_default(ctp, msg, &o->hdr);
    if (status != _RESMGR_DEFAULT)
        return status;
    if (msg->i.dcmd != DCMD_WT_RF_STATS)
        return ENOSYS;
    wt_rf_stats *out = _DEVCTL_DATA(msg->o);
    *out = stats;
    memset(&msg->o, 0, sizeof msg->o);
    msg->o.nbytes = sizeof *out;
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + sizeof *out);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: rf1090 [-p prio] [-u uid] [-g gid] [-m mode] [-T secpol_type]\n"
            "  -p  SCHED_FIFO priority (default 22)\n"
            "  -u/-g/-m  owner, group and octal mode of /dev/rf1090 (default 0:0 0660)\n"
            "  -T  secpol type to enter after attaching the path\n");
    exit(2);
}

int main(int argc, char **argv)
{
    int prio = 22, c;
    uid_t uid = 0;
    gid_t gid = 0;
    mode_t mode = 0660;
    const char *type = NULL;
    while ((c = getopt(argc, argv, "p:u:g:m:T:")) != -1) {
        switch (c) {
        case 'p': prio = atoi(optarg); break;
        case 'u': uid = (uid_t)atoi(optarg); break;
        case 'g': gid = (gid_t)atoi(optarg); break;
        case 'm': mode = (mode_t)strtoul(optarg, NULL, 8); break;
        case 'T': type = optarg; break;
        default: usage();
        }
    }

    start_ns = wt_mono_ns();
    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        wt_log(WHO, "dispatch_create: %s", strerror(errno));
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;
    io_funcs.devctl = io_devctl;
    io_funcs.unblock = io_unblock;
    iofunc_attr_init(&attr, S_IFCHR | mode, NULL, NULL);
    attr.uid = uid;
    attr.gid = gid;
    attr.mount = &mountpoint;

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 2;
    rattr.msg_max_size = 2048;
    if (resmgr_attach(dpp, &rattr, WT_DEV_RF, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) ==
        -1) {
        wt_log(WHO, "resmgr_attach %s: %s", WT_DEV_RF, strerror(errno));
        return 1;
    }
    wt_enter_type(WHO, type);
    if (wt_lock_memory() == -1)
        wt_log(WHO, "mlockall: %s", strerror(errno));
    if (wt_sched_fifo(prio) == -1)
        wt_log(WHO, "SCHED_FIFO %d refused", prio);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    wt_log(WHO, "serving %s (ring %u frames, prio %d)", WT_DEV_RF, WT_RING, prio);
    for (;;) {
        if (!dispatch_block(ctp)) {
            if (errno == EINTR)
                continue;
            wt_log(WHO, "dispatch_block: %s", strerror(errno));
            return 1;
        }
        dispatch_handler(ctp);
    }
}
