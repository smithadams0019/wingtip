/*
 * CRC-24, frame-line parsing and ADS-B field decoding.
 * Frames and expected values are the worked examples in J. Sun, "The 1090 MHz
 * Riddle" (2nd ed., open access), chapters on identification, airborne position and
 * airborne velocity.
 */
#include <string.h>

#include "wt_check.h"
#include "wt_modes.h"

static wt_frame frame(const char *hex)
{
    char line[64];
    wt_frame f;
    bool timed;
    uint64_t t;
    snprintf(line, sizeof line, "*%s;", hex);
    if (wt_line_parse(line, strlen(line), &f, &timed, &t) != 0)
        memset(&f, 0, sizeof f);
    return f;
}

static void test_crc(void)
{
    const char *good[] = {"8D4840D6202CC371C32CE0576098", "8D40621D58C382D690C8AC2863A7",
                          "8D40621D58C386435CC412692AD6", "8D485020994409940838175B284F",
                          "8DA05F219B06B6AF189400CBC33F"};
    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++) {
        wt_frame f = frame(good[i]);
        CHECK(f.len == 14);
        CHECK(wt_crc24_remainder(f.b, f.len) == 0);
        uint32_t pi = ((uint32_t)f.b[11] << 16) | ((uint32_t)f.b[12] << 8) | f.b[13];
        CHECK(wt_crc24_parity(f.b, f.len) == pi);
    }
    /* Every single-bit error is detected. */
    wt_frame f = frame(good[0]);
    int missed = 0;
    for (unsigned bit = 0; bit < 112; bit++) {
        wt_frame g = f;
        g.b[bit / 8] ^= (uint8_t)(0x80u >> (bit % 8));
        if (wt_crc24_remainder(g.b, g.len) == 0)
            missed++;
    }
    CHECK(missed == 0);

    wt_adsb a;
    wt_frame bad = f;
    bad.b[6] ^= 0x01;
    CHECK(wt_adsb_decode(&bad, &a) == WT_DEC_BAD_CRC);
}

static void test_ident(void)
{
    wt_frame f = frame("8D4840D6202CC371C32CE0576098");
    wt_adsb a;
    CHECK(wt_adsb_decode(&f, &a) == WT_DEC_OK);
    CHECK(a.df == 17);
    CHECK(a.icao == 0x4840D6);
    CHECK(a.tc == 4);
    CHECK(a.kind == WT_ME_IDENT);
    CHECK(strcmp(a.callsign, "KLM1023") == 0);
}

static void test_airpos(void)
{
    wt_adsb a;
    wt_frame even = frame("8D40621D58C382D690C8AC2863A7");
    CHECK(wt_adsb_decode(&even, &a) == WT_DEC_OK);
    CHECK(a.icao == 0x40621D);
    CHECK(a.tc == 11);
    CHECK(a.kind == WT_ME_AIRPOS);
    CHECK(a.alt_valid && a.alt_ft == 38000);
    CHECK(!a.cpr_odd);
    CHECK(a.cpr_lat == 93000);
    CHECK(a.cpr_lon == 51372);

    wt_frame odd = frame("8D40621D58C386435CC412692AD6");
    CHECK(wt_adsb_decode(&odd, &a) == WT_DEC_OK);
    CHECK(a.cpr_odd);
    CHECK(a.cpr_lat == 74158);
    CHECK(a.cpr_lon == 50194);
}

static void test_altitude(void)
{
    int32_t ft = 0;
    /* 0xC38 from the book's frame: Q=1, N=1560 -> 38000 ft. */
    CHECK(wt_alt_ac12(0xC38, &ft) && ft == 38000);
    /* N=0 with Q=1 is -1000 ft, the lowest code. */
    CHECK(wt_alt_ac12(0x010, &ft) && ft == -1000);
    CHECK(!wt_alt_ac12(0x000, &ft));     /* no altitude */
    CHECK(!wt_alt_ac12(0xC28, &ft));     /* Q=0: Gillham 100 ft code, reported unavailable */
}

static void test_velocity(void)
{
    wt_adsb a;
    wt_frame gs = frame("8D485020994409940838175B284F");
    CHECK(wt_adsb_decode(&gs, &a) == WT_DEC_OK);
    CHECK(a.kind == WT_ME_VELOCITY);
    CHECK(a.vel_valid && !a.vel_is_airspeed);
    CHECK_NEAR(a.speed_kt, 159.20, 0.01);
    CHECK_NEAR(a.track_deg, 182.88, 0.01);
    CHECK(a.vr_valid && a.vr_fpm == -832);

    wt_frame as = frame("8DA05F219B06B6AF189400CBC33F");
    CHECK(wt_adsb_decode(&as, &a) == WT_DEC_OK);
    CHECK(a.vel_valid && a.vel_is_airspeed);
    CHECK_NEAR(a.speed_kt, 375.0, 1e-9);
    CHECK_NEAR(a.track_deg, 243.98, 0.01);
    CHECK(a.vr_valid && a.vr_fpm == -2304);
}

static void test_lines(void)
{
    wt_frame f;
    bool timed;
    uint64_t t;
    const char *l1 = "@000000B71B008D4840D6202CC371C32CE0576098;\n";
    CHECK(wt_line_parse(l1, strlen(l1), &f, &timed, &t) == 0);
    CHECK(timed && t == 12000000u);
    CHECK(f.len == 14 && f.b[0] == 0x8D && f.b[13] == 0x98);

    const char *l2 = "  *5D4840D6A1B2C3;\r\n";
    CHECK(wt_line_parse(l2, strlen(l2), &f, &timed, &t) == 0);
    CHECK(!timed && f.len == 7);
    wt_adsb a;
    CHECK(wt_adsb_decode(&f, &a) == WT_DEC_SHORT);

    const char *bad[] = {"", ";", "*;", "8D4840D6202CC371C32CE0576098;",
                         "*8D4840D6202CC371C32CE057609;",      /* odd digit count */
                         "*8D4840D6202CC371C32CE0576098",      /* no ';' */
                         "*8D4840D6202CC371C32CE05760G8;",     /* not hex */
                         "@00000B71B008D4840D6202CC371C32CE0576098;", /* 11-digit time */
                         "*8D4840D6202CC371C32CE0576098AA;"};  /* 15 bytes */
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(wt_line_parse(bad[i], strlen(bad[i]), &f, &timed, &t) != 0);

    /* DF11 all-call: valid line, not an extended squitter. */
    wt_frame df11 = frame("5D4840D6A1B2C3");
    CHECK(df11.len == 7);
    wt_frame df4 = frame("20001838CA3804F0B43D6C1C6B7B");
    CHECK(wt_adsb_decode(&df4, &a) == WT_DEC_NOT_ES);
}

int main(void)
{
    test_crc();
    test_ident();
    test_airpos();
    test_altitude();
    test_velocity();
    test_lines();
    CHECK_DONE("test_modes");
}
