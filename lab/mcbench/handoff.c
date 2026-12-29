// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// handoff (E012): cost of the pooled + ordered pipeline (core/tools/pipe.h) against
// run-to-completion, with synthetic per-packet work. Linux only.
//   handoff -K sources -C workers(0 = inline) -B batch -p produce_ns -w work_ns -d deliver_ns [-t s] [-j ringjobs]
// Each source thread produces batches (p ns/packet), the parallel stage costs w ns/packet,
// the ordered stage d ns/packet. Ideal rates: inline K/(p+w+d); pooled min(K/p, C/w, K/d).
#include <stdio.h>
#include <string.h>

#include "../../core/tools/pipe.h"

static int K = 1, C = 0, B = 64, secs = 5, RJ = 8;
static double pns = 300, wns = 300, dns = 300;
static volatile int g_stop, g_pool_stop;

typedef struct {
    pjob h;
    uint64_t seq;
} bjob;

typedef struct {
    pring r;
    pjob *slots[64];
    bjob jobs[64];
    uint64_t next_expect, delivered, misorder;
} source;

static source src[64];
static ppool pool;

static inline uint64_t ns_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static void busy(double ns) {
    uint64_t end = ns_now() + (uint64_t)ns;
    while (ns_now() < end) {}
}

static void process(pjob *j) { busy(wns * B); }
static void deliver(pjob *j) {
    source *s = j->ring->user;
    bjob *b = (bjob *)j;
    if (b->seq != s->next_expect) s->misorder++;
    s->next_expect = b->seq + 1;
    busy(dns * B);
    s->delivered += (uint64_t)B;
    atomic_store_explicit(&j->state, PJ_FREE, memory_order_release);
}

static void *source_thread(void *arg) {
    source *s = arg;
    uint64_t seq = 0;
    while (!g_stop) {
        bjob *b = (bjob *)pring_acquire(&s->r);
        busy(pns * B);
        b->seq = seq++;
        pring_submit(&s->r, &b->h, C ? &pool : NULL);
    }
    return NULL;
}

int main(int argc, char **argv) {
    int opt;
    while ((opt = getopt(argc, argv, "K:C:B:p:w:d:t:j:s:")) != -1) {
        if (opt == 's') pool.spin_ns = (uint64_t)atoll(optarg) * 1000; // us
        if (opt == 'K') K = atoi(optarg);
        else if (opt == 'C') C = atoi(optarg);
        else if (opt == 'B') B = atoi(optarg);
        else if (opt == 'p') pns = atof(optarg);
        else if (opt == 'w') wns = atof(optarg);
        else if (opt == 'd') dns = atof(optarg);
        else if (opt == 't') secs = atoi(optarg);
        else if (opt == 'j') RJ = atoi(optarg);
    }
    for (int k = 0; k < K; k++) {
        for (int i = 0; i < RJ; i++) src[k].slots[i] = &src[k].jobs[i].h;
        pring_init(&src[k].r, (size_t)RJ, src[k].slots);
        src[k].r.process = process, src[k].r.deliver = deliver, src[k].r.user = &src[k];
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (C) ppool_start(&pool, C, &g_pool_stop);
    pthread_t th[64];
    for (int k = 0; k < K; k++) pthread_create(&th[k], NULL, source_thread, &src[k]);
    sleep(1);
    uint64_t d0 = 0, d1 = 0;
    for (int k = 0; k < K; k++) d0 += src[k].delivered;
    uint64_t t0 = ns_now();
    sleep((unsigned)secs);
    uint64_t t1 = ns_now();
    for (int k = 0; k < K; k++) d1 += src[k].delivered;
    g_stop = 1;
    for (int k = 0; k < K; k++) pthread_join(th[k], NULL); // sources first: their in-flight jobs still need workers
    g_pool_stop = 1;
    for (int i = 0; i < C; i++) pthread_join(pool.th[i], NULL);
    uint64_t mis = 0, stall = 0;
    for (int k = 0; k < K; k++) mis += src[k].misorder, stall += src[k].r.stall;
    double mpps = (double)(d1 - d0) / ((t1 - t0) * 1e-9) / 1e6;
    double ideal = C ? K * 1e3 / pns : K * 1e3 / (pns + wns + dns);
    if (C) {
        if (C * 1e3 / wns < ideal) ideal = C * 1e3 / wns;
        if (K * 1e3 / dns < ideal) ideal = K * 1e3 / dns;
    }
    printf("K=%d C=%d B=%d p=%.0f w=%.0f d=%.0f: %.3f Mpps (ideal %.3f, %.0f%%), misorder %llu, wakes %llu, stalls %llu\n", K, C, B, pns, wns,
           dns, mpps, ideal, 100 * mpps / ideal, (unsigned long long)mis, (unsigned long long)atomic_load(&pool.q.wakes),
           (unsigned long long)stall);
    return 0;
}
