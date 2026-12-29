/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
#pragma once
#include "axis/crypto.h"

// FIPS 204 ML-DSA-44, pure mode. Contexts are protocol constants.
enum { AXIS_DSA_PK = 1312, AXIS_DSA_SK = 2560, AXIS_DSA_SIG = 2420 };
int axis_dsa_keypair(uint8_t *pk, uint8_t *sk);
int axis_dsa_sign(uint8_t *sig, const void *msg, size_t len, const char *context, const uint8_t *sk);
int axis_dsa_verify(const uint8_t *sig, const void *msg, size_t len, const char *context, const uint8_t *pk);
