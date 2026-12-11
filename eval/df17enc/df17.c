/* df17.c - DF17 extended squitter encoder (see df17.h). */
#include "df17.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define CPR_SCALE 131072.0 /* 2^17 */
#define CPR_NZ 15

uint32_t modes_crc24(const uint8_t *msg, size_t nbits)
{
    uint32_t rem = 0;
    for (size_t i = 0; i < nbits; i++) {
        uint32_t bit = (uint32_t)(msg[i / 8] >> (7 - i % 8)) & 1u;
        uint32_t top = (rem >> 23) & 1u;
        rem = (rem << 1) & 0xFFFFFFu;
        if (bit ^ top)
            rem ^= 0xFFF409u;
    }
    return rem;
}

/* Write the low `width` bits of value at bit offset `pos` (0 = MSB of byte 0). */
static void put_bits(uint8_t *buf, unsigned pos, unsigned width, uint32_t value)
{
    for (unsigned i = 0; i < width; i++) {
        unsigned bit = (value >> (width - 1 - i)) & 1u;
        unsigned at = pos + i;
        uint8_t mask = (uint8_t)(0x80u >> (at % 8));
        if (bit)
            buf[at / 8] |= mask;
        else
            buf[at / 8] &= (uint8_t)~mask;
    }
}

static void frame_header(uint8_t out[DF17_BYTES], uint32_t icao)
{
    memset(out, 0, DF17_BYTES);
    put_bits(out, 0, 5, 17); /* DF */
    put_bits(out, 5, 3, 5);  /* CA: level 2+ transponder, airborne or ground */
    put_bits(out, 8, 24, icao & 0xFFFFFFu);
}

static void frame_parity(uint8_t out[DF17_BYTES])
{
    put_bits(out, 88, 24, modes_crc24(out, 88));
}

int cpr_nl(double lat)
{
    double a = fabs(lat);
    if (a < 1e-9)
        return 59;
    if (a > 87.0)
        return 1;
    if (a == 87.0)
        return 2;
    double c = cos(M_PI / 180.0 * a);
    double x = 1.0 - (1.0 - cos(M_PI / (2.0 * CPR_NZ))) / (c * c);
    return (int)floor(2.0 * M_PI / acos(x));
}

static double cpr_mod(double x, double y)
{
    return x - y * floor(x / y);
}

void cpr_encode(double lat, double lon, int odd, uint32_t *yz, uint32_t *xz)
{
    int i = odd ? 1 : 0;
    double dlat = 360.0 / (4.0 * CPR_NZ - i);
    double yzi = floor(CPR_SCALE * cpr_mod(lat, dlat) / dlat + 0.5);
    double rlat = dlat * (yzi / CPR_SCALE + floor(lat / dlat));
    int nl = cpr_nl(rlat) - i;
    double dlon = nl > 0 ? 360.0 / nl : 360.0;
    double xzi = floor(CPR_SCALE * cpr_mod(lon, dlon) / dlon + 0.5);
    *yz = (uint32_t)((long)yzi & 0x1FFFF);
    *xz = (uint32_t)((long)xzi & 0x1FFFF);
}

int alt12_encode(int alt_ft)
{
    if (alt_ft < -1000 || alt_ft > 50175)
        return -1;
    int n = (alt_ft + 1000 + 12) / 25; /* nearest 25 ft step */
    if (n > 2047)
        n = 2047;
    return ((n & 0x7F0) << 1) | 0x10 | (n & 0x0F);
}

int df17_airborne_position(uint8_t out[DF17_BYTES], uint32_t icao, int tc, double lat, double lon,
                           int alt_ft, int odd)
{
    if (tc < 9 || tc > 18 || lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0)
        return -1;
    int alt = alt12_encode(alt_ft);
    if (alt < 0)
        return -1;
    uint32_t yz, xz;
    cpr_encode(lat, lon, odd, &yz, &xz);
    frame_header(out, icao);
    put_bits(out, 32, 5, (uint32_t)tc);
    put_bits(out, 37, 2, 0); /* surveillance status: no condition */
    put_bits(out, 39, 1, 0); /* single antenna flag */
    put_bits(out, 40, 12, (uint32_t)alt);
    put_bits(out, 52, 1, 0); /* time: not UTC-synchronised */
    put_bits(out, 53, 1, odd ? 1u : 0u);
    put_bits(out, 54, 17, yz);
    put_bits(out, 71, 17, xz);
    frame_parity(out);
    return 0;
}

static uint32_t clamp_u(long v, long lo, long hi)
{
    return (uint32_t)(v < lo ? lo : (v > hi ? hi : v));
}

void velocity_from_track(double gs_kt, double track_deg, int *east_kt, int *north_kt)
{
    double r = track_deg * M_PI / 180.0;
    *east_kt = (int)lround(gs_kt * sin(r));
    *north_kt = (int)lround(gs_kt * cos(r));
}

int df17_velocity(uint8_t out[DF17_BYTES], uint32_t icao, const struct df17_velocity *v)
{
    if (!v || v->nac_v < 0 || v->nac_v > 7)
        return -1;
    frame_header(out, icao);
    put_bits(out, 32, 5, 19);
    put_bits(out, 37, 3, 1); /* subtype 1: ground speed, subsonic */
    put_bits(out, 40, 1, v->intent_change ? 1u : 0u);
    put_bits(out, 41, 1, v->ifr_capable ? 1u : 0u);
    put_bits(out, 42, 3, (uint32_t)v->nac_v);
    /* Each speed component: sign (1 = west / south), then |v| + 1 (0 = no information). */
    put_bits(out, 45, 1, v->east_kt < 0 ? 1u : 0u);
    put_bits(out, 46, 10, clamp_u(labs((long)v->east_kt) + 1, 1, 1023));
    put_bits(out, 56, 1, v->north_kt < 0 ? 1u : 0u);
    put_bits(out, 57, 10, clamp_u(labs((long)v->north_kt) + 1, 1, 1023));
    put_bits(out, 67, 1, v->vrate_from_gnss ? 0u : 1u); /* 1 = barometric */
    if (v->vrate_known) {
        long steps = lround(fabs((double)v->vrate_fpm) / 64.0);
        put_bits(out, 68, 1, v->vrate_fpm < 0 ? 1u : 0u);
        put_bits(out, 69, 9, clamp_u(steps + 1, 1, 511));
    }
    if (v->gnss_minus_baro_known) {
        long steps = lround(fabs((double)v->gnss_minus_baro_ft) / 25.0);
        put_bits(out, 80, 1, v->gnss_minus_baro_ft < 0 ? 1u : 0u);
        put_bits(out, 81, 7, clamp_u(steps + 1, 1, 127));
    }
    frame_parity(out);
    return 0;
}

static const char ais_charset[] =
    "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######";

int df17_ident(uint8_t out[DF17_BYTES], uint32_t icao, int tc, int category, const char *callsign)
{
    if (tc < 1 || tc > 4 || category < 0 || category > 7 || !callsign)
        return -1;
    size_t len = strlen(callsign);
    if (len > 8)
        return -1;
    uint32_t codes[8];
    for (size_t i = 0; i < 8; i++) {
        char ch = i < len ? callsign[i] : ' ';
        if (ch >= 'a' && ch <= 'z')
            ch = (char)(ch - 'a' + 'A');
        const char *hit = (ch == '#') ? NULL : strchr(ais_charset, ch);
        if (!hit || ch == '\0')
            return -1;
        codes[i] = (uint32_t)(hit - ais_charset);
    }
    frame_header(out, icao);
    put_bits(out, 32, 5, (uint32_t)tc);
    put_bits(out, 37, 3, (uint32_t)category);
    for (unsigned i = 0; i < 8; i++)
        put_bits(out, 40 + 6 * i, 6, codes[i]);
    frame_parity(out);
    return 0;
}

void df17_hex(const uint8_t frame[DF17_BYTES], char hex[2 * DF17_BYTES + 1])
{
    static const char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < DF17_BYTES; i++) {
        hex[2 * i] = digits[frame[i] >> 4];
        hex[2 * i + 1] = digits[frame[i] & 0xF];
    }
    hex[2 * DF17_BYTES] = '\0';
}
