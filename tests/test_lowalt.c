/*
 * The default low-altitude alert mode: 30 s projection into a closure-scaled
 * protection cylinder (wt_la_test), and the alerter difference from TCAS mode near
 * the ground. Geometries are hand-made; expected times are worked out in comments.
 */
#include <string.h>

#include "wt_check.h"
#include "wt_cpr.h"
#include "wt_tcas.h"

#define FT_PER_NM 6076.12
#define FTS_PER_KT 1.68781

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

static const wt_lowalt_params *P = &wt_lowalt_default;

static void test_params(void)
{
    CHECK_NEAR(P->lookahead_s, 30.0, 0);
    CHECK_NEAR(P->paz_min_ft, 750.0, 0);
    CHECK_NEAR(P->paz_min_vert_ft, 300.0, 0);
    CHECK_NEAR(P->caz_ft, 500.0, 0);
    CHECK_NEAR(P->caz_vert_ft, 200.0, 0);
    wt_alert_mode m;
    CHECK(wt_mode_parse("tcas", &m) && m == WT_MODE_TCAS);
    CHECK(wt_mode_parse("lowalt", &m) && m == WT_MODE_LOWALT);
    CHECK(!wt_mode_parse("TA", &m));
}

static void test_head_on(void)
{
    wt_target_state own = ac(1, 0, 0, 0, 150, 3000, 0);
    wt_ta_geom g;
    /* 300 kt closure = 506.3 ft/s; zone radius 5 s x 506.3 = 2532 ft.
     * From 5 NM: entry in (30381 - 2532)/506.3 = 55 s > 30 s -> no alert yet. */
    wt_target_state in = ac(2, 0, 5.0, 0, -150, 3000, 0);
    wt_la_test(&own, &in, P, &g);
    CHECK_NEAR(g.paz_ft, 300 * FTS_PER_KT * 5.0, 1.0);
    CHECK(!g.ta && g.t_entry_s < 0);
    /* From 2 NM: (12152 - 2532)/506.3 = 19.0 s -> alert. */
    in = ac(2, 0, 2.0, 0, -150, 3000, 0);
    wt_la_test(&own, &in, P, &g);
    CHECK(g.ta);
    CHECK_NEAR(g.t_entry_s, (2.0 * FT_PER_NM - 300 * FTS_PER_KT * 5.0) / (300 * FTS_PER_KT), 0.05);
    CHECK(g.caz); /* straight at each other: the 500 ft zone is hit too */
}

static void test_misses(void)
{
    wt_ta_geom g;
    /* Same course, same speed, 1 NM abeam: never closes. */
    wt_target_state own = ac(1, 0, 0, 0, 140, 1500, 0);
    wt_target_state in = ac(2, 1.0, 0, 0, 140, 1500, 0);
    wt_la_test(&own, &in, P, &g);
    CHECK(!g.ta);
    /* Directly overhead pass but 1,000 ft above, both level: vertical slab never met. */
    own = ac(1, 0, 0, 0, 150, 3000, 0);
    in = ac(2, 0, 1.0, 0, -150, 4000, 0);
    wt_la_test(&own, &in, P, &g);
    CHECK(!g.ta);
    /* Converging but passing 0.5 NM (3038 ft) to the side at 100 kt closure: zone is
     * 750 ft, so no alert. */
    own = ac(1, 0, 0, 0, 100, 2000, 0);
    in = ac(2, 0.5, 1.0, 0, 0, 2000, 0);
    wt_la_test(&own, &in, P, &g);
    CHECK(!g.ta);
}

static void test_vertical_closure(void)
{
    wt_ta_geom g;
    /* Intruder 0.1 NM (608 ft) ahead on the same track, 10 kt slower, so it stays
     * inside the 750 ft horizontal zone throughout; it is 1,000 ft below climbing
     * 2,000 fpm (33.3 ft/s): vertical zone 300 ft (5 s x 33.3 = 167 < 300), entry at
     * (1000 - 300)/33.3 = 21 s. */
    wt_target_state own = ac(1, 0, 0, 0, 120, 2500, 0);
    wt_target_state in = ac(2, 0, 0.1, 0, 110, 1500, 2000);
    wt_la_test(&own, &in, P, &g);
    CHECK(g.ta);
    CHECK_NEAR(g.t_entry_s, 21.0, 0.05);
    CHECK_NEAR(g.vtau_s, 30.0, 1e-6);
}

static void test_inside_and_noalt(void)
{
    wt_ta_geom g;
    wt_target_state own = ac(1, 0, 0, 0, 100, 1000, 0);
    wt_target_state in = ac(2, 0.05, 0, 0, 100, 1100, 0); /* 304 ft abeam, 100 ft above */
    wt_la_test(&own, &in, P, &g);
    CHECK(g.ta && g.caz);
    CHECK_NEAR(g.t_entry_s, 0.0, 1e-9);
    /* Not reporting altitude: the horizontal test alone decides. */
    in = ac(2, 0, 1.0, 0, -100, 0, 0);
    in.alt_valid = false;
    wt_la_test(&own, &in, P, &g);
    CHECK(g.ta && !g.alt_reporting);
}

/* The DCA geometry in miniature: an airliner on short final 400 ft above the field,
 * a helicopter 200 ft lower crossing its path. TCAS mode (SL2, ground declaration
 * below 1,750 ft AGL, intruder 200 ft above the field -> "on ground") stays silent;
 * the low-altitude mode alerts. */
static void test_dca_like(void)
{
    wt_alerter a;
    wt_target_state st[2];
    wt_adv_event ev[4];
    st[0] = ac(1, 0, 0, 0, 140, 415, -700);
    st[1] = ac(2, -0.6, 0.6, 100, 0, 215, 0);

    wt_alerter_init(&a, 1, 15.0);
    wt_alerter_set_mode(&a, WT_MODE_TCAS);
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, NULL) == 0);
    CHECK(a.sl == 2);

    wt_alerter_init(&a, 1, 15.0);
    wt_alerter_set_mode(&a, WT_MODE_LOWALT);
    wt_ta_geom geo[2];
    unsigned n = wt_alerter_step(&a, st, 2, 0.0, ev, 4, geo);
    CHECK(n == 1 && ev[0].kind == WT_EVT_TA_ON && ev[0].icao == 2);
    CHECK(a.sl == 0);
    CHECK(geo[1].t_entry_s > 0.0 && geo[1].t_entry_s < 30.0);

    /* Combined (the default): the zone trips, the TCAS side would too now that its
     * ground declaration is off (300 ft below at 0.85 NM inside SL2's tau). */
    wt_alerter_init(&a, 1, 15.0);
    CHECK(a.mode == WT_MODE_COMBINED);
    n = wt_alerter_step(&a, st, 2, 0.0, ev, 4, geo);
    CHECK(n == 1 && ev[0].kind == WT_EVT_TA_ON && geo[1].by_zone);
    CHECK(a.sl == 2);

    /* A target reporting surface position is still left out. */
    wt_alerter_init(&a, 1, 15.0);
    st[1].on_ground = true;
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, NULL) == 0);
}

/* Combined mode = OR of the two tests, each case built to trip exactly one. */
static void test_combined(void)
{
    wt_alerter a;
    wt_target_state st[2];
    wt_adv_event ev[4];
    wt_ta_geom geo[2];
    wt_alert_mode m;
    CHECK(wt_mode_parse("combined", &m) && m == WT_MODE_COMBINED);
    CHECK(strcmp(wt_mode_name(WT_MODE_COMBINED), "combined") == 0);

    /* TCAS only: head-on at 3,000 ft, 500 ft apart vertically, 2 NM. SL4 TA (tau 22.6 s,
     * 500 < 850 ft ZTHR) but the 300 ft zone is never entered. */
    st[0] = ac(1, 0, 0, 0, 150, 3000, 0);
    st[1] = ac(2, 0, 2.0, 0, -150, 3500, 0);
    wt_alerter_init(&a, 1, 0.0);
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, geo) == 1);
    CHECK(geo[1].by_tcas && !geo[1].by_zone);
    wt_alerter_init(&a, 1, 0.0);
    wt_alerter_set_mode(&a, WT_MODE_LOWALT);
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, NULL) == 0);

    /* Zone only: slow overtake 0.1 NM ahead at 3,000 ft, intruder 1,000 ft below
     * climbing 1,800 fpm (30 ft/s). TCAS SL4: inside DMOD, but 1,000 ft > ZTHR 850 and
     * vertical tau 33.3 s > 30 s -> no TCAS TA. Zone: (1000 - 300)/30 = 23.3 s -> TA. */
    st[0] = ac(1, 0, 0, 0, 120, 3000, 0);
    st[1] = ac(2, 0, 0.1, 0, 110, 2000, 1800);
    wt_alerter_init(&a, 1, 0.0);
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, geo) == 1);
    CHECK(geo[1].by_zone && !geo[1].by_tcas);
    CHECK_NEAR(geo[1].t_entry_s, 700.0 / 30.0, 0.05);

    /* Neither: parallel 1 NM abeam. */
    st[1] = ac(2, 1.0, 0, 0, 120, 3000, 0);
    wt_alerter_init(&a, 1, 0.0);
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, geo) == 0);
    CHECK(!geo[1].by_zone && !geo[1].by_tcas);

    /* TCAS side has no ground declaration in combined mode: own 800 ft AGL, intruder
     * 250 ft above the field, 2 NM ahead closing 300 kt, 550 ft below: TCAS-mode stays
     * silent (intruder declared on ground), combined alerts. */
    st[0] = ac(1, 0, 0, 0, 150, 1400, 0);
    st[1] = ac(2, 0, 1.4, 0, -150, 850, 0);
    wt_alerter_init(&a, 1, 600.0);
    wt_alerter_set_mode(&a, WT_MODE_TCAS);
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, NULL) == 0);
    wt_alerter_init(&a, 1, 600.0);
    CHECK(wt_alerter_step(&a, st, 2, 0.0, ev, 4, geo) == 1);
    CHECK(geo[1].by_tcas && !geo[1].by_zone);
}

int main(void)
{
    test_params();
    test_head_on();
    test_misses();
    test_vertical_closure();
    test_inside_and_noalt();
    test_dca_like();
    test_combined();
    CHECK_DONE("test_lowalt");
}
