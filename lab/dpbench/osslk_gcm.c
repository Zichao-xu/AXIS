// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
#if defined(__aarch64__) && (defined(__APPLE__) || defined(OSSLK_ASM))
#include <string.h>
#include "osslk_gcm.h"

int aes_v8_set_encrypt_key(const unsigned char *userKey, const int bits, void *key);
void aes_v8_encrypt(const unsigned char *in, unsigned char *out, const void *key);
void gcm_init_v8(uint64_t Htable[32], const uint64_t H[2]);
void gcm_ghash_v8(uint8_t Xi[16], const uint64_t Htable[32], const uint8_t *inp, size_t len);
size_t aes_gcm_enc_256_kernel(const uint8_t *, uint64_t, uint8_t *, uint8_t *, unsigned char[16], const void *);
size_t aes_gcm_dec_256_kernel(const uint8_t *, uint64_t, uint8_t *, uint8_t *, unsigned char[16], const void *);
#if defined(__APPLE__)
size_t unroll8_eor3_aes_gcm_enc_256_kernel(const uint8_t *, uint64_t, uint8_t *, uint8_t *, unsigned char[16], const void *);
size_t unroll8_eor3_aes_gcm_dec_256_kernel(const uint8_t *, uint64_t, uint8_t *, uint8_t *, unsigned char[16], const void *);
#else // op build: only the 4-way kernels are vendored (Cortex-A73 has no EOR3)
#define unroll8_eor3_aes_gcm_enc_256_kernel aes_gcm_enc_256_kernel
#define unroll8_eor3_aes_gcm_dec_256_kernel aes_gcm_dec_256_kernel
#endif

void osslk_init(osslk_key *k, const uint8_t key[32], int unroll8) {
    memset(k, 0, sizeof *k);
    aes_v8_set_encrypt_key(key, 256, &k->aes);
    uint8_t z[16] = {0}, h[16];
    aes_v8_encrypt(z, h, &k->aes);
    uint64_t hu[2];
    memcpy(hu, h, 16);
    k->g.H[0] = __builtin_bswap64(hu[0]);
    k->g.H[1] = __builtin_bswap64(hu[1]);
    gcm_init_v8(k->g.Htable, k->g.H);
    k->unroll8 = unroll8;
}

static inline void ctrblk(uint8_t b[16], const uint8_t iv[12], uint32_t c) {
    memcpy(b, iv, 12);
    b[12] = (uint8_t)(c >> 24), b[13] = (uint8_t)(c >> 16), b[14] = (uint8_t)(c >> 8), b[15] = (uint8_t)c;
}

static void core(osslk_key *k, const uint8_t iv[12], const uint8_t aad[16], uint8_t *out, const uint8_t *in, size_t len,
                 int enc, uint8_t tag[16]) {
    memset(k->g.Xi, 0, 16);
    gcm_ghash_v8(k->g.Xi, k->g.Htable, aad, 16);
    size_t full = len & ~(size_t)15;
    uint8_t ivec[16];
    ctrblk(ivec, iv, 2);
    if (full) {
        if (enc) (k->unroll8 ? unroll8_eor3_aes_gcm_enc_256_kernel : aes_gcm_enc_256_kernel)(in, full * 8, out, k->g.Xi, ivec, &k->aes);
        else (k->unroll8 ? unroll8_eor3_aes_gcm_dec_256_kernel : aes_gcm_dec_256_kernel)(in, full * 8, out, k->g.Xi, ivec, &k->aes);
    }
    size_t r = len - full;
    if (r) {
        uint8_t cb[16], ek[16], pad[16] = {0};
        ctrblk(cb, iv, 2 + (uint32_t)(full / 16));
        aes_v8_encrypt(cb, ek, &k->aes);
        for (size_t i = 0; i < r; i++) {
            uint8_t o = in[full + i] ^ ek[i];
            pad[i] = enc ? o : in[full + i];
            out[full + i] = o;
        }
        gcm_ghash_v8(k->g.Xi, k->g.Htable, pad, 16);
    }
    uint8_t lb[16];
    uint64_t ab = 16 * 8, cbits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(ab >> (56 - 8 * i)), lb[8 + i] = (uint8_t)(cbits >> (56 - 8 * i));
    gcm_ghash_v8(k->g.Xi, k->g.Htable, lb, 16);
    uint8_t j0[16], ek0[16];
    ctrblk(j0, iv, 1);
    aes_v8_encrypt(j0, ek0, &k->aes);
    for (int i = 0; i < 16; i++) tag[i] = k->g.Xi[i] ^ ek0[i];
}

void osslk_seal(osslk_key *k, const uint8_t iv[12], const uint8_t aad[16], uint8_t *ct, const uint8_t *pt, size_t len, uint8_t tag[16]) {
    core(k, iv, aad, ct, pt, len, 1, tag);
}
int osslk_open(osslk_key *k, const uint8_t iv[12], const uint8_t aad[16], uint8_t *pt, const uint8_t *ct, size_t len, const uint8_t tag[16]) {
    uint8_t t[16], d = 0;
    core(k, iv, aad, pt, ct, len, 0, t);
    for (int i = 0; i < 16; i++) d |= t[i] ^ tag[i];
    if (d) { memset(pt, 0, len); return -1; }
    return 0;
}
#endif
