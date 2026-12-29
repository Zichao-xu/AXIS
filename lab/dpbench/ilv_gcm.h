/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
#pragma once
#if defined(__aarch64__)
#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8x16_t rk[15]; // AES-256 round keys
    uint8x16_t hp[8];  // H^1..H^8, byte-reflected
} ilv_gcm_key;

void ilv_gcm_init(ilv_gcm_key *k, const uint8_t key[32]);
void ilv_gcm_seal(const ilv_gcm_key *k, const uint8_t iv[12], const uint8_t *aad, size_t alen, uint8_t *ct,
                  const uint8_t *pt, size_t len, uint8_t tag[16]);
int ilv_gcm_open(const ilv_gcm_key *k, const uint8_t iv[12], const uint8_t *aad, size_t alen, uint8_t *pt,
                 const uint8_t *ct, size_t len, const uint8_t tag[16]);
#endif
