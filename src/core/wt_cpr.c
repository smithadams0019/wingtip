/*
 * wt_cpr.c - CPR decoding (ICAO Doc 9871 / RTCA DO-260B, airborne format).
 */
#include "wt_cpr.h"

#include <math.h>

#define CPR_NZ 15
#define CPR_SCALE 131072.0 /* 2^17 */

int wt_cpr_nl(double lat)
{
    double a = fabs(lat);
    if (a < 1e-9)
        return 59;
    if (a > 87.0)
        return 1;
    if (a == 87.0)
        return 2;
    double num = 1.0 - cos(WT_PI / (2.0 * CPR_NZ));
    double c = cos(WT_PI / 180.0 * a);
    double x = 1.0 - num / (c * c);
    if (x <= -1.0)
        return 1;
    return (int)floor(2.0 * WT_PI / acos(x));
}

/* Floor modulo: result in [0, y). */
static double fmod_pos(double x, double y)
{
    double r = x - y * floor(x / y);
    return r >= y ? r - y : r;
}

bool wt_cpr_global(uint32_t lat_even, uint32_t lon_even, uint32_t lat_odd, uint32_t lon_odd,
                   bool odd_newest, double *lat, double *lon)
{
    const double dlat_e = 360.0 / 60.0, dlat_o = 360.0 / 59.0;
    double yz_e = lat_even / CPR_SCALE, yz_o = lat_odd / CPR_SCALE;
    double xz_e = lon_even / CPR_SCALE, xz_o = lon_odd / CPR_SCALE;

    double j = floor(59.0 * yz_e - 60.0 * yz_o + 0.5);
    double rlat_e = dlat_e * (fmod_pos(j, 60.0) + yz_e);
    double rlat_o = dlat_o * (fmod_pos(j, 59.0) + yz_o);
    if (rlat_e >= 270.0)
        rlat_e -= 360.0;
    if (rlat_o >= 270.0)
        rlat_o -= 360.0;
    if (rlat_e < -90.0 || rlat_e > 90.0 || rlat_o < -90.0 || rlat_o > 90.0)
        return false;

    int nl = wt_cpr_nl(rlat_e);
    if (nl != wt_cpr_nl(rlat_o))
        return false;

    double rlat = odd_newest ? rlat_o : rlat_e;
    int i = odd_newest ? 1 : 0;
    int ni = nl - i;
    if (ni < 1)
        ni = 1;
    double m = floor(xz_e * (nl - 1) - xz_o * nl + 0.5);
    double xz = odd_newest ? xz_o : xz_e;
    double rlon = (360.0 / ni) * (fmod_pos(m, ni) + xz);
    if (rlon >= 180.0)
        rlon -= 360.0;

    *lat = rlat;
    *lon = rlon;
    return true;
}

bool wt_cpr_local(uint32_t cpr_lat, uint32_t cpr_lon, bool odd, double ref_lat, double ref_lon,
                  double *lat, double *lon)
{
    int i = odd ? 1 : 0;
    double yz = cpr_lat / CPR_SCALE, xz = cpr_lon / CPR_SCALE;
    double dlat = 360.0 / (60.0 - i);
    double j = floor(ref_lat / dlat) + floor(fmod_pos(ref_lat, dlat) / dlat - yz + 0.5);
    double rlat = dlat * (j + yz);
    if (rlat < -90.0 || rlat > 90.0)
        return false;

    int ni = wt_cpr_nl(rlat) - i;
    if (ni < 1)
        ni = 1;
    double dlon = 360.0 / ni;
    double m = floor(ref_lon / dlon) + floor(fmod_pos(ref_lon, dlon) / dlon - xz + 0.5);
    double rlon = dlon * (m + xz);
    if (rlon >= 180.0)
        rlon -= 360.0;
    if (rlon < -180.0)
        rlon += 360.0;

    double e, n;
    wt_geo_offset_nm(ref_lat, ref_lon, rlat, rlon, &e, &n);
    if (sqrt(e * e + n * n) > WT_CPR_LOCAL_MAX_NM)
        return false;
    *lat = rlat;
    *lon = rlon;
    return true;
}

void wt_geo_offset_nm(double ref_lat, double ref_lon, double lat, double lon, double *east,
                      double *north)
{
    double dlon = lon - ref_lon;
    if (dlon > 180.0)
        dlon -= 360.0;
    if (dlon < -180.0)
        dlon += 360.0;
    double mid = (lat + ref_lat) * 0.5 * WT_PI / 180.0;
    *north = (lat - ref_lat) * WT_NM_PER_DEG_LAT;
    *east = dlon * WT_NM_PER_DEG_LAT * cos(mid);
}

void wt_geo_move(double *lat, double *lon, double east_nm, double north_nm)
{
    double nlat = *lat + north_nm / WT_NM_PER_DEG_LAT;
    double mid = (*lat + nlat) * 0.5 * WT_PI / 180.0;
    double c = cos(mid);
    if (c > 1e-6)
        *lon += east_nm / (WT_NM_PER_DEG_LAT * c);
    if (*lon >= 180.0)
        *lon -= 360.0;
    if (*lon < -180.0)
        *lon += 360.0;
    *lat = nlat;
}
