// SPDX-License-Identifier: MIT OR GPL-2.0
// The kernel core's platform functions on Linux (kcore.h): writers run under RTNL (nl.c takes it),
// readers under RCU (xmit, the lane workers, the UDP receive hook), so a replaced keypair is freed
// after a grace period.
#pragma once
#include <linux/rcupdate.h>
#include "axis_k.h"
#define KC_LIVE_PEERS 1 // RTNL writers, synchronize_net readers and generation-tagged queues

typedef int kc_wtok;
#define AX_KDEV(k) container_of(k, struct axis_kdev, k)

static inline void *kc_os_alloc(size_t n) { return kvzalloc(n, GFP_KERNEL); }
static inline void kc_os_free(void *p, size_t n) { kvfree(p); }
static inline unsigned kc_os_ncpu(void) { return nr_cpu_ids; }
#define KC_SIMD(stmt) AXIS_SIMD(stmt)
static inline kc_wtok kc_os_wlock(kc *k) { ASSERT_RTNL(); return 0; }
static inline void kc_os_wunlock(kc *k, kc_wtok t) {}
static inline void kc_os_aip_sync(kc *k) { synchronize_net(); }

static void kc_os_kp_rcu(struct rcu_head *h) { kc_kp_free(container_of((void *)h, kc_kp, os_link)); }
static inline void kc_os_retire(kc *k, kc_kp *kp) {
    BUILD_BUG_ON(sizeof(struct rcu_head) > sizeof(kp->os_link));
    call_rcu((struct rcu_head *)(void *)kp->os_link, kc_os_kp_rcu);
}
static inline void kc_os_event(kc *k, u32 kind, u32 lidx, const axis_kif_ep *from, const void *d, u32 len) {
    axis_nl_event(AX_KDEV(k), kind, lidx, from, d, len);
}
static inline int kc_os_bind(kc *k, u16 port) { return axis_kdev_bind(AX_KDEV(k), port); }
static inline int kc_os_send(kc *k, const axis_kif_ep *to, const void *d, u32 len) {
    return axis_kdev_send(AX_KDEV(k), to, d, len);
}

// Readers can run in softirq context. Publish address and port in one snapshot.
static inline void kc_read_ep(kc *k, kc_peer *p, axis_kif_ep *out) {
    seqlock_t *lock = &AX_KDEV(k)->endpoints;
    unsigned seq;
    do {
        seq = read_seqbegin(lock);
        *out = p->ep;
    } while (read_seqretry(lock, seq));
}
static inline void kc_write_ep(kc *k, kc_peer *p, const axis_kif_ep *in) {
    seqlock_t *lock = &AX_KDEV(k)->endpoints;
    write_seqlock_bh(lock);
    if (in->family) {
        dst_cache_reset(&AX_KDEV(k)->dst[p - k->peer]);
        dst_cache_reset(&AX_KDEV(k)->dst6[p - k->peer]);
    }
    p->ep = *in;
    write_sequnlock_bh(lock);
}
