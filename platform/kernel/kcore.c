// SPDX-License-Identifier: MIT OR GPL-2.0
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
        kc_st64(&p->ep, 0);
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
    uint32_t n = 0, a;
    int moved = 0;
    kc_wtok t;
    if (m->peer >= KC_PEERS || m->naip > AXIS_KIF_AIPS) return -KC_EINVAL;
    p = &k->peer[m->peer];
    t = kc_os_wlock(k);
    kc_st32(&p->naip, 0);
    kc_os_aip_sync(k);
    for (uint32_t i = 0; i < m->naip; i++) {
        uint32_t c = m->aip[i].cidr;
        if (m->aip[i].family != 4 || c > 32) continue; // IPv4 in this phase
        p->aip[n].mask = c ? ~0u << (32 - c) : 0;
        p->aip[n].addr = kc_bswap32(rd32(m->aip[i].addr)) & p->aip[n].mask;
        n++;
    }
    kc_st32(&p->naip, n);
    if (n && m->peer > k->last_peer) kc_st32(&k->last_peer, m->peer);
    if (m->ep[0].family == 4) {
        a = rd32(m->ep[0].addr);
        kc_st64(&p->ep, kc_ep(a, m->ep[0].port));
        moved = 1;
    }
    kc_os_wunlock(k, t);
    if (moved) kc_os_ep_changed(k, (int)m->peer);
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
    uint64_t ep;
    if (m->peer >= KC_PEERS) return -KC_EINVAL;
    p = &k->peer[m->peer];
    memset(o, 0, sizeof *o);
    o->keys = KC_KEYS;
    o->tx_packets = kc_ld64(&p->tx_packets), o->tx_bytes = kc_ld64(&p->tx_bytes);
    o->rx_packets = kc_ld64(&p->rx_packets), o->rx_bytes = kc_ld64(&p->rx_bytes);
    o->tx_nokey = kc_ld64(&p->tx_nokey), o->rx_data = kc_ld64(&p->rx_data);
    ep = kc_ld64(&p->ep);
    if (ep) {
        uint32_t a = kc_ep_addr(ep);
        o->ep.family = 4, o->ep.port = kc_ep_port(ep);
        memcpy(o->ep.addr, &a, 4);
    }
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
        if (len < hd || m->len > AXIS_KIF_DATA_MAX || len < hd + m->len || m->to.family != 4) return -KC_EINVAL;
        return kc_os_send(k, rd32(m->to.addr), m->to.port, m->data, m->len);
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

int kc_peer_of(kc *k, uint32_t dst) {
    uint32_t h = kc_bswap32(dst), best = 0;
    int pi = -1;
    for (uint32_t i = 0, last = kc_ld32(&k->last_peer); i <= last; i++) {
        const kc_peer *p = &k->peer[i];
        uint32_t n = kc_ld32(&p->naip);
        for (uint32_t j = 0; j < n; j++)
            if (((h ^ p->aip[j].addr) & p->aip[j].mask) == 0 && (pi < 0 || p->aip[j].mask > best))
                pi = (int)i, best = p->aip[j].mask;
    }
    return pi;
}

// Spec 8: the inner source's longest prefix, across every peer, must belong to this one.
// Its own /32 is final: nothing is longer.
static int owns_source(kc *k, const kc_peer *p, uint32_t src) {
    uint32_t h = kc_bswap32(src), n = kc_ld32(&p->naip);
    for (uint32_t j = 0; j < n; j++)
        if (p->aip[j].mask == ~0u && p->aip[j].addr == h) return 1;
    return kc_peer_of(k, src) == p - k->peer;
}

int kc_peer_ready(kc *k, int pi) {
    kc_peer *p = &k->peer[pi];
    if (kc_ldp(&p->tx) && kc_ld64(&p->ep)) return 1;
    kc_add64(&p->tx_nokey, 1); // the service sees this rise and starts a handshake (D011)
    return 0;
}

// Seals n packets of one peer on lane; returns how many, and where they go.
size_t kc_seal(kc *k, unsigned slot, int pi, unsigned lane, axis_buf *b, size_t n, uint32_t *addr, uint16_t *port) {
    kc_peer *p = &k->peer[pi];
    kc_kp *kp = kc_ldp(&p->tx);
    uint64_t ep = kc_ld64(&p->ep), bytes = 0;
    size_t r = 0;
    if (!kp || !ep) {
        kc_add64(&p->tx_nokey, n);
        return 0;
    }
    KC_SIMD(r = axis_seal_batch_on(&kp->kp, &kp->tx[slot], lane, b, n));
    for (size_t i = 0; i < r; i++) bytes += b[i].len;
    kc_add64(&p->tx_packets, r);
    kc_add64(&p->tx_bytes, bytes);
    *addr = kc_ep_addr(ep), *port = kc_ep_port(ep);
    return r;
}

static void open_one(kc *k, unsigned slot, kc_rx *x) {
    uint8_t *w = x->w, st = AXIS_EINDEX;
    uint32_t lidx, n = x->len < AXIS_KIF_DATA_MAX ? x->len : AXIS_KIF_DATA_MAX;
    kc_peer *p = NULL;
    kc_kp *kp = NULL;
    axis_buf b;
    uint64_t ep;
    x->verdict = KC_RX_BAD;
    if (x->len < 4 || w[1] != AXIS_PROTOCOL_VERSION || w[2] || w[3]) return;
    if (w[0] != AXIS_MSG_DATA) { // handshakes, cookies, RESET: the service's (D011)
        kc_add64(&k->rx_other, 1);
        kc_os_event(k, AXIS_KIF_EV_RAW, 0, x->src, x->sport, w, n);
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
        kc_os_event(k, AXIS_KIF_EV_RAW, 0, x->src, x->sport, w, n);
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
    if (!kc_xchg32(&kp->used, 1)) kc_os_event(k, AXIS_KIF_EV_KEY_USED, lidx, x->src, x->sport, NULL, 0); // key confirmation
    kc_add64(&p->rx_packets, 1);
    // Control frames can cross any path. Only lane-0 DATA may roam (§8.5).
    ep = kc_ep(x->src, x->sport);
    if (x->lane == 0 && (!b.len || w[AXIS_HDR_LEN] != 0) && kc_ld64(&p->ep) != ep) {
        kc_st64(&p->ep, ep);
        kc_os_ep_changed(k, (int)(p - k->peer));
    }
    if (b.len == 0 || w[AXIS_HDR_LEN] == 0) { // keepalive or control frame: the service's
        kc_add64(&k->rx_frames, 1);
        if (!x->lane || b.len)
            kc_os_event(k, AXIS_KIF_EV_FRAME, lidx, x->src, x->sport, w + AXIS_HDR_LEN, (uint32_t)b.len);
        x->verdict = KC_RX_TAKEN;
        return;
    }
    kc_add64(&p->rx_data, 1);
    if (b.len < 20 || (w[AXIS_HDR_LEN] >> 4) != 4 || !owns_source(k, p, rd32(w + AXIS_HDR_LEN + 12))) {
        kc_add64(&k->rx_bad, 1); // not IPv4, or a source another peer owns
        return;
    }
    memcpy(&x->pl, w + AXIS_HDR_LEN + 2, 2); // pl is 0 above: the low half on little-endian hosts
    x->pl = kc_bswap16((uint16_t)x->pl);
    if (x->pl < 20 || x->pl > b.len) {
        kc_add64(&k->rx_bad, 1);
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
uint8_t kc_flow_lane(const uint8_t *ip, uint32_t len) {
    uint32_t h = rd32(ip + 12) * 0x9E3779B1u ^ rd32(ip + 16) * 0x85EBCA77u ^ ip[9];
    uint32_t hl = (ip[0] & 15) * 4u;
    if ((ip[9] == 6 || ip[9] == 17) && len >= hl + 4) h ^= rd32(ip + hl) * 0xC2B2AE3Du;
    h ^= h >> 15;
    return (uint8_t)(1 + h % (AXIS_LANES - 1));
}
