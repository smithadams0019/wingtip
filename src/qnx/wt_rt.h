/*
 * wt_rt.h - the QNX layer shared by the Wingtip processes: scheduling, security
 * type entry, sender checks, trace markers, clocks.
 */
#ifndef WT_RT_H
#define WT_RT_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/neutrino.h>
#include <sys/trace.h>

#include "wt_ipc.h"

/* Logging: one line to stderr and slog2-free (keeps the image small). */
void wt_log(const char *who, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

uint64_t wt_mono_ns(void);
uint64_t wt_cycles_to_ns(uint64_t cycles);

/* SCHED_FIFO at prio for the calling thread. */
int wt_sched_fifo(int prio);

/* SCHED_SPORADIC: runs at prio for budget_ms of every period_ms, then drops to
 * low_prio until the budget is replenished. */
int wt_sched_sporadic(int prio, int low_prio, unsigned budget_ms, unsigned period_ms,
                      int max_repl);

/* Lock all memory so a busy disk cannot stall us through paging. */
int wt_lock_memory(void);

/* Switch to a secpol type by name; logs and returns -1 if no policy is in force. */
int wt_enter_type(const char *who, const char *type_name);

/* Who may send a message: a secpol type (if the policy defines it) or, without a
 * policy, a uid. Checked on every message. */
typedef struct {
    const char *who;
    bool logged_once;
    const char *type_name; /* NULL: no type check */
    uint32_t type_id;      /* resolved at init; SECPOL_INVALID_TYPE if unknown */
    int uid;               /* -1: any uid */
    uint64_t refused;
} wt_peer_rule;

void wt_peer_init(wt_peer_rule *r, const char *who, const char *type_name, int uid);
bool wt_peer_ok(wt_peer_rule *r, const struct _msg_info *info);
void wt_peer_forget(wt_peer_rule *r, int scoid);

/* HAM watch: if /proc/ham exists, attach this process with a 1 s heartbeat and ask HAM
 * to SIGKILL it after 3 missed beats (SLM then restarts it). wt_ham_beat() is called
 * from the loop that must keep running, at least every 500 ms; it beats at most every
 * 250 ms, so each of HAM's 1 s periods sees two or more beats. */
void wt_ham_start(const char *who, const char *entity);
void wt_ham_beat(void);

/* User trace event with two 32-bit values; free when tracing is off. */
static inline void wt_trace(unsigned code, uint32_t a, uint32_t b)
{
    (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, (int)code, (int)a, (int)b);
}

#endif
