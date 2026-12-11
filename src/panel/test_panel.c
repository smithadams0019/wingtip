/*
 * test_panel.c - host tests of the panel's layout maths, font and scene.
 *
 *   make -C src/panel test             run the checks
 *   build/panel/test_panel out.ppm     also write the test scene, for a look at the design
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../tests/wt_check.h"
#include "pn_geom.h"
#include "pn_raster.h"
#include "pn_scene.h"

static pn_target tgt(pn_sym sym, double brg, double rng, double rel_alt)
{
    pn_target t;
    memset(&t, 0, sizeof t);
    t.sym = sym;
    t.bearing_deg = brg;
    t.range_nm = rng;
    t.alt_reporting = true;
    t.rel_alt_ft = rel_alt;
    t.tau_s = -1;
    t.t_entry_s = -1;
    return t;
}

static void test_bearing_and_clock(void)
{
    CHECK_NEAR(pn_rel_bearing(90, 0), 90, 1e-9);
    CHECK_NEAR(pn_rel_bearing(10, 350), 20, 1e-9);
    CHECK_NEAR(pn_rel_bearing(350, 10), -20, 1e-9);
    CHECK_NEAR(pn_rel_bearing(180, 0), -180, 1e-9); /* [-180, 180) */
    CHECK_NEAR(pn_rel_bearing(720 + 45, 0), 45, 1e-9);
    CHECK(pn_clock(0) == 12);
    CHECK(pn_clock(14.9) == 12);
    CHECK(pn_clock(15.1) == 1);
    CHECK(pn_clock(60) == 2);
    CHECK(pn_clock(90) == 3);
    CHECK(pn_clock(-90) == 9);
    CHECK(pn_clock(180) == 6);
    CHECK(pn_clock(-179) == 6);
    CHECK(pn_clock(-31) == 11);
}

static void test_project(void)
{
    /* heading-up: a target dead ahead is straight up the screen */
    pn_pt p = pn_project(284, 3, 284, 6, 400, 400, 300);
    CHECK_NEAR(p.x, 400, 1e-9);
    CHECK_NEAR(p.y, 250, 1e-9);
    CHECK(!p.clipped);
    /* on the right wing, at the ring */
    p = pn_project(90, 6, 0, 6, 400, 400, 300);
    CHECK_NEAR(p.x, 700, 1e-9);
    CHECK_NEAR(p.y, 400, 1e-9);
    CHECK(!p.clipped);
    /* behind, beyond the ring: pinned on it */
    p = pn_project(180, 9, 0, 6, 400, 400, 300);
    CHECK_NEAR(p.x, 400, 1e-9);
    CHECK_NEAR(p.y, 700, 1e-9);
    CHECK(p.clipped);
    /* own track 90, target due north: 9 o'clock, left of centre */
    p = pn_project(0, 3, 90, 6, 400, 400, 300);
    CHECK_NEAR(p.x, 250, 1e-9);
    CHECK_NEAR(p.y, 400, 1e-9);
    /* nonsense in, centre out */
    p = pn_project(0, NAN, 0, 6, 400, 400, 300);
    CHECK_NEAR(p.x, 400, 1e-9);
    p = pn_project(0, 1, 0, 0, 400, 400, 300);
    CHECK_NEAR(p.y, 400, 1e-9);
}

static void test_range(void)
{
    pn_view v;
    memset(&v, 0, sizeof v);
    CHECK_NEAR(pn_range_pick(&v, 0), 6, 1e-9);  /* empty sky: 6 nm */
    CHECK_NEAR(pn_range_pick(&v, 6), 6, 1e-9);  /* and it stays there */
    CHECK_NEAR(pn_range_pick(&v, 12), 6, 1e-9); /* steps back to 6 */
    v.n = 2;
    v.t[0] = tgt(PN_SYM_OTHER, 0, 15, 0); /* others do not set the range */
    v.t[1] = tgt(PN_SYM_TA, 0, 1.2, 0);
    CHECK_NEAR(pn_range_pick(&v, 0), 2, 1e-9);
    CHECK_NEAR(pn_range_pick(&v, 6), 3, 1e-9); /* one step at a time: 1.2 <= 0.75 x 3 */
    CHECK_NEAR(pn_range_pick(&v, 3), 2, 1e-9); /* 1.2 <= 0.75 x 2 */
    v.t[1].range_nm = 1.6;                      /* 1.6 > 0.75 x 2 but <= 0.9 x 2 */
    CHECK_NEAR(pn_range_pick(&v, 3), 3, 1e-9); /* no shrink without room to spare */
    CHECK_NEAR(pn_range_pick(&v, 2), 2, 1e-9); /* still fits, stays */
    v.t[1].range_nm = 1.9;                      /* > 0.9 x 2: widen at once */
    CHECK_NEAR(pn_range_pick(&v, 2), 3, 1e-9);
    v.t[1].range_nm = 40;
    CHECK_NEAR(pn_range_pick(&v, 2), 20, 1e-9); /* largest there is */
    v.t[1].sym = PN_SYM_PROXIMATE;
    v.t[1].range_nm = 5;
    CHECK_NEAR(pn_range_pick(&v, 3), 6, 1e-9);
}

static void test_tags(void)
{
    char s[4];
    CHECK(pn_alt_tag(500, true, s) && strcmp(s, "+05") == 0);
    CHECK(pn_alt_tag(-300, true, s) && strcmp(s, "-03") == 0);
    CHECK(pn_alt_tag(49, true, s) && strcmp(s, "00") == 0);
    CHECK(pn_alt_tag(-49, true, s) && strcmp(s, "00") == 0);
    CHECK(pn_alt_tag(1250, true, s) && strcmp(s, "+13") == 0); /* 12.5 rounds away */
    CHECK(pn_alt_tag(25000, true, s) && strcmp(s, "+99") == 0);
    CHECK(pn_alt_tag(-25000, true, s) && strcmp(s, "-99") == 0);
    CHECK(!pn_alt_tag(500, false, s) && s[0] == '\0');
    CHECK(!pn_alt_tag(NAN, true, s));
    CHECK(pn_trend(499) == 0);
    CHECK(pn_trend(500) == 1);
    CHECK(pn_trend(-500) == -1);
    CHECK(pn_trend(NAN) == 0);
}

static void test_words(void)
{
    pn_target t = tgt(PN_SYM_TA, 60, 1.24, 400);
    char s[64];
    pn_callout(&t, 0, s, sizeof s);
    CHECK(strcmp(s, "2 O'CLOCK HIGH 1.2 NM") == 0);
    t.rel_alt_ft = -350;
    pn_callout(&t, 90, s, sizeof s); /* 60 - 90 = -30: 11 o'clock */
    CHECK(strcmp(s, "11 O'CLOCK LOW 1.2 NM") == 0);
    t.rel_alt_ft = 200;
    CHECK(strcmp(pn_vertical_word(&t), "LEVEL") == 0);
    t.alt_reporting = false;
    CHECK(strcmp(pn_vertical_word(&t), "ALT ?") == 0);

    t.by_zone = true;
    t.t_entry_s = 18.2;
    pn_reason(&t, s, sizeof s);
    CHECK(strcmp(s, "ZONE IN 18 S") == 0);
    t.t_entry_s = 0;
    pn_reason(&t, s, sizeof s);
    CHECK(strcmp(s, "INSIDE ZONE") == 0);
    CHECK(strcmp(pn_trip_name(&t), "ZONE") == 0);
    t.by_zone = false;
    t.by_tcas = true;
    t.tau_s = 22.4;
    pn_reason(&t, s, sizeof s);
    CHECK(strcmp(s, "TAU 22 S") == 0);
    CHECK(strcmp(pn_trip_name(&t), "TCAS") == 0);
    t.by_zone = true;
    CHECK(strcmp(pn_trip_name(&t), "ZONE+TCAS") == 0);

    memcpy(t.callsign, "UAL1234 ", 9);
    pn_target_name(&t, s, sizeof s);
    CHECK(strcmp(s, "UAL1234") == 0); /* trailing blanks dropped */
    memset(t.callsign, 0, sizeof t.callsign);
    t.icao = 0xa19b18;
    pn_target_name(&t, s, sizeof s);
    CHECK(strcmp(s, "A19B18") == 0);

    CHECK(strcmp(pn_mode_name(PN_MODE_COMBINED), "COMBINED") == 0);
    CHECK(strcmp(pn_mode_name(7), "MODE ?") == 0);
}

static void test_lead(void)
{
    pn_view v;
    memset(&v, 0, sizeof v);
    CHECK(pn_lead_ta(&v) == -1);
    v.n = 3;
    v.t[0] = tgt(PN_SYM_PROXIMATE, 0, 0.5, 0);
    v.t[1] = tgt(PN_SYM_TA, 0, 2.0, 0);
    v.t[2] = tgt(PN_SYM_TA, 0, 3.0, 0);
    CHECK(pn_lead_ta(&v) == 1); /* no times: nearest */
    v.t[2].by_zone = true;
    v.t[2].t_entry_s = 12;
    CHECK(pn_lead_ta(&v) == 2); /* soonest entry wins over nearest */
    v.t[1].by_tcas = true;
    v.t[1].tau_s = 9;
    CHECK(pn_lead_ta(&v) == 1);
}

static void test_font(void)
{
    const char *need = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-.:/' ";
    for (const char *p = need; *p; p++)
        CHECK(pn_glyph(*p) != NULL);
    CHECK(pn_glyph('~') == NULL);
    /* every point is two hex digits inside the 8 x 12 grid */
    for (int ch = 32; ch < 127; ch++) {
        const char *g = pn_glyph((char)ch);
        if (!g)
            continue;
        int run = 0, ok = 1;
        for (const char *q = g; *q; q++) {
            if (*q == ' ') {
                ok &= run % 2 == 0;
                run = 0;
                continue;
            }
            int v = *q >= '0' && *q <= '9' ? *q - '0' : *q >= 'a' && *q <= 'c' ? *q - 'a' + 10 : -1;
            ok &= v >= 0 && v <= (run % 2 ? 12 : 8);
            run++;
        }
        ok &= run % 2 == 0;
        if (!ok)
            fprintf(stderr, "bad glyph '%c': %s\n", ch, g);
        CHECK(ok);
    }
    CHECK_NEAR(pn_text_width(12, "A"), 8, 1e-9);
    CHECK_NEAR(pn_text_width(12, "AB"), 8 + 11.5, 1e-9);
    CHECK_NEAR(pn_text_width(12, ""), 0, 1e-9);
}

static uint32_t px(const pn_canvas *c, double x, double y)
{
    return c->px[(size_t)lround(y) * (size_t)c->stride + (size_t)lround(x)];
}

/* A scene like the one the alerter sends during an encounter. */
static void scene(pn_view *v)
{
    memset(v, 0, sizeof *v);
    v->link = PN_LINK_UP;
    v->link_age_s = 0.1;
    v->mode = PN_MODE_COMBINED;
    v->sl = 3;
    v->level = 2;
    v->own_valid = true;
    v->own_icao = 0xa1270b;
    v->own_trk_deg = 284;
    v->own_alt_ft = 2350;
    v->own_gs_kt = 142;
    v->own_vr_fpm = 640;
    v->src_s = 228.0;
    v->tick = 2280;
    v->decide_max_us = 3100;
    v->audio = PN_AUDIO_EVENT;
    v->chimes = 1;
    v->n = 4;
    v->t[0] = tgt(PN_SYM_TA, 284 + 60, 1.2, 400);
    v->t[0].icao = 0xa19b18;
    v->t[0].vr_fpm = -900;
    v->t[0].by_zone = true;
    v->t[0].by_tcas = true;
    v->t[0].t_entry_s = 18;
    v->t[0].tau_s = 25;
    v->t[1] = tgt(PN_SYM_PROXIMATE, 284 - 100, 2.4, -300);
    v->t[2] = tgt(PN_SYM_OTHER, 284 + 170, 4.5, 2100);
    v->t[3] = tgt(PN_SYM_OTHER, 284 - 30, 30, 0); /* out of range: not drawn */
}

static void test_scene(const char *ppm)
{
    enum { W = 1280, H = 720 };
    pn_canvas c = {calloc((size_t)W * H, sizeof(uint32_t)), W, H, W};
    CHECK(c.px != NULL);
    if (!c.px)
        return;
    pn_view v;
    scene(&v);
    double scale = pn_range_pick(&v, 0);
    CHECK_NEAR(scale, 3, 1e-9); /* furthest TA/proximate 2.4 nm -> 3 nm ring */
    pn_draw(&c, &v, scale);

    pn_layout L = pn_layout_for(W, H);
    pn_pt ta = pn_project(v.t[0].bearing_deg, v.t[0].range_nm, v.own_trk_deg, scale, L.cx,
                          L.cy, L.radius);
    CHECK(px(&c, ta.x, ta.y) == pn_col_ta);           /* TA symbol is amber */
    CHECK(ta.x > L.cx && ta.y < L.cy);                /* 2 o'clock: right and up */
    pn_pt pr = pn_project(v.t[1].bearing_deg, v.t[1].range_nm, v.own_trk_deg, scale, L.cx,
                          L.cy, L.radius);
    CHECK(px(&c, pr.x, pr.y) == pn_col_traffic);      /* proximate diamond is filled */
    pn_pt ot = pn_project(v.t[2].bearing_deg, v.t[2].range_nm, v.own_trk_deg, scale, L.cx,
                          L.cy, L.radius);
    CHECK(ot.clipped);                                /* 4.5 nm on a 3 nm ring */
    CHECK(px(&c, 790 * L.k, 120 * L.k) == pn_col_ta); /* the TRAFFIC banner is up */
    CHECK(px(&c, 5, 5) == pn_col_glass);

    /* the same scene with the link lost draws no traffic and no banner */
    v.link = PN_LINK_LOST;
    pn_draw(&c, &v, scale);
    CHECK(px(&c, ta.x, ta.y) != pn_col_ta);
    CHECK(px(&c, 790 * L.k, 120 * L.k) != pn_col_ta);
    v.link = PN_LINK_UP;

    /* a half-size canvas keeps the proportions */
    pn_canvas s = {calloc((size_t)640 * 360, sizeof(uint32_t)), 640, 360, 640};
    if (s.px) {
        pn_draw(&s, &v, scale);
        pn_layout Ls = pn_layout_for(640, 360);
        CHECK_NEAR(Ls.k, 0.5, 1e-9);
        pn_pt t2 = pn_project(v.t[0].bearing_deg, v.t[0].range_nm, v.own_trk_deg, scale,
                              Ls.cx, Ls.cy, Ls.radius);
        CHECK(px(&s, t2.x, t2.y) == pn_col_ta);
        free(s.px);
    }

    if (ppm) {
        pn_draw(&c, &v, scale);
        FILE *f = fopen(ppm, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", W, H);
            for (size_t i = 0; i < (size_t)W * H; i++) {
                unsigned char rgb[3] = {(unsigned char)(c.px[i] >> 16),
                                        (unsigned char)(c.px[i] >> 8), (unsigned char)c.px[i]};
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
        }
    }
    free(c.px);
}

int main(int argc, char **argv)
{
    test_bearing_and_clock();
    test_project();
    test_range();
    test_tags();
    test_words();
    test_lead();
    test_font();
    test_scene(argc > 1 ? argv[1] : NULL);
    CHECK_DONE("panel");
}
