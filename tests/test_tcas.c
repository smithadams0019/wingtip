/*
 * Sensitivity levels and the TA tests against the FAA TCAS II v7.1 Table 2 values,
 * plus the alerter's hold-down and own-state handling.
 */
#include <string.h>

#include "wt_check.h"
#include "wt_cpr.h"
#include "wt_tcas.h"

static void test_table(void)
{
    /* Table 2, TA columns. */
    const struct { int sl; double tau, dmod, zthr; } want[] = {
        {2, 20, 0.30, 850}, {3, 25, 0.33, 850}, {4, 30, 0.48, 850},
        {5, 40, 0.75, 850}, {6, 45, 1.00, 850}, {7, 48, 1.30, 850}};
    for (unsigned i = 0; i < 6; i++) {
        const wt_sl_row *r = wt_sl_row_for(want[i].sl, false);
        CHECK(r->sl == want[i].sl);
        CHECK_NEAR(r->tau_ta_s, want[i].tau, 0);
        CHECK_NEAR(r->dmod_ta_nm, want[i].dmod, 0);
        CHECK_NEAR(r->zthr_ta_ft, want[i].zthr, 0);
    }
    CHECK_NEAR(wt_sl_row_for(7, true)->zthr_ta_ft, 1200, 0);
    CHECK_NEAR(wt_sl_row_for(2, false)->tau_ra_s, 0, 0); /* RA inhibited in SL2 */
    CHECK_NEAR(wt_sl_row_for(3, false)->tau_ra_s, 15, 0);
}

static void test_select(void)
{
    /* (pressure alt, AGL) -> SL, no previous level */
    CHECK(wt_sl_select(500, 500, 0)->sl == 2);
    CHECK(wt_sl_select(1500, 999, 0)->sl == 2);
    CHECK(wt_sl_select(1500, 1000, 0)->sl == 3);
    CHECK(wt_sl_select(2400, 2349, 0)->sl == 3);
    CHECK(wt_sl_select(2400, 2350, 0)->sl == 4);
    CHECK(wt_sl_select(4999, 4999, 0)->sl == 4);
    CHECK(wt_sl_select(5000, 5000, 0)->sl == 5);
    CHECK(wt_sl_select(10000, 10000, 0)->sl == 6);
    CHECK(wt_sl_select(20000, 20000, 0)->sl == 7);
    CHECK(wt_sl_select(43000, 43000, 0)->zthr_ta_ft == 1200);
    /* Denver: 5,431 ft field, 600 ft AGL is still SL2 though pressure alt > 5000. */
    CHECK(wt_sl_select(6031, 600, 0)->sl == 2);

    /* Hysteresis: climbing through 1000 AGL switches only past 1100. */
    CHECK(wt_sl_select(1050, 1050, 2)->sl == 2);
    CHECK(wt_sl_select(1101, 1101, 2)->sl == 3);
    /* Descending through 5000 switches only below 4900. */
    CHECK(wt_sl_select(4950, 4950, 5)->sl == 5);
    CHECK(wt_sl_select(4899, 4899, 5)->sl == 4);
}

/* Own aircraft at the origin; intruder at (east,north) NM with velocities in kt. */
static wt_target_state ac(uint32_t icao, double east, double north, double ve, double vn,
                          double alt, double vr)
{
    wt_target_state s;
    memset(&s, 0, sizeof s);
    s.icao = icao;
    s.lat = 38.85;
    s.lon = -77.04;
    wt_geo_move(&s.lat, &s.lon, east, north);
    s.vel_valid = true;
    s.ve_kt = ve;
    s.vn_kt = vn;
    s.alt_valid = true;
    s.alt_ft = alt;
    s.vr_valid = true;
    s.vr_fpm = vr;
    return s;
}

static void test_range_tau(void)
{
    const wt_sl_row *sl4 = wt_sl_row_for(4, false);
    wt_target_state own = ac(1, 0, 0, 0, 150, 3000, 0);
    wt_ta_geom g;

    /* Head-on, 300 kt closure: 2.0 NM is 24 s of range tau. Modified tau with
     * DMOD 0.48: (4 - 0.2304)/(300*2)*3600 = 22.6 s < 30 -> range hit. */
    wt_target_state in = ac(2, 0, 2.0, 0, -150, 3000, 0);
    wt_ta_test(&own, &in, sl4, &g);
    CHECK_NEAR(g.range_nm, 2.0, 1e-3);
    CHECK_NEAR(g.range_rate_kt, -300.0, 0.5);
    CHECK_NEAR(g.tau_s, 24.0, 0.05);
    CHECK(g.range_hit && g.vert_hit && g.ta);
    CHECK_NEAR(g.bearing_deg, 0.0, 0.01);

    /* Same closure from 2.8 NM: modified tau 33.0 s > 30 -> no TA yet. */
    in = ac(2, 0, 2.8, 0, -150, 3000, 0);
    wt_ta_test(&own, &in, sl4, &g);
    CHECK(!g.range_hit && !g.ta);

    /* Inside DMOD and diverging: still a range hit (DMOD protects slow encounters). */
    in = ac(2, 0.4, 0, 100, 150, 3200, 0);
    wt_ta_test(&own, &in, sl4, &g);
    CHECK(g.range_hit && g.tau_s < 0);
    CHECK(g.ta);

    /* Diverging outside DMOD: no hit. */
    in = ac(2, 1.0, 0, 200, 150, 3000, 0);
    wt_ta_test(&own, &in, sl4, &g);
    CHECK(!g.range_hit);
}

static void test_vertical(void)
{
    const wt_sl_row *sl4 = wt_sl_row_for(4, false);
    wt_target_state own = ac(1, 0, 0, 0, 150, 3000, 0);
    wt_ta_geom g;

    /* 849 ft below and level: inside ZTHR. */
    wt_target_state in = ac(2, 0, 1.5, 0, -150, 2151, 0);
    wt_ta_test(&own, &in, sl4, &g);
    CHECK(g.vert_hit && g.ta);
    CHECK_NEAR(g.rel_alt_ft, -849, 1e-6);

    /* 1500 ft below and level: outside ZTHR, no closure -> no TA. */
    in = ac(2, 0, 1.5, 0, -150, 1500, 0);
    wt_ta_test(&own, &in, sl4, &g);
    CHECK(g.range_hit && !g.vert_hit && !g.ta);

    /* 1500 ft below climbing 4000 fpm: 22.5 s to co-altitude < 30 -> TA. */
    in = ac(2, 0, 1.5, 0, -150, 1500, 4000);
    wt_ta_test(&own, &in, sl4, &g);
    CHECK_NEAR(g.vtau_s, 22.5, 1e-6);
    CHECK(g.vert_hit && g.ta);

    /* Non-altitude-reporting: range test alone at the RA tau (20 s in SL4). */
    in = ac(2, 0, 2.0, 0, -150, 0, 0);
    in.alt_valid = false;
    wt_ta_test(&own, &in, sl4, &g);
    CHECK(!g.alt_reporting && !g.ta); /* modified tau 22.6 s > 20 */
    in = ac(2, 0, 1.6, 0, -150, 0, 0);
    in.alt_valid = false;
    wt_ta_test(&own, &in, sl4, &g);
    CHECK(g.ta);
}

static void test_alerter(void)
{
    wt_alerter a;
    wt_alerter_init(&a, 1, 0.0);
    CHECK(a.mode == WT_MODE_COMBINED); /* the default */
    wt_alerter_set_mode(&a, WT_MODE_TCAS);
    wt_target_state st[2];
    wt_adv_event ev[8];

    /* Converging pair at 3000 ft over sea-level ground: SL4. */
    st[0] = ac(1, 0, 0, 0, 150, 3000, 0);
    st[1] = ac(2, 0, 3.0, 0, -150, 3300, 0);
    st[1].last_seq = 77;
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 8, NULL) == 0);
    CHECK(a.sl == 4);

    st[1] = ac(2, 0, 2.0, 0, -150, 3300, 0);
    st[1].last_seq = 90;
    unsigned n = wt_alerter_step(&a, st, 2, 3.0, ev, 8, NULL);
    CHECK(n == 1 && ev[0].kind == WT_EVT_TA_ON && ev[0].icao == 2 && ev[0].seq == 90);
    CHECK(a.n_ta == 1 && wt_alerter_is_ta(&a, 2));

    /* Pass and diverge: the TA holds 8 s after the last hit, then clears once. */
    st[1] = ac(2, 0, -2.0, 0, -150, 3300, 0);
    CHECK(wt_alerter_step(&a, st, 2, 10.0, ev, 8, NULL) == 0);
    CHECK(wt_alerter_is_ta(&a, 2));
    n = wt_alerter_step(&a, st, 2, 11.0, ev, 8, NULL);
    CHECK(n == 1 && ev[0].kind == WT_EVT_TA_OFF);
    CHECK(a.n_ta == 0 && a.nslot == 0);

    /* Own state lost while a TA is up (gap in own fixes): the TA is held, not withdrawn,
     * and runs out 8 s after its last hit; no second TA_ON when own comes back in time. */
    st[1] = ac(2, 0, 1.0, 0, -150, 3300, 0);
    CHECK(wt_alerter_step(&a, st, 2, 20.0, ev, 8, NULL) == 1);
    CHECK(wt_alerter_step(&a, &st[1], 1, 20.1, ev, 8, NULL) == 0);
    CHECK(!a.own_valid && a.n_ta == 1 && wt_alerter_is_ta(&a, 2));
    CHECK(wt_alerter_step(&a, &st[1], 1, 27.9, ev, 8, NULL) == 0 && a.n_ta == 1);
    st[1] = ac(2, 0, 0.8, 0, -150, 3300, 0);
    CHECK(wt_alerter_step(&a, st, 2, 28.0, ev, 8, NULL) == 0);
    CHECK(a.own_valid && a.n_ta == 1);
    /* ... and a gap longer than the hold clears it once. */
    CHECK(wt_alerter_step(&a, &st[1], 1, 35.0, ev, 8, NULL) == 0);
    n = wt_alerter_step(&a, &st[1], 1, 36.0, ev, 8, NULL);
    CHECK(n == 1 && ev[0].kind == WT_EVT_TA_OFF && a.n_ta == 0);

    /* Ownship on the ground while a TA is up: withdrawn at once. */
    CHECK(wt_alerter_step(&a, st, 2, 40.0, ev, 8, NULL) == 1);
    st[0].on_ground = true;
    n = wt_alerter_step(&a, st, 2, 40.1, ev, 8, NULL);
    CHECK(n == 1 && ev[0].kind == WT_EVT_TA_OFF && !a.own_valid);
    st[0].on_ground = false;

    /* Intruder on the ground near the field: no TA while own is low. */
    wt_alerter_init(&a, 1, 600.0);
    wt_alerter_set_mode(&a, WT_MODE_TCAS);
    st[0] = ac(1, 0, 0, 0, 120, 1400, -700);   /* 800 ft AGL, SL2 */
    st[1] = ac(2, 0, 0.2, 0, 0, 650, 0);       /* 50 ft above field: on ground */
    wt_ta_geom geo[2];
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 8, geo) == 0);
    CHECK(a.sl == 2 && !geo[1].ta);
    st[1].on_ground = false;
    st[1].alt_ft = 1100;                       /* 500 ft AGL: airborne helicopter */
    CHECK(wt_alerter_step(&a, st, 2, 0.1, ev, 8, geo) == 1);
}

/* After the frames end nothing new is raised from projected tracks; a TA already up
 * runs out its hold and clears. Frames resuming re-enable the tests. */
static void test_data_ended(void)
{
    wt_alerter a;
    wt_target_state st[3];
    wt_adv_event ev[8];
    wt_alerter_init(&a, 1, 0.0);
    st[0] = ac(1, 0, 0, 0, 150, 3000, 0);
    st[1] = ac(2, 0, 2.0, 0, -150, 3300, 0); /* TA now */
    st[2] = ac(3, 1.0, 0, -150, 0, 3200, 0); /* would be a TA (tau 18.5 s) once tested */
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 8, NULL) == 1);
    a.data_ended = true;
    CHECK(wt_alerter_step(&a, st, 3, 1.0, ev, 8, NULL) == 0);
    CHECK(!wt_alerter_is_ta(&a, 3) && wt_alerter_is_ta(&a, 2));
    CHECK(wt_alerter_step(&a, st, 3, 7.9, ev, 8, NULL) == 0);
    unsigned n = wt_alerter_step(&a, st, 3, 8.0, ev, 8, NULL);
    CHECK(n == 1 && ev[0].kind == WT_EVT_TA_OFF && ev[0].icao == 2);
    CHECK(a.n_ta == 0);
    a.data_ended = false;
    CHECK(wt_alerter_step(&a, st, 3, 9.0, ev, 8, NULL) == 2);
}

int main(void)
{
    test_table();
    test_select();
    test_range_tau();
    test_vertical();
    test_alerter();
    test_data_ended();
    CHECK_DONE("test_tcas");
}
