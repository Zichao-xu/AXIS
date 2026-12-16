// AXIS v3. See docs/spec/axis-v3.md and formal/axis_v3.pvm.
#include <string.h>

#include "axis/aead.h"
#include "axis/handshake.h"

static const char CONSTRUCTION[] = "AXIS v3 ML-KEM-768 PAIR AES-256-GCM SHA3-256";
static const char LABEL_MAC1[] = "mac1----";

// message offsets
enum { M1_SIDI = 4, M1_EK = 8 };
enum { M2_SIDR = 4, M2_SIDI = 8, M2_CT = 12, M2_BIS = 1100 };
enum { M3_SIDI = 4, M3_SIDR = 8, M3_BIS = 12, M3_AUTH = 68 };

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint64_t get64(const uint8_t *p) { uint64_t v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | p[i]; return v; }

static void mix(uint8_t ck[32], const void *in, size_t len) { axis_kdf(ck, NULL, NULL, ck, in, len); }
static void okey(uint8_t out[32], const uint8_t ck[32], const char *label) { axis_hmac(out, ck, 32, label, strlen(label), NULL, 0); }

static void mac16(uint8_t out[16], const uint8_t key[32], const uint8_t *m, size_t len) {
    uint8_t full[32];
    axis_hmac(full, key, 32, m, len, NULL, 0);
    memcpy(out, full, 16);
}
static int mac1_ok(const uint8_t key[32], const uint8_t *m, size_t mac1_off) {
    uint8_t t[16];
    mac16(t, key, m, mac1_off);
    return !axis_ct_compare(t, m + mac1_off, 16);
}

// one-shot AEAD under key k, nonce n, associated data ad
static void seal(const uint8_t k[32], uint64_t n, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in, size_t len) {
    axis_aead a;
    axis_aead_init(&a, k);
    axis_aead_seal(&a, n, ad, adlen, out, in, len, out + len);
    axis_aead_wipe(&a);
}
static int open_(const uint8_t k[32], uint64_t n, const uint8_t *ad, size_t adlen, uint8_t *out, const uint8_t *in, size_t len) {
    axis_aead a;
    axis_aead_init(&a, k);
    int r = axis_aead_open(&a, n, ad, adlen, out, in, len, in + len);
    axis_aead_wipe(&a);
    return r;
}

static void header(uint8_t *m, int type) { m[0] = (uint8_t)type, m[1] = AXIS_HS_VERSION, m[2] = m[3] = 0; }

int axis_msg_type(const uint8_t *m, size_t len) {
    if (len < 4 || m[1] != AXIS_PROTOCOL_VERSION || m[2] | m[3]) return -1;
    if (m[0] == AXIS_MSG_DATA && len >= AXIS_OVERHEAD) return AXIS_MSG_DATA;
    if (m[0] == AXIS_MSG_HELLO && len == AXIS_HS1_LEN) return AXIS_MSG_HELLO;
    if (m[0] == AXIS_MSG_RESP && len == AXIS_HS2_LEN) return AXIS_MSG_RESP;
    if (m[0] == AXIS_MSG_CONF && len == AXIS_HS3_LEN) return AXIS_MSG_CONF;
    if (m[0] == AXIS_MSG_COOKIE && len == AXIS_COOKIE_LEN) return AXIS_MSG_COOKIE;
    if (m[0] == AXIS_MSG_RESET && len == AXIS_RESET_LEN) return AXIS_MSG_RESET;
    return -1;
}

static void chain0(uint8_t ck[32], const uint8_t responder_pub[32]) { axis_hash(ck, CONSTRUCTION, sizeof CONSTRUCTION - 1, responder_pub, 32); }
static void mac1_key(uint8_t k[32], const uint8_t pub[32]) { axis_hash(k, LABEL_MAC1, sizeof LABEL_MAC1 - 1, pub, 32); }

void axis_node_id(uint8_t pub[32], const uint8_t seed[32]) {
    static const char label[] = "AXIS v3 node";
    axis_hash(pub, label, sizeof label - 1, seed, 32);
}

int axis_identity_init(axis_identity *id, const uint8_t priv[32]) {
    if (!axis_ct_compare(priv, (uint8_t[32]){0}, 32)) return -1;
    memcpy(id->priv, priv, 32);
    axis_node_id(id->pub, id->priv);
    mac1_key(id->mac1_key, id->pub);
    chain0(id->ck0, id->pub);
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
    if (!psk || !axis_ct_compare(psk, (uint8_t[32]){0}, 32) ||
        !memcmp(self->pub, peer_pub, 32) || !memcmp(peer_pub, (uint8_t[32]){0}, 32)) return -1;
    memcpy(p->pub, peer_pub, 32);
    memcpy(p->psk, psk, 32);
    mac1_key(p->mac1_key, peer_pub);
    chain0(p->ck0, peer_pub);
    return 0;
}

void axis_peer_cancel(axis_peer *p) {
    p->stage = 0;
    axis_wipe(p->ck, 32), axis_wipe(p->kem_sk, sizeof p->kem_sk);
}

void axis_peer_wipe(axis_peer *p) { axis_wipe(p, sizeof *p); }

void axis_biscuits_rotate(axis_biscuits *b, uint64_t now) {
    if (b->key_ns && now - b->key_ns < AXIS_BISCUIT_KEY_LIFE_NS) return;
    if (b->key_ns) memcpy(b->key[1], b->key[0], 32);
    else axis_randombytes(b->key[1], 32);
    axis_randombytes(b->key[0], 32);
    b->key_ns = now ? now : 1;
}

int axis_hs1_create(axis_peer *p, uint32_t sidi, uint8_t out[AXIS_HS1_LEN]) {
    memset(out, 0, AXIS_HS1_LEN);
    header(out, AXIS_MSG_HELLO);
    put32(out + M1_SIDI, sidi);
    if (axis_mlkem_keypair(out + M1_EK, p->kem_sk)) return AXIS_HS_ECRYPTO;
    memcpy(p->ck, p->ck0, 32);
    mix(p->ck, out, AXIS_HS1_MAC1);
    mac16(out + AXIS_HS1_MAC1, p->mac1_key, out, AXIS_HS1_MAC1);
    p->sidi = sidi, p->stage = 1;
    return AXIS_HS_OK;
}

int axis_hs2_create(const axis_identity *self, axis_biscuits *b, uint32_t sidr, const uint8_t *m1, size_t len,
                    uint8_t out[AXIS_HS2_LEN]) {
    if (axis_msg_type(m1, len) != AXIS_MSG_HELLO) return AXIS_HS_EFORMAT;
    if (!mac1_ok(self->mac1_key, m1, AXIS_HS1_MAC1)) return AXIS_HS_EMAC1;
    uint8_t ck[32], ss[32];
    uint64_t no = b->next_no++;
    memset(out, 0, AXIS_HS2_LEN);
    header(out, AXIS_MSG_RESP);
    put32(out + M2_SIDR, sidr);
    memcpy(out + M2_SIDI, m1 + M1_SIDI, 4);
    int rc = AXIS_HS_ECRYPTO;
    if (axis_mlkem_encaps(out + M2_CT, ss, m1 + M1_EK)) goto out;
    memcpy(ck, self->ck0, 32);
    mix(ck, m1, AXIS_HS1_MAC1);
    mix(ck, out, M2_BIS);
    mix(ck, ss, 32);
    put64(out + M2_BIS, no); // biscuit: number (also the AEAD nonce) || AEAD(ck3), AD = sidr || sidi
    seal(b->key[0], no, out + M2_SIDR, 8, out + M2_BIS + 8, ck, 32);
    mac16(out + AXIS_HS2_MAC1, self->mac1_key, out, AXIS_HS2_MAC1);
    rc = AXIS_HS_OK;
out:
    axis_wipe(ck, 32), axis_wipe(ss, 32);
    return rc;
}

static void conf_core(uint8_t ck[32], const uint8_t *m3) {
    mix(ck, m3 + M3_BIS, AXIS_BISCUIT_LEN);
    mix(ck, m3, M3_BIS);
}

// The responder ID is in ck0. Bind the initiator ID without transmitting it.
static void conf_final(uint8_t key[32], uint8_t auth[32], const uint8_t ck[32], const uint8_t id[32], const uint8_t psk[32]) {
    axis_hmac(key, psk, 32, ck, 32, id, 32);
    okey(auth, key, "auth");
}

int axis_hs2_consume(const axis_identity *self, axis_peer *p, const uint8_t *m2, size_t len, uint8_t out[AXIS_HS3_LEN],
                     axis_session_keys *keys) {
    if (axis_msg_type(m2, len) != AXIS_MSG_RESP) return AXIS_HS_EFORMAT;
    if (p->stage != 1 || get32(m2 + M2_SIDI) != p->sidi) return AXIS_HS_ESTATE;
    if (!mac1_ok(p->mac1_key, m2, AXIS_HS2_MAC1)) return AXIS_HS_EMAC1;
    uint8_t ck[32], ss[32], k[32];
    int rc = AXIS_HS_ECRYPTO;
    memcpy(ck, p->ck, 32);
    mix(ck, m2, M2_BIS);
    if (axis_mlkem_decaps(ss, m2 + M2_CT, p->kem_sk)) goto out; // implicit rejection: a bad ct shows up at R
    mix(ck, ss, 32);                                               // ck3
    memset(out, 0, AXIS_HS3_LEN);
    header(out, AXIS_MSG_CONF);
    put32(out + M3_SIDI, p->sidi);
    memcpy(out + M3_SIDR, m2 + M2_SIDR, 4);
    memcpy(out + M3_BIS, m2 + M2_BIS, AXIS_BISCUIT_LEN);
    conf_core(ck, out);
    conf_final(k, out + M3_AUTH, ck, self->pub, p->psk);
    mac16(out + AXIS_HS3_MAC1, p->mac1_key, out, AXIS_HS3_MAC1);
    okey(keys->tx, k, "i->r"), okey(keys->rx, k, "r->i");
    keys->local_index = p->sidi, keys->remote_index = get32(m2 + M2_SIDR);
    axis_peer_cancel(p);
    rc = AXIS_HS_OK;
out:
    axis_wipe(ck, 32), axis_wipe(ss, 32), axis_wipe(k, 32);
    return rc;
}

int axis_hs3_biscuit_no(const uint8_t *m3, size_t len, uint64_t *no) {
    if (axis_msg_type(m3, len) != AXIS_MSG_CONF) return AXIS_HS_EFORMAT;
    *no = get64(m3 + M3_BIS);
    return AXIS_HS_OK;
}

int axis_hs3_open(const axis_identity *self, const axis_biscuits *b, const uint8_t *m3, size_t len, axis_hs3 *r) {
    if (axis_msg_type(m3, len) != AXIS_MSG_CONF) return AXIS_HS_EFORMAT;
    if (!mac1_ok(self->mac1_key, m3, AXIS_HS3_MAC1)) return AXIS_HS_EMAC1;
    uint8_t ad[8];
    memset(r, 0, sizeof *r);
    r->biscuit_no = get64(m3 + M3_BIS);
    memcpy(ad, m3 + M3_SIDR, 4), memcpy(ad + 4, m3 + M3_SIDI, 4); // same AD as at seal: sidr || sidi
    for (int i = 0; i < 2; i++) {
        if (open_(b->key[i], r->biscuit_no, ad, 8, r->ck, m3 + M3_BIS + 8, 32)) continue;
        conf_core(r->ck, m3);
        r->sidi = get32(m3 + M3_SIDI), r->sidr = get32(m3 + M3_SIDR);
        memcpy(r->auth, m3 + M3_AUTH, sizeof r->auth);
        return AXIS_HS_OK;
    }
    axis_wipe(r, sizeof *r);
    return AXIS_HS_EAUTH;
}

int axis_hs3_finish(const axis_peer *p, const axis_hs3 *r, axis_session_keys *keys) {
    uint8_t k[32], auth[32];
    conf_final(k, auth, r->ck, p->pub, p->psk);
    int bad = axis_ct_compare(auth, r->auth, sizeof auth);
    if (!bad) {
        okey(keys->rx, k, "i->r"), okey(keys->tx, k, "r->i");
        keys->local_index = r->sidr, keys->remote_index = r->sidi;
    }
    axis_wipe(k, 32), axis_wipe(auth, 32);
    return bad ? AXIS_HS_EAUTH : AXIS_HS_OK;
}
