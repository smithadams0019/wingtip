/*
 * wt_play - write a replay file (docs/replay-format.md) into /dev/rf1090 at its
 * recorded pace: each "@TS12..." line is written when TS12/12e6 seconds (divided
 * by the speed factor) have passed since the first frame. "*" lines are written
 * at -r frames per second. '#' lines are skipped. One write() per frame line.
 *
 * usage: wt_play [-d dev] [-x speed] [-r untimed_fps] [-k skip_s] replay.txt
 */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "wt_rt.h"

#define WHO "wt_play"

static void sleep_until(uint64_t ns)
{
    struct timespec ts = {(time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull)};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
}

static void usage(void)
{
    fprintf(stderr, "usage: wt_play [-d dev] [-x speed] [-r untimed_fps] [-k skip_s] replay.txt\n"
                    "  defaults: -d %s -x 1 -r 500 -k 0\n",
            WT_DEV_RF);
    exit(2);
}

int main(int argc, char **argv)
{
    const char *dev = WT_DEV_RF;
    double speed = 1.0, fps = 500.0, skip = 0.0;
    int c;
    while ((c = getopt(argc, argv, "d:x:r:k:")) != -1) {
        switch (c) {
        case 'd': dev = optarg; break;
        case 'x': speed = atof(optarg); break;
        case 'r': fps = atof(optarg); break;
        case 'k': skip = atof(optarg); break;
        default: usage();
        }
    }
    if (optind != argc - 1 || speed <= 0.0 || fps <= 0.0 || skip < 0.0)
        usage();
    FILE *fp = fopen(argv[optind], "r");
    if (!fp) {
        wt_log(WHO, "%s: %s", argv[optind], strerror(errno));
        return 1;
    }
    int fd = open(dev, O_WRONLY);
    if (fd == -1) {
        wt_log(WHO, "open %s: %s", dev, strerror(errno));
        return 1;
    }

    char line[256];
    uint64_t start_ns = 0, written = 0, skipped = 0, write_err = 0, untimed = 0;
    double t_first = -1.0, t_last = 0.0;
    while (fgets(line, sizeof line, fp)) {
        size_t n = strlen(line);
        if (line[0] == '#' || line[0] == '\n')
            continue;
        wt_frame f;
        bool timed;
        uint64_t ticks;
        if (wt_line_parse(line, n, &f, &timed, &ticks) != 0) {
            skipped++;
            continue;
        }
        uint64_t due;
        if (timed) {
            double t = (double)ticks / WT_TICKS_PER_S;
            if (t < skip)
                continue;
            if (t_first < 0.0) {
                t_first = t;
                start_ns = wt_mono_ns();
            }
            t_last = t;
            due = start_ns + (uint64_t)((t - t_first) / speed * 1e9);
        } else {
            if (start_ns == 0)
                start_ns = wt_mono_ns();
            due = start_ns + (uint64_t)((double)untimed++ / fps * 1e9);
        }
        sleep_until(due);
        if (write(fd, line, n) != (ssize_t)n)
            write_err++;
        else
            written++;
    }
    double wall = (double)(wt_mono_ns() - start_ns) / 1e9;
    printf("# wt_play written=%llu bad_lines=%llu write_err=%llu span_s=%.3f wall_s=%.3f "
           "speed=%.2f\n",
           (unsigned long long)written, (unsigned long long)skipped,
           (unsigned long long)write_err, t_first >= 0 ? t_last - t_first : 0.0, wall, speed);
    close(fd);
    fclose(fp);
    return write_err ? 1 : 0;
}
