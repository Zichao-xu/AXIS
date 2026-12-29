/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// Single-threaded adapter for native kcore tests. No driver or kernel privileges.
#include <stdlib.h>
typedef int kc_wtok;
#define KC_SIMD(op) do { op; } while (0)
static void *kc_os_alloc(size_t n) {
    void *p;
    if (posix_memalign(&p,64,n)) return NULL;
    return memset(p,0,n);
}
static void kc_os_free(void *p,size_t n) { free(p); }
static unsigned kc_os_ncpu(void) { return 1; }
static int kc_os_wlock(kc *k) { return 0; }
static void kc_os_wunlock(kc *k,int t) {}
static void kc_os_aip_sync(kc *k) {}
static void kc_os_retire(kc *k,kc_kp *kp) { if (kp) kc_kp_free(kp); }
static void kc_os_ep_changed(kc *k,int i) {}
static int kc_os_bind(kc *k,uint16_t port) { abort(); }
static int kc_os_send(kc *k,const axis_kif_ep *to,const void *p,uint32_t n) { abort(); }
static void (*test_event)(int, uint32_t, const axis_kif_ep *, const void *, uint32_t);
static void kc_os_event(kc *k,int kind,uint32_t ix,const axis_kif_ep *from,const void *p,uint32_t len) {
    if (test_event) test_event(kind,ix,from,p,len);
}
