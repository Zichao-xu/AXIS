// SPDX-License-Identifier: MIT
// The core's AES-256-GCM (core/src/aead_x86_64.c and its Win64 assembly) in the driver (D010
// step 3): CPU tier chosen once at load, the core's known-answer test before the driver accepts
// any adapter, and the extended-state sections every AVX / AVX-512 use needs in kernel mode.
#include <ndis.h>
#include "axis_nt.h"

NTSTATUS AxisAeadSetup(VOID) // CPU tier, then the core's known-answer test (axis_aead_selftest)
{
    axis_aead_setup();
    if (axis_aead_impl()[0] == 'n') // "none (needs AES-NI and PCLMULQDQ)"
        return STATUS_NOT_SUPPORTED;
    UCHAR *Scratch = ExAllocatePool2(POOL_FLAG_NON_PAGED, AXIS_SELFTEST_SCRATCH, AXIS_TAG);
    NTSTATUS St = Scratch ? STATUS_UNSUCCESSFUL : STATUS_INSUFFICIENT_RESOURCES;
    AXIS_SIMD S;
    if (Scratch && AxisSimdBegin(&S)) {
        St = axis_aead_selftest(Scratch) ? STATUS_INTERNAL_ERROR : STATUS_SUCCESS;
        AxisSimdEnd(&S);
    }
    if (Scratch)
        ExFreePoolWithTag(Scratch, AXIS_TAG);
    return St;
}

VOID AxisAeadExit(VOID) {}

AXIS_KP *AxisKpNew(const UCHAR TxKey[32], const UCHAR RxKey[32], ULONG LocalIndex, ULONG RemoteIndex) // PASSIVE
{
    ULONG Cpus = KeQueryMaximumProcessorCountEx(ALL_PROCESSOR_GROUPS);
    SIZE_T Head = ALIGN_UP_BY(sizeof(AXIS_KP), 64);
    AXIS_KP *K = ExAllocatePool2(POOL_FLAG_NON_PAGED, Head + 2 * (SIZE_T)Cpus * sizeof(axis_aead), AXIS_TAG);
    if (!K)
        return NULL;
    K->Cpus = Cpus;
    K->Tx = (axis_aead *)((UCHAR *)K + Head);
    K->Rx = K->Tx + Cpus;
    AXIS_SIMD S;
    int Bad = 1;
    if (AxisSimdBegin(&S)) {
        Bad = axis_keypair_init(&K->Kp, TxKey, RxKey, LocalIndex, RemoteIndex, 0);
        AxisSimdEnd(&S);
    }
    if (Bad) {
        ExFreePoolWithTag(K, AXIS_TAG);
        return NULL;
    }
    for (ULONG c = 0; c < Cpus; c++)
        axis_aead_copy(&K->Tx[c], &K->Kp.tx), axis_aead_copy(&K->Rx[c], &K->Kp.rx);
    return K;
}

VOID AxisKpFree(AXIS_KP *K)
{
    if (!K)
        return;
    for (ULONG c = 0; c < K->Cpus; c++)
        axis_aead_wipe(&K->Tx[c]), axis_aead_wipe(&K->Rx[c]);
    axis_keypair_wipe(&K->Kp);
    ExFreePoolWithTag(K, AXIS_TAG);
}
