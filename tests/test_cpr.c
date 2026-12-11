/*
 * CPR global and local decoding, NL zones, and the flat-earth helpers.
 * Expected positions are the worked example in "The 1090 MHz Riddle" (aircraft
 * 40621D: even frame newest, 52.25720 N, 3.91937 E).
 */
#include "wt_check.h"
#include "wt_cpr.h"

static void test_nl(void)
{
    CHECK(wt_cpr_nl(0.0) == 59);
    CHECK(wt_cpr_nl(52.2572) == 36);
    CHECK(wt_cpr_nl(-52.2572) == 36);
    CHECK(wt_cpr_nl(87.0) == 2);
    CHECK(wt_cpr_nl(88.0) == 1);
    /* Published transition latitudes: NL drops from 59 to 58 at 10.47047130 deg,
     * and from 3 to 2 at 86.53536998 deg. */
    CHECK(wt_cpr_nl(10.4704) == 59);
    CHECK(wt_cpr_nl(10.4705) == 58);
    CHECK(wt_cpr_nl(86.5353) == 3);
    CHECK(wt_cpr_nl(86.5354) == 2);
    /* NL never increases with latitude. */
    int prev = 59, mono = 1;
    for (double lat = 0.0; lat <= 90.0; lat += 0.01) {
        int nl = wt_cpr_nl(lat);
        if (nl > prev)
            mono = 0;
        prev = nl;
    }
    CHECK(mono);
}

static void test_global(void)
{
    double lat, lon;
    CHECK(wt_cpr_global(93000, 51372, 74158, 50194, false, &lat, &lon));
    CHECK_NEAR(lat, 52.2572021484375, 1e-9);
    CHECK_NEAR(lon, 3.91937255859375, 1e-9);

    /* The odd half of the same pair is a few hundred metres away. */
    CHECK(wt_cpr_global(93000, 51372, 74158, 50194, true, &lat, &lon));
    CHECK_NEAR(lat, 52.26578017412606, 1e-6);
    CHECK_NEAR(lon, 3.938912527901786, 1e-6);
}

static void test_local(void)
{
    double lat, lon;
    CHECK(wt_cpr_local(93000, 51372, false, 52.258, 3.918, &lat, &lon));
    CHECK_NEAR(lat, 52.2572021484375, 1e-9);
    CHECK_NEAR(lon, 3.91937255859375, 1e-9);

    /* A reference 150 NM away still resolves the same cell. */
    CHECK(wt_cpr_local(93000, 51372, false, 52.258 + 2.5, 3.918, &lat, &lon));
    CHECK_NEAR(lat, 52.2572021484375, 1e-9);

    /* More than half a latitude zone (3 deg) from the truth, local decoding lands in
     * the neighbouring zone. This is why the tracker only uses its own fix from the
     * last 10 s as the reference. */
    CHECK(wt_cpr_local(93000, 51372, false, 52.258 + 3.2, 3.918, &lat, &lon));
    CHECK_NEAR(lat, 52.2572021484375 + 6.0, 1e-9);
}

/* Round trip through an independent encoder written from the DO-260B formulas,
 * at places that matter to Wingtip (DCA, DFW, LAX, SFO, MIA) and both hemispheres. */
static uint32_t enc(double v, double dl)
{
    double m = v - dl * floor(v / dl);
    return (uint32_t)floor(131072.0 * m / dl + 0.5) & 0x1FFFFu;
}

static void encode(double lat, double lon, int i, uint32_t *yz, uint32_t *xz)
{
    double dlat = 360.0 / (60 - i);
    *yz = enc(lat, dlat);
    double rlat = dlat * (*yz / 131072.0 + floor(lat / dlat));
    int ni = wt_cpr_nl(rlat) - i;
    if (ni < 1)
        ni = 1;
    *xz = enc(lon, 360.0 / ni);
}

static void test_roundtrip(void)
{
    const double pts[][2] = {{38.8521, -77.0377}, {32.8998, -97.0403}, {33.9416, -118.4085},
                             {37.6213, -122.3790}, {25.7959, -80.2870}, {-33.9399, 151.1753},
                             {51.4700, -0.4543},   {0.05, 0.05},         {-0.05, -179.95}};
    for (unsigned k = 0; k < sizeof pts / sizeof pts[0]; k++) {
        uint32_t ye, xe, yo, xo;
        encode(pts[k][0], pts[k][1], 0, &ye, &xe);
        encode(pts[k][0], pts[k][1], 1, &yo, &xo);
        double lat, lon;
        CHECK(wt_cpr_global(ye, xe, yo, xo, true, &lat, &lon));
        CHECK_NEAR(lat, pts[k][0], 0.0001);
        CHECK_NEAR(lon, pts[k][1], 0.0002);
        CHECK(wt_cpr_local(ye, xe, false, pts[k][0] + 0.3, pts[k][1] - 0.3, &lat, &lon));
        CHECK_NEAR(lat, pts[k][0], 0.0001);
        CHECK_NEAR(lon, pts[k][1], 0.0002);
    }
}

static void test_geo(void)
{
    double e, n;
    wt_geo_offset_nm(38.85, -77.04, 38.85 + 1.0 / 60.0, -77.04, &e, &n);
    CHECK_NEAR(n, 1.0, 1e-9);
    CHECK_NEAR(e, 0.0, 1e-9);
    double lat = 38.85, lon = -77.04;
    wt_geo_move(&lat, &lon, 3.0, -2.0);
    wt_geo_offset_nm(38.85, -77.04, lat, lon, &e, &n);
    CHECK_NEAR(e, 3.0, 1e-6);
    CHECK_NEAR(n, -2.0, 1e-6);
    /* Across the antimeridian. */
    wt_geo_offset_nm(0.0, 179.99, 0.0, -179.99, &e, &n);
    CHECK_NEAR(e, 1.2, 1e-6);
}

int main(void)
{
    test_nl();
    test_global();
    test_local();
    test_roundtrip();
    test_geo();
    CHECK_DONE("test_cpr");
}
