/*
 * wt_modes.c - Mode S CRC-24, ADS-B field decoding and frame-line parsing.
 */
#include "wt_modes.h"

#include <math.h>
#include <string.h>

#define WT_PI 3.14159265358979323846

/* Mode S generator polynomial x^24 + ... (0x1FFF409), the top bit implied. */
#define WT_CRC_POLY 0xFFF409u

static uint32_t crc_table[256];
static bool crc_table_ready;

static void crc_table_build(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i << 16;
        for (int k = 0; k < 8; k++)
            c = (c & 0x800000u) ? ((c << 1) ^ WT_CRC_POLY) : (c << 1);
        crc_table[i] = c & 0xFFFFFFu;
    }
    crc_table_ready = true;
}

uint32_t wt_crc24_parity(const uint8_t *msg, size_t nbytes)
{
    if (!crc_table_ready)
        crc_table_build();
    uint32_t c = 0;
    for (size_t i = 0; i + 3 < nbytes; i++)
        c = ((c << 8) ^ crc_table[((c >> 16) ^ msg[i]) & 0xFFu]) & 0xFFFFFFu;
    return c;
}

uint32_t wt_crc24_remainder(const uint8_t *msg, size_t nbytes)
{
    if (nbytes < 4)
        return 0xFFFFFFFFu;
    uint32_t pi = ((uint32_t)msg[nbytes - 3] << 16) | ((uint32_t)msg[nbytes - 2] << 8) |
                  msg[nbytes - 1];
    return wt_crc24_parity(msg, nbytes) ^ pi;
}

unsigned wt_frame_df(const wt_frame *f)
{
    return (unsigned)(f->b[0] >> 3);
}

/* Bits of the 56-bit ME field, numbered 1..56 as in the standards. */
static uint32_t me_bits(const uint8_t *me, unsigned first, unsigned count)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < count; i++) {
        unsigned bit = first - 1 + i;
        v = (v << 1) | ((me[bit / 8] >> (7 - bit % 8)) & 1u);
    }
    return v;
}

bool wt_alt_ac12(uint32_t ac12, int32_t *ft)
{
    if (ac12 == 0)
        return false;
    if (!(ac12 & 0x10u)) /* Q bit (ME bit 16): 0 = Gillham 100 ft code, not used */
        return false;
    uint32_t n = ((ac12 & 0xFE0u) >> 1) | (ac12 & 0x00Fu);
    *ft = (int32_t)n * 25 - 1000;
    return true;
}

static const char ident_chars[] =
    "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######";

static void decode_ident(const uint8_t *me, wt_adsb *a)
{
    a->category = (uint8_t)((a->tc << 4) | me_bits(me, 6, 3));
    unsigned n = 0;
    for (unsigned i = 0; i < 8; i++) {
        char c = ident_chars[me_bits(me, 9 + 6 * i, 6)];
        a->callsign[n++] = (c == '#') ? '?' : c;
    }
    while (n > 0 && a->callsign[n - 1] == ' ')
        n--;
    a->callsign[n] = '\0';
}

static void decode_airpos(const uint8_t *me, wt_adsb *a)
{
    uint32_t ac = me_bits(me, 9, 12);
    if (a->kind == WT_ME_AIRPOS)
        a->alt_valid = wt_alt_ac12(ac, &a->alt_ft);
    a->cpr_odd = me_bits(me, 22, 1) != 0;
    a->cpr_lat = me_bits(me, 23, 17);
    a->cpr_lon = me_bits(me, 40, 17);
}

static void decode_velocity(const uint8_t *me, wt_adsb *a)
{
    unsigned st = me_bits(me, 6, 3);
    if (st == 1 || st == 2) {
        uint32_t vew = me_bits(me, 15, 10), vns = me_bits(me, 26, 10);
        if (vew != 0 && vns != 0) {
            double scale = (st == 2) ? 4.0 : 1.0;
            double ve = (double)(vew - 1) * scale * (me_bits(me, 14, 1) ? -1.0 : 1.0);
            double vn = (double)(vns - 1) * scale * (me_bits(me, 25, 1) ? -1.0 : 1.0);
            a->vel_valid = true;
            a->speed_kt = sqrt(ve * ve + vn * vn);
            double trk = atan2(ve, vn) * 180.0 / WT_PI;
            a->track_deg = trk < 0 ? trk + 360.0 : trk;
        }
    } else if (st == 3 || st == 4) {
        uint32_t as = me_bits(me, 26, 10);
        if (me_bits(me, 14, 1) && as != 0) {
            a->vel_valid = true;
            a->vel_is_airspeed = true;
            a->track_deg = (double)me_bits(me, 15, 10) * 360.0 / 1024.0;
            a->speed_kt = (double)(as - 1) * ((st == 4) ? 4.0 : 1.0);
        }
    } else {
        return;
    }
    uint32_t vr = me_bits(me, 38, 9);
    if (vr != 0) {
        a->vr_valid = true;
        a->vr_fpm = (int32_t)(vr - 1) * 64 * (me_bits(me, 37, 1) ? -1 : 1);
    }
}

wt_dec_status wt_adsb_decode(const wt_frame *f, wt_adsb *a)
{
    memset(a, 0, sizeof *a);
    if (f->len != WT_FRAME_LONG_BYTES)
        return WT_DEC_SHORT;
    unsigned df = wt_frame_df(f);
    unsigned cf = f->b[0] & 7u;
    /* DF17 = transponder ES; DF18 CF0 = non-transponder ES with an ICAO address. */
    if (!(df == 17 || (df == 18 && cf == 0)))
        return WT_DEC_NOT_ES;
    if (wt_crc24_remainder(f->b, f->len) != 0)
        return WT_DEC_BAD_CRC;

    const uint8_t *me = &f->b[4];
    a->df = (uint8_t)df;
    a->icao = ((uint32_t)f->b[1] << 16) | ((uint32_t)f->b[2] << 8) | f->b[3];
    a->tc = (uint8_t)me_bits(me, 1, 5);

    if (a->tc >= 1 && a->tc <= 4) {
        a->kind = WT_ME_IDENT;
        decode_ident(me, a);
    } else if (a->tc >= 5 && a->tc <= 8) {
        a->kind = WT_ME_SURFACE;
    } else if (a->tc >= 9 && a->tc <= 18) {
        a->kind = WT_ME_AIRPOS;
        decode_airpos(me, a);
    } else if (a->tc == 19) {
        a->kind = WT_ME_VELOCITY;
        decode_velocity(me, a);
    } else if (a->tc >= 20 && a->tc <= 22) {
        a->kind = WT_ME_AIRPOS_GNSS;
        decode_airpos(me, a);
    } else {
        a->kind = WT_ME_OTHER;
    }
    return WT_DEC_OK;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

int wt_line_parse(const char *s, size_t n, wt_frame *f, bool *timed, uint64_t *ticks12)
{
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        n--;
    while (n > 0 && (*s == ' ' || *s == '\t')) {
        s++;
        n--;
    }
    if (n < 2 || s[n - 1] != ';')
        return -1;
    n--; /* drop ';' */

    size_t pos = 1;
    *timed = false;
    *ticks12 = 0;
    if (s[0] == '@') {
        if (n < 1 + 12)
            return -1;
        uint64_t t = 0;
        for (size_t i = 1; i <= 12; i++) {
            int v = hexval(s[i]);
            if (v < 0)
                return -1;
            t = (t << 4) | (uint64_t)v;
        }
        *timed = true;
        *ticks12 = t;
        pos = 13;
    } else if (s[0] != '*') {
        return -1;
    }

    size_t hexlen = n - pos;
    if (hexlen != 2 * WT_FRAME_SHORT_BYTES && hexlen != 2 * WT_FRAME_LONG_BYTES)
        return -1;
    memset(f, 0, sizeof *f);
    f->len = (uint8_t)(hexlen / 2);
    for (size_t i = 0; i < f->len; i++) {
        int hi = hexval(s[pos + 2 * i]), lo = hexval(s[pos + 2 * i + 1]);
        if (hi < 0 || lo < 0)
            return -1;
        f->b[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}
