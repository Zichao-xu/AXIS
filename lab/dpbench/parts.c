// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
#include <stdio.h>
#include <time.h>
#include "ilv_gcm.h"
uint64_t ilv_part_aes(const ilv_gcm_key *k, size_t nb8);
uint64_t ilv_part_ghash(const ilv_gcm_key *k, size_t nb8, int swap);
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
int main(void) {
    ilv_gcm_key k; uint8_t key[32] = {1};
    ilv_gcm_init(&k, key);
    size_t n = 2000000; volatile uint64_t sink;
    double t = now(); sink = ilv_part_aes(&k, n); t = now() - t;
    printf("AES-256 8-wide: %.2f ns/block\n", t * 1e9 / (n * 8));
    t = now(); sink = ilv_part_ghash(&k, n, 1); t = now() - t;
    printf("GHASH agg8 (with bswap): %.2f ns/block\n", t * 1e9 / (n * 8));
    t = now(); sink = ilv_part_ghash(&k, n, 0); t = now() - t;
    printf("GHASH agg8 (no bswap): %.2f ns/block\n", t * 1e9 / (n * 8));
    (void)sink; return 0;
}
