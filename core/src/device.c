// AXIS device: peers, index table, symmetric handshakes, cookies. Spec: D004.
#include <stdlib.h>
#include <string.h>

#include "axis/aead.h"
#include "axis/device.h"

enum { IX_EMPTY = 0, IX_PENDING = 1, IX_SLOT = 2, IX_TOMB = 3 };

// ---------------- index table (open addressing, linear probing) ----------------

static axis_index_entry *ix_find(axis_device *d, uint32_t idx) {
    size_t m = d->index_cap - 1;
    for (size_t i = (idx * 2654435761u) & m, n = 0; n < d->index_cap; i = (i + 1) & m, n++) {
        axis_index_entry *e = &d->index[i];
        if (e->kind == IX_EMPTY) return NULL;
        if (e->kind != IX_TOMB && e->idx == idx) return e;
    }
    return NULL;
}

static void ix_put(axis_device *d, uint32_t idx, uint8_t kind, void *ptr) {
    size_t m = d->index_cap - 1;
    for (size_t i = (idx * 2654435761u) & m;; i = (i + 1) & m) {
        axis_index_entry *e = &d->index[i];
        if (e->kind == IX_EMPTY || e->kind == IX_TOMB) { *e = (axis_index_entry){idx, kind, ptr}; return; }
    }
}

static void ix_del(axis_device *d, uint32_t idx) {
    axis_index_entry *e = ix_find(d, idx);
    if (e) e->kind = IX_TOMB, e->ptr = NULL;
}

static uint32_t ix_new(axis_device *d) {
    for (;;) {
        uint32_t x;
        axis_randombytes((uint8_t *)&x, sizeof x);
        if (x && !ix_find(d, x)) return x;
    }
}

// ---------------- helpers ----------------

static void mac16(uint8_t out[16], const uint8_t *key, size_t keylen, const uint8_t *m, size_t len) {
    uint8_t full[32];
    axis_hmac(full, key, keylen, m, len, NULL, 0);
    memcpy(out, full, 16);
}

static int alive(const axis_slot *s, uint64_t now) { return s && now - s->born_ns < AXIS_REJECT_AFTER_TIME_NS; }

static void set_ep(axis_dpeer *p, const axis_endpoint *from) {
    if (from && from->len <= AXIS_ENDPOINT_MAX) p->ep = *from, p->have_ep = 1;
}

static void rotate_cookie_secret(axis_device *d, uint64_t now) {
    if (d->cookie_secret_ns && now - d->cookie_secret_ns < AXIS_COOKIE_SECRET_LIFE_NS) return;
    axis_randombytes(d->cookie_secret, 32);
    d->cookie_secret_ns = now ? now : 1;
}

static void cookie_for(axis_device *d, uint8_t c[16], const axis_endpoint *from) {
    mac16(c, d->cookie_secret, 32, from->b, from->len);
}

// mac2 over msg[0..mac2) with the cookie we hold for p (zero when none or stale)
static void put_mac2(axis_dpeer *p, uint8_t *msg, size_t mac2_off, uint64_t now) {
    if (p->cookie_ns && now - p->cookie_ns < AXIS_COOKIE_SECRET_LIFE_NS) mac16(msg + mac2_off, p->cookie, 16, msg, mac2_off);
    else memset(msg + mac2_off, 0, 16);
}

static int mac1_ok(const axis_device *d, const uint8_t *msg, size_t mac1_off) {
    uint8_t m[16];
    mac16(m, d->id.mac1_key, 32, msg, mac1_off);
    return !axis_ct_compare(m, msg + mac1_off, 16);
}

// Under load, a handshake message must carry mac2 for its source; otherwise answer with a
// cookie and do no asymmetric work. Returns 1 if the message may proceed.
static int cookie_gate(axis_device *d, uint64_t now, int under_load, const uint8_t *msg, size_t mac1_off,
                       const axis_endpoint *from, axis_out *out) {
    if (!under_load) return 1;
    size_t mac2_off = mac1_off + 16;
    uint8_t c[16], m2[16];
    rotate_cookie_secret(d, now);
    cookie_for(d, c, from);
    mac16(m2, c, 16, msg, mac2_off);
    if (!axis_ct_compare(m2, msg + mac2_off, 16)) return 1;
    // cookie reply: type, version, 0, 0, receiver index (= their sender index), nonce, AEAD(cookie)
    uint8_t *r = out->msg;
    memset(r, 0, AXIS_COOKIE_LEN);
    r[0] = AXIS_MSG_COOKIE, r[1] = AXIS_PROTOCOL_VERSION;
    memcpy(r + 4, msg + 4, 4);
    uint64_t n = d->cookie_nonce++;
    for (int i = 0; i < 8; i++) r[8 + i] = (uint8_t)(n >> (8 * i));
    axis_aead a;
    axis_aead_init(&a, d->cookie_key);
    axis_aead_seal(&a, n, msg + mac1_off, 16, r + 16, c, 16, r + 32); // AD = their mac1
    axis_aead_wipe(&a);
    out->to = *from, out->len = AXIS_COOKIE_LEN, out->peer = NULL;
    d->stat_cookies_sent++;
    return 0;
}

// a free keypair slot of p: never current / previous / next; unused first, else the oldest
static axis_slot *slot_alloc(axis_device *d, axis_dpeer *p) {
    axis_slot *best = NULL;
    for (int i = 0; i < AXIS_PEER_SLOTS; i++) {
        axis_slot *s = &p->slots[i];
        if (s == p->cur || s == p->prev || s == p->next) continue;
        if (!s->in_use) { best = s; break; }
        if (!best || s->born_ns < best->born_ns) best = s;
    }
    if (best->in_use) ix_del(d, best->kp.local_index);
    axis_keypair_wipe(&best->kp);
    best->in_use = 0;
    return best;
}

static axis_slot *install(axis_device *d, axis_dpeer *p, const axis_session_keys *k, uint64_t now, int we_initiated) {
    axis_slot *s = slot_alloc(d, p);
    if (axis_keypair_init(&s->kp, k->tx, k->rx, k->local_index, k->remote_index, 0)) return NULL;
    s->peer = p, s->born_ns = now, s->in_use = 1, s->we_initiated = we_initiated;
    ix_put(d, k->local_index, IX_SLOT, s);
    p->handshakes++;
    return s;
}

static void cancel_pending(axis_device *d, axis_dpeer *p) {
    if (p->hs.pending) ix_del(d, p->hs.local_index);
    p->hs.pending = 0;
    axis_wipe(p->hs.kem_sk, sizeof p->hs.kem_sk), axis_wipe(p->hs.e_priv, 32);
}

static void initiate(axis_device *d, axis_dpeer *p, uint64_t now, axis_out *out) {
    if (!p->have_ep) return; // nowhere to send: wait until the peer reaches us
    if (p->hs.pending && now - p->last_init_ns < AXIS_REKEY_TIMEOUT_NS) return;
    cancel_pending(d, p);
    uint32_t idx = ix_new(d);
    uint8_t ts[AXIS_TAI64N_LEN];
    axis_tai64n(ts, now);
    if (axis_hs_create_init(&d->id, &p->hs, idx, ts, p->init_msg)) return;
    ix_put(d, idx, IX_PENDING, p);
    put_mac2(p, p->init_msg, AXIS_HS_INIT_MAC2, now);
    memcpy(p->sent_mac1, p->init_msg + AXIS_HS_INIT_MAC1, 16);
    p->last_init_ns = now;
    if (!p->attempt_start_ns) p->attempt_start_ns = now ? now : 1;
    memcpy(out->msg, p->init_msg, AXIS_HS_INIT_LEN);
    out->to = p->ep, out->len = AXIS_HS_INIT_LEN, out->peer = p;
}

// ---------------- public API ----------------

int axis_device_init(axis_device *d, const uint8_t priv[32], size_t max_peers) {
    memset(d, 0, sizeof *d);
    if (axis_identity_init(&d->id, priv)) return -1;
    axis_hash(d->cookie_key, "cookie--", 8, d->id.pub, 32);
    axis_randombytes((uint8_t *)&d->cookie_nonce, sizeof d->cookie_nonce);
    d->maxpeers = max_peers;
    d->peers = calloc(max_peers ? max_peers : 1, sizeof *d->peers);
    size_t need = (max_peers + 1) * (AXIS_PEER_SLOTS + 1) * 2, cap = 64;
    while (cap < need) cap <<= 1;
    d->index_cap = cap;
    d->index = calloc(cap, sizeof *d->index);
    return d->peers && d->index ? 0 : -1;
}

void axis_device_free(axis_device *d) {
    for (size_t i = 0; i < d->npeers; i++) {
        for (int k = 0; k < AXIS_PEER_SLOTS; k++) axis_keypair_wipe(&d->peers[i].slots[k].kp);
        axis_peer_wipe(&d->peers[i].hs);
    }
    if (d->peers) axis_wipe(d->peers, d->maxpeers * sizeof *d->peers), free(d->peers);
    free(d->index);
    axis_wipe(d, sizeof *d);
}

axis_dpeer *axis_device_add_peer(axis_device *d, const uint8_t pub[32], const uint8_t psk[32], const axis_endpoint *ep) {
    if (d->npeers == d->maxpeers || !memcmp(pub, d->id.pub, 32)) return NULL;
    for (size_t i = 0; i < d->npeers; i++)
        if (!memcmp(d->peers[i].hs.pub, pub, 32)) return NULL;
    axis_dpeer *p = &d->peers[d->npeers];
    memset(p, 0, sizeof *p);
    if (axis_peer_init(&p->hs, &d->id, pub, psk)) return NULL;
    axis_hash(p->cookie_key, "cookie--", 8, pub, 32);
    if (ep) set_ep(p, ep);
    d->npeers++;
    return p;
}

static axis_dpeer *find_peer(axis_device *d, const uint8_t pub[32]) {
    for (size_t i = 0; i < d->npeers; i++)
        if (!memcmp(d->peers[i].hs.pub, pub, 32)) return &d->peers[i];
    return NULL;
}

axis_dpeer *axis_device_control(axis_device *d, uint64_t now, int under_load, const uint8_t *msg, size_t len,
                                const axis_endpoint *from, axis_out *out, int *rc) {
    out->len = 0;
    int t = axis_msg_type(msg, len);
    *rc = AXIS_HS_EFORMAT;
    if (t == AXIS_MSG_INIT) {
        if (!mac1_ok(d, msg, AXIS_HS_INIT_MAC1)) return *rc = AXIS_HS_EMAC1, NULL;
        if (!cookie_gate(d, now, under_load, msg, AXIS_HS_INIT_MAC1, from, out)) return *rc = AXIS_HS_ECOOKIE, NULL;
        axis_hs_init r;
        if ((*rc = axis_hs_consume_init(&d->id, msg, len, &r))) return NULL;
        axis_dpeer *p = find_peer(d, r.peer_pub);
        if (!p) { axis_wipe(&r, sizeof r); d->stat_rejected++; return *rc = AXIS_HS_EAUTH, NULL; }
        if ((*rc = axis_hs_accept_ts(&p->hs, &r))) { axis_wipe(&r, sizeof r); return NULL; }
        axis_session_keys k;
        uint32_t idx = ix_new(d);
        if ((*rc = axis_hs_create_resp(&d->id, &p->hs, &r, idx, out->msg, &k))) return NULL;
        axis_slot *s = install(d, p, &k, now, 0);
        axis_wipe(&k, sizeof k);
        if (!s) return *rc = AXIS_HS_ECRYPTO, NULL;
        p->next = s; // sent with only after the initiator proves it holds this key
        put_mac2(p, out->msg, AXIS_HS_RESP_MAC2, now);
        memcpy(p->sent_mac1, out->msg + AXIS_HS_RESP_MAC1, 16);
        set_ep(p, from); // authenticated and fresh
        out->to = *from, out->len = AXIS_HS_RESP_LEN, out->peer = p;
        return p;
    }
    if (t == AXIS_MSG_RESP) {
        if (!mac1_ok(d, msg, AXIS_HS_RESP_MAC1)) return *rc = AXIS_HS_EMAC1, NULL;
        if (!cookie_gate(d, now, under_load, msg, AXIS_HS_RESP_MAC1, from, out)) return *rc = AXIS_HS_ECOOKIE, NULL;
        uint32_t idx = (uint32_t)msg[8] | (uint32_t)msg[9] << 8 | (uint32_t)msg[10] << 16 | (uint32_t)msg[11] << 24;
        axis_index_entry *e = ix_find(d, idx);
        if (!e || e->kind != IX_PENDING) return *rc = AXIS_HS_ESTATE, NULL;
        axis_dpeer *p = e->ptr;
        axis_session_keys k;
        if ((*rc = axis_hs_consume_resp(&d->id, &p->hs, msg, len, &k))) return NULL;
        ix_del(d, idx);
        axis_slot *s = install(d, p, &k, now, 1);
        axis_wipe(&k, sizeof k);
        if (!s) return *rc = AXIS_HS_ECRYPTO, NULL;
        p->prev = p->cur, p->cur = s; // confirmed: the responder proved it holds the key
        p->attempt_start_ns = 0, p->need_keepalive = 1;
        set_ep(p, from);
        return p;
    }
    if (t == AXIS_MSG_COOKIE) { // unauthenticated by design: changes nothing but our next mac2
        uint32_t idx = (uint32_t)msg[4] | (uint32_t)msg[5] << 8 | (uint32_t)msg[6] << 16 | (uint32_t)msg[7] << 24;
        axis_index_entry *e = ix_find(d, idx);
        if (!e) return *rc = AXIS_HS_ESTATE, NULL;
        axis_dpeer *p = e->kind == IX_PENDING ? (axis_dpeer *)e->ptr : e->kind == IX_SLOT ? ((axis_slot *)e->ptr)->peer : NULL;
        if (!p) return *rc = AXIS_HS_ESTATE, NULL;
        uint64_t n = 0;
        for (int i = 7; i >= 0; i--) n = n << 8 | msg[8 + i];
        uint8_t c[16];
        axis_aead a;
        axis_aead_init(&a, p->cookie_key);
        int bad = axis_aead_open(&a, n, p->sent_mac1, 16, c, msg + 16, 16, msg + 32);
        axis_aead_wipe(&a);
        if (bad) return *rc = AXIS_HS_EAUTH, NULL;
        memcpy(p->cookie, c, 16), p->cookie_ns = now ? now : 1;
        if (e->kind == IX_PENDING) { // resend the same initiation, now with mac2
            put_mac2(p, p->init_msg, AXIS_HS_INIT_MAC2, now);
            memcpy(out->msg, p->init_msg, AXIS_HS_INIT_LEN);
            out->to = p->ep, out->len = AXIS_HS_INIT_LEN, out->peer = p;
        }
        *rc = AXIS_HS_OK;
        return NULL; // not an authenticated message: callers must not treat p as verified
    }
    return NULL;
}

axis_keypair *axis_device_rx(axis_device *d, uint32_t idx, uint64_t now, axis_dpeer **peer) {
    axis_index_entry *e = ix_find(d, idx);
    if (!e || e->kind != IX_SLOT) return NULL;
    axis_slot *s = e->ptr;
    if (!alive(s, now)) return NULL;
    *peer = s->peer;
    return &s->kp;
}

void axis_device_rx_ok(axis_device *d, axis_dpeer *p, axis_keypair *kp, const axis_endpoint *from) {
    set_ep(p, from);
    if (p->next && &p->next->kp == kp) p->prev = p->cur, p->cur = p->next, p->next = NULL;
}

axis_keypair *axis_device_tx(axis_device *d, axis_dpeer *p, uint64_t now, axis_out *out) {
    out->len = 0;
    axis_slot *c = alive(p->cur, now) ? p->cur : NULL;
    int due = !c;
    if (c) {
        uint64_t age = now - c->born_ns;
        due = (c->we_initiated && age >= AXIS_REKEY_AFTER_TIME_NS) || age >= AXIS_TAKEOVER_TIME_NS ||
              atomic_load_explicit(&c->kp.tx_next, memory_order_relaxed) >= AXIS_REKEY_AFTER_MESSAGES;
    }
    if (due) initiate(d, p, now, out);
    return c ? &c->kp : NULL;
}

void axis_device_tick(axis_device *d, axis_dpeer *p, uint64_t now, axis_out *out) {
    out->len = 0;
    if (!p->hs.pending || now - p->last_init_ns < AXIS_REKEY_TIMEOUT_NS) return;
    if (now - p->attempt_start_ns >= AXIS_REKEY_ATTEMPT_TIME_NS) { // give up until there is data again
        cancel_pending(d, p);
        p->attempt_start_ns = 0;
        return;
    }
    initiate(d, p, now, out);
}

int axis_dpeer_take_keepalive(axis_dpeer *p) {
    int k = p->need_keepalive;
    p->need_keepalive = 0;
    return k;
}
