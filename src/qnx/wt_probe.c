/*
 * wt_probe - check the Wingtip sender checks from outside: send one message of each
 * kind and print what the server answered. Run it in different secpol types
 * (e.g. `on -T wt_slm_t on -T wt_alert_t wt_probe -f`) to see a wrong sender refused.
 *
 *   -f  WT_MSG_TRACK_FEED to wingtip/track (only wt_decode_t may): one velocity-only
 *       message for ICAO 000001, which never gets a position and so never alerts
 *   -s  WT_MSG_TRACK_SNAPSHOT to wingtip/track (only wt_alert_t may)
 *   -a  DCMD_WT_ANN_SET level NONE to /dev/annunciator (only wt_alert_t may)
 *
 * Exit status: number of requests that were refused or failed.
 */
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <secpol/secpol.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <unistd.h>

#include "wt_rt.h"

static int report(const char *what, int err)
{
    printf("%s: %s\n", what, err == EOK ? "accepted" : strerror(err));
    return err == EOK ? 0 : 1;
}

int main(int argc, char **argv)
{
    bool feed = false, snapshot = false, ann = false;
    int c;
    while ((c = getopt(argc, argv, "fsa")) != -1) {
        switch (c) {
        case 'f': feed = true; break;
        case 's': snapshot = true; break;
        case 'a': ann = true; break;
        default:
            fprintf(stderr, "usage: wt_probe [-f] [-s] [-a]\n");
            return 2;
        }
    }
    const char *tn = secpol_get_type_name(NULL, secpol_type_id());
    printf("wt_probe uid=%d type=%s\n", (int)getuid(), tn ? tn : "(none)");
    int bad = 0;

    if (feed || snapshot) {
        int coid = name_open(WT_NAME_TRACK, 0);
        if (coid == -1) {
            bad += report("connect wingtip/track", errno);
        } else {
            if (feed) {
                static wt_feed_msg m;
                memset(&m, 0, sizeof m);
                m.hdr.type = WT_MSG_TRACK_FEED;
                m.hdr.version = WT_IPC_VERSION;
                m.hdr.count = 1;
                m.item[0].m.icao = 0x000001;
                m.item[0].m.kind = WT_ME_VELOCITY;
                size_t len = sizeof m.hdr + sizeof m.item[0];
                bad += report("feed to wingtip/track",
                              MsgSend(coid, &m, len, NULL, 0) == -1 ? errno : EOK);
            }
            if (snapshot) {
                static wt_snapshot snap;
                wt_msg_hdr req = {WT_MSG_TRACK_SNAPSHOT, WT_IPC_VERSION, 0};
                bad += report("snapshot from wingtip/track",
                              MsgSend(coid, &req, sizeof req, &snap, sizeof snap) == -1 ? errno
                                                                                       : EOK);
            }
            name_close(coid);
        }
    }
    if (ann) {
        int fd = open(WT_DEV_ANN, O_WRONLY);
        if (fd == -1) {
            bad += report("open " WT_DEV_ANN, errno);
        } else {
            wt_ann_cmd cmd;
            memset(&cmd, 0, sizeof cmd);
            cmd.level = WT_LEVEL_NONE;
            bad += report("annunciator set", devctl(fd, DCMD_WT_ANN_SET, &cmd, sizeof cmd, NULL));
            close(fd);
        }
    }
    return bad;
}
