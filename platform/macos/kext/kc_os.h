/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// The kernel core's platform functions on macOS (kcore.h): readers hold the device's table lock
// shared, writers exclusive, so a keypair replaced under the exclusive lock is freed at once.
#pragma once
#include "axis_xnu.h"

typedef int kc_wtok;
#define AX_DEV(k) ((ax_dev *)(k)) // kc is the first member of ax_dev

static inline void *kc_os_alloc(size_t n) {
    void *p = IOMalloc(n);
    if (p) bzero(p, n);
    return p;
}
static inline void kc_os_free(void *p, size_t n) { IOFree(p, n); }
static inline unsigned kc_os_ncpu(void) { return AX_SLOTS; }
// arm64 XNU keeps the vector registers of kernel threads across preemption (its own bcopy uses them)
#define KC_SIMD(stmt) do { stmt; } while (0)
static inline kc_wtok kc_os_wlock(kc *k) { lck_rw_lock_exclusive(AX_DEV(k)->rw); return 0; }
static inline void kc_os_wunlock(kc *k, kc_wtok t) { (void)t; lck_rw_unlock_exclusive(AX_DEV(k)->rw); }
static inline void kc_os_aip_sync(kc *k) { (void)k; }
static inline void kc_os_retire(kc *k, kc_kp *kp) { (void)k; kc_kp_free(kp); }
static inline void kc_os_ep_changed(kc *k, int pi) { (void)k, (void)pi; }
static inline void kc_os_event(kc *k, uint32_t kind, uint32_t lidx, const axis_kif_ep *from, const void *d, uint32_t len) {
    ax_event(AX_DEV(k), kind, lidx, from, d, len);
}
static inline int kc_os_bind(kc *k, uint16_t port) { return -ax_bind(AX_DEV(k), port); }
static inline int kc_os_send(kc *k, const axis_kif_ep *to, const void *d, uint32_t len) {
    return -ax_send(AX_DEV(k), to, d, len);
}
