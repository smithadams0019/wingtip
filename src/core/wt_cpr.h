/*
 * wt_cpr.h - Compact Position Reporting (airborne, 17-bit) and flat-earth geometry.
 */
#ifndef WT_CPR_H
#define WT_CPR_H

#include <stdbool.h>
#include <stdint.h>

#define WT_PI 3.14159265358979323846
#define WT_NM_PER_DEG_LAT 60.0
#define WT_CPR_PAIR_MAX_S 10.0   /* even/odd frames further apart are not paired */
#define WT_CPR_LOCAL_MAX_NM 180.0 /* airborne local decode is unambiguous within this */

/* Number of longitude zones at a latitude (NZ = 15), 1..59. */
int wt_cpr_nl(double lat_deg);

/* Globally unambiguous decode from one even and one odd frame.
 * odd_newest selects which frame's position is returned (the newer one).
 * Returns false when the pair straddles a longitude-zone boundary. */
bool wt_cpr_global(uint32_t lat_even, uint32_t lon_even, uint32_t lat_odd, uint32_t lon_odd,
                   bool odd_newest, double *lat, double *lon);

/* Locally unambiguous decode against a reference position within 180 NM. */
bool wt_cpr_local(uint32_t cpr_lat, uint32_t cpr_lon, bool odd, double ref_lat, double ref_lon,
                  double *lat, double *lon);

/* East/north offset in nautical miles of (lat,lon) from (ref_lat,ref_lon).
 * Equirectangular about the mid latitude: under 0.1 % error inside 20 NM. */
void wt_geo_offset_nm(double ref_lat, double ref_lon, double lat, double lon, double *east,
                      double *north);

/* Move (lat,lon) by east/north nautical miles. */
void wt_geo_move(double *lat, double *lon, double east_nm, double north_nm);

#endif
