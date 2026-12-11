/*
 * wt_ipc.h - every message, devctl and trace code that crosses a Wingtip process
 * boundary. Fixed-size, typed, versioned; a receiver checks type, version, length
 * and the sender's security type before it touches a payload.
 */
#ifndef WT_IPC_H
#define WT_IPC_H

#include <stdint.h>
#include <devctl.h>
#include <sys/iomsg.h>

#include "wt_modes.h"
#include "wt_tcas.h"
#include "wt_track.h"

#define WT_IPC_VERSION 1

#define WT_NAME_TRACK "wingtip/track"
#define WT_NAME_ALERT "wingtip/alert"
#define WT_DEV_RF "/dev/rf1090"
#define WT_DEV_ANN "/dev/annunciator"

/* Message types sit above the I/O range so they never look like a resmgr message. */
enum {
    WT_MSG_TRACK_FEED = _IO_MAX + 0x100, /* decode -> track: a batch of decoded frames */
    WT_MSG_TRACK_SNAPSHOT,               /* alert  -> track: target states now */
    WT_MSG_ALERT_PICTURE                 /* panel  -> alert: the advisory picture */
};

typedef struct {
    uint16_t type;
    uint16_t version;
    uint32_t count; /* items that follow, where the message has items */
} wt_msg_hdr;

/* ---- /dev/rf1090 ---- */

#define WT_RF_FLAG_TIMED 0x1u /* src_ticks came from the line's @ timestamp */
#define WT_RF_FLAG_EOS 0x2u   /* not a frame: a feeder closed /dev/rf1090 (end of stream) */

/* What a read() of /dev/rf1090 returns: whole records only. */
typedef struct {
    uint32_t seq;        /* 1, 2, 3 ... per rf1090 start */
    uint32_t flags;
    uint64_t rx_cycles;  /* ClockCycles() when the write arrived */
    uint64_t rx_ns;      /* CLOCK_MONOTONIC when the write arrived */
    uint64_t src_ticks;  /* 12 MHz source time: the @ stamp, or arrival time if untimed */
    wt_frame frame;
    uint8_t pad[1];
} wt_rf_frame;

typedef struct {
    uint64_t frames_in;
    uint64_t bad_lines;
    uint64_t overruns;    /* frames a slow reader lost */
    uint64_t long_lines;  /* lines over the 64-byte limit, dropped */
    uint32_t readers;
    uint32_t blocked_readers;
} wt_rf_stats;

#define DCMD_WT_RF_STATS __DIOF(_DCMD_MISC, 0x57A0, wt_rf_stats)

/* ---- decode -> track ---- */

#define WT_FEED_MAX 64

typedef struct {
    uint32_t seq;
    uint32_t flags;      /* WT_RF_FLAG_EOS: end of stream, m is empty */
    uint64_t src_ticks;
    uint64_t rx_cycles;
    uint64_t rx_ns;
    wt_adsb m;
} wt_feed_item;

typedef struct {
    wt_msg_hdr hdr;
    wt_feed_item item[WT_FEED_MAX];
} wt_feed_msg;

/* ---- alert -> track ---- */

typedef struct {
    wt_msg_hdr hdr;
    double t_eval;      /* source time the states are extrapolated to */
    double t_src_newest;
    uint64_t newest_rx_cycles;
    uint32_t newest_seq;
    uint32_t data_ended; /* the feeder closed after the newest frame; nothing is projected */
    wt_track_stats st;
    wt_target_state s[WT_TRACK_MAX]; /* hdr.count used */
} wt_snapshot;

/* ---- alert -> annunciator ---- */

typedef enum { WT_LEVEL_NONE = 0, WT_LEVEL_PROXIMATE = 1, WT_LEVEL_TA = 2, WT_LEVEL_NODATA = 3 } wt_level;

typedef struct {
    uint32_t level;     /* wt_level */
    uint32_t icao;      /* intruder of the newest TA, 0 if none */
    uint32_t seq;       /* rf1090 frame that caused it */
    uint32_t n_ta;
    double src_s;
    uint64_t rx_cycles; /* of that frame, for end-to-end latency */
} wt_ann_cmd;

typedef struct {
    uint32_t level;
    uint32_t icao;
    uint32_t chimes;     /* chimes started */
    uint32_t speaker;    /* 1 = PC speaker in use, 0 = tone events only */
    uint64_t commands;
    uint64_t refused;    /* commands from a sender that is not the alerter */
} wt_ann_stats;

#define DCMD_WT_ANN_SET __DIOT(_DCMD_MISC, 0x57B0, wt_ann_cmd)
#define DCMD_WT_ANN_STATS __DIOF(_DCMD_MISC, 0x57B1, wt_ann_stats)

/* ---- panel -> alert ---- */

#define WT_PIC_MAX 64

typedef struct {
    uint32_t icao;
    char callsign[9];
    uint8_t category;
    uint8_t ta;          /* advisory up (after hold-down) */
    uint8_t proximate;
    wt_ta_geom g;
    double alt_ft;       /* intruder pressure altitude, if g.alt_reporting */
    double vr_fpm;
} wt_pic_target;

typedef struct {
    wt_msg_hdr hdr;      /* count = targets that follow */
    uint32_t tick;
    uint32_t level;      /* wt_level */
    int32_t sl;
    uint32_t own_icao;
    uint8_t own_valid;
    uint8_t mode;        /* wt_alert_mode: 0 lowalt, 1 tcas, 2 combined (default) */
    uint8_t pad[2];
    double src_s;
    double own_lat, own_lon, own_alt_ft, own_trk_deg, own_gs_kt, own_vr_fpm;
    uint32_t deadline_misses;
    uint32_t snapshot_failures;
    uint32_t decide_max_us;
    uint32_t late_max_us;
    wt_pic_target t[WT_PIC_MAX];
} wt_picture;

/* ---- TraceEvent user codes (docs/core-interfaces.md) ---- */

enum {
    WT_EV_RF_IN = 100,
    WT_EV_DECODED = 101,
    WT_EV_TRACKED = 102,
    WT_EV_TICK = 103,
    WT_EV_DECIDED = 104,
    WT_EV_TA_ON = 105,
    WT_EV_ANNUNCIATED = 106
};

/* Pulse codes on the alerter's channel. */
#define WT_PULSE_TICK (_PULSE_CODE_MINAVAIL + 1)

#endif
