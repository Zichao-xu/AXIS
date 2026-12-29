// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// AES-256-GCM on x86-64: our per-packet driver around vendored assembly (arch/x86_64,
// Apache-2.0). Four tiers for bulk data, chosen once from CPUID and the OS-enabled register state:
//   4  VAES + VPCLMULQDQ, AVX-512 (Ice Lake, Zen 4 and later)     BoringSSL aes-gcm-avx512
//   3  VAES + VPCLMULQDQ, AVX2 (Zen 3, Alder Lake and later; also   BoringSSL aes-gcm-avx2
//      AVX-512 parts where 512-bit registers downclock)
//   2  AES-NI + PCLMULQDQ + AVX + MOVBE (Haswell, Zen and later)   OpenSSL stitched aesni-gcm
//   1  AES-NI + PCLMULQDQ                                           OpenSSL AES-NI CTR + CLMUL GHASH
// Without AES-NI and PCLMULQDQ there is no AEAD: axis_aead_init fails (D001: no software path).
// AXIS_X86_TIER=1|2|3 lowers the tier, for tests; it never raises it.
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#include <string.h>
#if defined(_MSC_VER) // D010: the Windows driver (MSVC, kernel mode)
#include <intrin.h>
#define AXIS_HIDDEN
#define bswap32(x) _byteswap_ulong(x)
#define bswap64(x) _byteswap_uint64(x)
#else
#if !defined(__KERNEL__)
#include <stdlib.h>
#endif
#define AXIS_HIDDEN __attribute__((visibility("hidden")))
#define bswap32(x) __builtin_bswap32(x)
#define bswap64(x) __builtin_bswap64(x)
#endif

#include "axis/aead.h"

// read by OpenSSL's assembly (symbols prefixed axis_, see arch/x86_64/README.md):
// [0] CPUID.1:EDX, [1] CPUID.1:ECX, [2] CPUID.7.0:EBX, [3] CPUID.7.0:ECX
AXIS_HIDDEN unsigned int axis_OPENSSL_ia32cap_P[10];

int axis_aesni_set_encrypt_key(const unsigned char *user_key, int bits, void *key);
void axis_aesni_encrypt(const unsigned char *in, unsigned char *out, const void *key);
void axis_aesni_ctr32_encrypt_blocks(const unsigned char *in, unsigned char *out, size_t blocks, const void *key,
                                     const unsigned char ivec[16]);
void axis_gcm_init_clmul(uint64_t htable[32], const uint64_t h[2]);
void axis_gcm_ghash_clmul(uint8_t xi[16], const uint64_t htable[32], const uint8_t *in, size_t len);
void axis_gcm_init_avx(uint64_t htable[32], const uint64_t h[2]);
void axis_gcm_ghash_avx(uint8_t xi[16], const uint64_t htable[32], const uint8_t *in, size_t len);
size_t axis_aesni_gcm_encrypt(const uint8_t *in, uint8_t *out, size_t len, const void *key, uint8_t ivec[16], uint8_t *xi);
size_t axis_aesni_gcm_decrypt(const uint8_t *in, uint8_t *out, size_t len, const void *key, uint8_t ivec[16], uint8_t *xi);
#define BSSL(v)                                                                                                        \
    void axis_gcm_init_vpclmulqdq_##v(uint64_t htable[32], const uint64_t h[2]);                                       \
    void axis_gcm_ghash_vpclmulqdq_##v(uint8_t xi[16], const uint64_t htable[32], const uint8_t *in, size_t len);      \
    void axis_aes_gcm_enc_update_vaes_##v(const uint8_t *in, uint8_t *out, size_t len, const void *key,               \
                                          const uint8_t ivec[16], const uint64_t htable[32], uint8_t xi[16]);          \
    void axis_aes_gcm_dec_update_vaes_##v(const uint8_t *in, uint8_t *out, size_t len, const void *key,               \
                                          const uint8_t ivec[16], const uint64_t htable[32], uint8_t xi[16]);
BSSL(avx2)
BSSL(avx512)

#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("aes,pclmul,sse4.1"))), apply_to = function)
#elif defined(__GNUC__)
#pragma GCC target("aes,pclmul,sse4.1")
#endif

static inline __m128i v_load(const uint8_t *p) { return _mm_loadu_si128((const __m128i *)(const void *)p); }
static inline __m128i v_ctr(__m128i base, uint32_t c) { return _mm_insert_epi32(base, (int)bswap32(c), 3); }
static inline void ctr_bytes(uint8_t b[16], uint64_t counter, uint32_t c) {
    memset(b, 0, 4);
    memcpy(b + 4, &counter, 8); // little-endian host
    b[12] = (uint8_t)(c >> 24), b[13] = (uint8_t)(c >> 16), b[14] = (uint8_t)(c >> 8), b[15] = (uint8_t)c;
}

typedef struct { uint32_t rd_key[60]; int rounds; } aes_key; // OpenSSL AES_KEY layout

typedef struct {
    _Alignas(16) aes_key aes;
    // OpenSSL's tier 1-2 assembly addresses H and its powers at fixed offsets after Xi
    _Alignas(16) uint8_t xi[16];
    uint64_t h[2];
    uint64_t htable[32]; // tiers 1-2: OpenSSL layout; tiers 3-4: BoringSSL layout
} impl;

_Static_assert(sizeof(impl) <= sizeof(((axis_aead *)0)->opaque), "axis_aead too small");
#define IMPL(a) ((impl *)(void *)(a)->opaque)

static int g_tier; // 0 = no AEAD on this CPU
// Direct calls by tier, no function pointers: in a kernel with indirect-branch tracking (IBT) an
// indirect call into assembly without ENDBR64 faults (D009), and CFI prefers it in userspace too.
static inline void g_ghash(uint8_t *xi, const uint64_t *htable, const uint8_t *in, size_t len) {
    switch (g_tier) {
    case 4: axis_gcm_ghash_vpclmulqdq_avx512(xi, htable, in, len); break;
    case 3: axis_gcm_ghash_vpclmulqdq_avx2(xi, htable, in, len); break;
    case 2: axis_gcm_ghash_avx(xi, htable, in, len); break;
    default: axis_gcm_ghash_clmul(xi, htable, in, len);
    }
}
static inline void g_update(int enc, const uint8_t *in, uint8_t *out, size_t len, const void *key, const uint8_t ivec[16],
                            const uint64_t *htable, uint8_t *xi) { // tiers 3-4
    if (g_tier == 4) {
        if (enc) axis_aes_gcm_enc_update_vaes_avx512(in, out, len, key, ivec, htable, xi);
        else axis_aes_gcm_dec_update_vaes_avx512(in, out, len, key, ivec, htable, xi);
    } else if (enc) axis_aes_gcm_enc_update_vaes_avx2(in, out, len, key, ivec, htable, xi);
    else axis_aes_gcm_dec_update_vaes_avx2(in, out, len, key, ivec, htable, xi);
}

static void cpuid(unsigned leaf, unsigned sub, unsigned r[4]) {
#if defined(_MSC_VER)
    __cpuidex((int *)r, (int)leaf, (int)sub);
#else
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
#endif
}

#if defined(AXIS_NT_KERNEL) || defined(__KERNEL__) // the kernel drivers call it once at load (D009, D010)
void axis_aead_setup(void) {
#else
__attribute__((constructor)) static void detect(void) {
#endif
    unsigned r[4], max;
    cpuid(0, 0, r);
    max = r[0];
    int intel = r[1] == 0x756e6547 && r[3] == 0x49656e69 && r[2] == 0x6c65746e; // "GenuineIntel"
    cpuid(1, 0, r);
    unsigned eax1 = r[0], ecx1 = r[2], edx1 = r[3], ebx7 = 0, ecx7 = 0;
    if (max >= 7) cpuid(7, 0, r), ebx7 = r[1], ecx7 = r[2];
    // register state the OS saves (XCR0): AVX needs XMM|YMM, AVX-512 also opmask|ZMM
    uint64_t xcr0 = 0;
    if (ecx1 & (1u << 27)) { // OSXSAVE
#if defined(_MSC_VER)
        xcr0 = _xgetbv(0);
#else
        unsigned lo, hi;
        __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
        xcr0 = ((uint64_t)hi << 32) | lo;
#endif
    }
    if ((xcr0 & 0x6) != 0x6) ecx1 &= ~(1u << 28), ebx7 &= ~(1u << 5), ecx7 &= ~((1u << 9) | (1u << 10)); // no AVX state
    if ((xcr0 & 0xe6) != 0xe6) ebx7 &= ~0xdc230000u, ecx7 &= ~((1u << 1) | (1u << 6) | (1u << 11) | (1u << 12) | (1u << 14)); // no AVX-512 state
    axis_OPENSSL_ia32cap_P[0] = edx1, axis_OPENSSL_ia32cap_P[1] = ecx1, axis_OPENSSL_ia32cap_P[2] = ebx7, axis_OPENSSL_ia32cap_P[3] = ecx7;

    unsigned family = (eax1 >> 8) & 15, model = (eax1 >> 4) & 15;
    if (family == 6 || family == 15) model |= ((eax1 >> 16) & 15) << 4;
    // as BoringSSL: these Intel parts downclock badly on 512-bit registers (crypto/cpu_intel.cc)
    int avoid_zmm = intel && family == 6 &&
                    (model == 85 || model == 106 || model == 108 || model == 125 || model == 126 || model == 140 || model == 141);
    int aesni = (ecx1 >> 25) & 1, clmul = (ecx1 >> 1) & 1, avx = (ecx1 >> 28) & 1, movbe = (ecx1 >> 22) & 1;
    int avx2 = (ebx7 >> 5) & 1, bmi2 = (ebx7 >> 8) & 1, bw = (ebx7 >> 30) & 1, vl = (ebx7 >> 31) & 1;
    int vaes = (ecx7 >> 9) & 1 && (ecx7 >> 10) & 1;
    int tier = !(aesni && clmul)                     ? 0
             : vaes && bw && vl && bmi2 && !avoid_zmm ? 4
             : vaes && avx2                          ? 3
             : avx && movbe                          ? 2
                                                     : 1;
#if !defined(AXIS_NT_KERNEL) && !defined(__KERNEL__)
    const char *cap = getenv("AXIS_X86_TIER");
    if (cap && *cap >= '1' && *cap <= '3' && *cap - '0' < tier) tier = *cap - '0';
#endif
    g_tier = tier;
}

const char *axis_aead_impl(void) {
    return g_tier == 4 ? "x86-64 vaes-avx512 (boringssl asm)"
         : g_tier == 3 ? "x86-64 vaes-avx2 (boringssl asm)"
         : g_tier == 2 ? "x86-64 aesni-avx stitched (openssl asm)"
         : g_tier == 1 ? "x86-64 aesni-clmul (openssl asm)"
                       : "none (needs AES-NI and PCLMULQDQ)";
}

int axis_aead_init(axis_aead *a, const uint8_t key[AXIS_KEY_LEN]) {
    impl *k = IMPL(a);
    memset(a, 0, sizeof *a);
    if (!g_tier || axis_aesni_set_encrypt_key(key, 256, &k->aes) != 0) return -1;
    uint8_t z[16] = {0}, hb[16];
    uint64_t hu[2];
    axis_aesni_encrypt(z, hb, &k->aes);
    memcpy(hu, hb, 16);
    k->h[0] = bswap64(hu[0]);
    k->h[1] = bswap64(hu[1]);
    if (g_tier == 4) axis_gcm_init_vpclmulqdq_avx512(k->htable, k->h);
    else if (g_tier == 3) axis_gcm_init_vpclmulqdq_avx2(k->htable, k->h);
    else if (g_tier == 2) axis_gcm_init_avx(k->htable, k->h);
    else axis_gcm_init_clmul(k->htable, k->h);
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

// GHASH over whole blocks, the last one zero-padded
static void ghash(impl *k, const uint8_t *p, size_t n) {
    size_t full = n & ~(size_t)15;
    if (full) g_ghash(k->xi, k->htable, p, full);
    if (n - full) {
        uint8_t pad[16] = {0};
        memcpy(pad, p + full, n - full);
        g_ghash(k->xi, k->htable, pad, 16);
    }
}

static inline void ghash1(impl *k, const uint8_t b[16]) { g_ghash(k->xi, k->htable, b, 16); }

static inline __m128i aes1(const __m128i rk[15], __m128i x) {
    x = _mm_xor_si128(x, rk[0]);
    for (int r = 1; r < 14; r++) x = _mm_aesenc_si128(x, rk[r]);
    return _mm_aesenclast_si128(x, rk[14]);
}

static void core(impl *k, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                 size_t len, int enc, uint8_t tag[16]) {
    // bulk data goes to the kernels; the single blocks around it (AAD, partial tail, lengths,
    // E(J0)) are done here, so a packet makes one kernel call
    __m128i rk[15];
    for (int i = 0; i < 15; i++) rk[i] = v_load((const uint8_t *)&k->aes + 16 * i);
    uint8_t b0[16];
    ctr_bytes(b0, counter, 0);
    __m128i base = v_load(b0), ej0 = aes1(rk, v_ctr(base, 1)); // independent of the rest: overlaps with it
    memset(k->xi, 0, 16);
    if (adlen == 16) ghash1(k, ad);
    else if (adlen) ghash(k, ad, adlen);
    size_t full = len & ~(size_t)15, done = 0;
    if (full && g_tier >= 3) { // BoringSSL: any number of whole blocks, counter not written back
        uint8_t ivec[16];
        ctr_bytes(ivec, counter, 2);
        g_update(enc, in, out, full, &k->aes, ivec, k->htable, k->xi);
        done = full;
    } else if (full && g_tier == 2) { // OpenSSL stitched: whole 96-byte groups, >= 288 (enc) / 96 (dec) bytes
        uint8_t ivec[16];
        ctr_bytes(ivec, counter, 2);
        done = enc ? axis_aesni_gcm_encrypt(in, out, full, &k->aes, ivec, k->xi)
                   : axis_aesni_gcm_decrypt(in, out, full, &k->aes, ivec, k->xi);
    }
    if (full > done) { // remaining whole blocks: CTR, GHASH over the ciphertext
        uint8_t ivec[16];
        ctr_bytes(ivec, counter, 2 + (uint32_t)(done / 16));
        if (!enc) ghash(k, in + done, full - done); // before an in-place decrypt overwrites it
        axis_aesni_ctr32_encrypt_blocks(in + done, out + done, (full - done) / 16, &k->aes, ivec);
        if (enc) ghash(k, out + done, full - done);
    }
    size_t rem = len - full;
    if (rem) {
        uint8_t ek[16], pad[16] = {0};
        _mm_storeu_si128((__m128i *)(void *)ek, aes1(rk, v_ctr(base, 2 + (uint32_t)(full / 16))));
        for (size_t i = 0; i < rem; i++) {
            uint8_t c = in[full + i], o = c ^ ek[i];
            pad[i] = enc ? o : c;
            out[full + i] = o;
        }
        ghash1(k, pad);
    }
    uint8_t lb[16];
    uint64_t abits = (uint64_t)adlen * 8, cbits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(abits >> (56 - 8 * i)), lb[8 + i] = (uint8_t)(cbits >> (56 - 8 * i));
    ghash1(k, lb);
    _mm_storeu_si128((__m128i *)(void *)tag, _mm_xor_si128(v_load(k->xi), ej0));
}

void axis_aead_seal(axis_aead *a, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out,
                    const uint8_t *in, size_t len, uint8_t tag[AXIS_TAG_LEN]) {
    core(IMPL(a), counter, ad, adlen, out, in, len, 1, tag);
}

int axis_aead_open(axis_aead *a, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out,
                   const uint8_t *in, size_t len, const uint8_t tag[AXIS_TAG_LEN]) {
    uint8_t t[16], expect[16], d = 0;
    memcpy(expect, tag, 16); // tag may sit right after in[] and be overwritten by an overlapping out
    core(IMPL(a), counter, ad, adlen, out, in, len, 0, t);
    for (int i = 0; i < 16; i++) d |= (uint8_t)(t[i] ^ expect[i]);
    if (d) {
        volatile uint8_t *p = out;
        for (size_t i = 0; i < len; i++) p[i] = 0;
        return -1;
    }
    return 0;
}

#if defined(__clang__)
#pragma clang attribute pop
#endif
#endif
