/*
 * wt_tcas.h - TCAS II-style traffic advisory (TA) logic.
 *
 * Three alert modes, chosen per run:
 *
 *  WT_MODE_COMBINED (default) - alert when EITHER the low-altitude zone test OR the
 *    TCAS II threshold test trips. The TCAS side runs without TCAS's ground
 *    declaration: only targets reporting surface position are skipped.
 *
 *  WT_MODE_LOWALT - a low-altitude-capable traffic alert. Ownship and the
 *    target are projected 30 s ahead; an alert is raised if the target is predicted to
 *    enter a protection cylinder around ownship whose size grows with closure rate.
 *    No alert is inhibited because ownship is near the ground; only targets that
 *    themselves report "on the ground" (surface position messages) are skipped.
 *    Modelled on the TSAA/ATAS alerting logic described in MIT ICAT-2012-9
 *    (S. Silva et al., "Human Factors Studies of an ADS-B Based Traffic Alerting
 *    System for General Aviation", 2012; NTSB docket DCA25MA108 exhibit 2-AIR-R):
 *    30 s projection, protected zone at least 750 ft radius / +/-300 ft, scaled with
 *    closure rate; collision zone 500 ft / +/-200 ft. The closure scaling factor is
 *    Wingtip's own choice (the report does not publish one). Not DO-317B compliant
 *    and not certified.
 *
 *  WT_MODE_TCAS - TCAS II-style TA logic with the FAA's published v7.1 thresholds
 *    ("Introduction to TCAS II Version 7.1", Feb 2011, Table 2), including TCAS's
 *    low-altitude inhibitions. Kept as the reference for the comparison against real
 *    TCAS resolution advisories. Not a certified TCAS: TAs only, no RAs.
 *
 * Either way it sees only aircraft that broadcast ADS-B.
 */
#ifndef WT_TCAS_H
#define WT_TCAS_H

#include <stdbool.h>
#include <stdint.h>

#include "wt_track.h"

typedef struct {
    int sl;
    double tau_ta_s;
    double tau_ra_s;   /* 0 where the table says N/A (SL2) */
    double dmod_ta_nm;
    double zthr_ta_ft;
} wt_sl_row;

#define WT_SL_HYST_FT 100.0       /* "(+/-100 feet)" boundary hysteresis */
#define WT_GROUND_CHECK_AGL 1750.0 /* below this, intruders near the ground are ignored */
#define WT_GROUND_ALLOW_FT 360.0
#define WT_TA_HOLD_S 8.0           /* Wingtip choice: a TA stays up this long after its tests clear */
#define WT_PROX_RANGE_NM 6.0       /* proximate traffic, for the display only */
#define WT_PROX_ALT_FT 1200.0

/* Table row for a sensitivity level 2..7; the 7 row above FL420 is index 8. */
const wt_sl_row *wt_sl_row_for(int sl, bool above_fl420);

/* Pick the sensitivity level from own height above ground (radio-altimeter band,
 * SL2/SL3) and pressure altitude (SL4..SL7), with +/-100 ft hysteresis around the
 * previous level (prev_sl <= 0: none). */
const wt_sl_row *wt_sl_select(double own_alt_ft, double own_agl_ft, int prev_sl);

typedef struct {
    double range_nm;
    double range_rate_kt; /* negative = closing */
    double tau_s;         /* unmodified range tau; < 0 when not closing */
    double rel_alt_ft;    /* intruder minus own; 0 if the intruder reports none */
    bool alt_reporting;
    double vtau_s;        /* time to co-altitude; < 0 when not converging */
    double bearing_deg;   /* true bearing from own to intruder */
    bool range_hit;
    bool vert_hit;
    bool ta;              /* this evaluation's raw TA test */
    bool proximate;
    /* WT_MODE_LOWALT only */
    double t_entry_s;     /* predicted entry into the protected zone, 0 if inside, -1 none */
    double paz_ft;        /* protected-zone radius used */
    double paz_vert_ft;   /* protected-zone half height used */
    bool caz;             /* also predicted inside the collision zone */
    bool by_zone;         /* the low-altitude zone test tripped */
    bool by_tcas;         /* the TCAS threshold test tripped */
} wt_ta_geom;

typedef enum { WT_MODE_LOWALT = 0, WT_MODE_TCAS = 1, WT_MODE_COMBINED = 2 } wt_alert_mode;

typedef struct {
    double lookahead_s;     /* 30 s (ICAT-2012-9) */
    double paz_min_ft;      /* 750 ft (ICAT-2012-9) */
    double paz_min_vert_ft; /* 300 ft (ICAT-2012-9) */
    double paz_scale_s;     /* Wingtip: radius = max(min, closure speed x this) */
    double caz_ft;          /* 500 ft (ICAT-2012-9) */
    double caz_vert_ft;     /* 200 ft (ICAT-2012-9) */
} wt_lowalt_params;

extern const wt_lowalt_params wt_lowalt_default;

const char *wt_mode_name(wt_alert_mode m);
bool wt_mode_parse(const char *s, wt_alert_mode *m);

/* Low-altitude projection test of one target. */
void wt_la_test(const wt_target_state *own, const wt_target_state *intr,
                const wt_lowalt_params *p, wt_ta_geom *g);

/* Run the range and altitude tests of one intruder against own aircraft.
 * Both states must be at the same time. */
void wt_ta_test(const wt_target_state *own, const wt_target_state *intr, const wt_sl_row *row,
                wt_ta_geom *g);

/* ---- per-intruder advisory state with hold-down, used by alert and wt_sim ---- */

#define WT_ADV_MAX WT_TRACK_MAX

typedef struct {
    uint32_t icao;
    bool ta;
    double t_on;
    double t_last_hit;
    bool seen; /* touched this cycle */
} wt_adv_slot;

typedef enum { WT_EVT_NONE = 0, WT_EVT_TA_ON, WT_EVT_TA_OFF } wt_evt_kind;

typedef struct {
    wt_evt_kind kind;
    uint32_t icao;
    uint32_t seq;
    wt_ta_geom g;
} wt_adv_event;

typedef struct {
    uint32_t own_icao;
    double elev_ft;
    wt_alert_mode mode;
    wt_lowalt_params la;
    int sl;               /* TCAS and combined modes; 0 in low-altitude mode */
    unsigned n_ta;
    bool own_valid;
    /* Set by the caller when the frame stream has ended (replay finished, feeder closed
     * /dev/rf1090). No target is projected or tested any more; advisories already up
     * run out their hold time and clear. Cleared again when frames resume. */
    bool data_ended;
    wt_adv_slot slot[WT_ADV_MAX];
    unsigned nslot;
} wt_alerter;

/* Starts in WT_MODE_COMBINED with wt_lowalt_default. */
void wt_alerter_init(wt_alerter *a, uint32_t own_icao, double elev_ft);
void wt_alerter_set_mode(wt_alerter *a, wt_alert_mode mode);

/* One evaluation at time t over every target state (own aircraft included or not;
 * it is recognised by ICAO). Writes up to max_ev TA on/off events and, if geo is not
 * NULL, the geometry of every target in the same order as states[] (own's slot zeroed).
 * Returns the number of events. */
unsigned wt_alerter_step(wt_alerter *a, const wt_target_state *states, unsigned n, double t,
                         wt_adv_event *ev, unsigned max_ev, wt_ta_geom *geo);

/* Which of the states is TA right now (after hold-down)? */
bool wt_alerter_is_ta(const wt_alerter *a, uint32_t icao);

#endif
