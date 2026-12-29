// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Single-thread AEAD seal throughput through the public axis_aead API, for the x86-64
// direct-call tiers vs OpenSSL EVP (build with -DAXIS_AEAD_EVP). One packet per call,
// 16-byte AD, as the data path uses it. Prints: impl size ns/packet Gb/s.
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "axis/aead.h"

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

int main(void) {
    static uint8_t buf[8192 + 16], key[32] = {1}, ad[16] = {2}, tag[16];
    axis_aead a;
    if (axis_aead_init(&a, key)) { puts("no AEAD"); return 1; }
    size_t sizes[] = {64, 1420, 8192};
    for (int s = 0; s < 3; s++) {
        size_t n = sizes[s];
        long iters = (long)(2e9 / (n + 200));
        for (long i = 0; i < iters / 10; i++) axis_aead_seal(&a, i, ad, 16, buf, buf, n, tag); // warm
        double t0 = now();
        for (long i = 0; i < iters; i++) axis_aead_seal(&a, i, ad, 16, buf, buf, n, tag);
        double dt = now() - t0;
        printf("%-40s %5zu %8.1f ns %7.2f Gb/s\n", axis_aead_impl(), n, dt / iters * 1e9, iters * n * 8 / dt / 1e9);
    }
    return 0;
}
