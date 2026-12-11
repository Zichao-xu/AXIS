// AES-256-GCM on x86-64: our per-packet driver around OpenSSL's assembly (arch/x86_64,
// Apache-2.0). Three tiers, chosen once from CPUID and the OS-enabled register state:
//   3  VAES + VPCLMULQDQ on AVX-512 (Ice Lake, Zen 4 and later): OpenSSL's AVX-512 GCM
//   2  AES-NI + PCLMULQDQ + AVX + MOVBE (Haswell, Zen and later): stitched AES/GHASH kernel
//   1  AES-NI + PCLMULQDQ: AES-NI CTR and carry-less-multiply GHASH
// Without AES-NI and PCLMULQDQ there is no AEAD: axis_aead_init fails (D001: no software path).
// AXIS_X86_TIER=1|2 lowers the tier, for tests; it never raises it.
#if defined(__x86_64__) && !defined(AXIS_AEAD_EVP)
#include <stdlib.h>
#include <string.h>

#include "axis/aead.h"

// read by the assembly (symbols prefixed axis_, see arch/x86_64/README.md): [0] CPUID.1:EDX, [1] CPUID.1:ECX, [2] CPUID.7.0:EBX, [3] CPUID.7.0:ECX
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
int axis_ossl_vaes_vpclmulqdq_capable(void);
void axis_ossl_aes_gcm_init_avx512(const void *ks, void *ctx);
void axis_ossl_aes_gcm_setiv_avx512(const void *ks, void *ctx, const unsigned char *iv, size_t ivlen);
void axis_ossl_aes_gcm_update_aad_avx512(void *ctx, const unsigned char *aad, size_t len);
void axis_ossl_aes_gcm_encrypt_avx512(const void *ks, void *ctx, unsigned int *pblocklen, const unsigned char *in, size_t len,
                                 unsigned char *out);
void axis_ossl_aes_gcm_decrypt_avx512(const void *ks, void *ctx, unsigned int *pblocklen, const unsigned char *in, size_t len,
                                 unsigned char *out);
void axis_ossl_aes_gcm_finalize_avx512(void *ctx, unsigned int pblocklen);
void axis_ossl_gcm_gmult_avx512(uint64_t xi[2], const void *ctx);

typedef struct { uint32_t rd_key[60]; int rounds; } aes_key; // OpenSSL AES_KEY layout

// the assembly addresses H and its powers at fixed offsets after Xi: Xi | H | Htable
typedef struct {
    _Alignas(16) uint8_t xi[16];
    uint64_t h[2];
    uint64_t htable[32];
} ghash_state;

// OpenSSL's GCM128_CONTEXT up to the end of Htable, as the AVX-512 code uses it
typedef struct {
    _Alignas(16) uint8_t yi[16], eki[16], ek0[16];
    uint64_t len[2]; // AAD bytes, message bytes
    uint8_t xi[16], h[16];
    uint8_t htable[256];
} gcm512_ctx;

typedef struct {
    _Alignas(16) aes_key aes;
    union {
        ghash_state g;  // tiers 1, 2
        gcm512_ctx g5;  // tier 3
    };
} impl;

_Static_assert(sizeof(impl) <= sizeof(((axis_aead *)0)->opaque), "axis_aead too small");
#define IMPL(a) ((impl *)(void *)(a)->opaque)

static int g_tier; // 0 = no AEAD on this CPU

static void cpuid(unsigned leaf, unsigned sub, unsigned r[4]) {
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

__attribute__((constructor)) static void detect(void) {
    unsigned r[4], max;
    cpuid(0, 0, r);
    max = r[0];
    cpuid(1, 0, r);
    unsigned ecx1 = r[2], edx1 = r[3], ebx7 = 0, ecx7 = 0;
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

    int aesni = (ecx1 >> 25) & 1, clmul = (ecx1 >> 1) & 1, avx = (ecx1 >> 28) & 1, movbe = (ecx1 >> 22) & 1;
    int tier = !(aesni && clmul) ? 0 : axis_ossl_vaes_vpclmulqdq_capable() ? 3 : (avx && movbe) ? 2 : 1;
    const char *cap = getenv("AXIS_X86_TIER");
    if (cap && *cap >= '1' && *cap <= '3' && *cap - '0' < tier) tier = *cap - '0';
    g_tier = tier;
}

const char *axis_aead_impl(void) {
    return g_tier == 3 ? "x86-64 vaes-avx512 (openssl asm)"
         : g_tier == 2 ? "x86-64 aesni-avx stitched (openssl asm)"
         : g_tier == 1 ? "x86-64 aesni-clmul (openssl asm)"
                       : "none (needs AES-NI and PCLMULQDQ)";
}

int axis_aead_init(axis_aead *a, const uint8_t key[AXIS_KEY_LEN]) {
    impl *k = IMPL(a);
    memset(a, 0, sizeof *a);
    if (!g_tier || axis_aesni_set_encrypt_key(key, 256, &k->aes) != 0) return -1;
    if (g_tier == 3) {
        axis_ossl_aes_gcm_init_avx512(&k->aes, &k->g5);
        return 0;
    }
    uint8_t z[16] = {0}, hb[16];
    uint64_t hu[2];
    axis_aesni_encrypt(z, hb, &k->aes);
    memcpy(hu, hb, 16);
    k->g.h[0] = __builtin_bswap64(hu[0]);
    k->g.h[1] = __builtin_bswap64(hu[1]);
    if (g_tier == 2) axis_gcm_init_avx(k->g.htable, k->g.h);
    else axis_gcm_init_clmul(k->g.htable, k->g.h);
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

static inline void nonce(uint8_t iv[12], uint64_t counter) {
    memset(iv, 0, 4);
    memcpy(iv + 4, &counter, 8); // little-endian host
}

static inline void ctr_block(uint8_t b[16], uint64_t counter, uint32_t c) {
    nonce(b, counter);
    b[12] = (uint8_t)(c >> 24), b[13] = (uint8_t)(c >> 16), b[14] = (uint8_t)(c >> 8), b[15] = (uint8_t)c;
}

// tiers 1 and 2: GHASH over whole blocks, the last one zero-padded
static void ghash(impl *k, const uint8_t *p, size_t n) {
    void (*gh)(uint8_t *, const uint64_t *, const uint8_t *, size_t) = g_tier == 2 ? axis_gcm_ghash_avx : axis_gcm_ghash_clmul;
    size_t full = n & ~(size_t)15;
    if (full) gh(k->g.xi, k->g.htable, p, full);
    if (n - full) {
        uint8_t pad[16] = {0};
        memcpy(pad, p + full, n - full);
        gh(k->g.xi, k->g.htable, pad, 16);
    }
}

static void core12(impl *k, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                   size_t len, int enc, uint8_t tag[16]) {
    memset(k->g.xi, 0, 16);
    if (adlen) ghash(k, ad, adlen);
    size_t full = len & ~(size_t)15, done = 0;
    if (full && g_tier == 2) { // stitched kernel: whole 96-byte groups, at least 288 (enc) / 96 (dec) bytes
        uint8_t ivec[16];
        ctr_block(ivec, counter, 2);
        done = enc ? axis_aesni_gcm_encrypt(in, out, full, &k->aes, ivec, k->g.xi)
                   : axis_aesni_gcm_decrypt(in, out, full, &k->aes, ivec, k->g.xi);
    }
    if (full > done) { // remaining whole blocks: CTR, GHASH over the ciphertext
        uint8_t ivec[16];
        ctr_block(ivec, counter, 2 + (uint32_t)(done / 16));
        if (!enc) ghash(k, in + done, full - done); // before an in-place decrypt overwrites it
        axis_aesni_ctr32_encrypt_blocks(in + done, out + done, (full - done) / 16, &k->aes, ivec);
        if (enc) ghash(k, out + done, full - done);
    }
    size_t rem = len - full;
    if (rem) {
        uint8_t cb[16], ek[16], pad[16] = {0};
        ctr_block(cb, counter, 2 + (uint32_t)(full / 16));
        axis_aesni_encrypt(cb, ek, &k->aes);
        for (size_t i = 0; i < rem; i++) {
            uint8_t c = in[full + i], o = c ^ ek[i];
            pad[i] = enc ? o : c;
            out[full + i] = o;
        }
        ghash(k, pad, 16);
    }
    uint8_t lb[16];
    uint64_t abits = (uint64_t)adlen * 8, cbits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(abits >> (56 - 8 * i)), lb[8 + i] = (uint8_t)(cbits >> (56 - 8 * i));
    ghash(k, lb, 16);
    uint8_t j0[16], ek0[16];
    ctr_block(j0, counter, 1);
    axis_aesni_encrypt(j0, ek0, &k->aes);
    for (int i = 0; i < 16; i++) tag[i] = k->g.xi[i] ^ ek0[i];
}

// tier 3: the AVX-512 code keeps its state in a GCM128_CONTEXT (as OpenSSL's provider drives it)
static void core3(impl *k, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                  size_t len, int enc, uint8_t tag[16]) {
    gcm512_ctx *c = &k->g5;
    memset(c->yi, 0, 48), memset(c->len, 0, 16), memset(c->xi, 0, 16);
    uint8_t iv[12];
    nonce(iv, counter);
    axis_ossl_aes_gcm_setiv_avx512(&k->aes, c, iv, 12);
    c->len[0] = adlen, c->len[1] = len;
    size_t full = adlen & ~(size_t)15;
    if (full) axis_ossl_aes_gcm_update_aad_avx512(c, ad, full);
    unsigned ares = (unsigned)(adlen - full);
    // the partial-block length: declared unsigned int *, but the assembly loads and stores it with
    // 64-bit moves (in OpenSSL it is GCM128_CONTEXT.mres followed by .ares). Give it both words.
    _Alignas(8) unsigned pb[2] = {0, 0};
    for (unsigned i = 0; i < ares; i++) c->xi[15 - i] ^= ad[full + i]; // the hash is stored reflected
    if (len) {
        if (ares) axis_ossl_gcm_gmult_avx512((uint64_t *)(void *)c->xi, c), ares = 0;
        if (enc) axis_ossl_aes_gcm_encrypt_avx512(&k->aes, c, pb, in, len, out);
        else axis_ossl_aes_gcm_decrypt_avx512(&k->aes, c, pb, in, len, out);
    }
    axis_ossl_aes_gcm_finalize_avx512(c, ares ? ares : pb[0]);
    memcpy(tag, c->xi, 16);
}

static void core(impl *k, uint64_t counter, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in,
                 size_t len, int enc, uint8_t tag[16]) {
    if (g_tier == 3) core3(k, counter, ad, adlen, out, in, len, enc, tag);
    else core12(k, counter, ad, adlen, out, in, len, enc, tag);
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
#endif
