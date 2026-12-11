/*
 * wt_tcas.c - sensitivity level selection and the TA range/altitude tests.
 */
#include "wt_tcas.h"

#include <math.h>
#include <string.h>

#include "wt_cpr.h"

/* FAA, "Introduction to TCAS II Version 7.1" (2011), Table 2, TA columns
 * (RA tau kept for the non-altitude-reporting range test). */
static const wt_sl_row sl_table[] = {
    {2, 20.0, 0.0, 0.30, 850.0},  /* < 1000 ft AGL */
    {3, 25.0, 15.0, 0.33, 850.0}, /* 1000 - 2350 ft AGL */
    {4, 30.0, 20.0, 0.48, 850.0}, /* 2350 - 5000 ft */
    {5, 40.0, 25.0, 0.75, 850.0}, /* 5000 - 10000 ft */
    {6, 45.0, 30.0, 1.00, 850.0}, /* 10000 - 20000 ft */
    {7, 48.0, 35.0, 1.30, 850.0}, /* 20000 - 42000 ft */
    {7, 48.0, 35.0, 1.30, 1200.0} /* > 42000 ft */
};

const wt_sl_row *wt_sl_row_for(int sl, bool above_fl420)
{
    if (sl < 2)
        sl = 2;
    if (sl > 7)
        sl = 7;
    if (sl == 7 && above_fl420)
        return &sl_table[6];
    return &sl_table[sl - 2];
}

static int sl_raw(double alt, double agl)
{
    if (agl < 1000.0)
        return 2;
    if (agl < 2350.0)
        return 3;
    if (alt < 5000.0)
        return 4;
    if (alt < 10000.0)
        return 5;
    if (alt < 20000.0)
        return 6;
    return 7;
}

const wt_sl_row *wt_sl_select(double alt, double agl, int prev_sl)
{
    int sl = sl_raw(alt, agl);
    if (prev_sl >= 2 && sl != prev_sl) {
        /* Change level only once the boundary is passed by the hysteresis band. */
        double d = (sl > prev_sl) ? -WT_SL_HYST_FT : WT_SL_HYST_FT;
        int confirmed = sl_raw(alt + d, agl + d);
        sl = (confirmed == prev_sl) ? prev_sl : confirmed;
    }
    return wt_sl_row_for(sl, alt > 42000.0);
}

void wt_ta_test(const wt_target_state *own, const wt_target_state *intr, const wt_sl_row *row,
                wt_ta_geom *g)
{
    memset(g, 0, sizeof *g);
    double e, n;
    wt_geo_offset_nm(own->lat, own->lon, intr->lat, intr->lon, &e, &n);
    double r = sqrt(e * e + n * n);
    g->range_nm = r;
    double brg = atan2(e, n) * 180.0 / WT_PI;
    g->bearing_deg = brg < 0 ? brg + 360.0 : brg;

    /* Range test with the modified tau, so slow closures still alert inside DMOD. */
    double rdot = 0.0;
    if (own->vel_valid && intr->vel_valid && r > 1e-6) {
        double ve = intr->ve_kt - own->ve_kt, vn = intr->vn_kt - own->vn_kt;
        rdot = (e * ve + n * vn) / r;
    }
    g->range_rate_kt = rdot;
    g->tau_s = (rdot < 0.0) ? -r / rdot * 3600.0 : -1.0;

    g->alt_reporting = intr->alt_valid;
    double tau_thr = row->tau_ta_s;
    if (!g->alt_reporting && row->tau_ra_s > 0.0)
        tau_thr = row->tau_ra_s; /* non-altitude-reporting: range test at RA tau */
    double dmod = row->dmod_ta_nm;
    if (r <= dmod) {
        g->range_hit = true;
    } else if (rdot < 0.0) {
        double tau_mod = (r * r - dmod * dmod) / (-rdot * r) * 3600.0;
        g->range_hit = tau_mod <= tau_thr;
    }

    if (g->alt_reporting) {
        double a = intr->alt_ft - own->alt_ft;
        double adot = (intr->vr_valid ? intr->vr_fpm : 0.0) - (own->vr_valid ? own->vr_fpm : 0.0);
        g->rel_alt_ft = a;
        g->vtau_s = (a * adot < 0.0) ? -a / adot * 60.0 : -1.0;
        g->vert_hit = fabs(a) < row->zthr_ta_ft || (g->vtau_s >= 0.0 && g->vtau_s <= row->tau_ta_s);
        g->ta = g->range_hit && g->vert_hit;
        g->proximate = r < WT_PROX_RANGE_NM && fabs(a) < WT_PROX_ALT_FT;
    } else {
        g->ta = g->range_hit;
        g->proximate = r < WT_PROX_RANGE_NM;
    }
}

#define FT_PER_NM 6076.12
#define FTS_PER_KT 1.68781

/* 30 s, 750 ft / 300 ft and 500 ft / 200 ft from ICAT-2012-9 section 2.2.1; the
 * 5 s closure scaling is Wingtip's: the zone grows by the distance the pair closes
 * in 5 s, so a fast closure is flagged while there is still time to look. */
const wt_lowalt_params wt_lowalt_default = {30.0, 750.0, 300.0, 5.0, 500.0, 200.0};

const char *wt_mode_name(wt_alert_mode m)
{
    return m == WT_MODE_TCAS ? "tcas" : m == WT_MODE_LOWALT ? "lowalt" : "combined";
}

bool wt_mode_parse(const char *s, wt_alert_mode *m)
{
    if (strcmp(s, "combined") == 0)
        *m = WT_MODE_COMBINED;
    else if (strcmp(s, "lowalt") == 0)
        *m = WT_MODE_LOWALT;
    else if (strcmp(s, "tcas") == 0)
        *m = WT_MODE_TCAS;
    else
        return false;
    return true;
}

/* Times t in [lo,hi] when |x0 + v t| <= r (1-D); false if never. */
static bool slab(double x0, double v, double r, double *lo, double *hi)
{
    if (fabs(v) < 1e-9) {
        *lo = -1e30;
        *hi = 1e30;
        return fabs(x0) <= r;
    }
    double a = (-r - x0) / v, b = (r - x0) / v;
    *lo = a < b ? a : b;
    *hi = a < b ? b : a;
    return true;
}

/* Times when |p + v t| <= r in the plane. */
static bool disc(double px, double py, double vx, double vy, double r, double *lo, double *hi)
{
    double a = vx * vx + vy * vy, b = 2.0 * (px * vx + py * vy), c = px * px + py * py - r * r;
    if (a < 1e-9) {
        *lo = -1e30;
        *hi = 1e30;
        return c <= 0.0;
    }
    double d = b * b - 4.0 * a * c;
    if (d < 0.0)
        return false;
    double sq = sqrt(d);
    *lo = (-b - sq) / (2.0 * a);
    *hi = (-b + sq) / (2.0 * a);
    return true;
}

/* Earliest t in [0,T] inside both the horizontal disc and the vertical slab; -1 if none. */
static double zone_entry(double px, double py, double vx, double vy, double r, bool alt,
                         double a, double adot, double h, double T)
{
    double lo = 0.0, hi = T, l, u;
    if (!disc(px, py, vx, vy, r, &l, &u))
        return -1.0;
    lo = fmax(lo, l);
    hi = fmin(hi, u);
    if (alt) {
        if (!slab(a, adot, h, &l, &u))
            return -1.0;
        lo = fmax(lo, l);
        hi = fmin(hi, u);
    }
    return lo <= hi ? lo : -1.0;
}

void wt_la_test(const wt_target_state *own, const wt_target_state *intr,
                const wt_lowalt_params *p, wt_ta_geom *g)
{
    memset(g, 0, sizeof *g);
    double e, n;
    wt_geo_offset_nm(own->lat, own->lon, intr->lat, intr->lon, &e, &n);
    double r = sqrt(e * e + n * n);
    g->range_nm = r;
    double brg = atan2(e, n) * 180.0 / WT_PI;
    g->bearing_deg = brg < 0 ? brg + 360.0 : brg;

    double ve = 0.0, vn = 0.0;
    if (own->vel_valid && intr->vel_valid) {
        ve = intr->ve_kt - own->ve_kt;
        vn = intr->vn_kt - own->vn_kt;
    }
    double rdot = r > 1e-6 ? (e * ve + n * vn) / r : 0.0;
    g->range_rate_kt = rdot;
    g->tau_s = (rdot < 0.0) ? -r / rdot * 3600.0 : -1.0;

    double px = e * FT_PER_NM, py = n * FT_PER_NM;
    double vx = ve * FTS_PER_KT, vy = vn * FTS_PER_KT;
    double hclose = rdot < 0.0 ? -rdot * FTS_PER_KT : 0.0;
    g->paz_ft = fmax(p->paz_min_ft, hclose * p->paz_scale_s);

    g->alt_reporting = intr->alt_valid;
    double a = 0.0, adot = 0.0;
    if (g->alt_reporting) {
        a = intr->alt_ft - own->alt_ft;
        adot = ((intr->vr_valid ? intr->vr_fpm : 0.0) - (own->vr_valid ? own->vr_fpm : 0.0)) / 60.0;
        g->rel_alt_ft = a;
        g->vtau_s = (a * adot < 0.0) ? -a / adot : -1.0;
    }
    double vclose = (a * adot < 0.0) ? fabs(adot) : 0.0;
    g->paz_vert_ft = fmax(p->paz_min_vert_ft, vclose * p->paz_scale_s);

    g->t_entry_s = zone_entry(px, py, vx, vy, g->paz_ft, g->alt_reporting, a, adot,
                              g->paz_vert_ft, p->lookahead_s);
    g->caz = zone_entry(px, py, vx, vy, p->caz_ft, g->alt_reporting, a, adot, p->caz_vert_ft,
                        p->lookahead_s) >= 0.0;
    g->ta = g->t_entry_s >= 0.0;
    g->range_hit = g->ta;
    g->vert_hit = g->ta || !g->alt_reporting;
    g->proximate = r < WT_PROX_RANGE_NM && (!g->alt_reporting || fabs(a) < WT_PROX_ALT_FT);
}

void wt_alerter_init(wt_alerter *a, uint32_t own_icao, double elev_ft)
{
    memset(a, 0, sizeof *a);
    a->own_icao = own_icao;
    a->elev_ft = elev_ft;
    a->mode = WT_MODE_COMBINED;
    a->la = wt_lowalt_default;
}

void wt_alerter_set_mode(wt_alerter *a, wt_alert_mode mode)
{
    a->mode = mode;
}

static wt_adv_slot *slot_get(wt_alerter *a, uint32_t icao, bool create)
{
    for (unsigned i = 0; i < a->nslot; i++)
        if (a->slot[i].icao == icao)
            return &a->slot[i];
    if (!create || a->nslot >= WT_ADV_MAX)
        return NULL;
    wt_adv_slot *s = &a->slot[a->nslot++];
    memset(s, 0, sizeof *s);
    s->icao = icao;
    return s;
}

bool wt_alerter_is_ta(const wt_alerter *a, uint32_t icao)
{
    for (unsigned i = 0; i < a->nslot; i++)
        if (a->slot[i].icao == icao)
            return a->slot[i].ta;
    return false;
}

static void push(wt_adv_event *ev, unsigned max_ev, unsigned *nev, wt_evt_kind k, uint32_t icao,
                 uint32_t seq, const wt_ta_geom *g)
{
    if (*nev >= max_ev)
        return;
    wt_adv_event *e = &ev[(*nev)++];
    memset(e, 0, sizeof *e);
    e->kind = k;
    e->icao = icao;
    e->seq = seq;
    if (g)
        e->g = *g;
}

unsigned wt_alerter_step(wt_alerter *a, const wt_target_state *st, unsigned n, double t,
                         wt_adv_event *ev, unsigned max_ev, wt_ta_geom *geo)
{
    unsigned nev = 0;
    const wt_target_state *own = NULL;
    for (unsigned i = 0; i < n; i++)
        if (st[i].icao == a->own_icao)
            own = &st[i];
    if (geo)
        memset(geo, 0, n * sizeof *geo);

    if (a->data_ended) {
        for (unsigned i = 0; i < a->nslot; i++)
            a->slot[i].seen = false;
        goto age_slots;
    }

    a->own_valid = own && own->alt_valid && !own->on_ground;
    if (!a->own_valid && !(own && own->on_ground)) {
        /* Own state stale or missing (a gap in ownship's position fixes): nothing new can
         * be judged, but an advisory already up runs out its hold, as it does for a target
         * that drops out. Withdrawing it at once made a short own-position gap clear the
         * TA and chime it again a moment later for the same intruder. */
        for (unsigned i = 0; i < a->nslot; i++)
            a->slot[i].seen = false;
        goto age_slots;
    }
    if (!a->own_valid) {
        /* Ownship on the ground: every advisory is withdrawn and logged as cleared. */
        for (unsigned i = 0; i < a->nslot; i++)
            if (a->slot[i].ta)
                push(ev, max_ev, &nev, WT_EVT_TA_OFF, a->slot[i].icao, 0, NULL);
        a->nslot = 0;
        a->n_ta = 0;
        a->sl = 0;
        return nev;
    }

    double agl = own->alt_ft - a->elev_ft;
    const wt_sl_row *row = NULL;
    if (a->mode != WT_MODE_LOWALT) {
        row = wt_sl_select(own->alt_ft, agl, a->sl);
        a->sl = row->sl;
    } else {
        a->sl = 0;
    }

    for (unsigned i = 0; i < a->nslot; i++)
        a->slot[i].seen = false;

    for (unsigned i = 0; i < n; i++) {
        const wt_target_state *in = &st[i];
        if (in == own)
            continue;
        wt_ta_geom g;
        bool on_ground;
        if (a->mode == WT_MODE_TCAS) {
            wt_ta_test(own, in, row, &g);
            g.by_tcas = g.ta;
            on_ground = in->on_ground || (agl < WT_GROUND_CHECK_AGL && in->alt_valid &&
                                          in->alt_ft - a->elev_ft < WT_GROUND_ALLOW_FT);
        } else if (a->mode == WT_MODE_COMBINED) {
            /* Either test trips the alert. The TCAS side runs without its ground
             * declaration; only a target reporting surface position is skipped. */
            wt_ta_geom tg;
            wt_ta_test(own, in, row, &tg);
            wt_la_test(own, in, &a->la, &g);
            g.by_zone = g.ta;
            g.by_tcas = tg.ta;
            g.ta = g.by_zone || g.by_tcas;
            g.range_hit = g.range_hit || tg.range_hit;
            g.vert_hit = g.vert_hit || tg.vert_hit;
            on_ground = in->on_ground;
        } else {
            /* No inhibition from ownship's height: only a target that itself reports
             * being on the surface is left out. */
            wt_la_test(own, in, &a->la, &g);
            g.by_zone = g.ta;
            on_ground = in->on_ground;
        }
        if (on_ground) {
            g.ta = false;
            g.proximate = false;
        }
        if (geo)
            geo[i] = g;

        wt_adv_slot *s = slot_get(a, in->icao, g.ta);
        if (!s)
            continue;
        s->seen = true;
        uint32_t seq = in->last_seq > own->last_seq ? in->last_seq : own->last_seq;
        if (g.ta) {
            s->t_last_hit = t;
            if (!s->ta) {
                s->ta = true;
                s->t_on = t;
                push(ev, max_ev, &nev, WT_EVT_TA_ON, in->icao, seq, &g);
            }
        } else if (s->ta && t - s->t_last_hit >= WT_TA_HOLD_S) {
            s->ta = false;
            push(ev, max_ev, &nev, WT_EVT_TA_OFF, in->icao, seq, &g);
        }
    }

age_slots:
    /* Targets that dropped out of the picture keep their TA through the hold time. */
    a->n_ta = 0;
    for (unsigned i = 0; i < a->nslot;) {
        wt_adv_slot *s = &a->slot[i];
        if (!s->seen && s->ta && t - s->t_last_hit >= WT_TA_HOLD_S) {
            s->ta = false;
            push(ev, max_ev, &nev, WT_EVT_TA_OFF, s->icao, 0, NULL);
        }
        if (!s->ta) {
            a->slot[i] = a->slot[--a->nslot];
            continue;
        }
        a->n_ta++;
        i++;
    }
    return nev;
}
