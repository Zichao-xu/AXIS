// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// AXIS device: peers, index table, symmetric handshakes, cookies. Spec: D004.
#include <stdatomic.h>
#include <stddef.h>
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
        if (axis_randombytes((uint8_t *)&x, sizeof x)) return 0;
        if (x && !ix_find(d, x)) return x;
    }
}

// ---------------- helpers ----------------

static int alive(const axis_slot *s, uint64_t now) { return s && now - s->born_ns < AXIS_REJECT_AFTER_TIME_NS; }

static void set_ep(axis_dpeer *p, const axis_endpoint *from) {
    if (from && from->len <= AXIS_ENDPOINT_MAX) p->ep = *from, p->have_ep = 1, p->ep_evicted = 0;
}

// ---------------- paths (D008) ----------------

static int ep_eq(const axis_endpoint *a, const axis_endpoint *b) { return a->len == b->len && !memcmp(a->b, b->b, a->len); }

static axis_path *path_find(axis_dpeer *p, const axis_endpoint *e) {
    for (int i = 0; i < AXIS_PATHS; i++)
        if (p->path[i].state && ep_eq(&p->path[i].ep, e)) return &p->path[i];
    return NULL;
}

static void path_forget(axis_dpeer *p, axis_path *q) {
    if (q->state == AXIS_PATH_DOWN && ep_eq(&q->ep, &p->ep)) p->ep_evicted = 1;
    q->state = AXIS_PATH_NONE;
}

// e as a path of p: found, else a free entry, else the least recently heard learned path that is
// not up. NULL if every entry is configured or up.
static axis_path *path_add(axis_dpeer *p, const axis_endpoint *e, int cfg, uint64_t now) {
    axis_path *v = path_find(p, e);
    if (v || e->len > AXIS_ENDPOINT_MAX) return v;
    for (int i = 0; i < AXIS_PATHS; i++) {
        axis_path *q = &p->path[i];
        if (!q->state) { v = q; break; }
        if (!q->cfg && q->state != AXIS_PATH_UP && (!v || q->seen_ns < v->seen_ns)) v = q;
    }
    if (!v) return NULL;
    path_forget(p, v);
    memset(v, 0, sizeof *v);
    v->ep = *e, v->state = AXIS_PATH_CAND, v->cfg = (uint8_t)cfg, v->seen_ns = now;
    return v;
}

// the best live path other than `not` (lowest smoothed RTT)
static axis_path *path_best(axis_dpeer *p, const axis_endpoint *not) {
    axis_path *b = NULL;
    for (int i = 0; i < AXIS_PATHS; i++) {
        axis_path *q = &p->path[i];
        if (q->state == AXIS_PATH_UP && !(not && ep_eq(&q->ep, not)) && (!b || q->srtt_ns < b->srtt_ns)) b = q;
    }
    return b;
}

// where the device's own messages go: the peer's latest address unless that path is down
static const axis_endpoint *dest(axis_dpeer *p) {
    axis_path *q = path_find(p, &p->ep), *b;
    if ((q ? q->state == AXIS_PATH_DOWN : p->ep_evicted) && (b = path_best(p, NULL))) return &b->ep;
    return &p->ep;
}

static axis_slot *slot_of(axis_keypair *kp) { return (axis_slot *)((char *)kp - offsetof(axis_slot, kp)); }

static void token_of(const axis_device *d, uint32_t idx, uint8_t t[16]) {
    uint8_t m[4] = {(uint8_t)idx, (uint8_t)(idx >> 8), (uint8_t)(idx >> 16), (uint8_t)(idx >> 24)};
    axis_mac16(t, d->reset_key, 32, m, sizeof m, NULL, 0);
}

// a control frame sealed under s on lane 0: payload = 0 || kind || body
static void frame_out(axis_slot *s, const axis_endpoint *to, uint8_t kind, const uint8_t *body, size_t n, axis_out *out) {
    uint8_t *pl = out->msg + AXIS_HDR_LEN;
    pl[0] = 0, pl[1] = kind;
    memcpy(pl + 2, body, n);
    axis_buf b = {out->msg, (uint32_t)(n + 2), sizeof out->msg};
    out->len = axis_seal_batch_on(&s->kp, &s->ctl, 0, &b, 1) ? b.len : 0;
    out->to = *to, out->peer = s->peer;
}

enum { FR_TOKEN = 1, FR_PROBE = 2, FR_PROBE_ACK = 3 };

static void token_out(axis_device *d, axis_slot *s, const axis_endpoint *to, axis_out *out) {
    uint8_t t[16];
    token_of(d, s->kp.local_index, t);
    frame_out(s, to, FR_TOKEN, t, 16, out);
}

static void rotate_cookie_secret(axis_device *d, uint64_t now) {
    if (d->cookie_secret_ns && now - d->cookie_secret_ns < AXIS_COOKIE_SECRET_LIFE_NS) return;
    if (axis_randombytes(d->cookie_secret, 32)) {
        axis_wipe(d->cookie_secret, 32);
        d->cookie_secret_ns = 0;
        return;
    }
    d->cookie_secret_ns = now ? now : 1;
}

static void end_cookie(axis_dpeer *p) {
    axis_wipe(p->cookie, sizeof p->cookie);
    p->cookie_ns = 0;
}

// Missing cookies carry independent padding covered by the outer pair proof.
static int put_mac2(axis_dpeer *p, uint8_t *msg, size_t mac2_off, uint64_t now) {
    if (p->cookie_ns && now - p->cookie_ns < AXIS_COOKIE_SECRET_LIFE_NS) axis_mac16(msg + mac2_off, p->cookie, 16, msg, mac2_off, NULL, 0);
    else return axis_randombytes(msg + mac2_off, 16);
    return 0;
}

// E047. Scalar admission filter, one precomputed receive key per peer.
#if defined(__aarch64__) || defined(_M_ARM64)
#define block_key aes_v8_set_encrypt_key
#define block_encrypt aes_v8_encrypt
#else
#define block_key axis_aesni_set_encrypt_key
#define block_encrypt axis_aesni_encrypt
#endif
extern int block_key(const unsigned char *, int, void *);
extern void block_encrypt(const unsigned char *, unsigned char *, const void *);

static void admission_key(uint8_t out[32], const uint8_t pair[32], const uint8_t src[32], const uint8_t dst[32]) {
    static const char domain[] = "AXIS E047 admission";
    uint8_t ids[64];
    memcpy(ids, src, 32);
    memcpy(ids + 32, dst, 32);
    axis_hmac(out, pair, 32, domain, sizeof domain - 1, ids, sizeof ids);
}

static int expand_filter(axis_filter_key *f, const uint8_t key[32]) {
    static const char label[] = "AXIS E047 filter";
    uint8_t secret[32];
    axis_hmac(secret, key, 32, label, sizeof label - 1, NULL, 0);
    int rc = block_key(secret, 256, f);
    axis_wipe(secret, sizeof secret);
    return rc;
}

static void hint(uint8_t out[8], const axis_filter_key *f, const uint8_t mac[16]) {
    uint8_t block[16];
    block_encrypt(mac, block, f);
    memcpy(out, block, 8);
    axis_wipe(block, sizeof block);
}

static axis_dpeer *candidate(axis_device *d, const uint8_t *hello) {
    axis_dpeer *found = NULL;
    size_t matches = 0;
    for (size_t i = 0; i < d->npeers; i++) {
        axis_dpeer *p = &d->peers[i];
        if (p->removed) continue;
        uint8_t expected[8];
        hint(expected, &p->filter, hello + AXIS_HS1_MAC1);
        if (!axis_ct_compare(expected, hello + AXIS_HS1_LEN - 8, 8)) {
            found = p;
            matches++;
        }
    }
    return matches == 1 ? found : NULL;
}

// MAC the body and mac2. COOKIE has no mac2 and carries its own trailing tag.
static void proof(uint8_t out[16], const uint8_t key[32], const uint8_t *m, size_t off) {
    size_t tail = m[0] == AXIS_MSG_COOKIE ? 0 : 16;
    axis_mac16(out, key, 32, m, off, m + off + 16, tail);
}

static int admitted(const axis_dpeer *p, const uint8_t *m, size_t off) {
    uint8_t tag[16];
    if (!p || p->removed) return 0;
    proof(tag, p->ingress, m, off);
    return !axis_ct_compare(tag, m + off, 16);
}

static void protect_request(axis_dpeer *p, axis_out *out) {
    uint8_t *m = out->msg;
    proof(m + p->last_mac1, p->egress, m, p->last_mac1);
    if (m[0] != AXIS_MSG_HELLO) return;
    axis_filter_key f;
    if (expand_filter(&f, p->egress)) out->len = 0;
    else hint(m + AXIS_HS1_LEN - 8, &f, m + AXIS_HS1_MAC1);
    axis_wipe(&f, sizeof f);
}

// Restore the inner MAC for the existing transcript and cookie routines.
static void inner(uint8_t *m, const uint8_t *wire, size_t len, size_t off, const uint8_t key[32]) {
    memcpy(m, wire, len);
    axis_mac16(m + off, key, 32, wire, off, NULL, 0);
}

static void challenge_key(uint8_t k[32], const uint8_t direction[32], const uint8_t salt[32]) {
    static const char label[] = "AXIS E047 cookie";
    axis_hmac(k, direction, 32, label, sizeof label - 1, salt, 32);
}

// Under load, a handshake message must carry mac2 for its source; otherwise answer with a
// cookie and do no asymmetric work. Returns 1 if the message may proceed.
static int cookie_gate(axis_device *d, uint64_t now, int under_load, axis_dpeer *p, const uint8_t *msg, size_t mac1_off,
                       const axis_endpoint *from, axis_out *out) {
    if (!under_load) return 1;
    size_t mac2_off = mac1_off + 16;
    uint8_t c[16], m2[16];
    rotate_cookie_secret(d, now);
    if (!d->cookie_secret_ns) return 0;
    axis_mac16(c, d->cookie_secret, 32, from->b, from->len, msg + 4, 4);
    axis_mac16(m2, c, 16, msg, mac2_off, NULL, 0);
    int valid = !axis_ct_compare(m2, msg + mac2_off, 16);
    axis_wipe(m2, sizeof m2);
    if (valid) { axis_wipe(c, sizeof c); return 1; }
    // cookie reply: type, version, 0, 0, receiver index (= their sender index), salt, AEAD(cookie), proof
    uint8_t *r = out->msg;
    memset(r, 0, AXIS_COOKIE_LEN);
    r[0] = AXIS_MSG_COOKIE, r[1] = AXIS_PROTOCOL_VERSION;
    memcpy(r + 4, msg + 4, 4);
    if (axis_randombytes(r + 8, 32)) { axis_wipe(c, sizeof c); return 0; }
    uint8_t k[32];
    challenge_key(k, p->egress, r + 8);
    axis_aead a;
    axis_aead_init(&a, k);
    axis_aead_seal(&a, 0, msg + mac1_off, 16, r + 40, c, 16, r + 56);
    axis_aead_wipe(&a);
    axis_wipe(k, sizeof k);
    axis_wipe(c, sizeof c);
    proof(r + AXIS_COOKIE_LEN - 16, p->egress, r, AXIS_COOKIE_LEN - 16);
    out->to = *from, out->len = AXIS_COOKIE_LEN, out->peer = NULL;
    d->stat_cookies_sent++;
    return 0;
}

static int held(axis_slot *s) { return atomic_load_explicit(&s->refs, memory_order_acquire) > 0; }

static void slot_wipe(axis_device *d, axis_slot *s) {
    if (s->in_use) ix_del(d, s->kp.local_index), axis_aead_wipe(&s->ctl);
    axis_keypair_wipe(&s->kp);
    axis_wipe(s->key_tx, 32), axis_wipe(s->key_rx, 32);
    s->in_use = 0;
}

// a free keypair slot of p: never current / previous / next or held by a caller; unused first,
// else the oldest. NULL if every candidate is held (the handshake is dropped and retried).
static axis_slot *slot_alloc(axis_device *d, axis_dpeer *p) {
    axis_slot *best = NULL;
    for (int i = 0; i < AXIS_PEER_SLOTS; i++) {
        axis_slot *s = &p->slots[i];
        if (s == p->cur || s == p->prev || s == p->next || held(s)) continue;
        if (!s->in_use) { best = s; break; }
        if (!best || s->born_ns < best->born_ns) best = s;
    }
    if (best) slot_wipe(d, best);
    return best;
}

static axis_slot *install(axis_device *d, axis_dpeer *p, const axis_session_keys *k, uint64_t now, int we_initiated) {
    axis_slot *s = slot_alloc(d, p);
    if (!s || axis_keypair_init(&s->kp, k->tx, k->rx, k->local_index, k->remote_index, 0)) return NULL;
    if (axis_aead_copy(&s->ctl, &s->kp.tx)) { axis_keypair_wipe(&s->kp); return NULL; }
    s->peer = p, s->born_ns = now, s->in_use = 1, s->we_initiated = we_initiated;
    if (d->export_keys) memcpy(s->key_tx, k->tx, 32), memcpy(s->key_rx, k->rx, 32); // D011
    ix_put(d, k->local_index, IX_SLOT, s);
    p->handshakes++;
    return s;
}

static void cancel_pending(axis_device *d, axis_dpeer *p) {
    if (p->hs.stage) ix_del(d, p->hs.sidi);
    axis_peer_cancel(&p->hs);
    p->conf_pending = 0; end_cookie(p);
}

static void remember(axis_dpeer *p, const uint8_t *m, size_t len, size_t mac1) {
    memcpy(p->last_msg, m, len);
    p->last_len = len, p->last_mac1 = mac1;
    memcpy(p->sent_mac1, m + mac1, 16);
}

static void resend(axis_dpeer *p, uint64_t now, axis_out *out) { // last msg1 / msg3, mac2 refreshed
    if (put_mac2(p, p->last_msg, p->last_mac1 + 16, now)) { out->len = 0; return; }
    memcpy(out->msg, p->last_msg, p->last_len);
    out->to = *dest(p), out->len = p->last_len, out->peer = p;
    p->last_sent_ns = now;
    protect_request(p, out);
}

static void initiate(axis_device *d, axis_dpeer *p, uint64_t now, axis_out *out) {
    if (!p->have_ep) return; // nowhere to send: wait until the peer reaches us
    if ((p->hs.stage || p->conf_pending) && now - p->last_sent_ns < AXIS_REKEY_TIMEOUT_NS) return;
    cancel_pending(d, p);
    uint32_t idx = ix_new(d);
    if (!idx) return;
    uint8_t m[AXIS_HS1_LEN];
    if (axis_hs1_create(&p->hs, idx, m)) return;
    ix_put(d, idx, IX_PENDING, p);
    remember(p, m, AXIS_HS1_LEN, AXIS_HS1_MAC1);
    if (!p->attempt_start_ns) p->attempt_start_ns = now ? now : 1;
    resend(p, now, out);
}

// the responder's confirmation: an empty data packet under the new key
static void confirm(axis_slot *s, const axis_endpoint *to, axis_out *out) {
    axis_buf b = {out->msg, 0, sizeof out->msg};
    memset(out->msg, 0, AXIS_OVERHEAD);
    out->len = axis_seal_batch_on(&s->kp, &s->ctl, 0, &b, 1) ? b.len : 0;
    out->to = *to, out->peer = s->peer;
}

// ---------------- public API ----------------

int axis_device_init(axis_device *d, const uint8_t priv[32], size_t max_peers) {
    memset(d, 0, sizeof *d);
    if (max_peers > SIZE_MAX / sizeof *d->peers) return -1;
    if (axis_identity_init(&d->id, priv)) return -1;
    axis_hmac(d->reset_key, d->id.priv, 32, (const uint8_t *)"AXIS reset token", 16, NULL, 0); // node seed
    d->maxpeers = max_peers;
    size_t need = (max_peers + 1) * (AXIS_PEER_SLOTS + 1) * 2, cap = 64;
    while (cap < need) cap <<= 1;
    d->index_cap = cap;
    // One zeroed block with room to align the peer array after the index.
    size_t mask = _Alignof(axis_dpeer) - 1, prefix = cap * sizeof *d->index + mask;
    size_t bytes = max_peers * sizeof *d->peers;
    if (bytes > SIZE_MAX - prefix) return -1;
    d->index = calloc(1, prefix + bytes);
    if (!d->index) return -1;
    d->peers = (axis_dpeer *)(((uintptr_t)d->index + prefix) & ~(uintptr_t)mask);
    return 0;
}

int axis_device_remove_peer(axis_device *d, size_t i) {
    if (i >= d->npeers || d->peers[i].removed) return -1;
    axis_dpeer *p = &d->peers[i];
    for (int k = 0; k < AXIS_PEER_SLOTS; k++) if (p->slots[k].in_use && held(&p->slots[k])) return -1;
    cancel_pending(d, p);
    for (int k = 0; k < AXIS_PEER_SLOTS; k++) slot_wipe(d, &p->slots[k]);
    axis_wipe(p, sizeof *p);
    p->removed = 1;
    return 0;
}

void axis_device_free(axis_device *d) {
    if (d->peers) axis_wipe(d->peers, d->maxpeers * sizeof *d->peers);
    free(d->index);
    axis_wipe(d, sizeof *d);
}

axis_dpeer *axis_device_add_peer(axis_device *d, const uint8_t pub[32], const uint8_t psk[32], const axis_endpoint *ep) {
    return axis_device_configure(d, pub, psk, ep, 0);
}
axis_dpeer *axis_device_configure(axis_device *d, const uint8_t pub[32], const uint8_t psk[32], const axis_endpoint *ep, int update) {
    size_t slot = d->npeers;
    for (size_t i = 0; i < d->npeers; i++) {
        if (d->peers[i].removed) { if (!update && slot == d->npeers) slot = i; }
        else if (!memcmp(d->peers[i].hs.pub, pub, 32)) {
            if (!update || ep) return NULL;
            slot = i;
        } else if (psk && !axis_ct_compare(d->peers[i].hs.psk, psk, 32)) return NULL;
    }
    if (slot == d->maxpeers || (update && slot == d->npeers)) return NULL;
    axis_dpeer *p = &d->peers[slot];
    axis_peer hs;
    if (axis_peer_init(&hs, &d->id, pub, psk)) return NULL;
    if (update) cancel_pending(d, p);
    p->hs = hs;
    axis_peer_wipe(&hs);
    admission_key(p->ingress, psk, pub, d->id.pub);
    admission_key(p->egress, psk, d->id.pub, pub);
    if (expand_filter(&p->filter, p->ingress)) return NULL;
    p->removed = 0;
    p->first_biscuit = d->biscuits.next_no;
    if (slot == d->npeers) d->npeers++;
    if (ep) set_ep(p, ep);
    return p;
}

axis_dpeer *axis_device_control(axis_device *d, uint64_t now, int under_load, const uint8_t *msg, size_t len,
                                const axis_endpoint *from, axis_out *out, int *rc) {
    out->len = 0;
    int t = axis_msg_type(msg, len);
    *rc = AXIS_HS_EFORMAT;
    if (t == AXIS_MSG_HELLO) { // stateless: answer with a biscuit, remember nothing
        axis_dpeer *p = candidate(d, msg);
        if (!admitted(p, msg, AXIS_HS1_MAC1)) {
            d->stat_rejected++;
            return *rc = AXIS_HS_EMAC1, NULL;
        }
        uint8_t m1[AXIS_HS1_LEN];
        inner(m1, msg, len, AXIS_HS1_MAC1, d->id.mac1_key);
        if (!cookie_gate(d, now, under_load, p, m1, AXIS_HS1_MAC1, from, out)) return *rc = AXIS_HS_ECOOKIE, NULL;
        uint32_t sidr = ix_new(d);
        if (!sidr || axis_biscuits_rotate(&d->biscuits, now)) return *rc = AXIS_HS_ECRYPTO, NULL;
        *rc = axis_hs2_create(&d->id, &d->biscuits, p - d->peers, sidr, m1, len, out->msg);
        if (*rc) return NULL;
        proof(out->msg + AXIS_HS2_MAC1, p->egress, out->msg, AXIS_HS2_MAC1);
        out->to = *from, out->len = AXIS_HS2_LEN, out->peer = NULL;
        return NULL;
    }
    if (t == AXIS_MSG_RESP) { // initiator: msg3 and the new keys (unconfirmed)
        axis_index_entry *e = ix_find(d, axis_get32(msg + 8));
        if (!e || e->kind != IX_PENDING) return *rc = AXIS_HS_ESTATE, NULL;
        axis_dpeer *p = e->ptr;
        axis_session_keys k;
        if (!admitted(p, msg, AXIS_HS2_MAC1)) return *rc = AXIS_HS_EMAC1, NULL;
        uint8_t m2[AXIS_HS2_LEN], m3[AXIS_HS3_LEN];
        inner(m2, msg, len, AXIS_HS2_MAC1, p->hs.mac1_key);
        if ((*rc = axis_hs2_consume(&d->id, &p->hs, m2, len, m3, &k))) return NULL;
        ix_del(d, k.local_index);
        axis_slot *s = install(d, p, &k, now, 1);
        axis_wipe(&k, sizeof k);
        if (!s) return *rc = AXIS_HS_ECRYPTO, NULL;
        p->next = s, p->conf_pending = 1;
        remember(p, m3, AXIS_HS3_LEN, AXIS_HS3_MAC1);
        resend(p, now, out);
        return NULL; // Still require session key confirmation.
    }
    if (t == AXIS_MSG_CONF) {
        if (!d->biscuits.key_ns || axis_biscuits_rotate(&d->biscuits, now)) return *rc = AXIS_HS_ESTATE, NULL;
        uint8_t m3[AXIS_HS3_LEN];
        inner(m3, msg, len, AXIS_HS3_MAC1, d->id.mac1_key);
        axis_hs3 r;
        if ((*rc = axis_hs3_open(&d->id, &d->biscuits, m3, len, &r))) return NULL;
        axis_session_keys k = {0};
        uint64_t no = r.biscuit_no;
        axis_dpeer *p = r.slot < d->npeers ? &d->peers[r.slot] : NULL;
        int ok = p && no >= p->first_biscuit && admitted(p, msg, AXIS_HS3_MAC1) &&
                 !axis_hs3_finish(&p->hs, &r, &k);
        axis_wipe(&r, sizeof r);
        if (!ok) {
            axis_wipe(&k, sizeof k);
            d->stat_rejected++;
            return *rc = AXIS_HS_EAUTH, NULL;
        }
        axis_index_entry *e = ix_find(d, k.local_index);
        if (!axis_replay_check(&d->biscuit_seen, no)) {
            axis_slot *s = e && e->kind == IX_SLOT ? e->ptr : NULL;
            if (s && s->peer == p && !s->we_initiated && s->accepted_no == no &&
                s->kp.remote_index == k.remote_index && alive(s, now)) confirm(s, from, out);
            axis_wipe(&k, sizeof k);
            return *rc = AXIS_HS_EREPLAY, NULL;
        }
        if (e || !cookie_gate(d, now, under_load, p, m3, AXIS_HS3_MAC1, from, out)) {
            axis_wipe(&k, sizeof k);
            return *rc = e ? AXIS_HS_ESTATE : AXIS_HS_ECOOKIE, NULL;
        }
        axis_slot *s = install(d, p, &k, now, 0);
        axis_wipe(&k, sizeof k);
        if (!s) return *rc = AXIS_HS_ECRYPTO, NULL;
        s->accepted_no = no;
        axis_replay_commit(&d->biscuit_seen, no);
        p->prev = p->cur, p->cur = s, p->token_due = 1; // the initiator proved it holds the key
        set_ep(p, from);                                // authenticated
        confirm(s, from, out);
        return p;
    }
    if (t == AXIS_MSG_RESET) { // the peer lost the session we address with this index (D008)
        uint32_t idx = axis_get32(msg + 4);
        for (size_t i = 0; i < d->npeers; i++) {
            axis_dpeer *p = &d->peers[i];
            for (int k = 0; k < AXIS_PEER_SLOTS; k++) {
                axis_slot *s = &p->slots[k];
                if (!s->in_use || !s->have_token || s->kp.remote_index != idx || axis_ct_compare(s->peer_token, msg + 8, 16)) continue;
                // proven by the token it gave us under the session key: forget its keys, start over now
                p->cur = p->prev = p->next = NULL;
                for (int j = 0; j < AXIS_PEER_SLOTS; j++)
                    if (p->slots[j].in_use && !held(&p->slots[j])) slot_wipe(d, &p->slots[j]);
                cancel_pending(d, p);
                p->attempt_start_ns = 0, p->unanswered_ns = 0;
                initiate(d, p, now, out);
                *rc = AXIS_HS_OK;
                return p;
            }
        }
        return *rc = AXIS_HS_ESTATE, NULL;
    }
    if (t == AXIS_MSG_COOKIE) { // pair-confirmed cookie updates only our next mac2
        axis_index_entry *e = ix_find(d, axis_get32(msg + 4));
        if (!e) return *rc = AXIS_HS_ESTATE, NULL;
        axis_dpeer *p = e->kind == IX_PENDING ? (axis_dpeer *)e->ptr : e->kind == IX_SLOT ? ((axis_slot *)e->ptr)->peer : NULL;
        if (!p || (e->kind == IX_SLOT && !(p->conf_pending && p->next == e->ptr))) return *rc = AXIS_HS_ESTATE, NULL;
        if (!admitted(p, msg, AXIS_COOKIE_LEN - 16)) return *rc = AXIS_HS_EMAC1, NULL;
        uint8_t c[16], k[32];
        challenge_key(k, p->ingress, msg + 8);
        axis_aead a;
        axis_aead_init(&a, k);
        int bad = axis_aead_open(&a, 0, p->sent_mac1, 16, c, msg + 40, 16, msg + 56);
        axis_aead_wipe(&a);
        axis_wipe(k, sizeof k);
        if (bad) { axis_wipe(c, sizeof c); return *rc = AXIS_HS_EAUTH, NULL; }
        memcpy(p->cookie, c, 16), p->cookie_ns = now ? now : 1;
        axis_wipe(c, sizeof c);
        resend(p, now, out); // the same msg1 / msg3, now with mac2
        *rc = AXIS_HS_OK;
        return NULL;
    }
    return NULL;
}

axis_keypair *axis_device_rx(axis_device *d, uint32_t idx, uint64_t now, axis_dpeer **peer) {
    axis_index_entry *e = ix_find(d, idx);
    if (!e || e->kind != IX_SLOT) return NULL;
    axis_slot *s = e->ptr;
    if (!alive(s, now)) return NULL;
    *peer = s->peer;
    atomic_fetch_add_explicit(&s->refs, 1, memory_order_relaxed);
    return &s->kp;
}

void axis_keypair_put(axis_keypair *kp) { atomic_fetch_sub_explicit(&slot_of(kp)->refs, 1, memory_order_release); }

static void maintain(axis_device *d, uint64_t now) {
    if (d->biscuits.key_ns) axis_biscuits_rotate(&d->biscuits, now); // a biscuit key lives <= 2 x 120 s
    if (d->cookie_secret_ns) rotate_cookie_secret(d, now);
    for (size_t i = 0; i < d->npeers; i++) {
        axis_dpeer *p = &d->peers[i];
        for (int k = 0; k < AXIS_PEER_SLOTS; k++) {
            axis_slot *s = &p->slots[k];
            if (!s->in_use || alive(s, now) || held(s)) continue;
            if (p->cur == s) p->cur = NULL; // expired keys are useless: forget them now
            if (p->prev == s) p->prev = NULL;
            if (p->next == s) p->next = NULL, p->conf_pending = 0, end_cookie(p);
            slot_wipe(d, s);
        }
    }
}

void axis_device_rx_ok(axis_device *d, axis_dpeer *p, axis_keypair *kp, const axis_endpoint *from, uint64_t now, int data) {
    if (from) { // NULL: confirm only, the source address is not the peer's (D007 lanes >= 1)
        set_ep(p, from);
        axis_path *q = path_add(p, from, 0, now); // an authenticated source is a live path, as in
        if (q) {                                  // WireGuard's roaming; only probes revive a down one
            if (q->state == AXIS_PATH_CAND) q->state = AXIS_PATH_UP;
            q->seen_ns = now;
        }
    }
    p->unanswered_ns = 0; // the peer is alive
    if (data) p->last_rx_data_ns = now ? now : 1;
    if (p->next && &p->next->kp == kp) { // the responder answered under the new key: confirmed
        p->prev = p->cur, p->cur = p->next, p->next = NULL;
        p->conf_pending = 0, p->attempt_start_ns = 0, p->token_due = 1; end_cookie(p);
    }
}

axis_keypair *axis_device_tx(axis_device *d, axis_dpeer *p, uint64_t now, axis_out *out) {
    out->len = 0;
    if (p->removed) return NULL;
    axis_slot *c = alive(p->cur, now) ? p->cur : NULL;
    int due = !c && !p->conf_pending;
    if (c) {
        uint64_t age = now - c->born_ns;
        due = (c->we_initiated && age >= AXIS_REKEY_AFTER_TIME_NS) || age >= AXIS_TAKEOVER_TIME_NS ||
              axis_keypair_tx_used(&c->kp) >= AXIS_REKEY_AFTER_MESSAGES;
    }
    if (due) initiate(d, p, now, out);
    if (c) { // the caller sends data now
        atomic_fetch_add_explicit(&c->refs, 1, memory_order_relaxed);
        p->last_tx_ns = now;
        if (!p->unanswered_ns) p->unanswered_ns = now ? now : 1;
    }
    // never send under an unconfirmed key: before the responder answers under it, an active
    // attacker could have played the responder, and a later leak of its static key would expose
    // that data (formal/axis_v3.pvm, -DFS -DEARLY_DATA; D005 section 6)
    return c ? &c->kp : NULL;
}

// probes on every path while p has two or more (D008): RTT, validation, loss
static void probe_paths(axis_dpeer *p, axis_slot *c, uint64_t now, axis_emit emit, void *ctx) {
    int n = 0;
    for (int i = 0; i < AXIS_PATHS; i++) n += p->path[i].state != AXIS_PATH_NONE;
    if (n < 2) return;
    for (int i = 0; i < AXIS_PATHS; i++) {
        axis_path *q = &p->path[i];
        if (!q->state) continue;
        uint64_t to = q->srtt_ns ? 3 * q->srtt_ns : AXIS_PROBE_TIMEOUT_NEW_NS;
        if (q->probe_ns && now - q->probe_ns >= (to > AXIS_PROBE_TIMEOUT_MIN_NS ? to : AXIS_PROBE_TIMEOUT_MIN_NS)) {
            q->probe_ns = 0, q->lost++;
            if (q->lost >= AXIS_PROBE_LOST && q->state == AXIS_PATH_UP) {
                q->state = AXIS_PATH_DOWN;
                if (ep_eq(&q->ep, &p->ep)) p->switches++;
            }
            if (q->lost >= AXIS_PATH_FORGET && !q->cfg) { path_forget(p, q); continue; }
        }
        if (!q->probe_ns && now >= q->next_ns) {
            axis_out o;
            if (axis_randombytes((uint8_t *)&q->probe_id, 8)) continue;
            frame_out(c, &q->ep, FR_PROBE, (const uint8_t *)&q->probe_id, 8, &o);
            q->probe_ns = now ? now : 1, q->next_ns = now + AXIS_PROBE_NS;
            emit(ctx, &o);
        }
    }
}

static void peer_tick(axis_device *d, axis_dpeer *p, uint64_t now, axis_emit emit, void *ctx) {
    axis_out o;
    o.len = 0;
    if (!p->hs.stage && !p->conf_pending) { // no handshake in flight: liveness of the current key
        if (!p->have_ep) return;
        axis_slot *c = alive(p->cur, now) ? p->cur : NULL;
        if (c) probe_paths(p, c, now, emit, ctx);
        if (c && p->token_due) token_out(d, c, dest(p), &o), emit(ctx, &o), p->token_due = 0, p->last_tx_ns = now, o.len = 0;
        if (p->keepalive_ns && now - p->last_tx_ns >= p->keepalive_ns) {
            // persistent keepalive behaves like data: no key (or a key due for rekey) => handshake
            if (!c || (c->we_initiated && now - c->born_ns >= AXIS_REKEY_AFTER_TIME_NS) || now - c->born_ns >= AXIS_TAKEOVER_TIME_NS) {
                initiate(d, p, now, &o);
                if (o.len) { p->last_tx_ns = now; emit(ctx, &o); return; }
            }
            if (c) token_out(d, c, dest(p), &o), p->last_tx_ns = now, emit(ctx, &o);
            return;
        }
        if (!c) return;
        if (p->unanswered_ns && now - p->unanswered_ns >= AXIS_KEEPALIVE_NS + AXIS_REKEY_TIMEOUT_NS) {
            p->unanswered_ns = 0; // data went out for 15 s and nothing came back: new handshake
            initiate(d, p, now, &o);
            emit(ctx, &o);
            return;
        }
        if (p->last_rx_data_ns > p->last_tx_ns && now - p->last_rx_data_ns >= AXIS_KEEPALIVE_NS) {
            token_out(d, c, dest(p), &o); // passive keepalive (carrying our token): not data, arms no timer
            p->last_tx_ns = now;
            emit(ctx, &o);
        }
        return;
    }
    if (now - p->last_sent_ns < AXIS_REKEY_TIMEOUT_NS) return;
    if (now - p->attempt_start_ns >= AXIS_REKEY_ATTEMPT_TIME_NS) { // give up until there is data again
        cancel_pending(d, p);
        p->attempt_start_ns = 0;
        return;
    }
    if (p->conf_pending) resend(p, now, &o); // msg3 lost, or its confirmation lost
    else initiate(d, p, now, &o);           // no msg2: a fresh msg1
    emit(ctx, &o);
}

void axis_device_tick(axis_device *d, uint64_t now, axis_emit emit, void *ctx) {
    if (!d->start_ns) d->start_ns = now ? now : 1;
    maintain(d, now);
    for (size_t i = 0; i < d->npeers; i++) if (!d->peers[i].removed) peer_tick(d, &d->peers[i], now, emit, ctx);
}

int axis_device_add_path(axis_device *d, axis_dpeer *p, const axis_endpoint *ep) {
    (void)d;
    return path_add(p, ep, 1, 0) ? 0 : -1;
}

int axis_device_paths(axis_device *d, axis_dpeer *p, int dup, axis_endpoint *pri, axis_endpoint *sec) {
    (void)d;
    if (!p->have_ep) return 0;
    *pri = *dest(p);
    axis_path *b = dup ? path_best(p, pri) : NULL;
    if (b) *sec = b->ep;
    return b ? 2 : 1;
}

void axis_device_frame(axis_device *d, axis_dpeer *p, axis_keypair *kp, const uint8_t *f, size_t len, const axis_endpoint *from,
                       uint64_t now, axis_out *out) {
    (void)d;
    out->len = 0;
    if (!axis_is_frame(f, len)) return;
    axis_slot *s = slot_of(kp);
    axis_path *q = from ? path_add(p, from, 0, now) : NULL; // probes travel every path: learn it, do not roam to it
    if (q && q->state == AXIS_PATH_CAND) q->state = AXIS_PATH_UP;
    if (q) q->seen_ns = now;
    if (f[1] == FR_TOKEN && len == 18) memcpy(s->peer_token, f + 2, 16), s->have_token = 1;
    else if (f[1] == FR_PROBE && len == 10 && from) frame_out(s, from, FR_PROBE_ACK, f + 2, 8, out); // answer on the path it came by
    else if (f[1] == FR_PROBE_ACK && len == 10)
        for (int i = 0; i < AXIS_PATHS; i++) {
            q = &p->path[i];
            if (!q->state || !q->probe_ns || memcmp(&q->probe_id, f + 2, 8)) continue;
            uint64_t rtt = now - q->probe_ns ? now - q->probe_ns : 1;
            q->srtt_ns = q->srtt_ns ? (7 * q->srtt_ns + rtt) / 8 : rtt;
            q->probe_ns = 0, q->lost = 0, q->state = AXIS_PATH_UP, q->seen_ns = now;
        }
}

void axis_device_unknown(axis_device *d, uint32_t idx, const axis_endpoint *from, uint64_t now, axis_out *out) {
    out->len = 0;
    if (!d->start_ns) d->start_ns = now ? now : 1;
    if (now - d->start_ns >= AXIS_RESET_WINDOW_NS || !from) return; // after that no old session can exist: stay silent
    if (now - d->reset_ns >= 1000000000ULL) d->reset_ns = now, d->reset_n = 0;
    if (++d->reset_n > 100) return; // per second
    uint8_t *r = out->msg;
    r[0] = AXIS_MSG_RESET, r[1] = AXIS_PROTOCOL_VERSION, r[2] = r[3] = 0;
    r[4] = (uint8_t)idx, r[5] = (uint8_t)(idx >> 8), r[6] = (uint8_t)(idx >> 16), r[7] = (uint8_t)(idx >> 24);
    token_of(d, idx, r + 8);
    out->len = AXIS_RESET_LEN, out->to = *from, out->peer = NULL;
}
