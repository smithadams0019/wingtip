/*
 * wt_rt.c - QNX helpers shared by the Wingtip processes.
 */
#include "wt_rt.h"

#include <errno.h>
#include <ha/ham.h>
#include <signal.h>
#include <sys/netmgr.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <secpol/secpol.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syspage.h>
#include <time.h>

void wt_log(const char *who, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s: %s\n", who, buf);
}

uint64_t wt_mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint64_t wt_cycles_to_ns(uint64_t cycles)
{
    uint64_t cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    if (cps == 0)
        return 0;
    return (cycles / cps) * 1000000000ull + (cycles % cps) * 1000000000ull / cps;
}

int wt_sched_fifo(int prio)
{
    struct sched_param p;
    memset(&p, 0, sizeof p);
    p.sched_priority = prio;
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    return rc == 0 ? 0 : -1;
}

static struct timespec ms_ts(unsigned ms)
{
    struct timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    return ts;
}

int wt_sched_sporadic(int prio, int low_prio, unsigned budget_ms, unsigned period_ms, int max_repl)
{
    struct sched_param p;
    memset(&p, 0, sizeof p);
    p.sched_priority = prio;
    p.sched_ss_low_priority = low_prio;
    p.sched_ss_max_repl = max_repl;
    p.sched_ss_repl_period = ms_ts(period_ms);
    p.sched_ss_init_budget = ms_ts(budget_ms);
    int rc = pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &p);
    if (rc != 0) {
        errno = rc;
        return -1;
    }
    return 0;
}

int wt_lock_memory(void)
{
    return mlockall(MCL_CURRENT | MCL_FUTURE);
}

int wt_enter_type(const char *who, const char *type_name)
{
    if (!type_name)
        return 0;
    if (secpol_transition_type(NULL, type_name, SECPOL_TYPE_NAME) != 0) {
        wt_log(who, "secpol type %s not entered (%s); running in the launch type", type_name,
               strerror(errno));
        return -1;
    }
    wt_log(who, "running as secpol type %s", type_name);
    return 0;
}

void wt_peer_init(wt_peer_rule *r, const char *who, const char *type_name, int uid)
{
    memset(r, 0, sizeof *r);
    r->who = who;
    r->type_name = type_name;
    r->type_id = SECPOL_INVALID_TYPE;
    r->uid = uid;
    if (type_name) {
        r->type_id = secpol_get_type_id(NULL, type_name);
        if (r->type_id == SECPOL_INVALID_TYPE)
            wt_log(who, "peer type %s is not in the policy; checking uid %d instead", type_name,
                   uid);
    }
}

/* The client's secpol type comes with every received message (_msg_info.type_id);
 * ConnectClientInfoExt(_NTO_CLIENTINFO_GETTYPEID) is the cross-check: the type id follows
 * the last supplementary group when _NTO_CI_TYPE_ID is set. */
static bool peer_check(wt_peer_rule *r, const struct _msg_info *info)
{
    if (r->type_id != SECPOL_INVALID_TYPE) {
        unsigned via_ci = SECPOL_INVALID_TYPE;
        struct _client_info *ci = NULL;
        if (ConnectClientInfoExt(info->scoid, &ci, _NTO_CLIENTINFO_GETTYPEID) != -1 && ci) {
            if (ci->flags & _NTO_CI_TYPE_ID)
                via_ci = (unsigned)ci->cred.grouplist[ci->cred.ngroups];
            ClientInfoExtFree(&ci);
        }
        bool ok = info->type_id == r->type_id;
        if (!ok || !r->logged_once) {
            r->logged_once = true;
            wt_log(r->who, "peer check %s: want type %u, message says %u, client info says %u -> %s",
                   r->type_name, (unsigned)r->type_id, (unsigned)info->type_id, via_ci,
                   ok ? "allowed" : "refused");
        }
        return ok;
    }
    if (r->uid >= 0) {
        struct _client_info ci;
        memset(&ci, 0, sizeof ci);
        if (ConnectClientInfo(info->scoid, &ci, 0) == -1)
            return false;
        return ci.cred.euid == (uid_t)r->uid;
    }
    return true;
}

/* Checked on every message, no cache: the type comes with the message, and a cached
 * verdict keyed by scoid goes stale when a closed connection's scoid is reused (a
 * resource manager never sees a disconnect pulse). */
bool wt_peer_ok(wt_peer_rule *r, const struct _msg_info *info)
{
    bool ok = peer_check(r, info);
    if (!ok)
        r->refused++;
    return ok;
}

void wt_peer_forget(wt_peer_rule *r, int scoid)
{
    (void)r;
    (void)scoid;
}

static bool ham_on;
static uint64_t ham_last_ns;
#define WT_HAM_BEAT_NS 250000000ull

void wt_ham_start(const char *who, const char *entity)
{
    if (access("/proc/ham", F_OK) != 0) {
        wt_log(who, "no /proc/ham: not watched by HAM");
        return;
    }
    ham_entity_t *e = ham_attach_self(entity, HAMHBEATMIN, 2, 3, 0);
    if (!e) {
        wt_log(who, "ham_attach_self: %s", strerror(errno));
        return;
    }
    ham_condition_t *c = ham_condition(e, CONDHBEATMISSEDHIGH, "stuck", HREARMAFTERRESTART);
    if (!c || !ham_action_notify_signal(c, "kill", ND_LOCAL_NODE, getpid(), SIGKILL, 0, 0, 0)) {
        wt_log(who, "ham condition/action: %s", strerror(errno));
        ham_detach_self(e, 0);
        return;
    }
    ham_on = true;
    ham_last_ns = wt_mono_ns();
    wt_log(who, "watched by HAM as %s (1 s heartbeat, SIGKILL after 3 missed)", entity);
}

void wt_ham_beat(void)
{
    if (!ham_on)
        return;
    uint64_t now = wt_mono_ns();
    /* HAM samples on its own 1 s period. A beat once a second drifts against that period,
     * so some periods see none and HAM counts a miss on a healthy process. Beating at
     * most every 250 ms puts at least two beats in every period (decode beats at least
     * every 500 ms, from its bounded read). */
    if (now - ham_last_ns < WT_HAM_BEAT_NS)
        return;
    ham_last_ns = now;
    ham_heartbeat();
}
