// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
#include "axis/auth.h"
#include <assert.h>
#include "axis/device.h"
#include <stdio.h>
#include <openssl/evp.h>
#include <time.h>

int main(void) {
    axis_identity peer;
    axis_device d;
    uint8_t priv[32], key[32] = {0};
    assert(!axis_randombytes(priv, sizeof priv) && !axis_identity_generate(&peer));
    assert(!axis_device_init(&d, priv, 2));
    assert(!axis_device_add_peer(&d, peer.pub, NULL, NULL));
    assert(!axis_device_add_peer(&d, peer.pub, key, NULL));
    assert(!axis_randombytes(key, sizeof key));
    assert(axis_device_add_peer(&d, peer.pub, key, NULL));
    assert(!axis_identity_generate(&peer));
    assert(!axis_device_add_peer(&d, peer.pub, key, NULL)); // no group-wide credential
    assert(!axis_randombytes(key, sizeof key));
    assert(axis_device_add_peer(&d, peer.pub, key, NULL));
    axis_device_free(&d);
    uint8_t pk[AXIS_DSA_PK], sk[AXIS_DSA_SK], sig[AXIS_DSA_SIG], msg[32] = {1};
    assert(!axis_dsa_keypair(pk, sk));
    assert(!axis_dsa_sign(sig, msg, sizeof msg, "", sk));
#if OPENSSL_VERSION_NUMBER >= 0x30500000L
    EVP_PKEY *p = EVP_PKEY_new_raw_public_key_ex(NULL, "ML-DSA-44", NULL, pk, sizeof pk);
    EVP_MD_CTX *m = EVP_MD_CTX_new();
    assert(m && p && EVP_DigestVerifyInit(m, NULL, NULL, NULL, p) == 1);
    assert(EVP_DigestVerify(m, sig, sizeof sig, msg, sizeof msg) == 1);
    EVP_MD_CTX_free(m);
    EVP_PKEY_free(p);
#endif
    assert(axis_dsa_verify(sig, msg, sizeof msg, "other", pk));
    clock_t start = clock();
    for (int i = 0; i < 100; i++) {
        msg[0] = i;
        assert(!axis_dsa_sign(sig, msg, sizeof msg, "test", sk));
        assert(!axis_dsa_verify(sig, msg, sizeof msg, "test", pk));
    }
    printf("ML-DSA-44 sign + verify: %.1f us per pair\n", 1e4*(clock()-start)/CLOCKS_PER_SEC);
    sig[0] ^= 1;
    assert(axis_dsa_verify(sig, msg, sizeof msg, "test", pk));
    axis_wipe(sk, sizeof sk);
}
