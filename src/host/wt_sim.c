/*
 * wt_sim - run a replay file through the Wingtip core on the host, in source time.
 *
 * Same decode -> track -> alert code as the QNX processes, no QNX services: the
 * alert loop runs every 100 ms of *source* time instead of on a kernel timer. Its
 * alert log matches the QNX alerter's format, so both can be scored the same way.
 *
 * usage: wt_sim [-m combined|lowalt|tcas] [-o ownship] [-e elev_ft] [-t tick_s] replay.txt
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "wt_log.h"
#include "wt_modes.h"
#include "wt_tcas.h"
#include "wt_track.h"

#define EV_MAX 64

static wt_track_table tt;
static wt_alerter al;
static wt_target_state states[WT_TRACK_MAX];

static void tick(double t, double src_s, uint32_t own)
{
    unsigned n = 0;
    for (unsigned i = 0; i < tt.count; i++)
        if (wt_tt_state(&tt.t[i], t, WT_TRACK_COAST_S, &states[n]))
            n++;
    wt_adv_event ev[EV_MAX];
    unsigned nev = wt_alerter_step(&al, states, n, t, ev, EV_MAX, NULL);
    for (unsigned i = 0; i < nev; i++)
        wt_log_event(stdout, &ev[i], src_s, own, al.sl);
    wt_tt_age(&tt, t, WT_TRACK_DROP_S);
}

static void usage(void)
{
    fprintf(stderr, "usage: wt_sim [-m combined|lowalt|tcas] [-o ownship_icao] [-e field_elev_ft] [-t tick_s] replay.txt\n");
    exit(2);
}

int main(int argc, char **argv)
{
    uint32_t own = 0;
    bool own_set = false, elev_set = false;
    double elev = 0.0, step = 0.1;
    wt_alert_mode mode = WT_MODE_COMBINED;
    int c;
    while ((c = getopt(argc, argv, "m:o:e:t:")) != -1) {
        switch (c) {
        case 'm':
            if (!wt_mode_parse(optarg, &mode))
                usage();
            break;
        case 'o':
            if (!wt_parse_icao(optarg, &own))
                usage();
            own_set = true;
            break;
        case 'e':
            elev = atof(optarg);
            elev_set = true;
            break;
        case 't':
            step = atof(optarg);
            if (step <= 0.0)
                usage();
            break;
        default:
            usage();
        }
    }
    if (optind != argc - 1)
        usage();
    FILE *fp = fopen(argv[optind], "r");
    if (!fp) {
        perror(argv[optind]);
        return 1;
    }

    /* Header metadata may set ownship / elevation unless given on the command line. */
    char line[512];
    unsigned long n_bad = 0, n_crc = 0, n_ok = 0, n_other = 0;
    bool started = false;
    double next_tick = 0.0, t = 0.0, t_applied = 0.0;
    uint32_t seq = 0;
    wt_tt_init(&tt);

    while (fgets(line, sizeof line, fp)) {
        if (line[0] == '#') {
            char key[32], val[64];
            if (sscanf(line + 1, " %31s %63s", key, val) == 2) {
                if (!own_set && strcmp(key, "ownship") == 0 && wt_parse_icao(val, &own))
                    own_set = true;
                if (!elev_set && strcmp(key, "elev_ft") == 0) {
                    elev = atof(val);
                    elev_set = true;
                }
            }
            continue;
        }
        wt_frame f;
        bool timed;
        uint64_t ticks;
        if (wt_line_parse(line, strlen(line), &f, &timed, &ticks) != 0) {
            if (line[0] != '\n')
                n_bad++;
            continue;
        }
        if (timed)
            t = (double)ticks / WT_TICKS_PER_S;
        if (!started) {
            if (!own_set) {
                fprintf(stderr, "wt_sim: no ownship (-o or '# ownship')\n");
                return 2;
            }
            wt_alerter_init(&al, own, elev);
            wt_alerter_set_mode(&al, mode);
            printf("# wt_sim mode %s ownship %06x elev_ft %.0f tick %.3f\n", wt_mode_name(mode),
                   (unsigned)own, elev, step);
            next_tick = t;
            started = true;
        }
        while (next_tick <= t) {
            tick(next_tick, t_applied, own);
            next_tick += step;
        }
        wt_adsb m;
        wt_dec_status s = wt_adsb_decode(&f, &m);
        seq++;
        if (s == WT_DEC_BAD_CRC) {
            n_crc++;
            continue;
        }
        if (s != WT_DEC_OK) {
            n_other++;
            continue;
        }
        n_ok++;
        wt_tt_apply(&tt, &m, t, seq);
        t_applied = t;
    }
    fclose(fp);
    if (started) {
        /* The frames have ended: nothing is projected past the last frame, and no new
         * advisory can start. Advisories already up run out their hold time, so every
         * TA in the log has its CLR. */
        al.data_ended = true;
        double end = t + WT_TA_HOLD_S + 1.0;
        while (next_tick <= end) {
            tick(next_tick, t_applied, own);
            next_tick += step;
        }
    }
    printf("# frames ok=%lu crc_bad=%lu not_adsb=%lu bad_lines=%lu pos_global=%u pos_local=%u "
           "pos_rejected=%u\n",
           n_ok, n_crc, n_other, n_bad, tt.st.pos_global, tt.st.pos_local, tt.st.pos_rejected);
    return 0;
}
