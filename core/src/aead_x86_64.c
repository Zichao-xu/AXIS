// AES-256-GCM on x86-64: our per-packet driver around vendored assembly (arch/x86_64,
// Apache-2.0). Four tiers for bulk data, chosen once from CPUID and the OS-enabled register state:
//   4  VAES + VPCLMULQDQ, AVX-512 (Ice Lake, Zen 4 and later)     BoringSSL aes-gcm-avx512
//   3  VAES + VPCLMULQDQ, AVX2 (Zen 3, Alder Lake and later; also   BoringSSL aes-gcm-avx2
//      AVX-512 parts where 512-bit registers downclock)
//   2  AES-NI + PCLMULQDQ + AVX + MOVBE (Haswell, Zen and later)   OpenSSL stitched aesni-gcm
//   1  AES-NI + PCLMULQDQ                                           OpenSSL AES-NI CTR + CLMUL GHASH
// Short packets on every tier take the whole-packet path (gcm_small.h) with AES-NI and
// PCLMULQDQ: the kernels' per-call setup costs more than the work.
// Without AES-NI and PCLMULQDQ there is no AEAD: axis_aead_init fails (D001: no software path).
// AXIS_X86_TIER=1|2|3 lowers the tier, for tests; it never raises it.
#if defined(__x86_64__) && !defined(AXIS_AEAD_EVP)
#include <immintrin.h>
#include <stdlib.h>
#include <string.h>

#include "axis/aead.h"

// read by OpenSSL's assembly (symbols prefixed axis_, see arch/x86_64/README.md):
// [0] CPUID.1:EDX, [1] CPUID.1:ECX, [2] CPUID.7.0:EBX, [3] CPUID.7.0:ECX
__attribute__((visibility("hidden"))) unsigned int axis_OPENSSL_ia32cap_P[10];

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
#else
#pragma GCC target("aes,pclmul,sse4.1")
#endif

// primitives for gcm_small.h
typedef __m128i vec;
static inline vec v_zero(void) { return _mm_setzero_si128(); }
static inline vec v_xor(vec a, vec b) { return _mm_xor_si128(a, b); }
static inline vec v_load(const uint8_t *p) { return _mm_loadu_si128((const __m128i *)(const void *)p); }
static inline void v_store(uint8_t *p, vec v) { _mm_storeu_si128((__m128i *)(void *)p, v); }
static inline vec v_rev(vec x) { return _mm_shuffle_epi8(x, _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)); }
static inline vec v_ctr(vec base, uint32_t c) { return _mm_insert_epi32(base, (int)__builtin_bswap32(c), 3); }
static inline void v_clmul(vec a, vec b, vec *lo, vec *hi) {
    vec t00 = _mm_clmulepi64_si128(a, b, 0x00), t11 = _mm_clmulepi64_si128(a, b, 0x11);
    vec mid = _mm_xor_si128(_mm_clmulepi64_si128(a, b, 0x10), _mm_clmulepi64_si128(a, b, 0x01));
    *lo = _mm_xor_si128(*lo, _mm_xor_si128(t00, _mm_slli_si128(mid, 8)));
    *hi = _mm_xor_si128(*hi, _mm_xor_si128(t11, _mm_srli_si128(mid, 8)));
}
static inline vec v_reduce(vec t3, vec t6) { // Gueron-Kounavis algorithm 5, steps 2-4
    vec t7 = _mm_srli_epi32(t3, 31), t8 = _mm_srli_epi32(t6, 31);
    t3 = _mm_slli_epi32(t3, 1), t6 = _mm_slli_epi32(t6, 1);
    vec t9 = _mm_srli_si128(t7, 12);
    t8 = _mm_slli_si128(t8, 4), t7 = _mm_slli_si128(t7, 4);
    t3 = _mm_or_si128(t3, t7), t6 = _mm_or_si128(_mm_or_si128(t6, t8), t9);
    t7 = _mm_xor_si128(_mm_xor_si128(_mm_slli_epi32(t3, 31), _mm_slli_epi32(t3, 30)), _mm_slli_epi32(t3, 25));
    t8 = _mm_srli_si128(t7, 4), t7 = _mm_slli_si128(t7, 12);
    t3 = _mm_xor_si128(t3, t7);
    vec t2 = _mm_xor_si128(_mm_xor_si128(_mm_srli_epi32(t3, 1), _mm_srli_epi32(t3, 2)),
                           _mm_xor_si128(_mm_srli_epi32(t3, 7), t8));
    return _mm_xor_si128(t6, _mm_xor_si128(t3, t2));
}
static inline void v_keys(const void *key, vec rk[15]) {
    for (int i = 0; i < 15; i++) rk[i] = v_load((const uint8_t *)key + 16 * i);
}
// AES-NI: latency about 4 cycles, two units (Zen 4), so 8 independent blocks per group keep
// it busy; a short group costs the same as a full one, so every group runs all 8 lanes
#define GCM_SMALL_LANES 8
static inline void v_aes(const vec rk[15], vec b[8], int n) {
    (void)n;
    vec x0 = _mm_xor_si128(b[0], rk[0]), x1 = _mm_xor_si128(b[1], rk[0]), x2 = _mm_xor_si128(b[2], rk[0]),
        x3 = _mm_xor_si128(b[3], rk[0]), x4 = _mm_xor_si128(b[4], rk[0]), x5 = _mm_xor_si128(b[5], rk[0]),
        x6 = _mm_xor_si128(b[6], rk[0]), x7 = _mm_xor_si128(b[7], rk[0]);
    for (int r = 1; r < 14; r++) {
        vec k = rk[r];
        x0 = _mm_aesenc_si128(x0, k), x1 = _mm_aesenc_si128(x1, k), x2 = _mm_aesenc_si128(x2, k), x3 = _mm_aesenc_si128(x3, k);
        x4 = _mm_aesenc_si128(x4, k), x5 = _mm_aesenc_si128(x5, k), x6 = _mm_aesenc_si128(x6, k), x7 = _mm_aesenc_si128(x7, k);
    }
    b[0] = _mm_aesenclast_si128(x0, rk[14]), b[1] = _mm_aesenclast_si128(x1, rk[14]);
    b[2] = _mm_aesenclast_si128(x2, rk[14]), b[3] = _mm_aesenclast_si128(x3, rk[14]);
    b[4] = _mm_aesenclast_si128(x4, rk[14]), b[5] = _mm_aesenclast_si128(x5, rk[14]);
    b[6] = _mm_aesenclast_si128(x6, rk[14]), b[7] = _mm_aesenclast_si128(x7, rk[14]);
}
#include "gcm_small.h"

// Longest message for the whole-packet path. Tiers 3-4: J0 and 7 data blocks fill one 8-lane
// AES group; the next block costs a second group and the VAES kernels win from 128 bytes.
// Tiers 1-2: their kernels are slower, and the path wins up to its limit (GCM_SMALL_MAX).
// Measurements: lab/x86aead/README.md.
static size_t g_small_max;

typedef struct { uint32_t rd_key[60]; int rounds; } aes_key; // OpenSSL AES_KEY layout

typedef struct {
    _Alignas(16) aes_key aes;
    // OpenSSL's tier 1-2 assembly addresses H and its powers at fixed offsets after Xi
    _Alignas(16) uint8_t xi[16];
    uint64_t h[2];
    uint64_t htable[32]; // tiers 1-2: OpenSSL layout; tiers 3-4: BoringSSL layout
    vec hp[GCM_SMALL_POWERS];
} impl;

_Static_assert(sizeof(impl) <= sizeof(((axis_aead *)0)->opaque), "axis_aead too small");
#define IMPL(a) ((impl *)(void *)(a)->opaque)

static int g_tier; // 0 = no AEAD on this CPU
typedef void ghash_fn(uint8_t *, const uint64_t *, const uint8_t *, size_t);
typedef void update_fn(const uint8_t *, uint8_t *, size_t, const void *, const uint8_t *, const uint64_t *, uint8_t *);
static ghash_fn *g_ghash;
static update_fn *g_enc, *g_dec; // tiers 3-4

static void cpuid(unsigned leaf, unsigned sub, unsigned r[4]) {
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

__attribute__((constructor)) static void detect(void) {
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
        unsigned lo, hi;
        __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
        xcr0 = ((uint64_t)hi << 32) | lo;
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
    const char *cap = getenv("AXIS_X86_TIER");
    if (cap && *cap >= '1' && *cap <= '3' && *cap - '0' < tier) tier = *cap - '0';
    g_tier = tier;
    g_ghash = tier == 4 ? axis_gcm_ghash_vpclmulqdq_avx512 : tier == 3 ? axis_gcm_ghash_vpclmulqdq_avx2
            : tier == 2 ? axis_gcm_ghash_avx : axis_gcm_ghash_clmul;
    g_enc = tier == 4 ? axis_aes_gcm_enc_update_vaes_avx512 : axis_aes_gcm_enc_update_vaes_avx2;
    g_dec = tier == 4 ? axis_aes_gcm_dec_update_vaes_avx512 : axis_aes_gcm_dec_update_vaes_avx2;
    g_small_max = tier >= 3 ? 112 : GCM_SMALL_MAX;
#ifdef AXIS_SMALL_MAX
    g_small_max = AXIS_SMALL_MAX; // measurements only
#endif
}

const char *axis_aead_impl(void) {
    return g_tier == 4 ? "x86-64 whole-packet <= 112 B, vaes-avx512 (boringssl asm)"
         : g_tier == 3 ? "x86-64 whole-packet <= 112 B, vaes-avx2 (boringssl asm)"
         : g_tier == 2 ? "x86-64 whole-packet <= 224 B, aesni-avx stitched (openssl asm)"
         : g_tier == 1 ? "x86-64 whole-packet <= 224 B, aesni-clmul (openssl asm)"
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
    k->h[0] = __builtin_bswap64(hu[0]);
    k->h[1] = __builtin_bswap64(hu[1]);
    if (g_tier == 4) axis_gcm_init_vpclmulqdq_avx512(k->htable, k->h);
    else if (g_tier == 3) axis_gcm_init_vpclmulqdq_avx2(k->htable, k->h);
    else if (g_tier == 2) axis_gcm_init_avx(k->htable, k->h);
    else axis_gcm_init_clmul(k->htable, k->h);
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

// one GHASH step for a single block, in the whole-packet path's field representation:
// Xi = (Xi ^ B) * H. Cheaper than a call into the bulk GHASH code for one block.
static inline void ghash1(impl *k, const uint8_t b[16]) {
    v_store(k->xi, v_rev(gf_mul(v_xor(v_rev(v_load(k->xi)), v_rev(v_load(b))), k->hp[0])));
}

static inline vec aes1(const vec rk[15], vec x) {
    x = _mm_xor_si128(x, rk[0]);
    for (int r = 1; r < 14; r++) x = _mm_aesenc_si128(x, rk[r]);
    return _mm_aesenclast_si128(x, rk[14]);
}

static void core(impl *k, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                 size_t len, int enc, uint8_t tag[16]) {
    if (adlen <= 16 && len <= g_small_max) {
        gcm_small(&k->aes, k->hp, counter, ad, adlen, out, in, len, enc, tag);
        return;
    }
    // bulk data goes to the kernels; the single blocks around it (AAD, partial tail, lengths,
    // E(J0)) are done here, so a packet makes one kernel call
    vec rk[15];
    v_keys(&k->aes, rk);
    uint8_t b0[16];
    ctr_bytes(b0, counter, 0);
    vec base = v_load(b0), ej0 = aes1(rk, v_ctr(base, 1)); // independent of the rest: overlaps with it
    memset(k->xi, 0, 16);
    if (adlen == 16) ghash1(k, ad);
    else if (adlen) ghash(k, ad, adlen);
    size_t full = len & ~(size_t)15, done = 0;
    if (full && g_tier >= 3) { // BoringSSL: any number of whole blocks, counter not written back
        uint8_t ivec[16];
        ctr_bytes(ivec, counter, 2);
        (enc ? g_enc : g_dec)(in, out, full, &k->aes, ivec, k->htable, k->xi);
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
        v_store(ek, aes1(rk, v_ctr(base, 2 + (uint32_t)(full / 16))));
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
    v_store(tag, v_xor(v_load(k->xi), ej0));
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
