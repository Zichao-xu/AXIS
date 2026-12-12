// SPDX-License-Identifier: MIT
// The core's AES-256-GCM (core/src/aead_x86_64.c and its Win64 assembly) in the driver (D010
// step 3): CPU tier chosen once at load, a known-answer test before the driver accepts any
// adapter, and the extended-state sections every AVX / AVX-512 use needs in kernel mode.
#include <ndis.h>
#include "axis_nt.h"

// AES-256-GCM, key 00..1f, nonce 0^32 || LE64(7), AAD a0..af, plaintext (7 i) mod 256; tags from
// an independent implementation (python cryptography)
static const USHORT KatLen[] = { 0, 1, 15, 16, 17, 64, 95, 96, 255, 256, 288, 511, 1420, 4096 };
static const UCHAR KatTag[][16] = {
    { 0x74, 0x6e, 0xc1, 0x79, 0x35, 0x4c, 0x8d, 0x9f, 0xcf, 0x34, 0x63, 0x8c, 0x7c, 0x29, 0x94, 0x68 },
    { 0xf7, 0xdb, 0x8e, 0x67, 0xaa, 0x0b, 0x78, 0x14, 0x2b, 0x90, 0x06, 0xe2, 0x6d, 0xf2, 0x0b, 0xf3 },
    { 0xa5, 0x36, 0xf8, 0x7f, 0xfb, 0x36, 0x72, 0xbe, 0x21, 0x23, 0xfb, 0x14, 0xda, 0xb7, 0x92, 0x80 },
    { 0x4f, 0xda, 0xec, 0x91, 0x7a, 0x8b, 0x6b, 0xee, 0x89, 0x79, 0x20, 0xa4, 0xa8, 0x9b, 0xfa, 0x7d },
    { 0xab, 0x27, 0xb0, 0xee, 0xe9, 0x84, 0x42, 0x2c, 0x2d, 0x13, 0x08, 0x19, 0xf4, 0x22, 0xc3, 0x36 },
    { 0xfb, 0x70, 0x0d, 0x05, 0xa5, 0x85, 0xed, 0xd2, 0xb6, 0xf9, 0x9e, 0x96, 0xb3, 0xe8, 0xd1, 0x1c },
    { 0x6b, 0x76, 0x65, 0x95, 0xd7, 0x80, 0xad, 0x9f, 0x36, 0x29, 0x53, 0xde, 0x48, 0xa4, 0x3c, 0xd7 },
    { 0x10, 0xab, 0x0c, 0x6e, 0x66, 0xf8, 0xec, 0x33, 0x84, 0xaf, 0xed, 0xbe, 0x1a, 0xf5, 0xe0, 0xe3 },
    { 0xd7, 0x89, 0xc6, 0xba, 0x52, 0x47, 0x8f, 0xc6, 0xf2, 0x51, 0x75, 0x8b, 0x01, 0xe6, 0xbb, 0x46 },
    { 0x48, 0x98, 0x01, 0x6c, 0xe6, 0xe6, 0x5a, 0x6f, 0xad, 0xc0, 0x07, 0x8f, 0xca, 0x97, 0x2e, 0x50 },
    { 0x4a, 0x28, 0xec, 0x61, 0x17, 0xc8, 0x9c, 0x15, 0x26, 0xbf, 0x2c, 0x84, 0x61, 0xf3, 0xf3, 0xb5 },
    { 0x7e, 0xa6, 0x1f, 0xf9, 0x29, 0x7c, 0x1d, 0x74, 0xdb, 0xb5, 0xb7, 0x72, 0x0b, 0x11, 0x9a, 0x85 },
    { 0x18, 0xcd, 0xea, 0xa7, 0xb7, 0x51, 0xea, 0xcc, 0x9a, 0x63, 0xb5, 0xd1, 0x1c, 0x8f, 0x71, 0x9a },
    { 0x9a, 0x28, 0x81, 0xc8, 0x47, 0xc5, 0x8b, 0x2f, 0xa2, 0xe7, 0x36, 0x57, 0x4f, 0xa5, 0xe1, 0xd5 },
};

NTSTATUS AxisAeadSetup(VOID)
{
    axis_aead_setup();
    if (axis_aead_impl()[0] == 'n') // "none (needs AES-NI and PCLMULQDQ)"
        return STATUS_NOT_SUPPORTED;
    UCHAR Key[32], Ad[16], Tag[16];
    for (int i = 0; i < 32; i++) Key[i] = (UCHAR)i;
    for (int i = 0; i < 16; i++) Ad[i] = (UCHAR)(0xa0 + i);
    UCHAR *Buf = ExAllocatePool2(POOL_FLAG_NON_PAGED, 4096, AXIS_TAG);
    axis_aead *A = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*A), AXIS_TAG);
    NTSTATUS St = Buf && A ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
    AXIS_SIMD S;
    if (NT_SUCCESS(St) && AxisSimdBegin(&S)) {
        if (axis_aead_init(A, Key))
            St = STATUS_INTERNAL_ERROR;
        for (ULONG t = 0; NT_SUCCESS(St) && t < ARRAYSIZE(KatLen); t++) {
            ULONG N = KatLen[t];
            for (ULONG i = 0; i < N; i++) Buf[i] = (UCHAR)(i * 7);
            axis_aead_seal(A, 7, Ad, 16, Buf, Buf, N, Tag);
            if (RtlCompareMemory(Tag, KatTag[t], 16) != 16 || axis_aead_open(A, 7, Ad, 16, Buf, Buf, N, Tag))
                St = STATUS_INTERNAL_ERROR;
            for (ULONG i = 0; NT_SUCCESS(St) && i < N; i++)
                if (Buf[i] != (UCHAR)(i * 7))
                    St = STATUS_INTERNAL_ERROR;
        }
        axis_aead_wipe(A);
        AxisSimdEnd(&S);
    } else if (NT_SUCCESS(St))
        St = STATUS_UNSUCCESSFUL;
    if (Buf) ExFreePoolWithTag(Buf, AXIS_TAG);
    if (A) ExFreePoolWithTag(A, AXIS_TAG);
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
