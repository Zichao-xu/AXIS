// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
#include "axis/auth.h"
#include <string.h>

#define MLD_CONFIG_PARAMETER_SET 44
#define randombytes axis_randombytes
#include "../../third_party/mldsa-native/mldsa/mldsa_native.h"
_Static_assert(MLDSA_PUBLICKEYBYTES(44) == AXIS_DSA_PK && MLDSA_SECRETKEYBYTES(44) == AXIS_DSA_SK &&
               MLDSA_BYTES(44) == AXIS_DSA_SIG, "ML-DSA parameter mismatch");

int axis_dsa_keypair(uint8_t *pk, uint8_t *sk) {
    return PQCP_MLDSA_NATIVE_MLDSA44_keypair(pk, sk);
}
int axis_dsa_sign(uint8_t *sig, const void *msg, size_t n, const char *ctx, const uint8_t *sk) {
    return PQCP_MLDSA_NATIVE_MLDSA44_signature(sig, msg, n, (const uint8_t *)ctx, strlen(ctx), sk);
}
int axis_dsa_verify(const uint8_t *sig, const void *msg, size_t n, const char *ctx, const uint8_t *pk) {
    return PQCP_MLDSA_NATIVE_MLDSA44_verify(sig, msg, n, (const uint8_t *)ctx, strlen(ctx), pk);
}
#include "../../third_party/mldsa-native/mldsa/mldsa_native.c"
