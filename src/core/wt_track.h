/*
 * wt_track.h - traffic table: one entry per ICAO address, built from decoded ADS-B.
 *
 * Time is "source time" in seconds (the replay's TS12 / 12e6, or arrival time for
 * untimed frames). The table never reads a clock itself, so host tests drive it.
 */
#ifndef WT_TRACK_H
#define WT_TRACK_H

#include <stdbool.h>
#include <stdint.h>

#include "wt_modes.h"

#define WT_TRACK_MAX 256
#define WT_TRACK_LOCAL_REF_S 10.0  /* own last fix is a local-decode reference this long */
#define WT_TRACK_MAX_SPEED_KT 1000.0 /* position jumps faster than this are rejected */
#define WT_TRACK_DROP_S 60.0         /* no message for this long: entry removed */
#define WT_TRACK_COAST_S 8.0         /* position older than this is not extrapolated */

typedef struct {
    uint32_t icao;
    char callsign[9];
    uint8_t category;

    double t_first, t_last;
    uint32_t last_seq; /* rf1090 sequence of the newest frame applied */
    uint32_t n_msgs;
    uint32_t n_pos_rejected;

    bool cpr_have[2]; /* [0] even, [1] odd */
    uint32_t cpr_lat[2], cpr_lon[2];
    double cpr_t[2];

    bool pos_valid;
    double lat, lon, t_pos;

    bool alt_valid;
    int32_t alt_ft;
    double t_alt;

    bool vel_valid;
    double vn_kt, ve_kt, t_vel;
    bool vr_valid;
    int32_t vr_fpm;

    bool on_ground;
    double t_ground;
} wt_track;

typedef struct {
    uint32_t frames;
    uint32_t pos_global, pos_local, pos_rejected, pos_unresolved;
    uint32_t table_full, aged_out;
} wt_track_stats;

typedef struct {
    wt_track t[WT_TRACK_MAX];
    unsigned count; /* entries 0..count-1 are live, kept dense */
    wt_track_stats st;
} wt_track_table;

/* State of one aircraft extrapolated to an evaluation time. */
typedef struct {
    uint32_t icao;
    char callsign[9];
    uint8_t category;
    bool on_ground;
    double lat, lon;
    double pos_age_s;
    bool alt_valid;
    double alt_ft;
    bool vel_valid;
    double vn_kt, ve_kt;
    bool vr_valid;
    double vr_fpm;
    uint32_t last_seq;
} wt_target_state;

void wt_tt_init(wt_track_table *tt);
wt_track *wt_tt_find(wt_track_table *tt, uint32_t icao);

/* Apply one decoded message received at source time t. Returns true when the
 * aircraft's position changed. */
bool wt_tt_apply(wt_track_table *tt, const wt_adsb *m, double t, uint32_t seq);

/* Remove entries silent for longer than drop_s; returns how many went. */
unsigned wt_tt_age(wt_track_table *tt, double now, double drop_s);

/* Extrapolate a track to time t. False if it has no position, or the position is
 * older than coast_s, or t is before the fix by more than 1 s. */
bool wt_tt_state(const wt_track *tr, double t, double coast_s, wt_target_state *out);

#endif
