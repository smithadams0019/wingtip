/*
 * wt_track.c - traffic table built from decoded ADS-B messages.
 */
#include "wt_track.h"

#include <math.h>
#include <string.h>

#include "wt_cpr.h"

#define POS_JUMP_SLACK_NM 0.5 /* CPR quantisation plus timestamp jitter */
#define POS_REJECT_RESET 3    /* this many rejected fixes in a row: re-acquire globally */
#define VEL_MAX_AGE_S 15.0
#define GROUND_HOLD_S 30.0

void wt_tt_init(wt_track_table *tt)
{
    memset(tt, 0, sizeof *tt);
}

wt_track *wt_tt_find(wt_track_table *tt, uint32_t icao)
{
    for (unsigned i = 0; i < tt->count; i++)
        if (tt->t[i].icao == icao)
            return &tt->t[i];
    return NULL;
}

static wt_track *find_or_add(wt_track_table *tt, uint32_t icao, double t)
{
    wt_track *tr = wt_tt_find(tt, icao);
    if (tr)
        return tr;
    if (tt->count >= WT_TRACK_MAX) {
        tt->st.table_full++;
        return NULL;
    }
    tr = &tt->t[tt->count++];
    memset(tr, 0, sizeof *tr);
    tr->icao = icao;
    tr->t_first = t;
    return tr;
}

static bool plausible(const wt_track *tr, double lat, double lon, double t)
{
    if (!tr->pos_valid)
        return true;
    double dt = fabs(t - tr->t_pos);
    double e, n;
    wt_geo_offset_nm(tr->lat, tr->lon, lat, lon, &e, &n);
    return sqrt(e * e + n * n) <= WT_TRACK_MAX_SPEED_KT * dt / 3600.0 + POS_JUMP_SLACK_NM;
}

static bool resolve_position(wt_track_table *tt, wt_track *tr, const wt_adsb *m, double t)
{
    int i = m->cpr_odd ? 1 : 0;
    tr->cpr_have[i] = true;
    tr->cpr_lat[i] = m->cpr_lat;
    tr->cpr_lon[i] = m->cpr_lon;
    tr->cpr_t[i] = t;

    double lat, lon;
    bool got = false, local = false;
    if (tr->pos_valid && t - tr->t_pos <= WT_TRACK_LOCAL_REF_S) {
        got = wt_cpr_local(m->cpr_lat, m->cpr_lon, m->cpr_odd, tr->lat, tr->lon, &lat, &lon);
        local = got;
    }
    if (!got && tr->cpr_have[0] && tr->cpr_have[1] &&
        fabs(tr->cpr_t[0] - tr->cpr_t[1]) <= WT_CPR_PAIR_MAX_S) {
        got = wt_cpr_global(tr->cpr_lat[0], tr->cpr_lon[0], tr->cpr_lat[1], tr->cpr_lon[1],
                            m->cpr_odd, &lat, &lon);
    }
    if (!got) {
        tt->st.pos_unresolved++;
        return false;
    }
    if (!plausible(tr, lat, lon, t)) {
        tt->st.pos_rejected++;
        if (++tr->n_pos_rejected >= POS_REJECT_RESET) {
            /* The stored fix is the odd one out; start again from a global pair. */
            tr->pos_valid = false;
            tr->n_pos_rejected = 0;
        }
        return false;
    }
    tr->n_pos_rejected = 0;
    if (local)
        tt->st.pos_local++;
    else
        tt->st.pos_global++;
    tr->pos_valid = true;
    tr->lat = lat;
    tr->lon = lon;
    tr->t_pos = t;
    return true;
}

bool wt_tt_apply(wt_track_table *tt, const wt_adsb *m, double t, uint32_t seq)
{
    tt->st.frames++;
    wt_track *tr = find_or_add(tt, m->icao, t);
    if (!tr)
        return false;
    if (t > tr->t_last)
        tr->t_last = t;
    tr->last_seq = seq;
    tr->n_msgs++;

    switch (m->kind) {
    case WT_ME_IDENT:
        memcpy(tr->callsign, m->callsign, sizeof tr->callsign);
        tr->category = m->category;
        return false;
    case WT_ME_SURFACE:
        tr->on_ground = true;
        tr->t_ground = t;
        return false;
    case WT_ME_VELOCITY:
        if (m->vel_valid) {
            double rad = m->track_deg * WT_PI / 180.0;
            tr->vn_kt = m->speed_kt * cos(rad);
            tr->ve_kt = m->speed_kt * sin(rad);
            tr->vel_valid = true;
            tr->t_vel = t;
        }
        if (m->vr_valid) {
            tr->vr_fpm = m->vr_fpm;
            tr->vr_valid = true;
        }
        tr->on_ground = false;
        return false;
    case WT_ME_AIRPOS:
        if (m->alt_valid) {
            tr->alt_ft = m->alt_ft;
            tr->alt_valid = true;
            tr->t_alt = t;
        }
        tr->on_ground = false;
        return resolve_position(tt, tr, m, t);
    case WT_ME_AIRPOS_GNSS:
        tr->on_ground = false;
        return resolve_position(tt, tr, m, t);
    default:
        return false;
    }
}

unsigned wt_tt_age(wt_track_table *tt, double now, double drop_s)
{
    unsigned gone = 0;
    for (unsigned i = 0; i < tt->count;) {
        if (now - tt->t[i].t_last > drop_s) {
            tt->t[i] = tt->t[--tt->count];
            gone++;
        } else {
            i++;
        }
    }
    tt->st.aged_out += gone;
    return gone;
}

bool wt_tt_state(const wt_track *tr, double t, double coast_s, wt_target_state *out)
{
    if (!tr->pos_valid)
        return false;
    double age = t - tr->t_pos;
    if (age > coast_s || age < -1.0)
        return false;

    memset(out, 0, sizeof *out);
    out->icao = tr->icao;
    memcpy(out->callsign, tr->callsign, sizeof out->callsign);
    out->category = tr->category;
    out->on_ground = tr->on_ground && (t - tr->t_ground) <= GROUND_HOLD_S;
    out->pos_age_s = age;
    out->last_seq = tr->last_seq;
    out->lat = tr->lat;
    out->lon = tr->lon;

    out->vel_valid = tr->vel_valid && (t - tr->t_vel) <= VEL_MAX_AGE_S;
    if (out->vel_valid) {
        out->vn_kt = tr->vn_kt;
        out->ve_kt = tr->ve_kt;
        wt_geo_move(&out->lat, &out->lon, tr->ve_kt * age / 3600.0, tr->vn_kt * age / 3600.0);
    }
    out->vr_valid = tr->vr_valid && out->vel_valid;
    out->vr_fpm = out->vr_valid ? tr->vr_fpm : 0.0;

    out->alt_valid = tr->alt_valid && (t - tr->t_alt) <= coast_s;
    if (out->alt_valid) {
        out->alt_ft = tr->alt_ft;
        if (out->vr_valid)
            out->alt_ft += out->vr_fpm * (t - tr->t_alt) / 60.0;
    }
    return true;
}
