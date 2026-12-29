// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Kernel data path core (D012), shared by the Linux, Windows and macOS drivers: see kcore.h.
#include <string.h>
#include "kcore.h"
#include "kc_os.h"

static void wipe(void *p, size_t n) {
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

static uint32_t le32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; } // little-endian hosts
static uint64_t le64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }  // as in memory

static uint32_t be32(const uint8_t *p) { return kc_bswap32(rd32(p)); }

// ---- endpoints ----
static int ep_get(kc_ep *e, axis_kif_ep *o) {
    uint64_t w[sizeof e->w / 8];
    uint32_t s = kc_ld32(&e->seq);
    for (size_t i = 0; i < sizeof w / 8; i++) w[i] = kc_ld64(&e->w[i]);
    memcpy(o, w, sizeof *o);
    return !(s & 1) && kc_ld32(&e->seq) == s && o->port;
}
static int ep_put(kc_ep *e, const axis_kif_ep *v) { // 0: another writer is at it
    uint64_t w[sizeof e->w / 8];
    uint32_t s;
    if (kc_xchg32(&e->busy, 1)) return 0;
    s = kc_ld32(&e->seq);
    memcpy(w, v, sizeof w);
    kc_st32(&e->seq, s + 1);
    for (size_t i = 0; i < sizeof w / 8; i++) kc_st64(&e->w[i], w[i]);
    kc_st32(&e->seq, s + 2);
    kc_st32(&e->busy, 0);
    return 1;
}
int kc_peer_ep(kc *k, int pi, axis_kif_ep *ep) { return ep_get(&k->peer[pi].ep, ep); }

// ---- inner addresses ----
static kc_addr addr_at(const uint8_t *p, int v6) {
    kc_addr a = { .hi = (uint64_t)be32(p) << 32, .v6 = (uint32_t)v6 };
    if (v6) a.hi |= be32(p + 4), a.lo = (uint64_t)be32(p + 8) << 32 | be32(p + 12);
    return a;
}
static uint64_t mask64(uint32_t bits) { return !bits ? 0 : bits >= 64 ? ~0ull : ~0ull << (64 - bits); }

uint32_t kc_ip_len(const uint8_t *ip, uint32_t len) {
    uint32_t n;
    if (len >= 20 && ip[0] >> 4 == 4) n = (uint32_t)ip[2] << 8 | ip[3];
    else if (len >= 40 && ip[0] >> 4 == 6) n = 40 + ((uint32_t)ip[4] << 8 | ip[5]);
    else return 0;
    return n < 20 || n > len ? 0 : n;
}

#define KP_HEAD ((sizeof(kc_kp) + 63) & ~(size_t)63)
static size_t kp_size(uint32_t ncpu) { return KP_HEAD + 2 * (size_t)ncpu * sizeof(axis_aead); }

static kc_kp *kp_new(const uint8_t tx[32], const uint8_t rx[32], uint32_t lidx, uint32_t ridx) {
    uint32_t ncpu = kc_os_ncpu(), c;
    kc_kp *kp = kc_os_alloc(kp_size(ncpu));
    int bad = 1;
    if (!kp) return NULL;
    kp->ncpu = ncpu;
    kp->tx = (axis_aead *)((uint8_t *)kp + KP_HEAD);
    kp->rx = kp->tx + ncpu;
    KC_SIMD(bad = axis_keypair_init(&kp->kp, tx, rx, lidx, ridx, 0));
    if (bad) {
        kc_os_free(kp, kp_size(ncpu));
        return NULL;
    }
    for (c = 0; c < ncpu; c++) axis_aead_copy(&kp->tx[c], &kp->kp.tx), axis_aead_copy(&kp->rx[c], &kp->kp.rx);
    return kp;
}

void kc_kp_free(kc_kp *kp) {
    uint32_t c;
    if (!kp) return;
    for (c = 0; c < kp->ncpu; c++) axis_aead_wipe(&kp->tx[c]), axis_aead_wipe(&kp->rx[c]);
    axis_keypair_wipe(&kp->kp);
    kc_os_free(kp, kp_size(kp->ncpu));
}

static kc_kp *find_key(kc_peer *p, uint32_t lidx) {
    for (int j = 0; j < KC_KEYS; j++) {
        kc_kp *kp = kc_ldp(&p->key[j]);
        if (kp && kp->kp.local_index == lidx) return kp;
    }
    return NULL;
}

void kc_reset(kc *k) {
    // Chain detached keys on the unused retirement link before handing
    // them to the OS. Kernel stack consumption stays independent of capacity.
    kc_kp *gone = NULL;
    kc_wtok t = kc_os_wlock(k);
    for (int i = 0; i < KC_PEERS; i++) {
        kc_peer *p = &k->peer[i];
        kc_st32(&p->naip, 0);
        kc_stp(&p->tx, NULL);
        for (int j = 0; j < KC_KEYS; j++) {
            kc_kp *kp = kc_ldp(&p->key[j]);
            if (kp) { kp->os_link[0] = gone; gone = kp; }
            kc_stp(&p->key[j], NULL);
        }
        while (!ep_put(&p->ep, &(axis_kif_ep){ .port = 0 })) {}
        p->tx_packets = p->tx_bytes = p->rx_packets = p->rx_bytes = p->tx_nokey = p->rx_data = 0;
    }
    kc_st32(&k->last_peer, 0);
    kc_os_wunlock(k, t);
    while (gone) {
        kc_kp *next = gone->os_link[0];
        kc_os_retire(k, gone);
        gone = next;
    }
}

static int set_peer(kc *k, const axis_kif_peer *m) {
    kc_peer *p;
    uint32_t n = 0;
    kc_wtok t;
    if (m->peer >= KC_PEERS || m->naip > AXIS_KIF_AIPS) return -KC_EINVAL;
    p = &k->peer[m->peer];
    t = kc_os_wlock(k);
    kc_st32(&p->naip, 0);
    kc_os_aip_sync(k);
    for (uint32_t i = 0; i < m->naip; i++) {
        uint32_t c = m->aip[i].cidr;
        int v6 = m->aip[i].family == 6;
        if ((!v6 && m->aip[i].family != 4) || c > (v6 ? 128u : 32u)) continue;
        p->aip[n].net = addr_at(m->aip[i].addr, v6);
        p->aip[n].hi = mask64(c), p->aip[n].lo = mask64(c > 64 ? c - 64 : 0);
        p->aip[n++].bits = c;
    }
    kc_st32(&p->naip, n);
    if (n && m->peer > k->last_peer) kc_st32(&k->last_peer, m->peer);
    if (m->ep[0].port) while (!ep_put(&p->ep, &m->ep[0])) {}
    kc_os_wunlock(k, t);
    if (m->ep[0].port) kc_os_ep_changed(k, (int)m->peer);
    return 0;
}

static int add_key(kc *k, axis_kif_key *m) {
    kc_kp *kp, *old;
    kc_peer *p;
    int slot = -1, j;
    kc_wtok t;
    if (m->peer >= KC_PEERS) return -KC_EINVAL;
    kp = kp_new(m->tx, m->rx, m->local_index, m->remote_index);
    wipe(m->tx, sizeof m->tx), wipe(m->rx, sizeof m->rx);
    if (!kp) return -KC_ENOMEM;
    p = &k->peer[m->peer];
    t = kc_os_wlock(k);
    for (j = 0; j < KC_KEYS && slot < 0; j++) // a free slot, else one that is not sending
        if (!kc_ldp(&p->key[j])) slot = j;
    for (j = 0; j < KC_KEYS && slot < 0; j++)
        if (kc_ldp(&p->key[j]) != kc_ldp(&p->tx)) slot = j;
    old = kc_ldp(&p->key[slot]);
    kc_stp(&p->key[slot], kp);
    if (m->peer > k->last_peer) kc_st32(&k->last_peer, m->peer);
    kc_os_wunlock(k, t);
    if (old) kc_os_retire(k, old);
    return 0;
}

static int set_tx(kc *k, const axis_kif_txkey *m) {
    int err = 0;
    kc_wtok t;
    if (m->peer >= KC_PEERS) return -KC_EINVAL;
    t = kc_os_wlock(k);
    if (!m->local_index) // no send key: data waits for a handshake (counted as tx_nokey)
        kc_stp(&k->peer[m->peer].tx, NULL);
    else {
        kc_kp *kp = find_key(&k->peer[m->peer], m->local_index);
        if (kp) kc_stp(&k->peer[m->peer].tx, kp);
        else err = -KC_ENOENT;
    }
    kc_os_wunlock(k, t);
    return err;
}

static int del_key(kc *k, const axis_kif_txkey *m) {
    kc_kp *gone = NULL;
    kc_wtok t = kc_os_wlock(k);
    for (int i = 0; i < KC_PEERS && !gone; i++)
        for (int j = 0; j < KC_KEYS && !gone; j++) {
            kc_peer *p = &k->peer[i];
            kc_kp *kp = kc_ldp(&p->key[j]);
            if (!kp || kp->kp.local_index != m->local_index) continue;
            if (kc_ldp(&p->tx) == kp) kc_stp(&p->tx, NULL);
            kc_stp(&p->key[j], NULL);
            gone = kp;
        }
    kc_os_wunlock(k, t);
    if (!gone) return -KC_ENOENT;
    kc_os_retire(k, gone);
    return 0;
}

static int get_peer(kc *k, const axis_kif_txkey *m, axis_kif_stats *o) {
    kc_peer *p;
    if (m->peer >= KC_PEERS) return -KC_EINVAL;
    p = &k->peer[m->peer];
    memset(o, 0, sizeof *o);
    o->keys = KC_KEYS;
    o->tx_packets = kc_ld64(&p->tx_packets), o->tx_bytes = kc_ld64(&p->tx_bytes);
    o->rx_packets = kc_ld64(&p->rx_packets), o->rx_bytes = kc_ld64(&p->rx_bytes);
    o->tx_nokey = kc_ld64(&p->tx_nokey), o->rx_data = kc_ld64(&p->rx_data);
    if (!ep_get(&p->ep, &o->ep)) memset(&o->ep, 0, sizeof o->ep);
    return 0;
}

// One D011 command. body may be changed (key material is wiped); reply / rlen: GET_PEER only.
int kc_cmd(kc *k, int cmd, void *body, uint32_t len, void *reply, uint32_t *rlen) {
#define NEED(T) if (len < sizeof(T)) return -KC_EINVAL
    switch (cmd) {
    case AXIS_KIF_SET_DEV: { // a service starts: it holds no keys yet, so neither do we
        const axis_kif_dev *m = body;
        NEED(axis_kif_dev);
        if (m->version != AXIS_KIF_VERSION) return -KC_EINVAL;
        if (!m->port) return 0;
        kc_reset(k);
        return kc_os_bind(k, m->port);
    }
    case AXIS_KIF_SET_PEER: NEED(axis_kif_peer); return set_peer(k, body);
    case AXIS_KIF_ADD_KEY: NEED(axis_kif_key); return add_key(k, body);
    case AXIS_KIF_SET_TX: NEED(axis_kif_txkey); return set_tx(k, body);
    case AXIS_KIF_DEL_KEY: NEED(axis_kif_txkey); return del_key(k, body);
    case AXIS_KIF_SEND: {
        const axis_kif_send *m = body;
        const uint32_t hd = (uint32_t)offsetof(axis_kif_send, data);
        if (len < hd || m->len > AXIS_KIF_DATA_MAX || len < hd + m->len || !m->to.port) return -KC_EINVAL;
        return kc_os_send(k, &m->to, m->data, m->len);
    }
    case AXIS_KIF_GET_PEER: {
        axis_kif_txkey m;
        NEED(axis_kif_txkey);
        if (!reply || !rlen || *rlen < sizeof(axis_kif_stats)) return -KC_EINVAL;
        memcpy(&m, body, sizeof m); // body and reply may share a buffer
        *rlen = sizeof(axis_kif_stats);
        return get_peer(k, &m, reply);
    }
    }
#undef NEED
    return -KC_EINVAL;
}

static int owner(kc *k, const kc_addr *a) { // longest prefix across every peer
    uint32_t best = 0;
    int pi = -1;
    for (uint32_t i = 0, last = kc_ld32(&k->last_peer); i <= last; i++) {
        const kc_peer *p = &k->peer[i];
        uint32_t n = kc_ld32(&p->naip);
        for (uint32_t j = 0; j < n; j++)
            if (!((a->hi ^ p->aip[j].net.hi) & p->aip[j].hi) && !((a->lo ^ p->aip[j].net.lo) & p->aip[j].lo) &&
                a->v6 == p->aip[j].net.v6 && (pi < 0 || p->aip[j].bits > best))
                pi = (int)i, best = p->aip[j].bits;
    }
    return pi;
}

// Spec 8: the inner source's longest prefix, across every peer, must belong to this one.
// Its own full address is final: nothing is longer.
static int owns_source(kc *k, const kc_peer *p, const uint8_t *ip) {
    int v6 = ip[0] >> 4 == 6;
    kc_addr a = addr_at(ip + (v6 ? 8 : 12), v6);
    uint32_t n = kc_ld32(&p->naip), full = v6 ? 128 : 32;
    for (uint32_t j = 0; j < n; j++)
        if (p->aip[j].bits == full && p->aip[j].net.v6 == a.v6 && p->aip[j].net.hi == a.hi && p->aip[j].net.lo == a.lo) return 1;
    return owner(k, &a) == p - k->peer;
}

int kc_peer_of(kc *k, const uint8_t *ip, uint32_t len) {
    int v6 = len >= 40 && ip[0] >> 4 == 6;
    kc_addr a;
    if (!v6 && (len < 20 || ip[0] >> 4 != 4)) return -1;
    a = addr_at(ip + (v6 ? 24 : 16), v6);
    return owner(k, &a);
}

int kc_peer_ready(kc *k, int pi) {
    kc_peer *p = &k->peer[pi];
    axis_kif_ep ep;
    if (kc_ldp(&p->tx) && ep_get(&p->ep, &ep)) return 1;
    kc_add64(&p->tx_nokey, 1); // the service sees this rise and starts a handshake (D011)
    return 0;
}

// Seals n packets of one peer on lane; returns how many, and where they go.
size_t kc_seal(kc *k, unsigned slot, int pi, unsigned lane, axis_buf *b, size_t n, axis_kif_ep *to) {
    kc_peer *p = &k->peer[pi];
    kc_kp *kp = kc_ldp(&p->tx);
    uint64_t bytes = 0;
    size_t r = 0;
    if (!kp || !ep_get(&p->ep, to)) {
        kc_add64(&p->tx_nokey, n);
        return 0;
    }
    KC_SIMD(r = axis_seal_batch_on(&kp->kp, &kp->tx[slot], lane, b, n));
    for (size_t i = 0; i < r; i++) bytes += b[i].len;
    kc_add64(&p->tx_packets, r);
    kc_add64(&p->tx_bytes, bytes);
    return r;
}

static void open_one(kc *k, unsigned slot, kc_rx *x) {
    uint8_t *w = x->w, st = AXIS_EINDEX;
    uint32_t lidx, n = x->len < AXIS_KIF_DATA_MAX ? x->len : AXIS_KIF_DATA_MAX;
    kc_peer *p = NULL;
    kc_kp *kp = NULL;
    axis_buf b;
    axis_kif_ep ep;
    x->verdict = KC_RX_BAD;
    if (x->len < 4 || w[1] != AXIS_PROTOCOL_VERSION || w[2] || w[3]) return;
    if (w[0] != AXIS_MSG_DATA) { // handshakes, cookies, RESET: the service's (D011)
        kc_add64(&k->rx_other, 1);
        kc_os_event(k, AXIS_KIF_EV_RAW, 0, &x->from, w, n);
        x->verdict = KC_RX_TAKEN;
        return;
    }
    if (x->len < AXIS_OVERHEAD || w[15] >= AXIS_LANES) {
        kc_add64(&k->rx_bad, 1);
        return;
    }
    lidx = le32(w + 4);
    for (uint32_t i = 0, last = kc_ld32(&k->last_peer); i <= last && !kp; i++)
        if ((kp = find_key(&k->peer[i], lidx))) p = &k->peer[i];
    if (!kp) { // an index we do not hold: maybe a RESET's trigger (the service reads the header)
        kc_add64(&k->rx_other, 1);
        kc_os_event(k, AXIS_KIF_EV_RAW, 0, &x->from, w, n);
        x->verdict = KC_RX_TAKEN;
        return;
    }
    x->lane = w[15];
    x->seq = le64(w + 8) & AXIS_SEQ_MASK; // in the clear; trusted only once the packet opens
    b.data = w, b.len = x->len, b.cap = x->len;
    if (!axis_open_batch_on(&kp->kp, &kp->rx[slot], &b, 1, &st)) {
        kc_add64(st == AXIS_EAUTH ? &k->rx_auth : &k->rx_bad, 1);
        x->verdict = st == AXIS_EAUTH ? KC_RX_AUTH : KC_RX_BAD;
        return;
    }
    if (!kc_xchg32(&kp->used, 1)) kc_os_event(k, AXIS_KIF_EV_KEY_USED, lidx, &x->from, NULL, 0); // key confirmation
    kc_add64(&p->rx_packets, 1);
    // Control frames can cross any path. Only lane-0 DATA may roam (§8.5).
    if (x->lane == 0 && (!b.len || w[AXIS_HDR_LEN] != 0) &&
        (!ep_get(&p->ep, &ep) || memcmp(&ep, &x->from, sizeof ep)) && ep_put(&p->ep, &x->from))
        kc_os_ep_changed(k, (int)(p - k->peer));
    if (b.len == 0 || w[AXIS_HDR_LEN] == 0) { // keepalive or control frame: the service's
        kc_add64(&k->rx_frames, 1);
        if (!x->lane || b.len)
            kc_os_event(k, AXIS_KIF_EV_FRAME, lidx, &x->from, w + AXIS_HDR_LEN, (uint32_t)b.len);
        x->verdict = KC_RX_TAKEN;
        return;
    }
    kc_add64(&p->rx_data, 1);
    x->pl = kc_ip_len(w + AXIS_HDR_LEN, (uint32_t)b.len);
    if (!x->pl || !owns_source(k, p, w + AXIS_HDR_LEN)) {
        kc_add64(&k->rx_bad, 1); // not IP, or a source another peer owns
        return;
    }
    kc_add64(&p->rx_bytes, x->len);
    x->verdict = KC_RX_DELIVER;
}

void kc_open(kc *k, unsigned slot, kc_rx *r, size_t n) {
    for (size_t i = 0; i < n; i++) r[i].verdict = KC_RX_BAD;
    KC_SIMD(for (size_t i = 0; i < n; i++) open_one(k, slot, &r[i]));
}

// One flow keeps one lane on both ends (D006 / D007): a hash of addresses, protocol and ports.
uint8_t kc_flow_lane(const uint8_t *ip, uint32_t len) { // the caller found a peer: the whole IP header is there
    int v6 = ip[0] >> 4 == 6;
    uint32_t end = v6 ? 40 : 20, l4 = v6 ? 40 : (ip[0] & 15) * 4u, h = ip[v6 ? 6 : 9];
    int ports = (h == 6 || h == 17) && len >= l4 + 4;
    for (uint32_t i = v6 ? 8 : 12; i < end; i += 4) h = (h ^ rd32(ip + i)) * 0x9E3779B1u, h ^= h >> 15;
    if (ports) h = (h ^ rd32(ip + l4)) * 0x9E3779B1u, h ^= h >> 15;
    return (uint8_t)(1 + h % (AXIS_LANES - 1));
}
