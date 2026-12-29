// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// The core's AES-256-GCM (core/src/aead_x86_64.c and its Win64 assembly) in the driver (D010
// step 3): CPU tier chosen once at load and the core's known-answer test before the driver accepts
// any adapter. Keypairs are the kernel core's (platform/kernel/kcore.c).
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
