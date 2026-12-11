/*
 * pn_geom.h - the panel's layout maths, kept apart from Screen so the host can test it.
 *
 * The panel draws a heading-up traffic plot: own aircraft at the centre, the top of the
 * plot is own track. A target's place on the glass comes from its true bearing and range
 * (both computed by the alerter), rotated by own track and scaled by the range in use.
 *
 * Symbols follow the conventions crews already know from TCAS displays: other traffic is
 * a hollow diamond, proximate traffic a filled diamond, a traffic advisory a filled amber
 * circle. The relative-altitude tag is in hundreds of feet with its sign (+05 = 500 ft
 * above), above the symbol when the target is above and below it when it is below.
 */
#ifndef PN_GEOM_H
#define PN_GEOM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PN_MAX_TARGETS 64

typedef enum { PN_SYM_OTHER = 0, PN_SYM_PROXIMATE = 1, PN_SYM_TA = 2 } pn_sym;

typedef struct {
    uint32_t icao;
    char callsign[9];   /* NUL-terminated, may be empty */
    uint8_t category;   /* ADS-B emitter category, 0 if unknown */
    pn_sym sym;
    double bearing_deg; /* true bearing from own aircraft */
    double range_nm;
    bool alt_reporting;
    double rel_alt_ft;  /* target minus own */
    double vr_fpm;      /* target vertical rate */
    double tau_s;       /* range tau, < 0 when not closing */
    double t_entry_s;   /* predicted protected-zone entry, 0 inside, < 0 none */
    bool by_zone, by_tcas, caz;
} pn_target;

/* What the panel knows about the alerter link. */
typedef enum { PN_LINK_WAIT = 0, PN_LINK_UP = 1, PN_LINK_LOST = 2 } pn_link;

/* What the panel knows about the annunciator (the audible half of the alert). */
typedef enum {
    PN_AUDIO_UNKNOWN = 0, /* /dev/annunciator not readable */
    PN_AUDIO_SPEAKER = 1, /* PC speaker in use */
    PN_AUDIO_EVENT = 2    /* tone events only (no speaker on this machine) */
} pn_audio;

/* Alert modes as the alerter numbers them (wt_alert_mode). */
enum { PN_MODE_LOWALT = 0, PN_MODE_TCAS = 1, PN_MODE_COMBINED = 2 };

typedef struct {
    pn_link link;
    double link_age_s;      /* since the last good picture */
    int mode;
    int sl;                 /* TCAS sensitivity level, 0 when not used */
    uint32_t level;         /* 0 none, 1 proximate, 2 TA, 3 no data */
    bool data_ended;        /* derived: level 3 */
    bool own_valid;
    uint32_t own_icao;
    double own_trk_deg, own_alt_ft, own_gs_kt, own_vr_fpm;
    double src_s;           /* source time of the newest frame */
    uint32_t tick, deadline_misses, decide_max_us, late_max_us;
    pn_audio audio;
    uint32_t chimes;        /* chimes the annunciator has started */
    uint32_t ann_level;     /* the annunciator's own level */
    unsigned n;
    pn_target t[PN_MAX_TARGETS];
} pn_view;

/* Outer-ring ranges the plot can use, nm. */
extern const double pn_ranges[];
extern const unsigned pn_nranges;

/* Relative bearing in [-180, 180): 0 = dead ahead, +90 = right wing. */
double pn_rel_bearing(double bearing_deg, double own_trk_deg);

/* Clock position of a relative bearing, 1..12 (12 = ahead). */
int pn_clock(double rel_bearing_deg);

typedef struct {
    double x, y;
    bool clipped; /* beyond the outer ring: drawn on it */
} pn_pt;

/* Screen position of a target: heading-up, centre (cx, cy), outer ring radius_px for
 * scale_nm. Targets beyond the ring are pulled onto it and flagged. */
pn_pt pn_project(double bearing_deg, double range_nm, double own_trk_deg, double scale_nm,
                 double cx, double cy, double radius_px);

/* Choose the outer range: the smallest that keeps every TA and proximate target inside
 * 90 % of the ring. It shrinks only when they would also fit inside 75 % of the smaller
 * ring, so the scale does not flicker at a boundary. current_nm <= 0: no previous. */
double pn_range_pick(const pn_view *v, double current_nm);

/* Relative-altitude tag: "+05", "-03", "00", capped at +/-99. Returns false (and an empty
 * string) for a target that does not report altitude. out needs 4 bytes. */
bool pn_alt_tag(double rel_alt_ft, bool reporting, char out[4]);

/* Vertical trend arrow for a target climbing or descending at 500 fpm or more:
 * +1 up, -1 down, 0 none. */
int pn_trend(double vr_fpm);

/* "HIGH", "LOW" or "LEVEL" (within 300 ft), "ALT ?" without altitude. */
const char *pn_vertical_word(const pn_target *t);

/* The spoken-style callout for a TA: "2 O'CLOCK HIGH 1.2 NM". */
void pn_callout(const pn_target *t, double own_trk_deg, char *out, size_t len);

/* Why the alert is up: "ZONE IN 18 S", "TAU 22 S", "INSIDE ZONE" ... */
void pn_reason(const pn_target *t, char *out, size_t len);

/* Which test raised it: "ZONE", "TCAS", "ZONE+TCAS" or "". */
const char *pn_trip_name(const pn_target *t);

/* The TA the banner talks about: the most urgent one (soonest predicted entry or tau,
 * then nearest). -1 when there is none. */
int pn_lead_ta(const pn_view *v);

/* Alert-mode label for the status column, and its one-line description. */
const char *pn_mode_name(int mode);
const char *pn_mode_detail(int mode);

/* Name for the target: callsign if it has one, else the ICAO address in hex. */
void pn_target_name(const pn_target *t, char *out, size_t len);

#endif
