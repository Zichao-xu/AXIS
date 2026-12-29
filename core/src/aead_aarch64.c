// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// AES-256-GCM on AArch64: our per-packet driver around OpenSSL's GCM assembly kernels
// (arch/aarch64, Apache-2.0). Requires ARMv8 Crypto Extensions (AES + PMULL). Two kernels:
//   4-way  every ARMv8 core with the Crypto Extensions
//   8-way  cores with SHA3 (EOR3): Apple M and A series, Neoverse. Used from 256 bytes of
//          whole blocks: it processes 8 blocks per iteration and its setup costs about one
//          iteration, so it pays from two (M3 Pro: 128 B 37 vs 43 ns, 256 B equal, 1420 B +13%).
// AXIS_ARM_TIER=1 keeps the 4-way kernel, for tests.
#if defined(__aarch64__) || defined(_M_ARM64)
#if defined(__KERNEL__) // D009: compiled into the Linux module; the caller holds a SIMD section
#include <linux/string.h>
#include <asm/cpufeature.h>
#elif defined(AXIS_XNU) // the macOS kext (D012): Kernel.framework headers
#include <string.h>
#include <sys/sysctl.h>
#elif defined(AXIS_NT_KERNEL) // the Windows ARM64 driver (D012), built with MSVC
#include <ntddk.h>
#include <string.h>
#else
#include <stdlib.h>
#include <string.h>
#endif
#if defined(__KERNEL__) || defined(AXIS_XNU) || defined(AXIS_NT_KERNEL)
#elif defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <sys/auxv.h>
#endif

#include "axis/aead.h"

int aes_v8_set_encrypt_key(const unsigned char *user_key, const int bits, void *key);
void aes_v8_encrypt(const unsigned char *in, unsigned char *out, const void *key);
void gcm_init_v8(uint64_t htable[32], const uint64_t h[2]);
void gcm_ghash_v8(uint8_t xi[16], const uint64_t htable[32], const uint8_t *in, size_t len);
size_t aes_gcm_enc_256_kernel(const uint8_t *in, uint64_t bits, uint8_t *out, uint8_t *xi, unsigned char ivec[16], const void *key);
size_t aes_gcm_dec_256_kernel(const uint8_t *in, uint64_t bits, uint8_t *out, uint8_t *xi, unsigned char ivec[16], const void *key);
size_t unroll8_eor3_aes_gcm_enc_256_kernel(const uint8_t *in, uint64_t bits, uint8_t *out, uint8_t *xi, unsigned char ivec[16],
                                           const void *key);
size_t unroll8_eor3_aes_gcm_dec_256_kernel(const uint8_t *in, uint64_t bits, uint8_t *out, uint8_t *xi, unsigned char ivec[16],
                                           const void *key);

#define EOR3_MIN 256 // bytes of whole blocks from which the 8-way kernel is faster (see top)
static int g_eor3;

#if defined(__KERNEL__)
void axis_aead_setup(void) { g_eor3 = cpu_have_named_feature(SHA3); }
#elif defined(AXIS_XNU)
void axis_aead_setup(void) {
    int sha3 = 0;
    size_t n = sizeof sha3;
    if (sysctlbyname("hw.optional.arm.FEAT_SHA3", &sha3, &n, NULL, 0)) sha3 = 0;
    g_eor3 = sha3;
}
#elif defined(AXIS_NT_KERNEL)
void axis_aead_setup(void) {
#if defined(PF_ARM_SHA3_INSTRUCTIONS_AVAILABLE)
    g_eor3 = ExIsProcessorFeaturePresent(PF_ARM_SHA3_INSTRUCTIONS_AVAILABLE);
#endif
}
#else
__attribute__((constructor)) static void detect(void) {
    int sha3 = 0;
#if defined(_WIN32) && defined(PF_ARM_SHA3_INSTRUCTIONS_AVAILABLE)
    sha3 = IsProcessorFeaturePresent(PF_ARM_SHA3_INSTRUCTIONS_AVAILABLE);
#elif defined(__APPLE__)
    size_t n = sizeof sha3;
    if (sysctlbyname("hw.optional.arm.FEAT_SHA3", &sha3, &n, NULL, 0)) sha3 = 0;
#elif defined(__linux__)
    sha3 = (getauxval(AT_HWCAP) >> 17) & 1; // HWCAP_SHA3
#endif
    const char *cap = getenv("AXIS_ARM_TIER");
    g_eor3 = sha3 && !(cap && *cap == '1');
}
#endif

#if !defined(__ARM_FEATURE_AES) && !defined(__KERNEL__) && !defined(_MSC_VER)
#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("aes"))), apply_to = function)
#else
#pragma GCC target("+crypto")
#endif
#endif

typedef struct {
    struct { uint32_t rd_key[60]; int rounds; } aes; // OpenSSL AES_KEY layout
    // the kernels read H^i at fixed offsets after Xi: Xi | H | Htable
    _Alignas(16) uint8_t xi[16];
    uint64_t h[2];
    uint64_t htable[32];
} impl;

_Static_assert(sizeof(impl) <= sizeof(((axis_aead *)0)->opaque), "axis_aead too small");
#define IMPL(a) ((impl *)(void *)(a)->opaque)

const char *axis_aead_impl(void) {
    return g_eor3 ? "aarch64 pmull 4-way/8-way eor3 (openssl asm)" : "aarch64 pmull 4-way (openssl asm)";
}

int axis_aead_init(axis_aead *a, const uint8_t key[AXIS_KEY_LEN]) {
    impl *k = IMPL(a);
    memset(a, 0, sizeof *a);
    if (aes_v8_set_encrypt_key(key, 256, &k->aes) != 0) return -1;
    uint8_t z[16] = {0}, hb[16];
    aes_v8_encrypt(z, hb, &k->aes);
    uint64_t hu[2];
    memcpy(hu, hb, 16);
#if defined(_MSC_VER) && !defined(__clang__)
    k->h[0] = _byteswap_uint64(hu[0]);
    k->h[1] = _byteswap_uint64(hu[1]);
#else
    k->h[0] = __builtin_bswap64(hu[0]);
    k->h[1] = __builtin_bswap64(hu[1]);
#endif
    gcm_init_v8(k->htable, k->h);
    return 0;
}

int axis_aead_copy(axis_aead *dst, const axis_aead *src) {
    memcpy(dst, src, sizeof *dst);
    return 0;
}

void axis_aead_wipe(axis_aead *a) {
    volatile uint64_t *p = (volatile uint64_t *)(void *)a->opaque; // 16-byte aligned
    for (size_t i = 0; i < sizeof a->opaque / sizeof *p; i++) p[i] = 0;
}

static inline void ctr_block(uint8_t b[16], uint64_t counter, uint32_t c) {
    memset(b, 0, 4);
    memcpy(b + 4, &counter, 8); // little-endian host (AArch64 Linux/macOS)
    b[12] = (uint8_t)(c >> 24), b[13] = (uint8_t)(c >> 16), b[14] = (uint8_t)(c >> 8), b[15] = (uint8_t)c;
}

static void ghash_bytes(impl *k, const uint8_t *p, size_t n) {
    size_t full = n & ~(size_t)15;
    if (full) gcm_ghash_v8(k->xi, k->htable, p, full);
    if (n - full) {
        uint8_t pad[16] = {0};
        memcpy(pad, p + full, n - full);
        gcm_ghash_v8(k->xi, k->htable, pad, 16);
    }
}

static void core(impl *k, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                 size_t len, int enc, uint8_t tag[16]) {
    memset(k->xi, 0, 16);
    if (adlen) ghash_bytes(k, ad, adlen);
    size_t full = len & ~(size_t)15;
    if (full) {
        uint8_t ivec[16];
        ctr_block(ivec, counter, 2);
        if (g_eor3 && full >= EOR3_MIN) {
            if (enc) unroll8_eor3_aes_gcm_enc_256_kernel(in, (uint64_t)full * 8, out, k->xi, ivec, &k->aes);
            else unroll8_eor3_aes_gcm_dec_256_kernel(in, (uint64_t)full * 8, out, k->xi, ivec, &k->aes);
        } else if (enc) aes_gcm_enc_256_kernel(in, (uint64_t)full * 8, out, k->xi, ivec, &k->aes);
        else aes_gcm_dec_256_kernel(in, (uint64_t)full * 8, out, k->xi, ivec, &k->aes);
    }
    size_t rem = len - full;
    if (rem) {
        uint8_t cb[16], ek[16], pad[16] = {0};
        ctr_block(cb, counter, 2 + (uint32_t)(full / 16));
        aes_v8_encrypt(cb, ek, &k->aes);
        for (size_t i = 0; i < rem; i++) {
            uint8_t c = in[full + i];
            uint8_t o = c ^ ek[i];
            pad[i] = enc ? o : c;
            out[full + i] = o;
        }
        gcm_ghash_v8(k->xi, k->htable, pad, 16);
    }
    uint8_t lb[16];
    uint64_t abits = (uint64_t)adlen * 8, cbits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(abits >> (56 - 8 * i)), lb[8 + i] = (uint8_t)(cbits >> (56 - 8 * i));
    gcm_ghash_v8(k->xi, k->htable, lb, 16);
    uint8_t j0[16], ek0[16];
    ctr_block(j0, counter, 1);
    aes_v8_encrypt(j0, ek0, &k->aes);
    for (int i = 0; i < 16; i++) tag[i] = k->xi[i] ^ ek0[i];
}

void axis_aead_seal(axis_aead *a, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out,
                    const uint8_t *in, size_t len, uint8_t tag[AXIS_TAG_LEN]) {
    core(IMPL(a), counter, ad, adlen, out, in, len, 1, tag);
}

int axis_aead_open(axis_aead *a, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out,
                   const uint8_t *in, size_t len, const uint8_t tag[AXIS_TAG_LEN]) {
    uint8_t t[16], expect[16], d = 0;
    memcpy(expect, tag, 16); // tag may sit right after in[] and be overwritten if out overlaps differently
    core(IMPL(a), counter, ad, adlen, out, in, len, 0, t);
    for (int i = 0; i < 16; i++) d |= (uint8_t)(t[i] ^ expect[i]);
    if (d) {
        volatile uint8_t *p = out;
        for (size_t i = 0; i < len; i++) p[i] = 0;
        return -1;
    }
    return 0;
}
#if !defined(__ARM_FEATURE_AES) && !defined(__KERNEL__) && defined(__clang__)
#pragma clang attribute pop
#endif
#endif
