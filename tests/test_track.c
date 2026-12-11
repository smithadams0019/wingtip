/*
 * Traffic table: first fix from an even/odd pair, local updates, jump rejection,
 * extrapolation, coasting limit and aging.
 */
#include <string.h>

#include "wt_check.h"
#include "wt_cpr.h"
#include "wt_track.h"

static uint32_t enc(double v, double dl)
{
    double m = v - dl * floor(v / dl);
    return (uint32_t)floor(131072.0 * m / dl + 0.5) & 0x1FFFFu;
}

static wt_adsb pos_msg(uint32_t icao, double lat, double lon, int odd, int32_t alt)
{
    wt_adsb m;
    memset(&m, 0, sizeof m);
    m.icao = icao;
    m.df = 17;
    m.tc = 11;
    m.kind = WT_ME_AIRPOS;
    m.alt_valid = true;
    m.alt_ft = alt;
    m.cpr_odd = odd != 0;
    double dlat = 360.0 / (60 - odd);
    m.cpr_lat = enc(lat, dlat);
    double rlat = dlat * (m.cpr_lat / 131072.0 + floor(lat / dlat));
    int ni = wt_cpr_nl(rlat) - odd;
    m.cpr_lon = enc(lon, 360.0 / (ni < 1 ? 1 : ni));
    return m;
}

static wt_adsb vel_msg(uint32_t icao, double gs, double trk, int32_t vr)
{
    wt_adsb m;
    memset(&m, 0, sizeof m);
    m.icao = icao;
    m.df = 17;
    m.tc = 19;
    m.kind = WT_ME_VELOCITY;
    m.vel_valid = true;
    m.speed_kt = gs;
    m.track_deg = trk;
    m.vr_valid = true;
    m.vr_fpm = vr;
    return m;
}

static wt_track_table tt;

static void test_first_fix(void)
{
    wt_tt_init(&tt);
    wt_adsb e = pos_msg(0xA1B2C3, 38.85, -77.04, 0, 2000);
    CHECK(!wt_tt_apply(&tt, &e, 100.0, 1)); /* one half: no position yet */
    wt_track *tr = wt_tt_find(&tt, 0xA1B2C3);
    CHECK(tr && !tr->pos_valid && tr->alt_valid && tr->alt_ft == 2000);
    CHECK(tt.st.pos_unresolved == 1);

    wt_adsb o = pos_msg(0xA1B2C3, 38.851, -77.04, 1, 2000);
    CHECK(wt_tt_apply(&tt, &o, 100.5, 2));
    CHECK(tr->pos_valid);
    CHECK_NEAR(tr->lat, 38.851, 1e-4);
    CHECK_NEAR(tr->lon, -77.04, 1e-4);
    CHECK(tt.st.pos_global == 1);
    CHECK(tr->last_seq == 2);

    /* Next frame decodes locally against the fix. */
    wt_adsb e2 = pos_msg(0xA1B2C3, 38.852, -77.04, 0, 2000);
    CHECK(wt_tt_apply(&tt, &e2, 101.0, 3));
    CHECK(tt.st.pos_local == 1);
    CHECK_NEAR(tr->lat, 38.852, 1e-4);
}

static void test_pair_too_far_apart(void)
{
    wt_tt_init(&tt);
    wt_adsb e = pos_msg(0x111111, 40.0, -74.0, 0, 5000);
    wt_adsb o = pos_msg(0x111111, 40.0, -74.0, 1, 5000);
    wt_tt_apply(&tt, &e, 0.0, 1);
    CHECK(!wt_tt_apply(&tt, &o, 10.5, 2)); /* > 10 s: not paired */
    CHECK(!wt_tt_find(&tt, 0x111111)->pos_valid);
}

static void test_jump_rejected(void)
{
    wt_tt_init(&tt);
    wt_adsb e = pos_msg(0x222222, 40.0, -74.0, 0, 5000);
    wt_adsb o = pos_msg(0x222222, 40.0, -74.0, 1, 5000);
    wt_tt_apply(&tt, &e, 0.0, 1);
    wt_tt_apply(&tt, &o, 0.2, 2);
    wt_track *tr = wt_tt_find(&tt, 0x222222);
    CHECK(tr->pos_valid);
    /* 30 NM in one second is not an aircraft. */
    wt_adsb far = pos_msg(0x222222, 40.5, -74.0, 0, 5000);
    CHECK(!wt_tt_apply(&tt, &far, 1.2, 3));
    CHECK(tt.st.pos_rejected == 1);
    CHECK_NEAR(tr->lat, 40.0, 1e-4);
}

static void test_extrapolate_and_coast(void)
{
    wt_tt_init(&tt);
    wt_adsb e = pos_msg(0x333333, 40.0, -74.0, 0, 3000);
    wt_adsb o = pos_msg(0x333333, 40.0, -74.0, 1, 3000);
    wt_adsb v = vel_msg(0x333333, 360.0, 0.0, 1200); /* due north, 6 NM/min, climbing */
    wt_tt_apply(&tt, &e, 0.0, 1);
    wt_tt_apply(&tt, &v, 0.0, 2);
    wt_tt_apply(&tt, &o, 0.0, 3);
    wt_track *tr = wt_tt_find(&tt, 0x333333);
    wt_target_state s;
    CHECK(wt_tt_state(tr, 5.0, WT_TRACK_COAST_S, &s));
    double east, north;
    wt_geo_offset_nm(tr->lat, tr->lon, s.lat, s.lon, &east, &north);
    CHECK_NEAR(north, 0.5, 1e-3); /* 360 kt * 5 s */
    CHECK_NEAR(east, 0.0, 1e-3);
    CHECK_NEAR(s.alt_ft, 3100.0, 1e-6); /* +1200 fpm * 5 s */
    CHECK_NEAR(s.pos_age_s, 5.0, 1e-9);
    CHECK(!wt_tt_state(tr, 8.5, WT_TRACK_COAST_S, &s)); /* beyond coasting */
}

static void test_ground_and_age(void)
{
    wt_tt_init(&tt);
    wt_adsb g;
    memset(&g, 0, sizeof g);
    g.icao = 0x444444;
    g.kind = WT_ME_SURFACE;
    g.tc = 7;
    wt_tt_apply(&tt, &g, 0.0, 1);
    CHECK(wt_tt_find(&tt, 0x444444)->on_ground);
    wt_adsb v = vel_msg(0x444444, 140.0, 90.0, 1500);
    wt_tt_apply(&tt, &v, 2.0, 2);
    CHECK(!wt_tt_find(&tt, 0x444444)->on_ground); /* airborne velocity clears it */

    wt_adsb e = pos_msg(0x555555, 40.0, -74.0, 0, 3000);
    wt_tt_apply(&tt, &e, 30.0, 3);
    CHECK(tt.count == 2);
    CHECK(wt_tt_age(&tt, 62.5, WT_TRACK_DROP_S) == 1); /* 0x444444 silent 60.5 s */
    CHECK(tt.count == 1 && wt_tt_find(&tt, 0x555555) && !wt_tt_find(&tt, 0x444444));
    CHECK(wt_tt_age(&tt, 91.0, WT_TRACK_DROP_S) == 1);
    CHECK(tt.count == 0 && tt.st.aged_out == 2);
}

static void test_table_full(void)
{
    wt_tt_init(&tt);
    for (uint32_t i = 0; i < WT_TRACK_MAX + 5; i++) {
        wt_adsb v = vel_msg(0x100000 + i, 200.0, 45.0, 0);
        wt_tt_apply(&tt, &v, 1.0, i);
    }
    CHECK(tt.count == WT_TRACK_MAX);
    CHECK(tt.st.table_full == 5);
}

int main(void)
{
    test_first_fix();
    test_pair_too_far_apart();
    test_jump_rejected();
    test_extrapolate_and_coast();
    test_ground_and_age();
    test_table_full();
    CHECK_DONE("test_track");
}
