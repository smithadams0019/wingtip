/* test_df17.c - check the DF17 encoder against published frames.
 *
 * Reference frames are the worked examples in Junzi Sun, "The 1090 MHz Riddle", 2nd ed.
 * (https://mode-s.org/1090mhz/): identification (ch. 4), airborne position (ch. 5) and
 * airborne velocity (ch. 6). The decoding helpers here are written straight from the
 * book's formulas and are deliberately independent of the encoder.
 */
#include "df17.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;
static int checks;

#define CHECK(cond, ...)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            failures++;                                                                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                   \
            fprintf(stderr, __VA_ARGS__);                                                          \
            fputc('\n', stderr);                                                                   \
        }                                                                                          \
    } while (0)

static void from_hex(const char *hex, uint8_t out[DF17_BYTES])
{
    for (size_t i = 0; i < DF17_BYTES; i++) {
        unsigned v;
        sscanf(hex + 2 * i, "%2x", &v);
        out[i] = (uint8_t)v;
    }
}

static uint32_t get_bits(const uint8_t *buf, unsigned pos, unsigned width)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < width; i++) {
        unsigned at = pos + i;
        v = (v << 1) | ((buf[at / 8] >> (7 - at % 8)) & 1u);
    }
    return v;
}

static void expect_frame(const uint8_t got[DF17_BYTES], const char *want, const char *what)
{
    char hex[2 * DF17_BYTES + 1];
    df17_hex(got, hex);
    CHECK(strcmp(hex, want) == 0, "%s: got %s want %s", what, hex, want);
}

/* Independent CPR global decode (book ch. 5.3), returning the position of the newer frame. */
static double modd(double x, double y)
{
    return x - y * floor(x / y);
}

static void cpr_global(uint32_t lat0, uint32_t lon0, uint32_t lat1, uint32_t lon1, int newer_odd,
                       double *lat, double *lon)
{
    double y0 = lat0 / 131072.0, x0 = lon0 / 131072.0;
    double y1 = lat1 / 131072.0, x1 = lon1 / 131072.0;
    double dlat0 = 360.0 / 60.0, dlat1 = 360.0 / 59.0;
    double j = floor(59.0 * y0 - 60.0 * y1 + 0.5);
    double la0 = dlat0 * (modd(j, 60.0) + y0);
    double la1 = dlat1 * (modd(j, 59.0) + y1);
    if (la0 >= 270.0)
        la0 -= 360.0;
    if (la1 >= 270.0)
        la1 -= 360.0;
    double la = newer_odd ? la1 : la0;
    int nl = cpr_nl(la);
    double m = floor(x0 * (nl - 1) - x1 * nl + 0.5);
    int ni = newer_odd ? (nl - 1 > 1 ? nl - 1 : 1) : (nl > 1 ? nl : 1);
    double lo = (360.0 / ni) * (modd(m, ni) + (newer_odd ? x1 : x0));
    if (lo >= 180.0)
        lo -= 360.0;
    *lat = la;
    *lon = lo;
}

static void test_crc(void)
{
    const char *good[] = {"8D4840D6202CC371C32CE0576098", "8D40621D58C382D690C8AC2863A7",
                          "8D40621D58C386435CC412692AD6", "8D485020994409940838175B284F",
                          "8DA05F219B06B6AF189400CBC33F"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        uint8_t f[DF17_BYTES];
        from_hex(good[i], f);
        CHECK(modes_crc24(f, 112) == 0, "CRC remainder of %s not zero", good[i]);
        CHECK(modes_crc24(f, 88) == get_bits(f, 88, 24), "parity of %s", good[i]);
        f[5] ^= 0x10; /* one flipped bit must be caught */
        CHECK(modes_crc24(f, 112) != 0, "flipped bit in %s not detected", good[i]);
    }
}

static void test_ident(void)
{
    uint8_t f[DF17_BYTES];
    CHECK(df17_ident(f, 0x4840D6, 4, 0, "KLM1023") == 0, "ident encode");
    expect_frame(f, "8D4840D6202CC371C32CE0576098", "KLM1023 identification");
    CHECK(df17_ident(f, 0x4840D6, 4, 0, "klm1023 ") == 0, "lower case accepted");
    expect_frame(f, "8D4840D6202CC371C32CE0576098", "lower-case callsign");
    CHECK(df17_ident(f, 0x4840D6, 4, 0, "TOOLONG99") < 0, "9-char callsign rejected");
    CHECK(df17_ident(f, 0x4840D6, 4, 0, "AB-1") < 0, "'-' rejected");
    CHECK(df17_ident(f, 0x4840D6, 5, 0, "AB1") < 0, "TC 5 rejected");
}

static void test_altitude(void)
{
    uint8_t ref[DF17_BYTES];
    from_hex("8D40621D58C382D690C8AC2863A7", ref);
    CHECK(alt12_encode(38000) == (int)get_bits(ref, 40, 12), "38000 ft field %03X vs %03X",
          alt12_encode(38000), get_bits(ref, 40, 12));
    CHECK(alt12_encode(-1000) == 0x010, "-1000 ft -> N=0 with Q bit");
    CHECK(alt12_encode(50175) == 0xFFF, "50175 ft is the top of the Q=1 range");
    CHECK(alt12_encode(50200) < 0, "above Q=1 range rejected");
    CHECK(alt12_encode(-1100) < 0, "below -1000 ft rejected");
    /* round trip every 25 ft step through an independent decoder */
    int bad = 0;
    for (int alt = -1000; alt <= 50175; alt += 25) {
        int f = alt12_encode(alt);
        int n = ((f & 0xFE0) >> 1) | (f & 0x0F);
        if (!(f & 0x10) || n * 25 - 1000 != alt)
            bad++;
    }
    CHECK(bad == 0, "%d altitudes failed the round trip", bad);
    CHECK(alt12_encode(1012) == alt12_encode(1000), "rounds to nearest 25 ft (down)");
    CHECK(alt12_encode(1013) == alt12_encode(1025), "rounds to nearest 25 ft (up)");
}

static void test_nl(void)
{
    CHECK(cpr_nl(0.0) == 59, "NL(0)");
    CHECK(cpr_nl(10.4704712) == 59 && cpr_nl(10.4704714) == 58,
          "first NL transition (10.47047130 deg)");
    CHECK(cpr_nl(52.2572) == 36, "NL(52.2572) = 36, got %d", cpr_nl(52.2572));
    CHECK(cpr_nl(-52.2572) == 36, "NL symmetric");
    CHECK(cpr_nl(86.9) == 2 && cpr_nl(87.0) == 2 && cpr_nl(87.1) == 1, "polar NL");
}

static void test_position(void)
{
    const char *even_hex = "8D40621D58C382D690C8AC2863A7";
    const char *odd_hex = "8D40621D58C386435CC412692AD6";
    uint8_t ev[DF17_BYTES], od[DF17_BYTES], f[DF17_BYTES];
    from_hex(even_hex, ev);
    from_hex(odd_hex, od);
    uint32_t lat0 = get_bits(ev, 54, 17), lon0 = get_bits(ev, 71, 17);
    uint32_t lat1 = get_bits(od, 54, 17), lon1 = get_bits(od, 71, 17);
    CHECK(lat0 == 93000 && lon0 == 51372 && lat1 == 74158 && lon1 == 50194,
          "book CPR fields read back");

    double la, lo;
    cpr_global(lat0, lon0, lat1, lon1, 0, &la, &lo);
    CHECK(fabs(la - 52.25720) < 5e-5 && fabs(lo - 3.91937) < 5e-5,
          "book position 52.25720, 3.91937, decoded %.5f %.5f", la, lo);

    /* Encoding the decoded positions must give back the exact transmitted frames. */
    CHECK(df17_airborne_position(f, 0x40621D, 11, la, lo, 38000, 0) == 0, "even encode");
    expect_frame(f, even_hex, "book even position frame");
    double la1, lo1;
    cpr_global(lat0, lon0, lat1, lon1, 1, &la1, &lo1);
    CHECK(df17_airborne_position(f, 0x40621D, 11, la1, lo1, 38000, 1) == 0, "odd encode");
    expect_frame(f, odd_hex, "book odd position frame");

    CHECK(df17_airborne_position(f, 0x40621D, 8, la, lo, 38000, 0) < 0, "TC 8 rejected");
    CHECK(df17_airborne_position(f, 0x40621D, 11, 91.0, lo, 38000, 0) < 0, "lat 91 rejected");
    CHECK(df17_airborne_position(f, 0x40621D, 11, la, lo, 60000, 0) < 0, "60000 ft rejected");
}

/* Round trip over US-style positions: encode even+odd, decode globally, within half a CPR
 * cell (about 5 m in latitude). Covers negative longitudes and zone edges. */
static void test_position_round_trip(void)
{
    const double pts[][2] = {
        {38.8512, -77.0402},  /* Washington National */
        {32.8968, -97.0380},  /* Dallas-Fort Worth */
        {33.9416, -118.4085}, /* Los Angeles */
        {25.7959, -80.2870},  /* Miami */
        {37.6213, -122.3790}, /* San Francisco */
        {-33.9461, 151.1772}, /* Sydney (south, east) */
        {0.0001, -0.0001},    {10.47047, -179.99}, {59.9999, 179.9999}, {86.99, 12.5},
    };
    double worst = 0.0;
    for (size_t i = 0; i < sizeof pts / sizeof pts[0]; i++) {
        uint8_t e[DF17_BYTES], o[DF17_BYTES];
        df17_airborne_position(e, 0xABCDEF, 11, pts[i][0], pts[i][1], 1500, 0);
        df17_airborne_position(o, 0xABCDEF, 11, pts[i][0], pts[i][1], 1500, 1);
        CHECK(modes_crc24(e, 112) == 0 && modes_crc24(o, 112) == 0, "CRC of encoded frames");
        for (int newer = 0; newer <= 1; newer++) {
            double la, lo;
            cpr_global(get_bits(e, 54, 17), get_bits(e, 71, 17), get_bits(o, 54, 17),
                       get_bits(o, 71, 17), newer, &la, &lo);
            double dla = fabs(la - pts[i][0]);
            double dlo = fabs(lo - pts[i][1]);
            if (dlo > 180.0)
                dlo = 360.0 - dlo;
            double dn = dla * 60.0 * 1852.0;
            double de = dlo * 60.0 * 1852.0 * cos(pts[i][0] * M_PI / 180.0);
            double err = sqrt(dn * dn + de * de);
            if (err > worst)
                worst = err;
            CHECK(err < 6.0, "point %zu newer=%d off by %.2f m", i, newer, err);
        }
    }
    printf("position round trip: worst error %.2f m\n", worst);
}

static void test_velocity(void)
{
    const char *hex = "8D485020994409940838175B284F";
    uint8_t ref[DF17_BYTES], f[DF17_BYTES];
    from_hex(hex, ref);
    /* Fields of the book frame, read independently. */
    int sew = (int)get_bits(ref, 45, 1), vew = (int)get_bits(ref, 46, 10) - 1;
    int sns = (int)get_bits(ref, 56, 1), vns = (int)get_bits(ref, 57, 10) - 1;
    int svr = (int)get_bits(ref, 68, 1), vr = ((int)get_bits(ref, 69, 9) - 1) * 64;
    struct df17_velocity v = {
        .east_kt = sew ? -vew : vew,
        .north_kt = sns ? -vns : vns,
        .vrate_fpm = svr ? -vr : vr,
        .vrate_known = 1,
        .vrate_from_gnss = get_bits(ref, 67, 1) ? 0 : 1,
        .nac_v = (int)get_bits(ref, 42, 3),
        .gnss_minus_baro_ft = (get_bits(ref, 80, 1) ? -1 : 1) * ((int)get_bits(ref, 81, 7) - 1) * 25,
        .gnss_minus_baro_known = get_bits(ref, 81, 7) != 0,
        .intent_change = (int)get_bits(ref, 40, 1),
        .ifr_capable = (int)get_bits(ref, 41, 1),
    };
    double gs = hypot(v.east_kt, v.north_kt);
    double trk = modd(atan2(v.east_kt, v.north_kt) * 180.0 / M_PI, 360.0);
    CHECK(fabs(gs - 159.20) < 0.01 && fabs(trk - 182.88) < 0.01 && v.vrate_fpm == -832,
          "book values 159.20 kt 182.88 deg -832 fpm, read %.2f %.2f %d", gs, trk, v.vrate_fpm);
    CHECK(df17_velocity(f, 0x485020, &v) == 0, "velocity encode");
    expect_frame(f, hex, "book velocity frame");

    /* From ground speed and track as stored in a trace. */
    int e, n;
    velocity_from_track(159.20, 182.88, &e, &n);
    CHECK(e == v.east_kt && n == v.north_kt, "track 182.88 -> %d,%d", e, n);
    velocity_from_track(100.0, 90.0, &e, &n);
    CHECK(e == 100 && n == 0, "due east");
    velocity_from_track(100.0, 270.0, &e, &n);
    CHECK(e == -100 && n == 0, "due west");

    struct df17_velocity unknown = {0};
    CHECK(df17_velocity(f, 0x485020, &unknown) == 0, "minimal velocity");
    CHECK(get_bits(f, 69, 9) == 0, "unknown vertical rate stays 0 (no information)");
    struct df17_velocity fast = {.east_kt = 5000, .north_kt = -5000};
    df17_velocity(f, 0x485020, &fast);
    CHECK(get_bits(f, 46, 10) == 1023 && get_bits(f, 57, 10) == 1023 && get_bits(f, 56, 1) == 1,
          "speed components clamp at 1022 kt");
    struct df17_velocity badnac = {.nac_v = 9};
    CHECK(df17_velocity(f, 0x485020, &badnac) < 0, "NACv 9 rejected");
}

int main(void)
{
    test_crc();
    test_ident();
    test_altitude();
    test_nl();
    test_position();
    test_position_round_trip();
    test_velocity();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
