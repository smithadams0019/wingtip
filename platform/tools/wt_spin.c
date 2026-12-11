/*
 * wt_spin: asks the kernel for a SCHED_FIFO priority and, if it gets it, burns CPU at that
 * priority for a bounded time. It is the attacker in the Wingtip priority-cap test: run as an
 * ordinary login (uid 1000, type user_qnxuser_t) it must be refused at or above the procnto -P
 * cap, and an allowed request just below the cap must still end on its own.
 *
 *   wt_spin -p <priority> [-t <seconds>] [-n <threads>]
 *
 * One line per thread on stdout:
 *   wt_spin uid=1000 thread=0 want=FIFO/18 refused errno=1 (Operation not permitted)
 *   wt_spin uid=1000 thread=0 want=FIFO/16 granted got=FIFO/16 spun=2.00s loops=812345678
 * Exit status: 0 every thread granted, 3 at least one refused, 2 bad arguments, 1 other error.
 *
 * Plain POSIX, so it builds with the host gcc as well as qcc (where the test means something).
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WT_SPIN_MAX_THREADS 8

struct spin_job {
    int index;
    int priority;
    double seconds;
    int refused;
    int failed;
};

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static const char *policy_name(int policy)
{
    switch (policy) {
    case SCHED_FIFO: return "FIFO";
    case SCHED_RR: return "RR";
    case SCHED_OTHER: return "OTHER";
    default: return "?";
    }
}

static void *spin_thread(void *arg)
{
    struct spin_job *job = arg;
    struct sched_param sp = { .sched_priority = job->priority };
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rc != 0) {
        job->refused = (rc == EPERM || rc == EINVAL);
        job->failed = !job->refused;
        printf("wt_spin uid=%u thread=%d want=FIFO/%d refused errno=%d (%s)\n",
               (unsigned)getuid(), job->index, job->priority, rc, strerror(rc));
        fflush(stdout);
        return NULL;
    }

    int policy = -1;
    struct sched_param got = { 0 };
    pthread_getschedparam(pthread_self(), &policy, &got);

    /* The deadline is checked on every pass, so even a granted spinner ends by itself. */
    volatile unsigned long loops = 0;
    const double start = now_s();
    double elapsed = 0.0;
    while (elapsed < job->seconds) {
        for (int i = 0; i < 4096; i++) {
            loops++;
        }
        elapsed = now_s() - start;
    }
    printf("wt_spin uid=%u thread=%d want=FIFO/%d granted got=%s/%d spun=%.2fs loops=%lu\n",
           (unsigned)getuid(), job->index, job->priority, policy_name(policy),
           got.sched_priority, elapsed, (unsigned long)loops);
    fflush(stdout);
    return NULL;
}

static void usage(void)
{
    fprintf(stderr, "usage: wt_spin -p <priority 1-255> [-t <seconds, max 30>] [-n <threads 1-%d>]\n",
            WT_SPIN_MAX_THREADS);
}

int main(int argc, char **argv)
{
    long priority = -1;
    double seconds = 2.0;
    long threads = 1;
    int opt;
    char *end;

    while ((opt = getopt(argc, argv, "p:t:n:")) != -1) {
        switch (opt) {
        case 'p':
            priority = strtol(optarg, &end, 10);
            if (*end != '\0') priority = -1;
            break;
        case 't':
            seconds = strtod(optarg, &end);
            if (*end != '\0') seconds = -1.0;
            break;
        case 'n':
            threads = strtol(optarg, &end, 10);
            if (*end != '\0') threads = -1;
            break;
        default:
            usage();
            return 2;
        }
    }
    if (priority < 1 || priority > 255 || seconds <= 0.0 || seconds > 30.0 ||
        threads < 1 || threads > WT_SPIN_MAX_THREADS || optind != argc) {
        usage();
        return 2;
    }

    struct spin_job jobs[WT_SPIN_MAX_THREADS];
    pthread_t tids[WT_SPIN_MAX_THREADS];
    for (long i = 0; i < threads; i++) {
        jobs[i] = (struct spin_job){ .index = (int)i, .priority = (int)priority, .seconds = seconds };
        int rc = pthread_create(&tids[i], NULL, spin_thread, &jobs[i]);
        if (rc != 0) {
            fprintf(stderr, "wt_spin: pthread_create: %s\n", strerror(rc));
            return 1;
        }
    }

    int refused = 0, failed = 0;
    for (long i = 0; i < threads; i++) {
        pthread_join(tids[i], NULL);
        refused += jobs[i].refused;
        failed += jobs[i].failed;
    }
    if (failed) return 1;
    return refused ? 3 : 0;
}
