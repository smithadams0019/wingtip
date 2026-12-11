/* df17.h - build Mode S DF17 extended squitter frames from decoded aircraft state.
 *
 * Used to turn recorded ADS-B traces (decoded positions) back into the 112-bit frames a
 * receiver would have heard, so a recording can be replayed through Wingtip's real decoder.
 * Field layouts follow ICAO Annex 10 Vol IV / RTCA DO-260B as explained in Junzi Sun,
 * "The 1090 MHz Riddle" (2nd ed.), chapters 3-6.
 */
#ifndef WINGTIP_DF17_H
#define WINGTIP_DF17_H

#include <stddef.h>
#include <stdint.h>

#define DF17_BYTES 14

/* Mode S CRC-24 (generator 0x1FFF409) over the first nbits of msg. For a received DF17
 * frame, crc over all 112 bits is 0 when the frame is intact. */
uint32_t modes_crc24(const uint8_t *msg, size_t nbits);

/* Number of longitude zones at latitude lat (degrees), 1..59. */
int cpr_nl(double lat);

/* CPR-encode a position. odd = 0 for an even frame, 1 for odd. Writes the 17-bit
 * latitude and longitude fields. */
void cpr_encode(double lat, double lon, int odd, uint32_t *yz, uint32_t *xz);

/* 12-bit altitude field with Q = 1 (25 ft steps). Returns -1 if alt_ft is outside
 * -1000 .. 50175 ft, which this encoder does not cover (Gillham coding). */
int alt12_encode(int alt_ft);

/* Airborne position, barometric altitude (type codes 9..18). */
int df17_airborne_position(uint8_t out[DF17_BYTES], uint32_t icao, int tc, double lat, double lon,
                           int alt_ft, int odd);

/* Airborne velocity, subtype 1 (ground speed, subsonic). east_kt / north_kt are the
 * velocity components; vrate_fpm is positive when climbing. Unknown fields are encoded as
 * "no information" (0). */
struct df17_velocity {
    int east_kt;
    int north_kt;
    int vrate_fpm;
    int vrate_known;     /* 0: vertical rate field left as "no information" */
    int vrate_from_gnss; /* 0: barometric source */
    int nac_v;           /* 0..7 */
    int gnss_minus_baro_ft;
    int gnss_minus_baro_known;
    int intent_change;
    int ifr_capable;
};
int df17_velocity(uint8_t out[DF17_BYTES], uint32_t icao, const struct df17_velocity *v);

/* Convert ground speed (kt) and true track (degrees) into rounded east/north components. */
void velocity_from_track(double gs_kt, double track_deg, int *east_kt, int *north_kt);

/* Identification and category (type codes 1..4). callsign: up to 8 chars, A-Z, 0-9, space;
 * other characters are rejected. */
int df17_ident(uint8_t out[DF17_BYTES], uint32_t icao, int tc, int category, const char *callsign);

/* Write the frame as upper-case hex (28 chars + NUL). */
void df17_hex(const uint8_t frame[DF17_BYTES], char hex[2 * DF17_BYTES + 1]);

#endif
