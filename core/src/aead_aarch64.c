// AES-256-GCM on AArch64: our per-packet driver around OpenSSL's GCM assembly kernels
// (arch/aarch64, Apache-2.0). Requires ARMv8 Crypto Extensions (AES + PMULL). Two kernels:
//   4-way  every ARMv8 core with the Crypto Extensions
//   8-way  cores with SHA3 (EOR3): Apple M and A series, Neoverse. Used from 256 bytes of
//          whole blocks: it processes 8 blocks per iteration and its setup costs about one
//          iteration, so it pays from two (M3 Pro: 128 B 37 vs 43 ns, 256 B equal, 1420 B +13%).
// AXIS_ARM_TIER=1 keeps the 4-way kernel, for tests.
#if defined(__aarch64__) && !defined(AXIS_AEAD_EVP)
#include <stdlib.h>
#include <string.h>
#include <arm_neon.h>
#if defined(__APPLE__)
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

__attribute__((constructor)) static void detect(void) {
    int sha3 = 0;
#if defined(__APPLE__)
    size_t n = sizeof sha3;
    if (sysctlbyname("hw.optional.arm.FEAT_SHA3", &sha3, &n, NULL, 0)) sha3 = 0;
#elif defined(__linux__)
    sha3 = (getauxval(AT_HWCAP) >> 17) & 1; // HWCAP_SHA3
#endif
    const char *cap = getenv("AXIS_ARM_TIER");
    g_eor3 = sha3 && !(cap && *cap == '1');
}

#if !defined(__ARM_FEATURE_AES)
#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("aes"))), apply_to = function)
#else
#pragma GCC target("+crypto")
#endif
#endif

// primitives for gcm_small.h
typedef uint8x16_t vec;
#define U32(x) vreinterpretq_u32_u8(x)
#define U8(x) vreinterpretq_u8_u32(x)
static inline vec v_zero(void) { return vdupq_n_u8(0); }
static inline vec v_xor(vec a, vec b) { return veorq_u8(a, b); }
static inline vec v_load(const uint8_t *p) { return vld1q_u8(p); }
static inline void v_store(uint8_t *p, vec v) { vst1q_u8(p, v); }
static inline vec v_rev(vec x) { x = vrev64q_u8(x); return vextq_u8(x, x, 8); }
static inline void v_clmul(vec a, vec b, vec *lo, vec *hi) {
    poly64x2_t A = vreinterpretq_p64_u8(a), B = vreinterpretq_p64_u8(b);
    vec t00 = vreinterpretq_u8_p128(vmull_p64(vgetq_lane_p64(A, 0), vgetq_lane_p64(B, 0)));
    vec t11 = vreinterpretq_u8_p128(vmull_high_p64(A, B));
    vec t01 = vreinterpretq_u8_p128(vmull_p64(vgetq_lane_p64(A, 0), vgetq_lane_p64(B, 1)));
    vec t10 = vreinterpretq_u8_p128(vmull_p64(vgetq_lane_p64(A, 1), vgetq_lane_p64(B, 0)));
    vec mid = veorq_u8(t01, t10), z = vdupq_n_u8(0);
    *lo = veorq_u8(*lo, veorq_u8(t00, vextq_u8(z, mid, 8)));  // mid << 64
    *hi = veorq_u8(*hi, veorq_u8(t11, vextq_u8(mid, z, 8)));  // mid >> 64
}
static inline vec v_reduce(vec lo, vec hi) {
    vec z = vdupq_n_u8(0);
    uint32x4_t t3 = U32(lo), t6 = U32(hi);
    uint32x4_t t7 = vshrq_n_u32(t3, 31), t8 = vshrq_n_u32(t6, 31);
    t3 = vshlq_n_u32(t3, 1), t6 = vshlq_n_u32(t6, 1);
    uint32x4_t t9 = U32(vextq_u8(U8(t7), z, 12));   // >> 96
    t8 = U32(vextq_u8(z, U8(t8), 12));              // << 32
    t7 = U32(vextq_u8(z, U8(t7), 12));              // << 32
    t3 = vorrq_u32(t3, t7), t6 = vorrq_u32(vorrq_u32(t6, t8), t9);
    t7 = veorq_u32(veorq_u32(vshlq_n_u32(t3, 31), vshlq_n_u32(t3, 30)), vshlq_n_u32(t3, 25));
    t8 = U32(vextq_u8(U8(t7), z, 4));               // >> 32
    t7 = U32(vextq_u8(z, U8(t7), 4));               // << 96
    t3 = veorq_u32(t3, t7);
    uint32x4_t t2 = veorq_u32(veorq_u32(vshrq_n_u32(t3, 1), vshrq_n_u32(t3, 2)), veorq_u32(vshrq_n_u32(t3, 7), t8));
    return U8(veorq_u32(t6, veorq_u32(t3, t2)));
}
static inline vec v_ctr(vec base, uint32_t c) { return U8(vsetq_lane_u32(__builtin_bswap32(c), U32(base), 3)); }
static inline void v_keys(const void *key, vec rk[15]) {
    for (int i = 0; i < 15; i++) rk[i] = vld1q_u8((const uint8_t *)key + 16 * i);
}
// one fully unrolled body per block count: the blocks stay in registers, and cores with few
// AES units (Cortex-A73) do no work for empty lanes
#define AES_R(x, k) x = vaesmcq_u8(vaeseq_u8(x, k))
#define AES_L(x) x = veorq_u8(vaeseq_u8(x, rk[13]), rk[14])
static inline void v_aes(const vec rk[15], vec b[4], int n) {
    vec x0 = b[0], x1 = b[1], x2 = b[2], x3 = b[3];
    switch (n) {
    case 1: for (int r = 0; r < 13; r++) AES_R(x0, rk[r]); AES_L(x0); break;
    case 2: for (int r = 0; r < 13; r++) { AES_R(x0, rk[r]); AES_R(x1, rk[r]); } AES_L(x0); AES_L(x1); break;
    case 3: for (int r = 0; r < 13; r++) { AES_R(x0, rk[r]); AES_R(x1, rk[r]); AES_R(x2, rk[r]); } AES_L(x0); AES_L(x1); AES_L(x2); break;
    default: for (int r = 0; r < 13; r++) { AES_R(x0, rk[r]); AES_R(x1, rk[r]); AES_R(x2, rk[r]); AES_R(x3, rk[r]); }
             AES_L(x0); AES_L(x1); AES_L(x2); AES_L(x3);
    }
    b[0] = x0, b[1] = x1, b[2] = x2, b[3] = x3;
}
#include "gcm_small.h"

// Longest message for the whole-packet path: J0 plus up to 7 data blocks fill exactly two
// 4-lane AES groups; one more block adds a third group and the kernels win (M3 Pro, ns,
// kernels vs whole-packet: 16 B 31 vs 21, 64 B 28 vs 27, 96 B 36 vs 31, 128 B 36 vs 36).
// Only on the wide cores that also have SHA3 (g_eor3): on the BPI-R4's Cortex-A73 the
// kernels' Karatsuba GHASH stays ahead (64 B 290 vs 310 ns), so it keeps them.
#ifndef AXIS_SMALL_MAX
#define AXIS_SMALL_MAX 112
#endif

typedef struct {
    struct { uint32_t rd_key[60]; int rounds; } aes; // OpenSSL AES_KEY layout
    // the kernels read H^i at fixed offsets after Xi: Xi | H | Htable
    _Alignas(16) uint8_t xi[16];
    uint64_t h[2];
    uint64_t htable[32];
    vec hp[GCM_SMALL_POWERS]; // H^1..H^16 for the whole-packet path (gcm_small.h)
} impl;

_Static_assert(sizeof(impl) <= sizeof(((axis_aead *)0)->opaque), "axis_aead too small");
#define IMPL(a) ((impl *)(void *)(a)->opaque)

const char *axis_aead_impl(void) {
    return g_eor3 ? "aarch64 whole-packet <= 112 B, 4-way/8-way eor3 (openssl asm)" : "aarch64 pmull 4-way (openssl asm)";
}

int axis_aead_init(axis_aead *a, const uint8_t key[AXIS_KEY_LEN]) {
    impl *k = IMPL(a);
    memset(a, 0, sizeof *a);
    if (aes_v8_set_encrypt_key(key, 256, &k->aes) != 0) return -1;
    uint8_t z[16] = {0}, hb[16];
    aes_v8_encrypt(z, hb, &k->aes);
    uint64_t hu[2];
    memcpy(hu, hb, 16);
    k->h[0] = __builtin_bswap64(hu[0]);
    k->h[1] = __builtin_bswap64(hu[1]);
    gcm_init_v8(k->htable, k->h);
    gcm_small_init(k->hp, hb);
    return 0;
}

int axis_aead_copy(axis_aead *dst, const axis_aead *src) {
    memcpy(dst, src, sizeof *dst);
    return 0;
}

void axis_aead_wipe(axis_aead *a) {
    volatile uint8_t *p = a->opaque;
    for (size_t i = 0; i < sizeof a->opaque; i++) p[i] = 0;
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
    if (g_eor3 && adlen <= 16 && len <= AXIS_SMALL_MAX) {
        gcm_small(&k->aes, k->hp, counter, ad, adlen, out, in, len, enc, tag);
        return;
    }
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
#if !defined(__ARM_FEATURE_AES) && defined(__clang__)
#pragma clang attribute pop
#endif
#endif
