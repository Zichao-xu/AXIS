/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
#pragma once
// Direct calls into OpenSSL's AArch64 GCM assembly kernels (macOS only: they are present in
// Homebrew's static libcrypto.a; the router's libcrypto.so does not export them). E009.
#include <stddef.h>
#include <stdint.h>
typedef struct {
    struct { uint32_t rd_key[60]; int rounds; } aes; // OpenSSL AES_KEY layout
    struct { uint8_t Xi[16]; uint64_t H[2]; uint64_t Htable[32]; } g __attribute__((aligned(16)));
    int unroll8; // 1: unroll8_eor3 kernels (cores with SHA3/EOR3), 0: the 4-way kernels (what Cortex-A73 runs)
} osslk_key;
void osslk_init(osslk_key *k, const uint8_t key[32], int unroll8);
void osslk_seal(osslk_key *k, const uint8_t iv[12], const uint8_t aad[16], uint8_t *ct, const uint8_t *pt, size_t len, uint8_t tag[16]);
int osslk_open(osslk_key *k, const uint8_t iv[12], const uint8_t aad[16], uint8_t *pt, const uint8_t *ct, size_t len, const uint8_t tag[16]);
