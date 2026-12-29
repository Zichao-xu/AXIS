// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Handshake E047 tests: OpenSSL interop for every primitive (with
// -DAXIS_TEST_OPENSSL), handshake round trip, failure cases, and timing.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "axis/dataplane.h"
#include "axis/handshake.h"

#ifdef AXIS_TEST_OPENSSL
#include <openssl/evp.h>
#include <openssl/hmac.h>
#endif

static int fails;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } \
    } while (0)

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec * 1e-6;
}

#ifdef AXIS_TEST_OPENSSL
static void test_openssl(void) {
    // ML-KEM-768 both directions, 50 rounds each (OpenSSL >= 3.5 only)
#if OPENSSL_VERSION_NUMBER >= 0x30500000L
    for (int i = 0; i < 50; i++) {
        // OpenSSL key, our encaps, OpenSSL decaps
        EVP_PKEY *k = EVP_PKEY_Q_keygen(NULL, NULL, "ML-KEM-768");
        uint8_t pk[AXIS_MLKEM_PK_LEN], ct[AXIS_MLKEM_CT_LEN], ss1[32], ss2[32];
        size_t pl = sizeof pk, cl = sizeof ct, sl = 32;
        CHECK(k && EVP_PKEY_get_raw_public_key(k, pk, &pl) == 1 && pl == sizeof pk);
        CHECK(axis_mlkem_encaps(ct, ss1, pk) == 0);
        EVP_PKEY_CTX *c = EVP_PKEY_CTX_new_from_pkey(NULL, k, NULL);
        CHECK(EVP_PKEY_decapsulate_init(c, NULL) == 1 && EVP_PKEY_decapsulate(c, ss2, &sl, ct, sizeof ct) == 1);
        CHECK(!memcmp(ss1, ss2, 32));
        EVP_PKEY_CTX_free(c), EVP_PKEY_free(k);
        // our key, OpenSSL encaps, our decaps
        uint8_t sk[AXIS_MLKEM_SK_LEN];
        CHECK(axis_mlkem_keypair(pk, sk) == 0);
        k = EVP_PKEY_new_raw_public_key_ex(NULL, "ML-KEM-768", NULL, pk, sizeof pk);
        c = EVP_PKEY_CTX_new_from_pkey(NULL, k, NULL);
        sl = 32;
        CHECK(k && c && EVP_PKEY_encapsulate_init(c, NULL) == 1 && EVP_PKEY_encapsulate(c, ct, &cl, ss1, &sl) == 1);
        CHECK(axis_mlkem_decaps(ss2, ct, sk) == 0 && !memcmp(ss1, ss2, 32));
        EVP_PKEY_CTX_free(c), EVP_PKEY_free(k);
    }
#else
    printf("  ML-KEM-768 vs OpenSSL: skipped (OpenSSL < 3.5 has no ML-KEM)\n");
#endif
    // SHA3-256 and HMAC-SHA3-256
    static uint8_t m[1500];
    axis_randombytes(m, sizeof m);
    for (size_t len = 0; len <= 1500; len += 1 + len / 3) {
        uint8_t a[32], b[32], key[200];
        unsigned bl = 32;
        axis_hash(a, m, len / 2, m + len / 2, len - len / 2);
        EVP_Digest(m, len, b, &bl, EVP_sha3_256(), NULL);
        CHECK(!memcmp(a, b, 32));
        size_t kl = len % 200;
        axis_randombytes(key, sizeof key);
        axis_hmac(a, key, kl, m, len / 3, m + len / 3, len - len / 3);
        HMAC(EVP_sha3_256(), key, (int)kl, m, len, b, &bl);
        CHECK(!memcmp(a, b, 32));
    }
}
#endif

static axis_identity I, R;
static axis_peer iR, rI; // I's config for R, R's config for I
static axis_biscuits B;

static void pair(const uint8_t *psk_i, const uint8_t *psk_r) {
    axis_identity_generate(&I), axis_identity_generate(&R);
    CHECK(axis_peer_init(&iR, &I, R.pub, psk_i) == 0 && axis_peer_init(&rI, &R, I.pub, psk_r) == 0);
    memset(&B, 0, sizeof B);
    axis_biscuits_rotate(&B, 1);
}

static void remac(uint8_t *m, size_t mac1) { // recompute mac1 (keyed by R's public key) after a tamper
    uint8_t k[32], t[32];
    axis_hash(k, "mac1----", 8, R.pub, 32);
    axis_hmac(t, k, 32, m, mac1, NULL, 0);
    memcpy(m + mac1, t, 16);
}

// full three-message run; flip one bit at byte `pos` of message `which` (0 = none).
// Returns 0 when both sides finish with matching keys, else the first failing code.
static int run3(int which, size_t pos, axis_session_keys *ki, axis_session_keys *kr) {
    uint8_t m1[AXIS_HS1_LEN], m2[AXIS_HS2_LEN], m3[AXIS_HS3_LEN];
    int rc;
    if ((rc = axis_hs1_create(&iR, 0x11111111, m1))) return rc;
    if (which == 1) m1[pos] ^= 1, remac(m1, AXIS_HS1_MAC1);
    if ((rc = axis_hs2_create(&R, &B, 0, 0x22222222, m1, sizeof m1, m2))) return rc;
    if (which == 2) m2[pos] ^= 1, remac(m2, AXIS_HS2_MAC1);
    if ((rc = axis_hs2_consume(&I, &iR, m2, sizeof m2, m3, ki))) return rc;
    if (which == 3) m3[pos] ^= 1, remac(m3, AXIS_HS3_MAC1);
    axis_hs3 r;
    if ((rc = axis_hs3_open(&R, &B, m3, sizeof m3, &r))) return rc;
    if ((rc = axis_hs3_finish(&rI, &r, kr))) return rc;
    return memcmp(ki->tx, kr->rx, 32) || memcmp(ki->rx, kr->tx, 32) ? AXIS_HS_EAUTH : 0;
}

static void test_handshake(void) {
    CHECK(AXIS_HS1_LEN <= 1232 && AXIS_HS2_LEN <= 1232 && AXIS_HS3_LEN <= 1232 && AXIS_HS2_LEN <= AXIS_HS1_LEN);
    uint8_t psk[32];
    axis_randombytes(psk, 32);
    axis_session_keys ki, kr;
    axis_identity_generate(&I), axis_identity_generate(&R);
    CHECK(axis_peer_init(&iR, &I, R.pub, NULL) != 0);
    CHECK(axis_peer_init(&iR, &I, R.pub, (uint8_t[32]){0}) != 0);
    CHECK(axis_peer_init(&iR, &I, I.pub, psk) != 0);
    {
        pair(psk, psk);
        rI.pub[0] ^= 1;
        CHECK(run3(0, 0, &ki, &kr) == AXIS_HS_EAUTH);
        rI.pub[0] ^= 1;
        CHECK(run3(0, 0, &ki, &kr) == 0);
        CHECK(ki.local_index == 0x11111111 && ki.remote_index == 0x22222222 && kr.local_index == 0x22222222 && kr.remote_index == 0x11111111);
        CHECK(memcmp(ki.tx, ki.rx, 32));
        axis_keypair a, b; // the keys drive the data plane
        axis_keypair_init(&a, ki.tx, ki.rx, ki.local_index, ki.remote_index, 0);
        axis_keypair_init(&b, kr.tx, kr.rx, kr.local_index, kr.remote_index, 0);
        uint8_t pkt[128] = {0}, st;
        memcpy(pkt + AXIS_HDR_LEN, "hello", 5);
        axis_buf bf = {pkt, 5, sizeof pkt};
        CHECK(axis_seal_batch(&a, &bf, 1) == 1 && axis_open_batch(&b, &bf, 1, &st) == 1 && !memcmp(pkt + AXIS_HDR_LEN, "hello", 5));
        axis_keypair_wipe(&a), axis_keypair_wipe(&b);
    }
    // PSK mismatch fails at the responder's auth check
    uint8_t psk2[32];
    axis_randombytes(psk2, 32);
    pair(psk, psk2);
    CHECK(run3(0, 0, &ki, &kr) == AXIS_HS_EAUTH);
    // a hello for someone else fails mac1 before any work
    pair(psk, psk);
    static axis_identity X;
    axis_identity_generate(&X);
    uint8_t m1[AXIS_HS1_LEN], m2[AXIS_HS2_LEN];
    axis_hs1_create(&iR, 1, m1);
    m1[1] = 2;
    CHECK(axis_msg_type(m1, sizeof m1) == -1);
    m1[1] = AXIS_HS_VERSION;
    CHECK(axis_hs2_create(&X, &B, 0, 2, m1, sizeof m1, m2) == AXIS_HS_EMAC1);
    // Cover every byte before the two outer MACs, including reserved bytes.
    const size_t bound[] = {AXIS_HS1_MAC1, AXIS_HS2_MAC1, AXIS_HS3_MAC1};
    for (int m = 1; m <= 3; m++)
        for (size_t i = 0; i < bound[m - 1]; i++) {
            pair(psk, psk);
            CHECK(run3(m, i, &ki, &kr) != 0);
        }
    // biscuits survive one key rotation, not two
    pair(psk, psk);
    uint8_t m3[AXIS_HS3_LEN];
    axis_hs3 r;
    axis_hs1_create(&iR, 1, m1), axis_hs2_create(&R, &B, 0, 2, m1, sizeof m1, m2), axis_hs2_consume(&I, &iR, m2, sizeof m2, m3, &ki);
    axis_biscuits_rotate(&B, 1 + AXIS_BISCUIT_KEY_LIFE_NS);
    CHECK(axis_hs3_open(&R, &B, m3, sizeof m3, &r) == 0);
    axis_biscuits_rotate(&B, 1 + 2 * AXIS_BISCUIT_KEY_LIFE_NS);
    CHECK(axis_hs3_open(&R, &B, m3, sizeof m3, &r) == AXIS_HS_EAUTH);
}

static void bench(void) {
    uint8_t psk[32];
    axis_randombytes(psk, sizeof psk);
    pair(psk, psk);
    double ti = 0, tr = 0;
    int N = 50;
    for (int i = 0; i < N; i++) {
        uint8_t m1[AXIS_HS1_LEN], m2[AXIS_HS2_LEN], m3[AXIS_HS3_LEN];
        axis_session_keys ki, kr;
        axis_hs3 r;
        double t0 = now_ms();
        axis_hs1_create(&iR, 1, m1);
        double t1 = now_ms();
        axis_hs2_create(&R, &B, 0, 2, m1, sizeof m1, m2);
        double t2 = now_ms();
        axis_hs2_consume(&I, &iR, m2, sizeof m2, m3, &ki);
        double t3 = now_ms();
        int ok = axis_hs3_open(&R, &B, m3, sizeof m3, &r) == 0 && axis_hs3_finish(&rI, &r, &kr) == 0;
        double t4 = now_ms();
        CHECK(ok);
        ti += (t1 - t0) + (t3 - t2), tr += (t2 - t1) + (t4 - t3);
    }
    printf("  handshake (3 msgs, %d/%d/%d B): initiator %.3f ms, responder %.3f ms (%.0f handshakes/s/core)\n", AXIS_HS1_LEN, AXIS_HS2_LEN,
           AXIS_HS3_LEN, ti / N, tr / N, 1000.0 / (tr / N));
}

int main(void) {
#ifdef AXIS_TEST_OPENSSL
    test_openssl();
    printf("  %sSHA3 / HMAC: match OpenSSL %s\n", OPENSSL_VERSION_NUMBER >= 0x30500000L ? "ML-KEM-768 / " : "",
           OpenSSL_version(OPENSSL_VERSION));
#endif
    test_handshake();
    bench();
    if (fails) { printf("handshake: %d FAILED\n", fails); return 1; }
    printf("handshake: all passed\n");
    return 0;
}
