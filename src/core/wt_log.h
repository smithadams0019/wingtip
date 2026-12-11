/*
 * wt_log.h - the alert log line format shared by the QNX alerter and the host
 * simulator (docs/replay-format.md, "Alert log").
 */
#ifndef WT_LOG_H
#define WT_LOG_H

#include <stdio.h>

#include "wt_tcas.h"

/* "TA <src_s> <own> <intruder> <range_nm> <rel_alt_ft> <tau_s> sl=<n> seq=<n>"
 * "CLR <src_s> <own> <intruder>"
 * tau_s is -1.0 when the pair is not closing (TA from DMOD or altitude alone). */
int wt_log_event(FILE *fp, const wt_adv_event *e, double src_s, uint32_t own_icao, int sl);

/* Parse a hex ICAO address ("a1270b"); returns false if it is not 1-6 hex digits. */
bool wt_parse_icao(const char *s, uint32_t *icao);

#endif
