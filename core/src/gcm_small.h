// Whole-packet AES-256-GCM for short packets, shared by the AArch64 and x86-64 drivers.
//
// The assembly kernels are built for bulk data: each call loads its tables, and a packet
// takes three or four calls (AAD, data, length block, E(J0)). For short packets that fixed
// cost is most of the time (M3 Pro: 29 ns at 0 bytes, 28 ns at 64). Here a packet is one
// pass: E(J0) and every counter block go through AES together, and GHASH multiplies each
// block by its own power of H and reduces once (aggregated reduction):
//   X = sum_i B_i * H^(m-i)  over the m blocks AAD | data | lengths, starting from X0 = 0.
// The power table H^1..H^GCM_SMALL_POWERS is precomputed per key.
//
// Field arithmetic follows Intel's "Carry-Less Multiplication and its Usage for Computing the
// GCM Mode" (Gueron, Kounavis), algorithm 5: operands byte-reflected, 256-bit product shifted
// left by one, then reduced modulo x^128 + x^7 + x^2 + x + 1. Shift and reduction are linear,
// so products are summed unreduced and reduced once.
//
// Constant time: no branch or index depends on key or data; loop bounds are lengths only.
//
// The including file defines, for one 128-bit vector type `vec`:
//   vec v_zero(void); vec v_xor(vec, vec); vec v_load(const uint8_t *); void v_store(uint8_t *, vec);
//   vec v_rev(vec)                      reverse the 16 bytes
//   void v_clmul(vec a, vec b, vec *lo, vec *hi)   lo:hi ^= a*b, carry-less, 256-bit
//   vec v_reduce(vec lo, vec hi)        shift left by one and reduce (algorithm 5, steps 2-4)
//   void v_aes(const vec rk[15], vec b[GCM_SMALL_LANES], int n)  encrypt the first n blocks in place, AES-256
// and may define GCM_SMALL_LANES, the blocks per AES group (default 4): enough independent
// chains to cover the AES latency on that core.
//   void v_keys(const void *aes_key, vec rk[15])   load the 15 round keys
//   vec v_ctr(vec base, uint32_t c)     base with its last 4 bytes set to c, big-endian
#pragma once

#ifndef GCM_SMALL_LANES
#define GCM_SMALL_LANES 4
#endif
#define GCM_SMALL_POWERS 16                           // H^1..H^16: AAD block + 14 data blocks + lengths
#define GCM_SMALL_MAX ((GCM_SMALL_POWERS - 2) * 16)  // longest message for this path (bytes)

static inline vec gf_mul(vec a, vec b) {
    vec lo = v_zero(), hi = v_zero();
    v_clmul(a, b, &lo, &hi);
    return v_reduce(lo, hi);
}

// h = E_K(0^128) as bytes; hp[i] = H^(i+1) in the reflected domain
static void gcm_small_init(vec hp[GCM_SMALL_POWERS], const uint8_t h[16]) {
    hp[0] = v_rev(v_load(h));
    for (int i = 1; i < GCM_SMALL_POWERS; i++) hp[i] = gf_mul(hp[i - 1], hp[0]);
}

static inline void ctr_bytes(uint8_t b[16], uint64_t counter, uint32_t c) {
    memset(b, 0, 4);
    memcpy(b + 4, &counter, 8); // little-endian host
    b[12] = (uint8_t)(c >> 24), b[13] = (uint8_t)(c >> 16), b[14] = (uint8_t)(c >> 8), b[15] = (uint8_t)c;
}

// adlen <= 16, len <= GCM_SMALL_MAX. in and out may be the same buffer.
static void gcm_small(const void *aes_key, const vec hp[GCM_SMALL_POWERS], uint64_t counter, const uint8_t *ad,
                      size_t adlen, uint8_t *out, const uint8_t *in, size_t len, int enc, uint8_t tag[16]) {
    vec rk[15];
    v_keys(aes_key, rk);
    size_t nb = (len + 15) / 16;              // data blocks, the last one possibly partial
    int m = (adlen ? 1 : 0) + (int)nb + 1;    // GHASH blocks: AAD, data, lengths
    vec lo = v_zero(), hi = v_zero(), ej0 = v_zero();
    int idx = 0;
    if (adlen == 16) v_clmul(v_rev(v_load(ad)), hp[m - 1 - idx++], &lo, &hi);
    else if (adlen) {
        uint8_t pad[16] = {0};
        memcpy(pad, ad, adlen);
        v_clmul(v_rev(v_load(pad)), hp[m - 1 - idx++], &lo, &hi);
    }
    uint8_t nb0[16];
    ctr_bytes(nb0, counter, 0);
    vec base = v_load(nb0);
    // keystream in groups of GCM_SMALL_LANES: E(J0) rides in the first group's slot 0
    for (size_t g = 0; g * GCM_SMALL_LANES < nb + 1; g++) {
        vec b[GCM_SMALL_LANES];
        int n = (int)(nb + 1 - g * GCM_SMALL_LANES < GCM_SMALL_LANES ? nb + 1 - g * GCM_SMALL_LANES : GCM_SMALL_LANES);
        for (int j = 0; j < GCM_SMALL_LANES; j++) b[j] = v_ctr(base, (uint32_t)(g * GCM_SMALL_LANES + j + 1));
        v_aes(rk, b, n);
        for (int j = 0; j < n; j++) {
            size_t blk = g * GCM_SMALL_LANES + j; // 0 = J0, then data block blk-1
            if (blk == 0) { ej0 = b[j]; continue; }
            size_t off = (blk - 1) * 16;
            vec c, o;
            if (len - off >= 16) {
                c = v_load(in + off), o = v_xor(c, b[j]);
                v_store(out + off, o);
            } else { // the partial last block, zero-padded for GHASH
                size_t take = len - off;
                uint8_t cb[16] = {0}, ob[16];
                memcpy(cb, in + off, take);
                c = v_load(cb);
                v_store(ob, v_xor(c, b[j]));
                memset(ob + take, 0, 16 - take);
                memcpy(out + off, ob, take);
                o = v_load(ob);
            }
            v_clmul(v_rev(enc ? o : c), hp[m - 1 - idx++], &lo, &hi);
        }
    }
    uint8_t lb[16];
    uint64_t abits = (uint64_t)adlen * 8, cbits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(abits >> (56 - 8 * i)), lb[8 + i] = (uint8_t)(cbits >> (56 - 8 * i));
    v_clmul(v_rev(v_load(lb)), hp[0], &lo, &hi);
    v_store(tag, v_xor(v_rev(v_reduce(lo, hi)), ej0));
}
