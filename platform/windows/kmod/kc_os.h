// SPDX-License-Identifier: MIT
// The kernel core's platform functions on Windows (kcore.h): readers hold the adapter's lock
// shared (DISPATCH_LEVEL), writers exclusive, so a keypair replaced under the exclusive lock is
// freed at once. Commands arrive at PASSIVE_LEVEL (ioctl.c).
#pragma once
#include <ndis.h>
#include "axis_nt.h"

typedef KIRQL kc_wtok;
#define AX_A(k) CONTAINING_RECORD(k, AXIS_ADAPTER, K)

static __forceinline void *kc_os_alloc(size_t n) { return ExAllocatePool2(POOL_FLAG_NON_PAGED, n, AXIS_TAG); } // zeroed
static __forceinline void kc_os_free(void *p, size_t n) { UNREFERENCED_PARAMETER(n); ExFreePoolWithTag(p, AXIS_TAG); }
static __forceinline unsigned kc_os_ncpu(void) { return KeQueryMaximumProcessorCountEx(ALL_PROCESSOR_GROUPS); }
// AVX / AVX-512 state around every AEAD use (kernel mode saves only the legacy XMM state)
#define KC_SIMD(stmt) do { AXIS_SIMD S_; if (AxisSimdBegin(&S_)) { stmt; AxisSimdEnd(&S_); } } while (0)
static __forceinline kc_wtok kc_os_wlock(kc *k) { return ExAcquireSpinLockExclusive(&AX_A(k)->Lock); }
static __forceinline void kc_os_wunlock(kc *k, kc_wtok t) { ExReleaseSpinLockExclusive(&AX_A(k)->Lock, t); }
static __forceinline void kc_os_aip_sync(kc *k) { UNREFERENCED_PARAMETER(k); }
static __forceinline void kc_os_retire(kc *k, kc_kp *kp) { UNREFERENCED_PARAMETER(k); kc_kp_free(kp); }
static __forceinline void kc_os_ep_changed(kc *k, int pi) { UNREFERENCED_PARAMETER(k); UNREFERENCED_PARAMETER(pi); }
static __forceinline void kc_os_event(kc *k, uint32_t kind, uint32_t lidx, uint32_t src, uint16_t sport, const void *d, uint32_t len)
{
    SOCKADDR_IN From = { .sin_family = AF_INET, .sin_port = sport };
    From.sin_addr.s_addr = src;
    AxisEvent(AX_A(k), kind, lidx, &From, d, len);
}
static __forceinline int kc_os_status(kc *k, NTSTATUS St) // the NTSTATUS goes to the service (ioctl.c)
{
    AX_A(k)->OsSt = St;
    return NT_SUCCESS(St) ? 0 : -KC_EIO;
}
static __forceinline int kc_os_bind(kc *k, uint16_t port) { return kc_os_status(k, AxisSockOpen(AX_A(k), port)); }
static __forceinline int kc_os_send(kc *k, uint32_t addr, uint16_t port, const void *d, uint32_t len)
{
    SOCKADDR_IN To = { .sin_family = AF_INET, .sin_port = port };
    To.sin_addr.s_addr = addr;
    return kc_os_status(k, AxisSockSendOne(AX_A(k), d, len, &To));
}
