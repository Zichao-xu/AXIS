// SPDX-License-Identifier: MIT
// Interim axis_aead backend on kernel-mode CNG (BCrypt AES-GCM), for D010 step 2: it lets the
// data path run while the core's own AES-GCM assembly is ported to Win64 (step 3). Same API
// and nonce layout as core/src/aead_*.c: 4 zero bytes || LE64 counter.
#include <ntddk.h>
#include <bcrypt.h>
#include "axis/aead.h"

static BCRYPT_ALG_HANDLE Alg;

typedef struct { BCRYPT_KEY_HANDLE Key; } impl;
#define IMPL(a) ((impl *)(void *)(a)->opaque)

NTSTATUS AxisAeadSetup(VOID)
{
    NTSTATUS St = BCryptOpenAlgorithmProvider(&Alg, BCRYPT_AES_ALGORITHM, NULL, BCRYPT_PROV_DISPATCH);
    if (!NT_SUCCESS(St))
        return St;
    St = BCryptSetProperty(Alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
    if (!NT_SUCCESS(St)) {
        BCryptCloseAlgorithmProvider(Alg, 0);
        Alg = NULL;
    }
    return St;
}

VOID AxisAeadExit(VOID)
{
    if (Alg)
        BCryptCloseAlgorithmProvider(Alg, 0);
    Alg = NULL;
}

const char *axis_aead_impl(void) { return "windows kernel cng (interim)"; }

int axis_aead_init(axis_aead *a, const uint8_t key[AXIS_KEY_LEN])
{
    RtlZeroMemory(a, sizeof(*a));
    return NT_SUCCESS(BCryptGenerateSymmetricKey(Alg, &IMPL(a)->Key, NULL, 0, (PUCHAR)key, AXIS_KEY_LEN, 0)) ? 0 : -1;
}

int axis_aead_copy(axis_aead *dst, const axis_aead *src)
{
    RtlZeroMemory(dst, sizeof(*dst));
    return NT_SUCCESS(BCryptDuplicateKey(IMPL(src)->Key, &IMPL(dst)->Key, NULL, 0, 0)) ? 0 : -1;
}

void axis_aead_wipe(axis_aead *a)
{
    if (IMPL(a)->Key)
        BCryptDestroyKey(IMPL(a)->Key);
    RtlSecureZeroMemory(a, sizeof(*a));
}

static void mode_info(BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *I, UCHAR Nonce[12], uint64_t Counter, const uint8_t *Ad,
                      size_t AdLen, uint8_t *Tag)
{
    RtlZeroMemory(Nonce, 4);
    RtlCopyMemory(Nonce + 4, &Counter, 8); // little-endian host
    BCRYPT_INIT_AUTH_MODE_INFO(*I);
    I->pbNonce = Nonce, I->cbNonce = 12;
    I->pbAuthData = (PUCHAR)Ad, I->cbAuthData = (ULONG)AdLen;
    I->pbTag = Tag, I->cbTag = AXIS_TAG_LEN;
}

void axis_aead_seal(axis_aead *a, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                    size_t len, uint8_t tag[AXIS_TAG_LEN])
{
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO I;
    UCHAR Nonce[12];
    ULONG Done;
    mode_info(&I, Nonce, counter, ad, adlen, tag);
    if (!NT_SUCCESS(BCryptEncrypt(IMPL(a)->Key, (PUCHAR)in, (ULONG)len, &I, NULL, 0, out, (ULONG)len, &Done, 0)))
        RtlZeroMemory(tag, AXIS_TAG_LEN); // the receiver rejects it
}

int axis_aead_open(axis_aead *a, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                   size_t len, const uint8_t tag[AXIS_TAG_LEN])
{
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO I;
    UCHAR Nonce[12], T[AXIS_TAG_LEN];
    ULONG Done;
    RtlCopyMemory(T, tag, AXIS_TAG_LEN);
    mode_info(&I, Nonce, counter, ad, adlen, T);
    if (!NT_SUCCESS(BCryptDecrypt(IMPL(a)->Key, (PUCHAR)in, (ULONG)len, &I, NULL, 0, out, (ULONG)len, &Done, 0))) {
        RtlSecureZeroMemory(out, len);
        return -1;
    }
    return 0;
}
