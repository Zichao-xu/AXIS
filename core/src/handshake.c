// AXIS handshake v1. Spec: docs/kb/decisions/D003-handshake-v1.md. Notation follows the
// WireGuard paper: C = chaining key, H = transcript hash, KDFn = Noise HKDF.
#include <string.h>

#include "axis/aead.h"
#include "axis/dataplane.h"
#include "axis/handshake.h"

static const char CONSTRUCTION[] = "AXIS v1 Noise_IKpsk2+MLKEM768_25519_AESGCM_SHA3";
static const char IDENTIFIER[] = "AXIS v1 handshake";
static const char LABEL_MAC1[] = "mac1----";

// message 1 offsets
enum { I_EPH = 8, I_KEM = 40, I_STATIC = 1224, I_TS = 1272, I_MAC1 = 1300, I_MAC2 = 1316 };
// message 2 offsets
enum { R_EPH = 12, R_CT = 44, R_EMPTY = 1132, R_MAC1 = 1148, R_MAC2 = 1164 };

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void c0(uint8_t ck[32]) { axis_hash(ck, CONSTRUCTION, sizeof CONSTRUCTION - 1, NULL, 0); }

// h0 = HASH(HASH(C0 || IDENTIFIER) || responder static)
static void h0(uint8_t h[32], const uint8_t responder_pub[32]) {
    uint8_t ck[32];
    c0(ck);
    axis_hash(h, ck, 32, IDENTIFIER, sizeof IDENTIFIER - 1);
    axis_hash(h, h, 32, responder_pub, 32);
}

static void mac1_key(uint8_t k[32], const uint8_t pub[32]) { axis_hash(k, LABEL_MAC1, sizeof LABEL_MAC1 - 1, pub, 32); }

static void mac1(uint8_t out[16], const uint8_t key[32], const uint8_t *msg, size_t len) {
    uint8_t full[32];
    axis_hmac(full, key, 32, msg, len, NULL, 0);
    memcpy(out, full, 16);
}

static void mix_hash(uint8_t h[32], const uint8_t *d, size_t len) { axis_hash(h, h, 32, d, len); }

// AEAD with a one-shot key, nonce 0, transcript hash as associated data
static void hs_seal(const uint8_t k[32], const uint8_t h[32], uint8_t *out, const uint8_t *in, size_t len) {
    axis_aead a;
    axis_aead_init(&a, k);
    axis_aead_seal(&a, 0, h, 32, out, in, len, out + len);
    axis_aead_wipe(&a);
}
static int hs_open(const uint8_t k[32], const uint8_t h[32], uint8_t *out, const uint8_t *in, size_t len) {
    axis_aead a;
    axis_aead_init(&a, k);
    int r = axis_aead_open(&a, 0, h, 32, out, in, len, in + len);
    axis_aead_wipe(&a);
    return r;
}

int axis_msg_type(const uint8_t *m, size_t len) {
    if (len < 4) return -1;
    if (m[1] != AXIS_PROTOCOL_VERSION || m[2] | m[3]) return -1;
    if (m[0] == AXIS_MSG_DATA && len >= AXIS_OVERHEAD) return AXIS_MSG_DATA;
    if (m[0] == AXIS_MSG_COOKIE && len == AXIS_COOKIE_LEN) return AXIS_MSG_COOKIE;
    if (m[0] == AXIS_MSG_INIT && len == AXIS_HS_INIT_LEN) return AXIS_MSG_INIT;
    if (m[0] == AXIS_MSG_RESP && len == AXIS_HS_RESP_LEN) return AXIS_MSG_RESP;
    return -1;
}

void axis_tai64n(uint8_t out[12], uint64_t unix_ns) {
    uint64_t s = (1ULL << 62) + 10 + unix_ns / 1000000000ULL; // TAI64 label
    uint32_t n = (uint32_t)(unix_ns % 1000000000ULL);
    for (int i = 0; i < 8; i++) out[i] = (uint8_t)(s >> (56 - 8 * i));
    for (int i = 0; i < 4; i++) out[8 + i] = (uint8_t)(n >> (24 - 8 * i));
}

int axis_identity_init(axis_identity *id, const uint8_t priv[32]) {
    memcpy(id->priv, priv, 32);
    id->priv[0] &= 248, id->priv[31] &= 127, id->priv[31] |= 64;
    if (axis_x25519_base(id->pub, id->priv)) return -1;
    mac1_key(id->mac1_key, id->pub);
    h0(id->h0, id->pub);
    return 0;
}

int axis_identity_generate(axis_identity *id) {
    uint8_t k[32];
    if (axis_randombytes(k, 32)) return -1;
    int r = axis_identity_init(id, k);
    axis_wipe(k, 32);
    return r;
}

int axis_peer_init(axis_peer *p, const axis_identity *self, const uint8_t peer_pub[32], const uint8_t psk[32]) {
    memset(p, 0, sizeof *p);
    memcpy(p->pub, peer_pub, 32);
    if (psk) memcpy(p->psk, psk, 32);
    mac1_key(p->mac1_key, peer_pub);
    h0(p->h0, peer_pub);
    return axis_x25519(p->ss, self->priv, peer_pub) ? -1 : 0;
}

void axis_peer_wipe(axis_peer *p) { axis_wipe(p, sizeof *p); }

int axis_hs_create_init(const axis_identity *self, axis_peer *p, uint32_t local_index, const uint8_t ts[12],
                        uint8_t out[AXIS_HS_INIT_LEN]) {
    uint8_t ck[32], h[32], k[32], dh[32];
    memset(out, 0, AXIS_HS_INIT_LEN);
    out[0] = AXIS_MSG_INIT, out[1] = AXIS_HS_VERSION;
    put32(out + 4, local_index);
    c0(ck);
    memcpy(h, p->h0, 32);
    mix_hash(h, out, I_EPH); // header (type, version, sender index) is part of the transcript
    if (axis_randombytes(p->e_priv, 32) || axis_x25519_base(out + I_EPH, p->e_priv)) return AXIS_HS_ECRYPTO;
    if (axis_mlkem_keypair(out + I_KEM, p->kem_sk)) return AXIS_HS_ECRYPTO;
    axis_kdf(ck, NULL, NULL, ck, out + I_EPH, 32);
    mix_hash(h, out + I_EPH, 32);
    mix_hash(h, out + I_KEM, AXIS_MLKEM_PK_LEN);
    if (axis_x25519(dh, p->e_priv, p->pub)) return AXIS_HS_ECRYPTO; // es
    axis_kdf(ck, k, NULL, ck, dh, 32);
    hs_seal(k, h, out + I_STATIC, self->pub, 32);
    mix_hash(h, out + I_STATIC, 48);
    axis_kdf(ck, k, NULL, ck, p->ss, 32); // ss
    hs_seal(k, h, out + I_TS, ts, 12);
    mix_hash(h, out + I_TS, 28);
    mac1(out + I_MAC1, p->mac1_key, out, I_MAC1);
    memcpy(p->ck, ck, 32), memcpy(p->h, h, 32);
    p->local_index = local_index;
    p->pending = 1;
    axis_wipe(ck, 32), axis_wipe(k, 32), axis_wipe(dh, 32);
    return AXIS_HS_OK;
}

int axis_hs_consume_init(const axis_identity *self, const uint8_t *m, size_t len, axis_hs_init *r) {
    uint8_t mac[16], k[32], dh[32];
    if (len != AXIS_HS_INIT_LEN || m[0] != AXIS_MSG_INIT || m[1] != AXIS_HS_VERSION || m[2] | m[3]) return AXIS_HS_EFORMAT;
    mac1(mac, self->mac1_key, m, I_MAC1);
    if (axis_ct_compare(mac, m + I_MAC1, 16)) return AXIS_HS_EMAC1;
    r->remote_index = get32(m + 4);
    memcpy(r->e_pub, m + I_EPH, 32);
    r->kem_pk = m + I_KEM;
    c0(r->ck);
    memcpy(r->h, self->h0, 32);
    mix_hash(r->h, m, I_EPH);
    axis_kdf(r->ck, NULL, NULL, r->ck, r->e_pub, 32);
    mix_hash(r->h, r->e_pub, 32);
    mix_hash(r->h, r->kem_pk, AXIS_MLKEM_PK_LEN);
    int rc = AXIS_HS_EAUTH;
    if (axis_x25519(dh, self->priv, r->e_pub)) { rc = AXIS_HS_ECRYPTO; goto out; } // es
    axis_kdf(r->ck, k, NULL, r->ck, dh, 32);
    if (hs_open(k, r->h, r->peer_pub, m + I_STATIC, 32)) goto out;
    mix_hash(r->h, m + I_STATIC, 48);
    if (axis_x25519(dh, self->priv, r->peer_pub)) { rc = AXIS_HS_ECRYPTO; goto out; } // ss
    axis_kdf(r->ck, k, NULL, r->ck, dh, 32);
    if (hs_open(k, r->h, r->ts, m + I_TS, 12)) goto out;
    mix_hash(r->h, m + I_TS, 28);
    rc = AXIS_HS_OK;
out:
    axis_wipe(k, 32), axis_wipe(dh, 32);
    if (rc) axis_wipe(r, sizeof *r);
    return rc;
}

int axis_hs_accept_ts(axis_peer *p, const axis_hs_init *r) {
    if (memcmp(r->ts, p->last_ts, AXIS_TAI64N_LEN) <= 0) return AXIS_HS_EREPLAY; // big-endian: memcmp orders time
    memcpy(p->last_ts, r->ts, AXIS_TAI64N_LEN);
    return AXIS_HS_OK;
}

int axis_hs_create_resp(const axis_identity *self, const axis_peer *p, axis_hs_init *r, uint32_t local_index,
                        uint8_t out[AXIS_HS_RESP_LEN], axis_session_keys *keys) {
    uint8_t e_priv[32], dh[32], ss[32], tau[32], k[32];
    int rc = AXIS_HS_ECRYPTO;
    memset(out, 0, AXIS_HS_RESP_LEN);
    out[0] = AXIS_MSG_RESP, out[1] = AXIS_HS_VERSION;
    put32(out + 4, local_index);
    put32(out + 8, r->remote_index);
    if (axis_randombytes(e_priv, 32) || axis_x25519_base(out + R_EPH, e_priv)) goto out;
    mix_hash(r->h, out, R_EPH); // header incl. both indices
    axis_kdf(r->ck, NULL, NULL, r->ck, out + R_EPH, 32);
    mix_hash(r->h, out + R_EPH, 32);
    if (axis_x25519(dh, e_priv, r->e_pub)) goto out; // ee
    axis_kdf(r->ck, NULL, NULL, r->ck, dh, 32);
    if (axis_x25519(dh, e_priv, p->pub)) goto out; // se
    axis_kdf(r->ck, NULL, NULL, r->ck, dh, 32);
    if (axis_mlkem_encaps(out + R_CT, ss, r->kem_pk)) goto out; // hybrid: KEM secret into the chain
    mix_hash(r->h, out + R_CT, AXIS_MLKEM_CT_LEN);
    axis_kdf(r->ck, NULL, NULL, r->ck, ss, 32);
    axis_kdf(r->ck, tau, k, r->ck, p->psk, 32);
    mix_hash(r->h, tau, 32);
    hs_seal(k, r->h, out + R_EMPTY, NULL, 0);
    mix_hash(r->h, out + R_EMPTY, 16);
    mac1(out + R_MAC1, p->mac1_key, out, R_MAC1);
    axis_kdf(keys->rx, keys->tx, NULL, r->ck, NULL, 0); // (T_i->r, T_r->i)
    keys->local_index = local_index, keys->remote_index = r->remote_index;
    rc = AXIS_HS_OK;
out:
    axis_wipe(e_priv, 32), axis_wipe(dh, 32), axis_wipe(ss, 32), axis_wipe(tau, 32), axis_wipe(k, 32);
    axis_wipe(r, sizeof *r);
    return rc;
}

int axis_hs_consume_resp(const axis_identity *self, axis_peer *p, const uint8_t *m, size_t len, axis_session_keys *keys) {
    uint8_t mac[16], dh[32], ss[32], tau[32], k[32], ck[32], h[32];
    if (len != AXIS_HS_RESP_LEN || m[0] != AXIS_MSG_RESP || m[1] != AXIS_HS_VERSION || m[2] | m[3]) return AXIS_HS_EFORMAT;
    if (!p->pending || get32(m + 8) != p->local_index) return AXIS_HS_ESTATE;
    mac1(mac, self->mac1_key, m, R_MAC1);
    if (axis_ct_compare(mac, m + R_MAC1, 16)) return AXIS_HS_EMAC1;
    memcpy(ck, p->ck, 32), memcpy(h, p->h, 32);
    int rc = AXIS_HS_ECRYPTO;
    mix_hash(h, m, R_EPH);
    axis_kdf(ck, NULL, NULL, ck, m + R_EPH, 32);
    mix_hash(h, m + R_EPH, 32);
    if (axis_x25519(dh, p->e_priv, m + R_EPH)) goto out; // ee
    axis_kdf(ck, NULL, NULL, ck, dh, 32);
    if (axis_x25519(dh, self->priv, m + R_EPH)) goto out; // se
    axis_kdf(ck, NULL, NULL, ck, dh, 32);
    if (axis_mlkem_decaps(ss, m + R_CT, p->kem_sk)) goto out; // implicit rejection: a bad ct fails the AEAD below
    mix_hash(h, m + R_CT, AXIS_MLKEM_CT_LEN);
    axis_kdf(ck, NULL, NULL, ck, ss, 32);
    axis_kdf(ck, tau, k, ck, p->psk, 32);
    mix_hash(h, tau, 32);
    rc = AXIS_HS_EAUTH;
    if (hs_open(k, h, NULL, m + R_EMPTY, 0)) goto out;
    axis_kdf(keys->tx, keys->rx, NULL, ck, NULL, 0); // initiator sends with T_i->r
    keys->local_index = p->local_index, keys->remote_index = get32(m + 4);
    p->pending = 0;
    axis_wipe(p->ck, 32), axis_wipe(p->h, 32), axis_wipe(p->e_priv, 32), axis_wipe(p->kem_sk, sizeof p->kem_sk);
    rc = AXIS_HS_OK;
out:
    axis_wipe(dh, 32), axis_wipe(ss, 32), axis_wipe(tau, 32), axis_wipe(k, 32), axis_wipe(ck, 32), axis_wipe(h, 32);
    return rc;
}
