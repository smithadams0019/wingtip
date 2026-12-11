/*
 * Whole core path on one synthetic geometry: frame text -> CRC/decode -> track ->
 * TA logic, ticked every 100 ms like the QNX alerter.
 *
 * Two aircraft fly head-on at 3,000 ft and 150 kt each (300 kt closure), 300 ft
 * apart vertically, starting 5 NM apart. Each broadcasts an even and an odd
 * position every 0.5 s and a velocity every 0.5 s, encoded here to DO-260B.
 * Expected first TA: SL4 (tau 30 s, DMOD 0.48 NM) fires when the modified tau
 * (r^2 - DMOD^2)/(r * 300 kt) reaches 30 s, i.e. at r = 2.5926 NM, t = 28.89 s.
 * This is a geometry test of the code, not evidence about real traffic.
 */
#include <stdlib.h>
#include <string.h>

#include "wt_check.h"
#include "wt_cpr.h"
#include "wt_modes.h"
#include "wt_tcas.h"
#include "wt_track.h"

typedef struct {
    uint64_t v;
    unsigned n;
} bitbuf;

static void put(bitbuf *b, uint64_t val, unsigned bits)
{
    b->v = (b->v << bits) | (val & ((1ull << bits) - 1));
    b->n += bits;
}

static void finish(wt_frame *f, uint32_t icao, const bitbuf *me)
{
    memset(f, 0, sizeof *f);
    f->len = 14;
    f->b[0] = (17u << 3) | 5u;
    f->b[1] = (uint8_t)(icao >> 16);
    f->b[2] = (uint8_t)(icao >> 8);
    f->b[3] = (uint8_t)icao;
    for (int i = 0; i < 7; i++)
        f->b[4 + i] = (uint8_t)(me->v >> (8 * (6 - i)));
    uint32_t p = wt_crc24_parity(f->b, 14);
    f->b[11] = (uint8_t)(p >> 16);
    f->b[12] = (uint8_t)(p >> 8);
    f->b[13] = (uint8_t)p;
}

static uint32_t enc(double v, double dl)
{
    double m = v - dl * floor(v / dl);
    return (uint32_t)floor(131072.0 * m / dl + 0.5) & 0x1FFFFu;
}

static void airpos(wt_frame *f, uint32_t icao, double lat, double lon, int odd, int alt)
{
    double dlat = 360.0 / (60 - odd);
    uint32_t yz = enc(lat, dlat);
    double rlat = dlat * (yz / 131072.0 + floor(lat / dlat));
    int ni = wt_cpr_nl(rlat) - odd;
    uint32_t xz = enc(lon, 360.0 / (ni < 1 ? 1 : ni));
    uint32_t n = (uint32_t)((alt + 1000) / 25);
    uint32_t ac = ((n & 0x7F0u) << 1) | 0x10u | (n & 0xFu);
    bitbuf b = {0, 0};
    put(&b, 11, 5);
    put(&b, 0, 3);
    put(&b, ac, 12);
    put(&b, 0, 1);
    put(&b, (uint64_t)odd, 1);
    put(&b, yz, 17);
    put(&b, xz, 17);
    finish(f, icao, &b);
}

static void velocity(wt_frame *f, uint32_t icao, double ve, double vn, int vr)
{
    bitbuf b = {0, 0};
    put(&b, 19, 5);
    put(&b, 1, 3);
    put(&b, 0, 5);
    put(&b, ve < 0, 1);
    put(&b, (uint64_t)(fabs(ve) + 0.5) + 1, 10);
    put(&b, vn < 0, 1);
    put(&b, (uint64_t)(fabs(vn) + 0.5) + 1, 10);
    put(&b, 0, 1);
    put(&b, vr < 0, 1);
    put(&b, (uint64_t)(abs(vr) / 64) + 1, 9);
    put(&b, 0, 10);
    finish(f, icao, &b);
}

static wt_track_table tt;
static wt_alerter al;
static wt_target_state st[WT_TRACK_MAX];

static void feed(const wt_frame *f, double t, uint32_t seq, unsigned *bad)
{
    /* Go through the text line format too, as rf1090 does. */
    char line[64];
    int n = snprintf(line, sizeof line, "@%012llX", (unsigned long long)(t * WT_TICKS_PER_S + 0.5));
    for (int i = 0; i < f->len; i++)
        n += snprintf(line + n, sizeof line - (size_t)n, "%02X", f->b[i]);
    snprintf(line + n, sizeof line - (size_t)n, ";\n");
    wt_frame g;
    bool timed;
    uint64_t ticks;
    wt_adsb m;
    if (wt_line_parse(line, strlen(line), &g, &timed, &ticks) != 0 ||
        wt_adsb_decode(&g, &m) != WT_DEC_OK) {
        (*bad)++;
        return;
    }
    wt_tt_apply(&tt, &m, (double)ticks / WT_TICKS_PER_S, seq);
}

int main(void)
{
    const uint32_t own = 0xA00001, intr = 0xA00002;
    const double lat0 = 38.85, lon0 = -77.04;
    wt_tt_init(&tt);
    wt_alerter_init(&al, own, 0.0);
    wt_alerter_set_mode(&al, WT_MODE_TCAS);

    double t_on = -1.0, t_off = -1.0, range_on = 0.0;
    uint32_t seq = 0;
    unsigned bad = 0;
    int odd = 0;
    double next_frames = 0.0;
    for (double t = 0.0; t <= 60.0 + 1e-9; t += 0.1) {
        if (t + 1e-9 >= next_frames) {
            /* own flies north from the origin; intruder flies south from 5 NM north */
            double lo = lat0, ln = lon0, li = lat0, lni = lon0;
            wt_geo_move(&lo, &ln, 0.0, 150.0 * t / 3600.0);
            wt_geo_move(&li, &lni, 0.0, 5.0 - 150.0 * t / 3600.0);
            wt_frame f;
            airpos(&f, own, lo, ln, odd, 3000);
            feed(&f, t, ++seq, &bad);
            velocity(&f, own, 0.0, 150.0, 0);
            feed(&f, t, ++seq, &bad);
            airpos(&f, intr, li, lni, odd, 3300);
            feed(&f, t, ++seq, &bad);
            velocity(&f, intr, 0.0, -150.0, 0);
            feed(&f, t, ++seq, &bad);
            odd ^= 1;
            next_frames += 0.5;
        }
        unsigned n = 0;
        for (unsigned i = 0; i < tt.count; i++)
            if (wt_tt_state(&tt.t[i], t, WT_TRACK_COAST_S, &st[n]))
                n++;
        wt_adv_event ev[4];
        unsigned nev = wt_alerter_step(&al, st, n, t, ev, 4, NULL);
        for (unsigned i = 0; i < nev; i++) {
            if (ev[i].kind == WT_EVT_TA_ON && t_on < 0) {
                t_on = t;
                range_on = ev[i].g.range_nm;
                CHECK(ev[i].icao == intr);
                CHECK_NEAR(ev[i].g.rel_alt_ft, 300.0, 1.0);
            }
            if (ev[i].kind == WT_EVT_TA_OFF)
                t_off = t;
        }
    }
    CHECK(bad == 0);
    CHECK(al.sl == 4);
    /* Positions are 0.5 s apart and extrapolated in between: within 0.2 s. */
    CHECK_NEAR(t_on, 28.89, 0.2);
    CHECK_NEAR(range_on, 2.5926, 0.02);
    /* Closest approach at 60 s; after that the TA holds 8 s, so no CLR before 60 s. */
    CHECK(t_off < 0 || t_off > 60.0);
    CHECK(tt.st.pos_global >= 2 && tt.st.pos_rejected == 0);
    CHECK_DONE("test_pipeline");
}
