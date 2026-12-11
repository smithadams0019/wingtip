/* trace2avr - turn time-ordered aircraft state points into a timestamped DF17 replay stream.
 *
 * Input (stdin), one point per line, comma separated, sorted by time:
 *   t_s,icao,lat,lon,alt_ft,gs_kt,track_deg,vrate_fpm,callsign,category
 * t_s is seconds since the replay start (>= 0). alt_ft may be "ground". gs_kt, track_deg,
 * vrate_fpm, callsign and category (e.g. "A3") may be empty when unknown. Lines starting
 * with '#' are copied to the output unchanged.
 *
 * Output (stdout): the format in docs/replay-format.md. For each airborne point: an even and
 * an odd airborne-position frame, then a velocity frame when speed and track are known.
 * An identification frame is sent at the first point of each aircraft and then at most every
 * 5 s while a callsign is known. Nothing is interpolated.
 *
 * Exit status 0 on success, 1 on a malformed or out-of-order line (reported with its number).
 */
#include "df17.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICKS_PER_S 12000000.0
#define IDENT_PERIOD_S 5.0
#define MAX_AIRCRAFT 256
#define POSITION_TC 11 /* barometric altitude, NIC 8 class (< 0.1 nmi containment) */

struct seen {
    uint32_t icao;
    double last_ident_s;
};

static struct seen fleet[MAX_AIRCRAFT];
static size_t fleet_len;

static struct seen *lookup(uint32_t icao)
{
    for (size_t i = 0; i < fleet_len; i++)
        if (fleet[i].icao == icao)
            return &fleet[i];
    if (fleet_len == MAX_AIRCRAFT)
        return NULL;
    fleet[fleet_len].icao = icao;
    fleet[fleet_len].last_ident_s = -1e9;
    return &fleet[fleet_len++];
}

/* Split a line in place on commas; returns the field count (at most max). */
static size_t split(char *line, char **fields, size_t max)
{
    size_t n = 0;
    char *p = line;
    while (n < max) {
        fields[n++] = p;
        char *comma = strchr(p, ',');
        if (!comma)
            break;
        *comma = '\0';
        p = comma + 1;
    }
    return n;
}

static int parse_double(const char *s, double *out)
{
    if (!s || !*s)
        return 0;
    char *end;
    errno = 0;
    double v = strtod(s, &end);
    if (errno || end == s || *end != '\0' || !isfinite(v))
        return -1;
    *out = v;
    return 1;
}

static int emit(unsigned long long ticks, const uint8_t frame[DF17_BYTES])
{
    char hex[2 * DF17_BYTES + 1];
    df17_hex(frame, hex);
    return printf("@%012llX%s;\n", ticks, hex) < 0 ? -1 : 0;
}

/* Map an emitter category such as "A3" to (type code, category). */
static void category_code(const char *cat, int *tc, int *code)
{
    *tc = 4;
    *code = 0;
    if (cat && strlen(cat) == 2 && cat[0] >= 'A' && cat[0] <= 'D' && cat[1] >= '0' && cat[1] <= '7') {
        *tc = 4 - (cat[0] - 'A');
        *code = cat[1] - '0';
    }
}

static int handle_point(char **f, size_t nf, double prev_t, double *t_out, long lineno)
{
    if (nf != 10) {
        fprintf(stderr, "trace2avr: line %ld: expected 10 fields, got %zu\n", lineno, nf);
        return -1;
    }
    double t, lat, lon, alt = 0.0, gs = 0.0, trk = 0.0, vr = 0.0;
    char *iend;
    unsigned long icao = strtoul(f[1], &iend, 16);
    int ground = strcmp(f[4], "ground") == 0;
    int have_gs = parse_double(f[5], &gs), have_trk = parse_double(f[6], &trk);
    int have_vr = parse_double(f[7], &vr);
    if (parse_double(f[0], &t) != 1 || t < 0.0 || *iend != '\0' || iend == f[1] ||
        icao > 0xFFFFFFul || parse_double(f[2], &lat) != 1 || parse_double(f[3], &lon) != 1 ||
        (!ground && parse_double(f[4], &alt) != 1) || have_gs < 0 || have_trk < 0 || have_vr < 0) {
        fprintf(stderr, "trace2avr: line %ld: bad field\n", lineno);
        return -1;
    }
    if (t < prev_t) {
        fprintf(stderr, "trace2avr: line %ld: time %.3f before %.3f\n", lineno, t, prev_t);
        return -1;
    }
    *t_out = t;
    unsigned long long ticks = (unsigned long long)llround(t * TICKS_PER_S);
    struct seen *s = lookup((uint32_t)icao);
    if (!s) {
        fprintf(stderr, "trace2avr: more than %d aircraft\n", MAX_AIRCRAFT);
        return -1;
    }
    uint8_t frame[DF17_BYTES];

    const char *callsign = f[8];
    while (*callsign == ' ')
        callsign++;
    if (*callsign && t - s->last_ident_s >= IDENT_PERIOD_S) {
        char cs[9] = {0};
        strncpy(cs, callsign, 8);
        for (size_t i = strlen(cs); i > 0 && cs[i - 1] == ' '; i--)
            cs[i - 1] = '\0';
        int tc, code;
        category_code(f[9], &tc, &code);
        if (df17_ident(frame, (uint32_t)icao, tc, code, cs) == 0) {
            if (emit(ticks, frame) < 0)
                return -1;
            s->last_ident_s = t;
        }
    }
    if (ground)
        return 0; /* surface position messages are out of scope; airborne traffic only */

    int alt_ft = (int)lround(alt);
    for (int odd = 0; odd <= 1; odd++) {
        if (df17_airborne_position(frame, (uint32_t)icao, POSITION_TC, lat, lon, alt_ft, odd) != 0) {
            fprintf(stderr, "trace2avr: line %ld: position out of encodable range\n", lineno);
            return -1;
        }
        if (emit(ticks, frame) < 0)
            return -1;
    }
    if (have_gs == 1 && have_trk == 1) {
        struct df17_velocity v = {0};
        velocity_from_track(gs, trk, &v.east_kt, &v.north_kt);
        v.vrate_fpm = (int)lround(vr);
        v.vrate_known = have_vr == 1;
        v.nac_v = 1;
        if (df17_velocity(frame, (uint32_t)icao, &v) != 0 || emit(ticks, frame) < 0)
            return -1;
    }
    return 0;
}

int main(void)
{
    char line[512];
    long lineno = 0;
    double prev_t = 0.0;
    while (fgets(line, sizeof line, stdin)) {
        lineno++;
        size_t len = strlen(line);
        if (len && line[len - 1] != '\n' && !feof(stdin)) {
            fprintf(stderr, "trace2avr: line %ld too long\n", lineno);
            return 1;
        }
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0)
            continue;
        if (line[0] == '#') {
            if (printf("%s\n", line) < 0)
                return 1;
            continue;
        }
        char *fields[11];
        size_t nf = split(line, fields, 11);
        if (handle_point(fields, nf, prev_t, &prev_t, lineno) != 0)
            return 1;
    }
    if (ferror(stdin) || fflush(stdout) != 0) {
        perror("trace2avr");
        return 1;
    }
    return 0;
}
