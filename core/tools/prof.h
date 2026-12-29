/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// Per-stage lap timer for the data path (E015, H-DP-09). Compiled in only with -DAXIS_PROF:
// each source thread reads the clock once per stage per batch and charges the interval to
// that stage; at exit it prints ns per packet by stage. Needs -c 0, so that seal/open run on
// the source thread and the stages of one direction add up.
#pragma once
#ifdef AXIS_PROF
#include <stdio.h>
#include <time.h>

enum { PS_WAIT, PS_TUNRD, PS_ROUTE, PS_KEY, PS_SEAL, PS_SEND, PS_RECV, PS_DEMUX, PS_OPEN, PS_CHECK, PS_WRITE, PS_N };
static const char *const ps_name[PS_N] = {"wait", "tun read", "route", "key", "seal", "send", "recv", "demux", "open", "check", "write"};
typedef struct { uint64_t t, cpu0, batches, ns[PS_N], pk[PS_N]; } prof_t;
static __thread prof_t t_prof;

static inline uint64_t prof_cpu(void) {
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static inline void prof_lap(int s, uint64_t n) {
    uint64_t now = pipe_ns();
    t_prof.ns[s] += now - t_prof.t, t_prof.pk[s] += n, t_prof.t = now;
}
// main: the stage whose packet count is the denominator (seal or open). One write, so the
// reports of the two threads do not interleave.
static void prof_dump(const char *who, int main) {
    uint64_t cpu = prof_cpu() - t_prof.cpu0, P = t_prof.pk[main], busy = 0, t0 = pipe_ns();
    for (int i = 0; i < 1000; i++) (void)pipe_ns();
    double clk = (double)(pipe_ns() - t0) / 1000;
    for (int s = 1; s < PS_N; s++) busy += t_prof.ns[s];
    if (!P) return;
    char out[2048];
    int n = snprintf(out, sizeof out, "prof %s: %llu pkts, %.1f pkts/batch, busy %.1f ns/pkt, thread cpu %.1f ns/pkt, clock %.1f ns/read\n",
                     who, (unsigned long long)P, (double)P / (double)(t_prof.batches ? t_prof.batches : 1), (double)busy / (double)P,
                     (double)cpu / (double)P, clk);
    for (int s = 1; s < PS_N; s++)
        if (t_prof.ns[s] && n < (int)sizeof out)
            n += snprintf(out + n, sizeof out - (size_t)n, "prof %s:   %-8s %7.1f ns/pkt %5.1f %%\n", who, ps_name[s],
                          (double)t_prof.ns[s] / (double)P, 100.0 * (double)t_prof.ns[s] / (double)busy);
    fputs(out, stderr);
}
#define PROF_START() (t_prof.t = pipe_ns(), t_prof.cpu0 = prof_cpu())
#define PROF_LAP(s, n) prof_lap((s), (n))
#define PROF_BATCH() (t_prof.batches++)
#define PROF_DUMP(who, main) prof_dump((who), (main))
#else
#define PROF_START() ((void)0)
#define PROF_LAP(s, n) ((void)(n))
#define PROF_BATCH() ((void)0)
#define PROF_DUMP(who, main) ((void)0)
#endif
