/*
 * wt_modes.h - Mode S frames, CRC-24 parity and ADS-B (DF17/DF18) field decoding.
 *
 * Portable C11: no QNX headers. Bit positions follow ICAO Annex 10 Vol IV and
 * "The 1090 MHz Riddle" (J. Sun): message bits are numbered 1..112, the ME field
 * is bits 33..88 and its own bits are numbered 1..56.
 */
#ifndef WT_MODES_H
#define WT_MODES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WT_FRAME_SHORT_BYTES 7u
#define WT_FRAME_LONG_BYTES 14u

typedef struct {
    uint8_t b[WT_FRAME_LONG_BYTES];
    uint8_t len; /* 7 or 14 bytes */
} wt_frame;

/* CRC-24 remainder over the whole frame (data + parity). Zero means the parity
 * field matches, which is the acceptance test for DF17/DF18. */
uint32_t wt_crc24_remainder(const uint8_t *msg, size_t nbytes);

/* Parity over the first nbytes-3 bytes; equals the last 3 bytes of a valid frame. */
uint32_t wt_crc24_parity(const uint8_t *msg, size_t nbytes);

unsigned wt_frame_df(const wt_frame *f);

typedef enum {
    WT_ME_NONE = 0,
    WT_ME_IDENT,    /* TC 1-4  aircraft identification */
    WT_ME_SURFACE,  /* TC 5-8  surface position: only the on-ground fact is used */
    WT_ME_AIRPOS,   /* TC 9-18 airborne position, barometric altitude */
    WT_ME_AIRPOS_GNSS, /* TC 20-22 airborne position, GNSS height */
    WT_ME_VELOCITY, /* TC 19   airborne velocity */
    WT_ME_OTHER
} wt_me_kind;

typedef struct {
    uint32_t icao;
    uint8_t df;
    uint8_t tc;
    wt_me_kind kind;

    /* WT_ME_IDENT */
    char callsign[9];
    uint8_t category; /* (TC << 4) | CA, e.g. 0xA3 = A3 large */

    /* WT_ME_AIRPOS / WT_ME_AIRPOS_GNSS */
    bool alt_valid;   /* false: no altitude, GNSS height, or Gillham (Q=0) coded */
    int32_t alt_ft;
    bool cpr_odd;
    uint32_t cpr_lat; /* 17-bit CPR latitude */
    uint32_t cpr_lon; /* 17-bit CPR longitude */

    /* WT_ME_VELOCITY */
    bool vel_valid;
    bool vel_is_airspeed; /* subtypes 3/4: heading + airspeed, no wind correction */
    double speed_kt;
    double track_deg; /* true track (ground speed) or magnetic heading (airspeed) */
    bool vr_valid;
    int32_t vr_fpm;
} wt_adsb;

typedef enum {
    WT_DEC_OK = 0,
    WT_DEC_SHORT,   /* 56-bit frame: not ADS-B */
    WT_DEC_NOT_ES,  /* DF other than 17, or DF18 with a CF that is not ADS-B */
    WT_DEC_BAD_CRC
} wt_dec_status;

wt_dec_status wt_adsb_decode(const wt_frame *f, wt_adsb *out);

/* Decode the 12-bit AC field of an airborne position (ME bits 9-20).
 * Returns true with feet when Q=1 (25 ft steps); false for Q=0 or all-zero. */
bool wt_alt_ac12(uint32_t ac12, int32_t *ft);

/* Parse one frame line from docs/replay-format.md: "@TS12HEX;" or "*HEX;".
 * Leading/trailing whitespace and a trailing newline are allowed.
 * Returns 0 on success; *timed tells whether ticks12 (12 MHz counter) is set. */
int wt_line_parse(const char *s, size_t n, wt_frame *f, bool *timed, uint64_t *ticks12);

#define WT_TICKS_PER_S 12000000.0

#endif
