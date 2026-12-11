/*
 * pn_geom.c - panel layout maths (no Screen, no QNX: tested on the host).
 */
#include "pn_geom.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PN_PI 3.14159265358979323846

const double pn_ranges[] = {2.0, 3.0, 6.0, 12.0, 20.0};
const unsigned pn_nranges = sizeof pn_ranges / sizeof pn_ranges[0];

#define PN_RANGE_FILL 0.90   /* keep the targets that matter inside this share of the ring */
#define PN_RANGE_SHRINK 0.75 /* zoom in only when they fit this share of the smaller ring */

double pn_rel_bearing(double bearing_deg, double own_trk_deg)
{
    double r = fmod(bearing_deg - own_trk_deg, 360.0);
    if (r < -180.0)
        r += 360.0;
    if (r >= 180.0)
        r -= 360.0;
    return r;
}

int pn_clock(double rel_bearing_deg)
{
    double r = fmod(rel_bearing_deg, 360.0);
    if (r < 0)
        r += 360.0;
    int c = (int)lround(r / 30.0) % 12;
    return c == 0 ? 12 : c;
}

pn_pt pn_project(double bearing_deg, double range_nm, double own_trk_deg, double scale_nm,
                 double cx, double cy, double radius_px)
{
    pn_pt p = {cx, cy, false};
    if (!(scale_nm > 0) || !(range_nm >= 0))
        return p;
    double frac = range_nm / scale_nm;
    if (frac > 1.0) {
        frac = 1.0;
        p.clipped = true;
    }
    double a = pn_rel_bearing(bearing_deg, own_trk_deg) * PN_PI / 180.0;
    p.x = cx + frac * radius_px * sin(a);
    p.y = cy - frac * radius_px * cos(a);
    return p;
}

double pn_range_pick(const pn_view *v, double current_nm)
{
    double need = 0; /* furthest TA or proximate target */
    for (unsigned i = 0; i < v->n && i < PN_MAX_TARGETS; i++)
        if (v->t[i].sym != PN_SYM_OTHER && v->t[i].range_nm > need)
            need = v->t[i].range_nm;

    unsigned want = pn_nranges - 1;
    for (unsigned k = 0; k < pn_nranges; k++)
        if (need <= pn_ranges[k] * PN_RANGE_FILL) {
            want = k;
            break;
        }
    if (current_nm <= 0)
        return need > 0 || pn_ranges[want] >= 6.0 ? pn_ranges[want] : 6.0;

    unsigned cur = pn_nranges;
    for (unsigned k = 0; k < pn_nranges; k++)
        if (fabs(pn_ranges[k] - current_nm) < 1e-9)
            cur = k;
    if (cur == pn_nranges)
        return pn_ranges[want];
    if (want > cur)
        return pn_ranges[want]; /* something important is outside: widen at once */
    /* Narrow one step at a time, and only with room to spare. Never below 6 nm without a
     * TA or proximate target: the crew should see the airspace around them. */
    if (cur > 0 && want < cur) {
        double smaller = pn_ranges[cur - 1];
        double floor_nm = need > 0 ? 0 : 6.0;
        if (smaller >= floor_nm && need <= smaller * PN_RANGE_SHRINK)
            return smaller;
    }
    return pn_ranges[cur];
}

bool pn_alt_tag(double rel_alt_ft, bool reporting, char out[4])
{
    out[0] = '\0';
    if (!reporting || !isfinite(rel_alt_ft))
        return false;
    long h = lround(rel_alt_ft / 100.0);
    if (h > 99)
        h = 99;
    if (h < -99)
        h = -99;
    if (h == 0)
        snprintf(out, 4, "00");
    else
        snprintf(out, 4, "%c%02ld", h > 0 ? '+' : '-', h > 0 ? h : -h);
    return true;
}

int pn_trend(double vr_fpm)
{
    if (!isfinite(vr_fpm))
        return 0;
    if (vr_fpm >= 500.0)
        return 1;
    if (vr_fpm <= -500.0)
        return -1;
    return 0;
}

const char *pn_vertical_word(const pn_target *t)
{
    if (!t->alt_reporting)
        return "ALT ?";
    if (t->rel_alt_ft > 300.0)
        return "HIGH";
    if (t->rel_alt_ft < -300.0)
        return "LOW";
    return "LEVEL";
}

void pn_callout(const pn_target *t, double own_trk_deg, char *out, size_t len)
{
    int clk = pn_clock(pn_rel_bearing(t->bearing_deg, own_trk_deg));
    snprintf(out, len, "%d O'CLOCK %s %.1f NM", clk, pn_vertical_word(t), t->range_nm);
}

void pn_reason(const pn_target *t, char *out, size_t len)
{
    if (t->by_zone && t->t_entry_s == 0)
        snprintf(out, len, "INSIDE ZONE");
    else if (t->by_zone && t->t_entry_s > 0)
        snprintf(out, len, "ZONE IN %.0f S", t->t_entry_s);
    else if (t->by_tcas && t->tau_s >= 0)
        snprintf(out, len, "TAU %.0f S", t->tau_s);
    else if (t->by_tcas)
        snprintf(out, len, "INSIDE DMOD");
    else
        snprintf(out, len, "HOLDING");
}

const char *pn_trip_name(const pn_target *t)
{
    if (t->by_zone && t->by_tcas)
        return "ZONE+TCAS";
    if (t->by_zone)
        return "ZONE";
    if (t->by_tcas)
        return "TCAS";
    return "";
}

/* Seconds to the event that makes this TA urgent; large when unknown. */
static double urgency_s(const pn_target *t)
{
    double u = 1e9;
    if (t->by_zone && t->t_entry_s >= 0)
        u = t->t_entry_s;
    if (t->by_tcas && t->tau_s >= 0 && t->tau_s < u)
        u = t->tau_s;
    return u;
}

int pn_lead_ta(const pn_view *v)
{
    int best = -1;
    for (unsigned i = 0; i < v->n && i < PN_MAX_TARGETS; i++) {
        const pn_target *t = &v->t[i];
        if (t->sym != PN_SYM_TA)
            continue;
        if (best < 0) {
            best = (int)i;
            continue;
        }
        const pn_target *b = &v->t[best];
        double ut = urgency_s(t), ub = urgency_s(b);
        if (ut < ub || (ut == ub && t->range_nm < b->range_nm))
            best = (int)i;
    }
    return best;
}

const char *pn_mode_name(int mode)
{
    switch (mode) {
    case PN_MODE_LOWALT: return "LOW-ALT ZONE";
    case PN_MODE_TCAS: return "TCAS TABLE";
    case PN_MODE_COMBINED: return "COMBINED";
    default: return "MODE ?";
    }
}

const char *pn_mode_detail(int mode)
{
    switch (mode) {
    case PN_MODE_LOWALT: return "30 S ZONE PROJECTION";
    case PN_MODE_TCAS: return "TCAS II V7.1 TA TABLE";
    case PN_MODE_COMBINED: return "ZONE OR TCAS TABLE";
    default: return "";
    }
}

void pn_target_name(const pn_target *t, char *out, size_t len)
{
    char cs[sizeof t->callsign];
    memcpy(cs, t->callsign, sizeof cs);
    cs[sizeof cs - 1] = '\0';
    size_t n = strlen(cs);
    while (n > 0 && cs[n - 1] == ' ')
        cs[--n] = '\0';
    if (n > 0)
        snprintf(out, len, "%s", cs);
    else
        snprintf(out, len, "%06X", (unsigned)(t->icao & 0xFFFFFFu));
}
