// Handshake v1 tests (D003): RFC 7748 vectors, OpenSSL interop for every primitive (with
// -DAXIS_TEST_OPENSSL), handshake round trip, failure cases, and timing.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "axis/dataplane.h"
#include "axis/handshake.h"
#include "axis/session.h"

#ifdef AXIS_TEST_OPENSSL
#include <openssl/evp.h>
#include <openssl/hmac.h>
#endif

static int fails;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } \
    } while (0)

static void unhex(uint8_t *o, const char *h) {
    for (size_t i = 0; h[2 * i]; i++) sscanf(h + 2 * i, "%2hhx", &o[i]);
}

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec * 1e-6;
}

static void test_rfc7748(void) {
    uint8_t k[32], u[32], out[32], exp[32];
    unhex(k, "a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4");
    unhex(u, "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c");
    unhex(exp, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
    CHECK(axis_x25519(out, k, u) == 0 && !memcmp(out, exp, 32));
    uint8_t a[32], b[32], ap[32], bp[32], s1[32], s2[32];
    unhex(a, "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    unhex(b, "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    axis_x25519_base(ap, a), axis_x25519_base(bp, b);
    unhex(exp, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    CHECK(!memcmp(ap, exp, 32));
    unhex(exp, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
    CHECK(!memcmp(bp, exp, 32));
    axis_x25519(s1, a, bp), axis_x25519(s2, b, ap);
    unhex(exp, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    CHECK(!memcmp(s1, exp, 32) && !memcmp(s2, exp, 32));
    // low-order point (0) must be rejected
    memset(u, 0, 32);
    CHECK(axis_x25519(out, a, u) == -1);
}

#ifdef AXIS_TEST_OPENSSL
static void test_openssl(void) {
    // X25519 against OpenSSL, 200 random pairs
    for (int i = 0; i < 200; i++) {
        uint8_t a[32], b[32], bp[32], mine[32], theirs[32];
        size_t l = 32;
        axis_randombytes(a, 32), axis_randombytes(b, 32);
        axis_x25519_base(bp, b);
        axis_x25519(mine, a, bp);
        EVP_PKEY *ka = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, a, 32), *kb = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, bp, 32);
        EVP_PKEY_CTX *c = EVP_PKEY_CTX_new(ka, NULL);
        EVP_PKEY_derive_init(c), EVP_PKEY_derive_set_peer(c, kb), EVP_PKEY_derive(c, theirs, &l);
        CHECK(!memcmp(mine, theirs, 32));
        uint8_t pub_ssl[32];
        l = 32;
        EVP_PKEY_get_raw_public_key(ka, pub_ssl, &l);
        uint8_t pub_mine[32];
        axis_x25519_base(pub_mine, a);
        CHECK(!memcmp(pub_ssl, pub_mine, 32));
        EVP_PKEY_CTX_free(c), EVP_PKEY_free(ka), EVP_PKEY_free(kb);
    }
    // ML-KEM-768 both directions, 50 rounds each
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

static void hs_pair(axis_identity *I, axis_identity *R, axis_peer *iR, axis_peer *rI, const uint8_t *psk_i, const uint8_t *psk_r) {
    axis_identity_generate(I), axis_identity_generate(R);
    CHECK(axis_peer_init(iR, I, R->pub, psk_i) == 0);
    CHECK(axis_peer_init(rI, R, I->pub, psk_r) == 0);
}

static void test_handshake(void) {
    static axis_identity I, R;
    static axis_peer iR, rI;
    uint8_t psk[32], ts[12], m1[AXIS_HS_INIT_LEN], m2[AXIS_HS_RESP_LEN];
    axis_randombytes(psk, 32);
    for (int with_psk = 0; with_psk < 2; with_psk++) {
        hs_pair(&I, &R, &iR, &rI, with_psk ? psk : NULL, with_psk ? psk : NULL);
        axis_tai64n(ts, 1765000000ULL * 1000000000ULL);
        CHECK(axis_hs_create_init(&I, &iR, 0x11111111, ts, m1) == 0);
        CHECK(axis_msg_type(m1, sizeof m1) == AXIS_MSG_INIT);
        axis_hs_init r;
        CHECK(axis_hs_consume_init(&R, m1, sizeof m1, &r) == 0);
        CHECK(!memcmp(r.peer_pub, I.pub, 32) && r.remote_index == 0x11111111);
        CHECK(axis_hs_accept_ts(&rI, &r) == 0);
        axis_session_keys kr, ki;
        CHECK(axis_hs_create_resp(&R, &rI, &r, 0x22222222, m2, &kr) == 0);
        CHECK(axis_msg_type(m2, sizeof m2) == AXIS_MSG_RESP);
        CHECK(axis_hs_consume_resp(&I, &iR, m2, sizeof m2, &ki) == 0);
        CHECK(!memcmp(ki.tx, kr.rx, 32) && !memcmp(ki.rx, kr.tx, 32) && memcmp(ki.tx, ki.rx, 32));
        CHECK(ki.local_index == 0x11111111 && ki.remote_index == 0x22222222 && kr.local_index == 0x22222222 && kr.remote_index == 0x11111111);
        // the resulting keys drive the data plane
        axis_keypair a, b;
        axis_keypair_init(&a, ki.tx, ki.rx, ki.local_index, ki.remote_index, 0);
        axis_keypair_init(&b, kr.tx, kr.rx, kr.local_index, kr.remote_index, 0);
        uint8_t pkt[128] = {0}, st;
        memcpy(pkt + AXIS_HDR_LEN, "hello", 5);
        axis_buf bf = {pkt, 5, sizeof pkt};
        CHECK(axis_seal_batch(&a, &bf, 1) == 1 && axis_open_batch(&b, &bf, 1, &st) == 1 && !memcmp(pkt + AXIS_HDR_LEN, "hello", 5));
        axis_keypair_wipe(&a), axis_keypair_wipe(&b);
        // a second consume of the same response fails (state cleared)
        CHECK(axis_hs_consume_resp(&I, &iR, m2, sizeof m2, &ki) == AXIS_HS_ESTATE);
        // replayed initiation: authenticates, but the timestamp is not newer
        CHECK(axis_hs_consume_init(&R, m1, sizeof m1, &r) == 0 && axis_hs_accept_ts(&rI, &r) == AXIS_HS_EREPLAY);
    }

    // PSK mismatch: the responder answers, the initiator rejects
    uint8_t psk2[32];
    axis_randombytes(psk2, 32);
    hs_pair(&I, &R, &iR, &rI, psk, psk2);
    axis_tai64n(ts, 1);
    axis_hs_create_init(&I, &iR, 1, ts, m1);
    axis_hs_init r;
    axis_session_keys k;
    CHECK(axis_hs_consume_init(&R, m1, sizeof m1, &r) == 0 && axis_hs_accept_ts(&rI, &r) == 0);
    CHECK(axis_hs_create_resp(&R, &rI, &r, 2, m2, &k) == 0);
    CHECK(axis_hs_consume_resp(&I, &iR, m2, sizeof m2, &k) == AXIS_HS_EAUTH);

    // wrong responder: mac1 fails before any DH
    static axis_identity X;
    axis_identity_generate(&X);
    hs_pair(&I, &R, &iR, &rI, NULL, NULL);
    axis_hs_create_init(&I, &iR, 1, ts, m1);
    CHECK(axis_hs_consume_init(&X, m1, sizeof m1, &r) == AXIS_HS_EMAC1);

    // every byte of message 1 and 2 is protected: flip one bit in each region
    static const size_t pos1[] = {1, 4, 8, 40, 600, 1223, 1224, 1271, 1272, 1299, 1300};
    for (size_t i = 0; i < sizeof pos1 / sizeof pos1[0]; i++) {
        hs_pair(&I, &R, &iR, &rI, NULL, NULL);
        axis_hs_create_init(&I, &iR, 1, ts, m1);
        m1[pos1[i]] ^= 1;
        int rc = axis_hs_consume_init(&R, m1, sizeof m1, &r);
        if (pos1[i] < 1300 && pos1[i] != 1) { // (byte 1 = version: rejected as format) // a tamper caught only by mac1 would hide an AEAD gap: recompute mac1
            uint8_t mk[32], mac[32];
            axis_hash(mk, "mac1----", 8, R.pub, 32);
            axis_hmac(mac, mk, 32, m1, 1300, NULL, 0);
            memcpy(m1 + 1300, mac, 16);
            rc = axis_hs_consume_init(&R, m1, sizeof m1, &r);
            if (rc == 0) { // ephemeral / KEM key tamper: passes msg 1, must fail at msg 2
                axis_hs_accept_ts(&rI, &r);
                CHECK(axis_hs_create_resp(&R, &rI, &r, 2, m2, &k) == 0);
                CHECK(axis_hs_consume_resp(&I, &iR, m2, sizeof m2, &k) != 0);
                continue;
            }
        }
        CHECK(rc != 0);
    }
    static const size_t pos2[] = {4, 8, 12, 44, 500, 1131, 1132, 1147};
    for (size_t i = 0; i < sizeof pos2 / sizeof pos2[0]; i++) {
        hs_pair(&I, &R, &iR, &rI, NULL, NULL);
        axis_hs_create_init(&I, &iR, 7, ts, m1);
        axis_hs_consume_init(&R, m1, sizeof m1, &r);
        axis_hs_accept_ts(&rI, &r);
        axis_hs_create_resp(&R, &rI, &r, 2, m2, &k);
        m2[pos2[i]] ^= 1;
        uint8_t mk[32], mac[32]; // recompute mac1 so the cryptographic check is what fails
        axis_hash(mk, "mac1----", 8, I.pub, 32);
        axis_hmac(mac, mk, 32, m2, 1148, NULL, 0);
        memcpy(m2 + 1148, mac, 16);
        CHECK(axis_hs_consume_resp(&I, &iR, m2, sizeof m2, &k) != 0);
    }
}

// send one data packet a -> b, return 1 if b opens it
static int xfer(axis_session *a, axis_session *b, uint64_t now) {
    axis_keypair *t = axis_session_tx(a, now);
    if (!t) return 0;
    uint8_t pkt[64] = {0}, st;
    axis_buf bf = {pkt, 4, sizeof pkt};
    memcpy(pkt + AXIS_HDR_LEN, "ping", 4);
    axis_seal_batch(t, &bf, 1);
    uint32_t idx;
    axis_peek_index(pkt, bf.len, &idx);
    axis_keypair *r = axis_session_rx(b, idx, now);
    if (!r || axis_open_batch(r, &bf, 1, &st) != 1) return 0;
    axis_session_confirmed(b, r);
    return 1;
}

static void test_session(void) {
    static axis_identity I, R;
    static axis_session si, sr;
    axis_identity_generate(&I), axis_identity_generate(&R);
    CHECK(axis_session_init(&si, &I, R.pub, NULL, 1) == 0 && axis_session_init(&sr, &R, I.pub, NULL, 0) == 0);
    uint8_t m1[AXIS_HS_INIT_LEN], m2[AXIS_HS_RESP_LEN];
    uint64_t t = 1765000000ULL * 1000000000ULL, S = 1000000000ULL;
    CHECK(axis_session_tx(&si, t) == NULL && axis_session_poll(&sr, t, m1) == 0); // responder never initiates
    CHECK(axis_session_poll(&si, t, m1) == AXIS_HS_INIT_LEN);
    CHECK(axis_session_poll(&si, t + S, m1) == 0);                               // waiting for the answer
    CHECK(axis_session_poll(&si, t + 5 * S, m1) == AXIS_HS_INIT_LEN);            // retry after 5 s
    CHECK(axis_session_handshake(&sr, t + 5 * S, m1, sizeof m1, m2) == AXIS_HS_RESP_LEN);
    CHECK(axis_session_tx(&sr, t + 5 * S) == NULL);                              // not before confirmation
    CHECK(axis_session_handshake(&si, t + 5 * S, m2, sizeof m2, m2) == 0);
    CHECK(axis_session_take_keepalive(&si) == 1 && axis_session_take_keepalive(&si) == 0);
    CHECK(xfer(&si, &sr, t + 5 * S));                                            // keepalive confirms
    CHECK(xfer(&sr, &si, t + 6 * S) && xfer(&si, &sr, t + 6 * S));
    CHECK(axis_session_poll(&si, t + 60 * S, m1) == 0);                          // no rekey yet
    // rekey at 2 minutes; a packet sealed under the old key still opens after the switch
    uint64_t t2 = t + 126 * S;
    axis_keypair *old = axis_session_tx(&si, t2);
    uint8_t pkt[64] = {0}, st;
    axis_buf bf = {pkt, 4, sizeof pkt};
    axis_seal_batch(old, &bf, 1);
    CHECK(axis_session_poll(&si, t2, m1) == AXIS_HS_INIT_LEN);
    CHECK(axis_session_handshake(&sr, t2, m1, sizeof m1, m2) == AXIS_HS_RESP_LEN);
    CHECK(axis_session_handshake(&si, t2, m2, sizeof m2, m2) == 0);
    CHECK(axis_session_tx(&si, t2) != old);
    CHECK(xfer(&si, &sr, t2) && xfer(&sr, &si, t2));
    uint32_t idx;
    axis_peek_index(pkt, bf.len, &idx);
    axis_keypair *r = axis_session_rx(&sr, idx, t2);
    CHECK(r && axis_open_batch(r, &bf, 1, &st) == 1);
    // a replayed initiation is refused
    CHECK(axis_session_handshake(&sr, t2, m1, sizeof m1, m2) == AXIS_HS_EREPLAY);
    // no answer for 3 minutes: keys expire, sending stops, initiations keep going out
    uint64_t t3 = t2 + 181 * S;
    CHECK(axis_session_tx(&si, t3) == NULL && axis_session_tx(&sr, t3) == NULL);
    CHECK(axis_session_poll(&si, t3, m1) == AXIS_HS_INIT_LEN);
    CHECK(si.handshakes == 2 && sr.handshakes == 2);
    axis_session_wipe(&si), axis_session_wipe(&sr);
}

static void bench(void) {
    static axis_identity I, R;
    static axis_peer iR, rI;
    uint8_t ts[12], m1[AXIS_HS_INIT_LEN], m2[AXIS_HS_RESP_LEN];
    hs_pair(&I, &R, &iR, &rI, NULL, NULL);
    double t_init = 0, t_resp = 0, t_fin = 0;
    int N = 50;
    for (int i = 0; i < N; i++) {
        axis_tai64n(ts, (uint64_t)(i + 1));
        axis_hs_init r;
        axis_session_keys k;
        double t0 = now_ms();
        axis_hs_create_init(&I, &iR, 1, ts, m1);
        double t1 = now_ms();
        axis_hs_consume_init(&R, m1, sizeof m1, &r);
        axis_hs_accept_ts(&rI, &r);
        axis_hs_create_resp(&R, &rI, &r, 2, m2, &k);
        double t2 = now_ms();
        CHECK(axis_hs_consume_resp(&I, &iR, m2, sizeof m2, &k) == 0);
        double t3 = now_ms();
        t_init += t1 - t0, t_resp += t2 - t1, t_fin += t3 - t2;
    }
    { // primitive costs, to split the responder's time into classical vs hybrid parts
        uint8_t a[32], b[32], o[32], pk[AXIS_MLKEM_PK_LEN], sk[AXIS_MLKEM_SK_LEN], ct[AXIS_MLKEM_CT_LEN], ss[32];
        axis_randombytes(a, 32), axis_x25519_base(b, a);
        double t0 = now_ms();
        for (int i = 0; i < N; i++) axis_x25519(o, a, b);
        double t1 = now_ms();
        axis_mlkem_keypair(pk, sk);
        for (int i = 0; i < N; i++) axis_mlkem_encaps(ct, ss, pk);
        double t2 = now_ms();
        for (int i = 0; i < N; i++) axis_mlkem_keypair(pk, sk);
        double t3 = now_ms();
        for (int i = 0; i < N; i++) axis_mlkem_decaps(ss, ct, sk);
        double t4 = now_ms();
        printf("  primitives: x25519 %.3f ms, ML-KEM-768 keygen %.3f / encaps %.3f / decaps %.3f ms\n", (t1 - t0) / N, (t3 - t2) / N,
               (t2 - t1) / N, (t4 - t3) / N);
    }
    printf("  handshake: initiator %.3f + %.3f ms, responder %.3f ms (%.0f handshakes/s/core)\n", t_init / N, t_fin / N,
           t_resp / N, 1000.0 / (t_resp / N));
}

int main(void) {
    test_rfc7748();
#ifdef AXIS_TEST_OPENSSL
    test_openssl();
    printf("  x25519 / ML-KEM-768 / SHA3 / HMAC: match OpenSSL %s\n", OpenSSL_version(OPENSSL_VERSION));
#endif
    test_handshake();
    test_session();
    bench();
    if (fails) { printf("handshake: %d FAILED\n", fails); return 1; }
    printf("handshake: all passed\n");
    return 0;
}
