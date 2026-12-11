/*
 * wt_stat - print the counters of /dev/rf1090 and /dev/annunciator.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "wt_rt.h"

int main(void)
{
    int rc = 0;
    int fd = open(WT_DEV_RF, O_RDONLY | O_NONBLOCK);
    wt_rf_stats rs;
    if (fd == -1 || devctl(fd, DCMD_WT_RF_STATS, &rs, sizeof rs, NULL) != EOK) {
        printf("%s: unavailable (%s)\n", WT_DEV_RF, strerror(errno));
        rc = 1;
    } else {
        printf("%s frames_in=%llu bad_lines=%llu long_lines=%llu overruns=%llu readers=%u "
               "blocked=%u\n",
               WT_DEV_RF, (unsigned long long)rs.frames_in, (unsigned long long)rs.bad_lines,
               (unsigned long long)rs.long_lines, (unsigned long long)rs.overruns,
               (unsigned)rs.readers, (unsigned)rs.blocked_readers);
    }
    if (fd != -1)
        close(fd);

    fd = open(WT_DEV_ANN, O_RDONLY);
    wt_ann_stats as;
    if (fd == -1 || devctl(fd, DCMD_WT_ANN_STATS, &as, sizeof as, NULL) != EOK) {
        printf("%s: unavailable (%s)\n", WT_DEV_ANN, strerror(errno));
        rc = 1;
    } else {
        printf("%s level=%u icao=%06x chimes=%u speaker=%u commands=%llu refused=%llu\n",
               WT_DEV_ANN, (unsigned)as.level, (unsigned)as.icao, (unsigned)as.chimes,
               (unsigned)as.speaker, (unsigned long long)as.commands,
               (unsigned long long)as.refused);
    }
    if (fd != -1)
        close(fd);
    return rc;
}
