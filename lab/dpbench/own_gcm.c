// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// own_gcm: minimal AES-256-GCM for AArch64 (ARMv8 Crypto Extensions: AESE/AESMC + PMULL).
// Experimental. Purpose: measure how much of the per-packet fixed cost seen through
// OpenSSL EVP is API/dispatch overhead versus the cipher itself. Deliberately simple:
// one block at a time (no interleaving), so bulk speed is NOT representative of a
// tuned implementation; per-packet fixed cost is. Verified against OpenSSL in dpbench.

#if defined(__aarch64__)
#include <arm_neon.h>
#include <stdint.h>
#include <string.h>

#include "own_gcm.h"

// ---- AES-256 key expansion (portable; done once per key) ----
static const uint8_t sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

static void expand256(const uint8_t key[32], uint8_t rk[15][16]) {
    uint8_t w[240];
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
    memcpy(rk, w, 240);
}

__attribute__((target("aes"))) static inline uint8x16_t aes_block(const own_gcm_key *k, uint8x16_t b) {
    for (int r = 0; r < 13; r++) b = vaesmcq_u8(vaeseq_u8(b, k->rk[r]));
    b = vaeseq_u8(b, k->rk[13]);
    return veorq_u8(b, k->rk[14]);
}

// ---- GHASH: classic Intel "gfmul" (byte-reflected domain), ported to NEON ----
static inline uint8x16_t bswap128(uint8x16_t v) {
    v = vrev64q_u8(v);
    return vextq_u8(v, v, 8);
}

#define clmul(a, b, ai, bi) vmull_p64((poly64_t)vgetq_lane_u64((a), (ai)), (poly64_t)vgetq_lane_u64((b), (bi)))

#define SRLI_SI128(x, n) vextq_u8((x), z, (n))
#define SLLI_SI128(x, n) vextq_u8(z, (x), 16 - (n))

__attribute__((target("aes"))) static uint8x16_t gfmul(uint8x16_t a8, uint8x16_t b8) {
    const uint8x16_t z = vdupq_n_u8(0);
    uint64x2_t a = vreinterpretq_u64_u8(a8), b = vreinterpretq_u64_u8(b8);
    uint8x16_t t3 = vreinterpretq_u8_p128(clmul(a, b, 0, 0));
    uint8x16_t t6 = vreinterpretq_u8_p128(clmul(a, b, 1, 1));
    uint8x16_t t4 = vreinterpretq_u8_p128(clmul(a, b, 0, 1));
    uint8x16_t t5 = vreinterpretq_u8_p128(clmul(a, b, 1, 0));
    t4 = veorq_u8(t4, t5);
    t5 = SLLI_SI128(t4, 8);
    t4 = SRLI_SI128(t4, 8);
    t3 = veorq_u8(t3, t5);
    t6 = veorq_u8(t6, t4);
    // shift the 256-bit product t6:t3 left by one bit
    uint32x4_t u3 = vreinterpretq_u32_u8(t3), u6 = vreinterpretq_u32_u8(t6);
    uint8x16_t t7 = vreinterpretq_u8_u32(vshrq_n_u32(u3, 31));
    uint8x16_t t8 = vreinterpretq_u8_u32(vshrq_n_u32(u6, 31));
    u3 = vshlq_n_u32(u3, 1);
    u6 = vshlq_n_u32(u6, 1);
    uint8x16_t t9 = SRLI_SI128(t7, 12);
    t8 = SLLI_SI128(t8, 4);
    t7 = SLLI_SI128(t7, 4);
    t3 = vorrq_u8(vreinterpretq_u8_u32(u3), t7);
    t6 = vorrq_u8(vorrq_u8(vreinterpretq_u8_u32(u6), t8), t9);
    // reduce modulo x^128 + x^127 + x^126 + x^121 + 1
    u3 = vreinterpretq_u32_u8(t3);
    t7 = veorq_u8(veorq_u8(vreinterpretq_u8_u32(vshlq_n_u32(u3, 31)), vreinterpretq_u8_u32(vshlq_n_u32(u3, 30))),
                  vreinterpretq_u8_u32(vshlq_n_u32(u3, 25)));
    t8 = SRLI_SI128(t7, 4);
    t7 = SLLI_SI128(t7, 12);
    t3 = veorq_u8(t3, t7);
    u3 = vreinterpretq_u32_u8(t3);
    uint8x16_t t2 = veorq_u8(veorq_u8(vreinterpretq_u8_u32(vshrq_n_u32(u3, 1)), vreinterpretq_u8_u32(vshrq_n_u32(u3, 2))),
                             vreinterpretq_u8_u32(vshrq_n_u32(u3, 7)));
    t2 = veorq_u8(t2, t8);
    t3 = veorq_u8(t3, t2);
    return veorq_u8(t6, t3);
}

__attribute__((target("aes"))) void own_gcm_init(own_gcm_key *k, const uint8_t key[32]) {
    uint8_t rk[15][16];
    expand256(key, rk);
    for (int i = 0; i < 15; i++) k->rk[i] = vld1q_u8(rk[i]);
    k->h = bswap128(aes_block(k, vdupq_n_u8(0)));
}

static inline uint8x16_t load_partial(const uint8_t *p, size_t n) {
    uint8_t b[16] = {0};
    memcpy(b, p, n);
    return vld1q_u8(b);
}

__attribute__((target("aes"))) static uint8x16_t ghash_update(const own_gcm_key *k, uint8x16_t x, const uint8_t *p, size_t n) {
    while (n >= 16) {
        x = gfmul(veorq_u8(x, bswap128(vld1q_u8(p))), k->h);
        p += 16, n -= 16;
    }
    if (n) x = gfmul(veorq_u8(x, bswap128(load_partial(p, n))), k->h);
    return x;
}

static inline uint8x16_t ctr_block(const uint8_t iv[12], uint32_t c) {
    uint8_t b[16];
    memcpy(b, iv, 12);
    b[12] = (uint8_t)(c >> 24), b[13] = (uint8_t)(c >> 16), b[14] = (uint8_t)(c >> 8), b[15] = (uint8_t)c;
    return vld1q_u8(b);
}

__attribute__((target("aes"))) static uint8x16_t finish(const own_gcm_key *k, uint8x16_t x, const uint8_t iv[12], size_t alen, size_t clen) {
    uint8_t lb[16];
    uint64_t ab = (uint64_t)alen * 8, cb = (uint64_t)clen * 8;
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(ab >> (56 - 8 * i)), lb[8 + i] = (uint8_t)(cb >> (56 - 8 * i));
    x = gfmul(veorq_u8(x, bswap128(vld1q_u8(lb))), k->h);
    return veorq_u8(bswap128(x), aes_block(k, ctr_block(iv, 1)));
}

__attribute__((target("aes"))) static void ctr_xor(const own_gcm_key *k, const uint8_t iv[12], uint8_t *out, const uint8_t *in, size_t n) {
    uint32_t c = 2;
    while (n >= 16) {
        vst1q_u8(out, veorq_u8(vld1q_u8(in), aes_block(k, ctr_block(iv, c++))));
        in += 16, out += 16, n -= 16;
    }
    if (n) {
        uint8_t ks[16];
        vst1q_u8(ks, aes_block(k, ctr_block(iv, c)));
        for (size_t i = 0; i < n; i++) out[i] = in[i] ^ ks[i];
    }
}

__attribute__((target("aes"))) void own_gcm_seal(const own_gcm_key *k, const uint8_t iv[12], const uint8_t *aad, size_t alen,
                                                 uint8_t *ct, const uint8_t *pt, size_t len, uint8_t tag[16]) {
    ctr_xor(k, iv, ct, pt, len);
    uint8x16_t x = ghash_update(k, vdupq_n_u8(0), aad, alen);
    x = ghash_update(k, x, ct, len);
    vst1q_u8(tag, finish(k, x, iv, alen, len));
}

__attribute__((target("aes"))) int own_gcm_open(const own_gcm_key *k, const uint8_t iv[12], const uint8_t *aad, size_t alen,
                                                uint8_t *pt, const uint8_t *ct, size_t len, const uint8_t tag[16]) {
    uint8x16_t x = ghash_update(k, vdupq_n_u8(0), aad, alen);
    x = ghash_update(k, x, ct, len);
    uint8x16_t d = veorq_u8(finish(k, x, iv, alen, len), vld1q_u8(tag));
    uint64x2_t d64 = vreinterpretq_u64_u8(d);
    if ((vgetq_lane_u64(d64, 0) | vgetq_lane_u64(d64, 1)) != 0) return -1; // constant-time compare
    ctr_xor(k, iv, pt, ct, len);
    return 0;
}
#endif
