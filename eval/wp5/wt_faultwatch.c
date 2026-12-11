/*
 * wt_faultwatch - inject one fault into a running Wingtip process and time what follows.
 *
 *   wt_faultwatch -n <name> -s KILL|STOP|TERM [-t timeout_s]
 *
 * Finds the process whose /proc/<pid>/exefile ends in "/<name>", sends it the signal, then
 * polls /proc every 5 ms and reports, in ms after the signal:
 *   gone_ms  the old pid no longer exists (for STOP: HAM's SIGKILL has landed)
 *   new_ms   a process with the same name and a different pid exists (SLM restarted it)
 * One line of key=value pairs on stdout; gone_ms/new_ms are -1 if not seen before the timeout.
 * Run it as root in type wt_ctl_t (`on -T wt_ctl_t wt_faultwatch ...`): that type may signal
 * and look up the Wingtip uids, nothing else.
 * Exit status: 0 restarted, 1 not restarted in time, 2 usage, 3 process not found or the
 * signal was refused.
 */
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

static int name_of(pid_t pid, char *buf, size_t len)
{
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/exefile", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    size_t n = fread(buf, 1, len - 1, f);
    fclose(f);
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\n' || buf[n - 1] == '\0'))
        buf[--n] = '\0';
    return 0;
}

/* First pid running /.../<name>, other than `skip`; 0 if none. */
static pid_t find(const char *name, pid_t skip)
{
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    struct dirent *e;
    pid_t found = 0;
    char exe[512];
    size_t nl = strlen(name);
    while (!found && (e = readdir(d)) != NULL) {
        char *end;
        long v = strtol(e->d_name, &end, 10);
        if (*end != '\0' || v <= 1 || (pid_t)v == skip)
            continue;
        if (name_of((pid_t)v, exe, sizeof exe) != 0)
            continue;
        size_t el = strlen(exe);
        if (el > nl && exe[el - nl - 1] == '/' && strcmp(exe + el - nl, name) == 0)
            found = (pid_t)v;
    }
    closedir(d);
    return found;
}

static int alive(pid_t pid)
{
    char exe[512];
    return name_of(pid, exe, sizeof exe) == 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: wt_faultwatch -n name -s KILL|STOP|TERM [-t timeout_s]\n");
    exit(2);
}

int main(int argc, char **argv)
{
    const char *name = NULL, *sname = NULL;
    double timeout_s = 15.0;
    int c;
    while ((c = getopt(argc, argv, "n:s:t:")) != -1) {
        switch (c) {
        case 'n': name = optarg; break;
        case 's': sname = optarg; break;
        case 't': timeout_s = atof(optarg); break;
        default: usage();
        }
    }
    if (!name || !sname || timeout_s <= 0.0)
        usage();
    int sig = strcmp(sname, "KILL") == 0   ? SIGKILL
              : strcmp(sname, "STOP") == 0 ? SIGSTOP
              : strcmp(sname, "TERM") == 0 ? SIGTERM
                                           : 0;
    if (!sig)
        usage();

    pid_t old = find(name, 0);
    if (!old) {
        printf("name=%s error=not_found\n", name);
        return 3;
    }
    struct timespec wall;
    clock_gettime(CLOCK_REALTIME, &wall);
    double t0 = now_ms();
    if (kill(old, sig) == -1) {
        printf("name=%s old_pid=%d signal=%s error=%s\n", name, (int)old, sname, strerror(errno));
        return 3;
    }
    double gone = -1.0, born = -1.0;
    pid_t fresh = 0;
    while (now_ms() - t0 < timeout_s * 1e3) {
        double t = now_ms() - t0;
        if (gone < 0.0 && !alive(old))
            gone = t;
        if (born < 0.0 && (fresh = find(name, old)) != 0)
            born = t;
        if (gone >= 0.0 && born >= 0.0)
            break;
        struct timespec ts = {0, 5000000L};
        nanosleep(&ts, NULL);
    }
    printf("name=%s signal=%s old_pid=%d new_pid=%d signal_unix=%lld.%03ld gone_ms=%.1f new_ms=%.1f\n",
           name, sname, (int)old, (int)fresh, (long long)wall.tv_sec, wall.tv_nsec / 1000000L, gone,
           born);
    return born >= 0.0 ? 0 : 1;
}
