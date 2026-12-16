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
    kc_kp *gone[KC_PEERS * KC_KEYS];
    int n = 0;
    kc_wtok t = kc_os_wlock(k);
    kc_st32(&k->npeers, 0);
    for (int i = 0; i < KC_PEERS; i++) {
        kc_peer *p = &k->peer[i];
        kc_st32(&p->naip, 0);
        kc_stp(&p->tx, NULL);
        for (int j = 0; j < KC_KEYS; j++) {
            kc_kp *kp = kc_ldp(&p->key[j]);
            if (kp) gone[n++] = kp;
            kc_stp(&p->key[j], NULL);
        }
        axis_kif_ep empty = { 0 };
        kc_write_ep(k, p, &empty);
        p->tx_packets = p->tx_bytes = p->rx_packets = p->rx_bytes = p->tx_nokey = p->rx_data = 0;
    }
    kc_os_aip_sync(k); // wait out old readers before slots can be reused
    kc_os_wunlock(k, t);
    while (n) kc_os_retire(k, gone[--n]);
}

static int set_peer(kc *k, const axis_kif_peer *m, int edit) {
    kc_peer *p;
    kc_wtok t;
    if (m->peer >= KC_PEERS || m->naip > AXIS_KIF_AIPS ||
        (m->ep[0].family && m->ep[0].family != 4 && m->ep[0].family != 6)) return -KC_EINVAL;
    for (uint32_t i = 0; i < m->naip; i++) {
        const axis_kif_prefix *x = &m->aip[i];
        if ((x->family != 4 && x->family != 6) || x->cidr > (x->family == 4 ? 32u : 128u)) return -KC_EINVAL;
    }
    p = &k->peer[m->peer];
    t = kc_os_wlock(k);
    // Managed peers have disjoint prefixes. First close admission and wait
    // for old producers. Invalidate their queued plaintext before reusing a slot.
    if (edit) {
        kc_st32(&p->naip, 0);
        kc_os_aip_sync(k);
        kc_st32(&p->generation, kc_ld32(&p->generation) + 1);
        if (!m->naip) {
            axis_kif_ep empty = { 0 };
            kc_stp(&p->tx, NULL);
            for (int j = 0; j < KC_KEYS; j++) {
                kc_kp *kp = kc_ldp(&p->key[j]);
                kc_stp(&p->key[j], NULL);
                if (kp) kc_os_retire(k, kp);
            }
            kc_write_ep(k, p, &empty);
        }
        kc_os_aip_sync(k);
        if (!m->naip) {
            p->tx_packets = p->tx_bytes = p->rx_packets = p->rx_bytes = p->tx_nokey = p->rx_data = 0;
            kc_os_wunlock(k, t);
            return 0;
        }
    }
    // Prefix ownership stays fixed on ordinary SET_PEER. Roaming must
    // never temporarily expose a more specific route to a default-route peer.
    if (kc_ld32(&p->naip)) {
        if (kc_ld32(&p->naip) != m->naip || memcmp(p->aip, m->aip, m->naip * sizeof *p->aip)) {
            kc_os_wunlock(k, t);
            return -KC_EINVAL;
        }
    } else {
        memcpy(p->aip, m->aip, m->naip * sizeof *p->aip);
        kc_st32(&p->naip, m->naip);
        if (kc_ld32(&k->npeers) <= m->peer) kc_st32(&k->npeers, m->peer + 1);
    }
    if (m->ep[0].family) kc_write_ep(k, p, &m->ep[0]);
    kc_os_wunlock(k, t);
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
    o->tx_packets = kc_ld64(&p->tx_packets), o->tx_bytes = kc_ld64(&p->tx_bytes);
    o->rx_packets = kc_ld64(&p->rx_packets), o->rx_bytes = kc_ld64(&p->rx_bytes);
    o->tx_nokey = kc_ld64(&p->tx_nokey), o->rx_data = kc_ld64(&p->rx_data);
    kc_wtok t = kc_os_wlock(k);
    kc_read_ep(k, p, &o->ep);
    kc_os_wunlock(k, t);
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
    case AXIS_KIF_SET_PEER: NEED(axis_kif_peer); return set_peer(k, body, 0);
#ifdef KC_LIVE_PEERS
    case AXIS_KIF_EDIT_PEER: NEED(axis_kif_peer); return set_peer(k, body, 1);
#endif
    case AXIS_KIF_ADD_KEY: NEED(axis_kif_key); return add_key(k, body);
    case AXIS_KIF_SET_TX: NEED(axis_kif_txkey); return set_tx(k, body);
    case AXIS_KIF_DEL_KEY: NEED(axis_kif_txkey); return del_key(k, body);
    case AXIS_KIF_SEND: {
        const axis_kif_send *m = body;
        const uint32_t hd = (uint32_t)offsetof(axis_kif_send, data);
        if (len < hd || m->len > AXIS_KIF_DATA_MAX || len < hd + m->len || (m->to.family != 4 && m->to.family != 6)) return -KC_EINVAL;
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

// Spec 8.6: both directions use the same owner. Later configured slots win ties.
static int owner(kc *k, const uint8_t *addr, unsigned family) {
    uint32_t count = kc_ld32(&k->npeers), best = 0;
    int pi = -1;
    for (uint32_t i = 0; i < count; i++) {
        const kc_peer *p = &k->peer[i];
        uint32_t n = kc_ld32(&p->naip);
        for (uint32_t j = 0; j < n; j++) {
            const axis_kif_prefix *x = &p->aip[j];
            uint32_t bytes = x->cidr / 8, bits = x->cidr % 8;
            if (x->family != family || x->cidr < best) continue;
            if (bytes == 4 ? rd32(x->addr) != rd32(addr) : bytes && memcmp(x->addr, addr, bytes)) continue;
            if (bits && ((x->addr[bytes] ^ addr[bytes]) >> (8 - bits))) continue;
            pi = (int)i, best = x->cidr;
        }
    }
    return pi;
}

int kc_peer_of(kc *k, const uint8_t *ip, uint32_t len) {
    if (len >= 20 && ip[0] >> 4 == 4) return owner(k, ip + 16, 4);
    if (len >= 40 && ip[0] >> 4 == 6) return owner(k, ip + 24, 6);
    return -1;
}

int kc_peer_ready(kc *k, int pi) {
    kc_peer *p = &k->peer[pi];
    axis_kif_ep ep;
    kc_read_ep(k, p, &ep);
    if (kc_ldp(&p->tx) && ep.family) return 1;
    kc_add64(&p->tx_nokey, 1); // the service sees this rise and starts a handshake (D011)
    return 0;
}

// Seals n packets of one peer on lane; returns how many, and where they go.
size_t kc_seal(kc *k, unsigned slot, int pi, unsigned lane, axis_buf *b, size_t n, axis_kif_ep *to) {
    kc_peer *p = &k->peer[pi];
    kc_kp *kp = kc_ldp(&p->tx);
    uint64_t bytes = 0;
    size_t r = 0;
    kc_read_ep(k, p, to);
    if (!kp || !to->family) {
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
    for (int i = 0; i < KC_PEERS && !kp; i++)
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
    if (!kc_ld32(&kp->used) && !kc_xchg32(&kp->used, 1)) kc_os_event(k, AXIS_KIF_EV_KEY_USED, lidx, &x->from, NULL, 0); // key confirmation
    kc_add64(&p->rx_packets, 1);
    if (b.len == 0 || w[AXIS_HDR_LEN] == 0) { // keepalive or control frame: the service's
        if (x->lane) { kc_add64(&k->rx_bad, 1); return; } // service traffic belongs to lane zero
        kc_add64(&k->rx_frames, 1);
        kc_os_event(k, AXIS_KIF_EV_FRAME, lidx, &x->from, w + AXIS_HDR_LEN, (uint32_t)b.len);
        x->verdict = KC_RX_TAKEN;
        return;
    }
    const uint8_t *ip = w + AXIS_HDR_LEN;
    int v6 = ip[0] >> 4 == 6;
    uint32_t minlen = v6 ? 40u : (ip[0] & 15u) * 4;
    if ((!v6 && (ip[0] >> 4 != 4 || minlen < 20)) || b.len < minlen ||
        (x->pl = kc_ip_len(ip)) < minlen || x->pl > b.len ||
        owner(k, ip + (v6 ? 8 : 12), v6 ? 6 : 4) != (int)(p - k->peer)) {
        kc_add64(&k->rx_bad, 1);
        return;
    }
    // Only an authenticated lane-0 source may move the session. Let the
    // service update the path set and publish the whole endpoint together.
    if (!x->lane) {
        axis_kif_ep ep;
        kc_read_ep(k, p, &ep);
        if (memcmp(&ep, &x->from, sizeof ep))
            kc_os_event(k, AXIS_KIF_EV_ROAM, lidx, &x->from, NULL, 0);
    }
    kc_add64(&p->rx_data, 1);
    kc_add64(&p->rx_bytes, x->len);
    x->verdict = KC_RX_DELIVER;
}

void kc_open(kc *k, unsigned slot, kc_rx *r, size_t n) {
    for (size_t i = 0; i < n; i++) r[i].verdict = KC_RX_BAD;
    KC_SIMD(for (size_t i = 0; i < n; i++) open_one(k, slot, &r[i]));
}

// One flow keeps one lane on both ends (D006 / D007): a hash of addresses, protocol and ports.
uint8_t kc_flow_lane(const uint8_t *ip, uint32_t len) {
    int v6 = ip[0] >> 4 == 6;
    uint32_t proto = ip[v6 ? 6 : 9], hl = v6 ? 40u : (ip[0] & 15) * 4u;
    uint32_t h = rd32(ip + (v6 ? 20 : 12)) * 0x9E3779B1u ^ rd32(ip + (v6 ? 36 : 16)) * 0x85EBCA77u ^ proto;
    if ((proto == 6 || proto == 17) && len >= hl + 4) h ^= rd32(ip + hl) * 0xC2B2AE3Du;
    h ^= h >> 15;
    return (uint8_t)(1 + h % (AXIS_LANES - 1));
}
