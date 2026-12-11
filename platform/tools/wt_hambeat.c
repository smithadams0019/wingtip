/*
 * wt_hambeat: the HAM wiring every heartbeating Wingtip process uses, as a stand-alone test.
 *
 * It attaches itself to HAM with a 1 s heartbeat, asks HAM to SIGKILL it after a run of missed
 * beats, beats for a while, then keeps running without beating, which is what a stuck process
 * looks like from outside. HAM should kill it; under SLM, repair=restart then starts it again.
 *
 *   wt_hambeat [-n name] [-b beats] [-l missed_low] [-m missed_high]
 *
 * It prints one line per event with CLOCK_MONOTONIC milliseconds, so the time from the last
 * beat to the kill can be read from its own output (the kill itself ends the output; the
 * caller notes when the process disappeared).
 *
 * The same calls belong in a real process (see docs/platform-notes.md):
 *   e = ham_attach_self(name, 1 s, low, high, 0);
 *   c = ham_condition(e, CONDHBEATMISSEDHIGH, "stuck", HREARMAFTERRESTART);
 *   ham_action_notify_signal(c, "kill", ND_LOCAL_NODE, getpid(), SIGKILL, 0, 0, 0);
 *   ... ham_heartbeat() from the loop that must keep running.
 */
#include <errno.h>
#include <ha/ham.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/netmgr.h>
#include <time.h>
#include <unistd.h>

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void usage(void)
{
    fprintf(stderr, "usage: wt_hambeat [-n name] [-b beats 1-600] [-l missed_low] [-m missed_high]\n");
    exit(2);
}

int main(int argc, char **argv)
{
    const char *name = "wt_hambeat";
    long beats = 5, low = 2, high = 3;
    int c;
    while ((c = getopt(argc, argv, "n:b:l:m:")) != -1) {
        switch (c) {
        case 'n': name = optarg; break;
        case 'b': beats = strtol(optarg, NULL, 10); break;
        case 'l': low = strtol(optarg, NULL, 10); break;
        case 'm': high = strtol(optarg, NULL, 10); break;
        default: usage();
        }
    }
    if (beats < 1 || beats > 600 || low < 1 || high < low || high > 60 || optind != argc)
        usage();

    ham_entity_t *e = ham_attach_self(name, HAMHBEATMIN, (int)low, (int)high, 0);
    if (e == NULL) {
        printf("%lld wt_hambeat attach %s failed: %s\n", now_ms(), name, strerror(errno));
        return 1;
    }
    ham_condition_t *cond = ham_condition(e, CONDHBEATMISSEDHIGH, "stuck", HREARMAFTERRESTART);
    if (cond == NULL ||
        ham_action_notify_signal(cond, "kill", ND_LOCAL_NODE, getpid(), SIGKILL, 0, 0, 0) == NULL) {
        printf("%lld wt_hambeat condition/action failed: %s\n", now_ms(), strerror(errno));
        ham_detach_self(e, 0);
        return 1;
    }
    printf("%lld wt_hambeat pid=%d entity=%s period=1000ms missed_high=%ld\n", now_ms(),
           (int)getpid(), name, high);
    fflush(stdout);

    for (long i = 1; i <= beats; i++) {
        sleep(1);
        if (ham_heartbeat() == -1)
            printf("%lld wt_hambeat heartbeat %ld failed: %s\n", now_ms(), i, strerror(errno));
        else
            printf("%lld wt_hambeat beat %ld\n", now_ms(), i);
        fflush(stdout);
    }

    printf("%lld wt_hambeat stops beating (still running)\n", now_ms());
    fflush(stdout);
    for (int s = 0; s < 60; s++) {
        sleep(1);
        printf("%lld wt_hambeat alive, not beating\n", now_ms());
        fflush(stdout);
    }
    printf("%lld wt_hambeat was never killed\n", now_ms());
    ham_detach_self(e, 0);
    return 3;
}
