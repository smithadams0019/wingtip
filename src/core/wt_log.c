/*
 * wt_log.c - alert log lines.
 */
#include "wt_log.h"

#include <ctype.h>

int wt_log_event(FILE *fp, const wt_adv_event *e, double src_s, uint32_t own, int sl)
{
    if (e->kind == WT_EVT_TA_ON)
        return fprintf(fp, "TA %.3f %06x %06x %.3f %.0f %.1f sl=%d seq=%u t_entry=%.1f by=%s%s%s\n",
                       src_s, (unsigned)own, (unsigned)e->icao, e->g.range_nm, e->g.rel_alt_ft,
                       e->g.tau_s, sl, (unsigned)e->seq, e->g.t_entry_s,
                       e->g.by_zone ? (e->g.by_tcas ? "both" : "zone") : "tcas",
                       e->g.caz ? " caz" : "", e->g.alt_reporting ? "" : " noalt");
    if (e->kind == WT_EVT_TA_OFF)
        return fprintf(fp, "CLR %.3f %06x %06x\n", src_s, (unsigned)own, (unsigned)e->icao);
    return 0;
}

bool wt_parse_icao(const char *s, uint32_t *icao)
{
    uint32_t v = 0;
    unsigned n = 0;
    for (; *s && n < 7; s++, n++) {
        int c = tolower((unsigned char)*s);
        if (c >= '0' && c <= '9')
            v = (v << 4) | (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            v = (v << 4) | (uint32_t)(c - 'a' + 10);
        else
            return false;
    }
    if (n == 0 || n > 6 || *s)
        return false;
    *icao = v;
    return true;
}
