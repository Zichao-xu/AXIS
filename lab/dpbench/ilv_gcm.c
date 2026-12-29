// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// ilv_gcm: AES-256-GCM for AArch64 (ARMv8 Crypto Extensions), direct-call, interleaved.
// Experimental (E009). Design goals, from E007:
//   - no per-packet dispatch: key schedule and H^1..H^8 precomputed once per key
//   - AES on 8 independent counter blocks at a time (fills the AESE/AESMC pipelines);
//     GCM's counter 1 (tag mask) rides in the first batch, so a packet of <= 112 bytes
//     needs exactly one AES batch
//   - GHASH aggregated over up to 8 blocks with one reduction (sum of X_i * H^(n-i+1))
// Correctness is checked byte-for-byte against OpenSSL by dpbench's self-check.

#if defined(__aarch64__)
#include <arm_neon.h>
#include <stdint.h>
#include <string.h>

#include "ilv_gcm.h"

#define TGT __attribute__((target("aes")))

static const uint8_t sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

static void expand256(const uint8_t key[32], uint8_t w[240]) {
    memcpy(w, key, 32);
    uint8_t rcon = 1;
    for (int i = 8; i < 60; i++) {
        uint8_t t[4];
        memcpy(t, w + 4 * (i - 1), 4);
        if (i % 8 == 0) {
            uint8_t u = t[0];
            t[0] = sbox[t[1]] ^ rcon, t[1] = sbox[t[2]], t[2] = sbox[t[3]], t[3] = sbox[u];
            rcon = (uint8_t)((rcon << 1) ^ ((rcon >> 7) * 0x1b));
        } else if (i % 8 == 4) {
            for (int j = 0; j < 4; j++) t[j] = sbox[t[j]];
        }
        for (int j = 0; j < 4; j++) w[4 * i + j] = w[4 * (i - 8) + j] ^ t[j];
    }
}

static inline uint8x16_t bswap128(uint8x16_t v) {
    v = vrev64q_u8(v);
    return vextq_u8(v, v, 8);
}

// ---------- GHASH in the byte-reflected domain (Intel gfmul, split into mul + reduce) ----------

typedef struct { uint8x16_t lo, mid, hi; } acc256;

#define PM(a, ai, b, bi) vreinterpretq_u8_p128(vmull_p64((poly64_t)vgetq_lane_u64((a), ai), (poly64_t)vgetq_lane_u64((b), bi)))

TGT static inline void mul_acc(acc256 *r, uint8x16_t a8, uint8x16_t b8) {
    uint64x2_t a = vreinterpretq_u64_u8(a8), b = vreinterpretq_u64_u8(b8);
    r->lo = veorq_u8(r->lo, PM(a, 0, b, 0));
    r->hi = veorq_u8(r->hi, PM(a, 1, b, 1));
    r->mid = veorq_u8(r->mid, veorq_u8(PM(a, 0, b, 1), PM(a, 1, b, 0)));
}

TGT static inline uint8x16_t reduce(acc256 r) {
    const uint8x16_t z = vdupq_n_u8(0);
    uint8x16_t t3 = veorq_u8(r.lo, vextq_u8(z, r.mid, 8));
    uint8x16_t t6 = veorq_u8(r.hi, vextq_u8(r.mid, z, 8));
    uint32x4_t u3 = vreinterpretq_u32_u8(t3), u6 = vreinterpretq_u32_u8(t6);
    uint8x16_t t7 = vreinterpretq_u8_u32(vshrq_n_u32(u3, 31));
    uint8x16_t t8 = vreinterpretq_u8_u32(vshrq_n_u32(u6, 31));
    u3 = vshlq_n_u32(u3, 1);
    u6 = vshlq_n_u32(u6, 1);
    uint8x16_t t9 = vextq_u8(t7, z, 12);
    t8 = vextq_u8(z, t8, 12);
    t7 = vextq_u8(z, t7, 12);
    t3 = vorrq_u8(vreinterpretq_u8_u32(u3), t7);
    t6 = vorrq_u8(vorrq_u8(vreinterpretq_u8_u32(u6), t8), t9);
    u3 = vreinterpretq_u32_u8(t3);
    t7 = veorq_u8(veorq_u8(vreinterpretq_u8_u32(vshlq_n_u32(u3, 31)), vreinterpretq_u8_u32(vshlq_n_u32(u3, 30))),
                  vreinterpretq_u8_u32(vshlq_n_u32(u3, 25)));
    t8 = vextq_u8(t7, z, 4);
    t7 = vextq_u8(z, t7, 4);
    t3 = veorq_u8(t3, t7);
    u3 = vreinterpretq_u32_u8(t3);
    uint8x16_t t2 = veorq_u8(veorq_u8(vreinterpretq_u8_u32(vshrq_n_u32(u3, 1)), vreinterpretq_u8_u32(vshrq_n_u32(u3, 2))),
                             vreinterpretq_u8_u32(vshrq_n_u32(u3, 7)));
    t2 = veorq_u8(t2, t8);
    t3 = veorq_u8(t3, t2);
    return veorq_u8(t6, t3);
}

TGT static inline uint8x16_t gfmul(uint8x16_t a, uint8x16_t b) {
    acc256 r = {vdupq_n_u8(0), vdupq_n_u8(0), vdupq_n_u8(0)};
    mul_acc(&r, a, b);
    return reduce(r);
}

// GHASH stream: blocks are queued (already byte-swapped) and folded 8 at a time.
typedef struct {
    uint8x16_t x;
    uint8x16_t q[8];
    int n;
} ghs;

TGT static inline void ghs_flush(const ilv_gcm_key *k, ghs *g) {
    if (!g->n) return;
    acc256 r = {vdupq_n_u8(0), vdupq_n_u8(0), vdupq_n_u8(0)};
    int n = g->n;
    mul_acc(&r, veorq_u8(g->x, g->q[0]), k->hp[n - 1]);
    for (int i = 1; i < n; i++) mul_acc(&r, g->q[i], k->hp[n - 1 - i]);
    g->x = reduce(r);
    g->n = 0;
}

TGT static inline void ghs_push(const ilv_gcm_key *k, ghs *g, uint8x16_t blk) {
    g->q[g->n++] = bswap128(blk);
    if (g->n == 8) ghs_flush(k, g);
}

// fold n full blocks directly (fast path when the queue is empty); n is a compile-time constant
TGT static inline void ghs_foldn(const ilv_gcm_key *k, ghs *g, const uint8x16_t *c, int n) {
    acc256 r = {vdupq_n_u8(0), vdupq_n_u8(0), vdupq_n_u8(0)};
    mul_acc(&r, veorq_u8(g->x, bswap128(c[0])), k->hp[n - 1]);
    for (int i = 1; i < n; i++) mul_acc(&r, bswap128(c[i]), k->hp[n - 1 - i]);
    g->x = reduce(r);
}

#ifndef ILV_BULK
#define ILV_BULK 8 /* blocks per bulk iteration: 8 or 4 */
#endif

static inline uint8x16_t load_partial(const uint8_t *p, size_t n) {
    uint8_t b[16] = {0};
    memcpy(b, p, n);
    return vld1q_u8(b);
}

// ---------- AES: 8 independent blocks per call ----------

TGT static inline void aesn(const ilv_gcm_key *k, uint8x16_t *b, int n) {
    for (int r = 0; r < 13; r++) {
        uint8x16_t rk = k->rk[r];
        for (int i = 0; i < n; i++) b[i] = vaesmcq_u8(vaeseq_u8(b[i], rk));
    }
    for (int i = 0; i < n; i++) b[i] = veorq_u8(vaeseq_u8(b[i], k->rk[13]), k->rk[14]);
}
#define aes8(k, b) aesn((k), (b), 8)

TGT static inline void ctrn(uint8x16_t *b, uint32x4_t base, uint32_t c, int n) {
    for (int i = 0; i < n; i++) b[i] = vreinterpretq_u8_u32(vsetq_lane_u32(__builtin_bswap32(c + i), base, 3));
}
#define ctr8(b, base, c) ctrn((b), (base), (c), 8)

TGT void ilv_gcm_init(ilv_gcm_key *k, const uint8_t key[32]) {
    uint8_t w[240];
    expand256(key, w);
    for (int i = 0; i < 15; i++) k->rk[i] = vld1q_u8(w + 16 * i);
    uint8x16_t b[8] = {0};
    aes8(k, b);
    uint8x16_t h = bswap128(b[0]);
    k->hp[0] = h;
    for (int i = 1; i < 8; i++) k->hp[i] = gfmul(k->hp[i - 1], h);
}

// shared core. enc=1: in=plaintext, GHASH over output; enc=0: in=ciphertext, GHASH over input.
TGT static inline uint8x16_t gcm_core(const ilv_gcm_key *k, const uint8_t iv[12], const uint8_t *aad, size_t alen,
                                      uint8_t *out, const uint8_t *in, size_t len, int enc) {
    uint8_t ivb[16];
    memcpy(ivb, iv, 12);
    memset(ivb + 12, 0, 4);
    uint32x4_t base = vreinterpretq_u32_u8(vld1q_u8(ivb));
    const uint64_t abits = (uint64_t)alen * 8, cbits = (uint64_t)len * 8;
    ghs g = {.x = vdupq_n_u8(0), .n = 0};

    while (alen >= 16) ghs_push(k, &g, vld1q_u8(aad)), aad += 16, alen -= 16;
    if (alen) ghs_push(k, &g, load_partial(aad, alen));

    // first AES batch: counter 1 = tag mask, counters 2..8 = first 7 data blocks
    uint8x16_t ks[8];
    ctr8(ks, base, 1);
    aes8(k, ks);
    const uint8x16_t tagmask = ks[0];
    int ki = 1;
    uint32_t next = 9;

    while (len >= 16) {
        if (ki == 8) {
            if (len >= 16 * ILV_BULK) { // bulk: ILV_BULK blocks per AES batch and per GHASH reduction
                // (a software-pipelined variant interleaving AES of batch j with GHASH of j-1 was
                // tried in E009 and was slower on Cortex-A73; see the experiment record)
                ghs_flush(k, &g);
                do {
                    uint8x16_t kb[ILV_BULK], c[ILV_BULK];
                    ctrn(kb, base, next, ILV_BULK);
                    next += ILV_BULK;
                    aesn(k, kb, ILV_BULK);
                    for (int i = 0; i < ILV_BULK; i++) {
                        uint8x16_t x = vld1q_u8(in + 16 * i), y = veorq_u8(x, kb[i]);
                        vst1q_u8(out + 16 * i, y);
                        c[i] = enc ? y : x;
                    }
                    ghs_foldn(k, &g, c, ILV_BULK);
                    in += 16 * ILV_BULK, out += 16 * ILV_BULK, len -= 16 * ILV_BULK;
                } while (len >= 16 * ILV_BULK);
                if (len < 16) break;
            }
            ctr8(ks, base, next);
            next += 8;
            aes8(k, ks);
            ki = 0;
        }
        uint8x16_t x = vld1q_u8(in), y = veorq_u8(x, ks[ki++]);
        vst1q_u8(out, y);
        ghs_push(k, &g, enc ? y : x);
        in += 16, out += 16, len -= 16;
    }
    if (len) {
        if (ki == 8) {
            ctr8(ks, base, next);
            aes8(k, ks);
            ki = 0;
        }
        uint8_t kb[16], cb[16] = {0};
        vst1q_u8(kb, ks[ki]);
        for (size_t i = 0; i < len; i++) {
            uint8_t o = in[i] ^ kb[i];
            cb[i] = enc ? o : in[i];
            out[i] = o;
        }
        ghs_push(k, &g, vld1q_u8(cb));
    }
    uint8_t lb[16];
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(abits >> (56 - 8 * i)), lb[8 + i] = (uint8_t)(cbits >> (56 - 8 * i));
    ghs_push(k, &g, vld1q_u8(lb));
    ghs_flush(k, &g);
    return veorq_u8(bswap128(g.x), tagmask);
}

TGT void ilv_gcm_seal(const ilv_gcm_key *k, const uint8_t iv[12], const uint8_t *aad, size_t alen, uint8_t *ct,
                      const uint8_t *pt, size_t len, uint8_t tag[16]) {
    vst1q_u8(tag, gcm_core(k, iv, aad, alen, ct, pt, len, 1));
}

// Decrypts in place-or-not, then verifies. On failure the output is wiped. (A production
// version must not release plaintext before verification; here we decrypt and GHASH in one
// pass for speed and zero the output on mismatch.)
TGT int ilv_gcm_open(const ilv_gcm_key *k, const uint8_t iv[12], const uint8_t *aad, size_t alen, uint8_t *pt,
                     const uint8_t *ct, size_t len, const uint8_t tag[16]) {
    uint8x16_t d = veorq_u8(gcm_core(k, iv, aad, alen, pt, ct, len, 0), vld1q_u8(tag));
    uint64x2_t d64 = vreinterpretq_u64_u8(d);
    if ((vgetq_lane_u64(d64, 0) | vgetq_lane_u64(d64, 1)) != 0) {
        memset(pt, 0, len);
        return -1;
    }
    return 0;
}
#endif

#if defined(__aarch64__) && defined(ILV_PARTS)
// micro-benchmarks of the two halves (E009 profiling)
TGT uint64_t ilv_part_aes(const ilv_gcm_key *k, size_t nb8) {
    uint32x4_t base = vdupq_n_u32(0);
    uint8x16_t acc = vdupq_n_u8(0);
    for (size_t j = 0; j < nb8; j++) {
        uint8x16_t b[8];
        ctrn(b, base, (uint32_t)(j * 8), 8);
        aesn(k, b, 8);
        for (int i = 0; i < 8; i++) acc = veorq_u8(acc, b[i]);
    }
    return vgetq_lane_u64(vreinterpretq_u64_u8(acc), 0);
}
TGT uint64_t ilv_part_ghash(const ilv_gcm_key *k, size_t nb8, int swap) {
    ghs g = {.x = vdupq_n_u8(0), .n = 0};
    uint8x16_t c[8];
    for (int i = 0; i < 8; i++) c[i] = vdupq_n_u8((uint8_t)i);
    for (size_t j = 0; j < nb8; j++) {
        if (swap) ghs_foldn(k, &g, c, 8);
        else {
            acc256 r = {vdupq_n_u8(0), vdupq_n_u8(0), vdupq_n_u8(0)};
            mul_acc(&r, veorq_u8(g.x, c[0]), k->hp[7]);
            for (int i = 1; i < 8; i++) mul_acc(&r, c[i], k->hp[7 - i]);
            g.x = reduce(r);
        }
        c[0] = veorq_u8(c[0], g.x);
    }
    return vgetq_lane_u64(vreinterpretq_u64_u8(g.x), 0);
}
#endif
