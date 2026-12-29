// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Device tests (D004) on a simulated network: nodes, a FIFO of datagrams, a controllable
// clock, spoofable sources. Covers on-demand and concurrent handshakes, many peers, rekey,
// takeover, expiry, cookies under load, unknown identities, retry and give-up.
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "axis/aead.h"
#include "axis/device.h"

static int fails;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } \
    } while (0)

#define S 1000000000ULL
#define MAXN 4
typedef struct {
    axis_device d;
    axis_endpoint ep, ep2; // ep2: the node's address on a second path (D008)
    uint8_t priv[32];
    int under_load, drop_in, drop_type; // drop_type: drop the next incoming message of that type
    uint64_t got_data, got_keepalive, got_from[MAXN], got_reset;
} node;
static int cut[2]; // drop everything on path 0 / 1

typedef struct {
    int to;
    axis_endpoint from;
    size_t len;
    uint8_t m[1500];
} pkt;

static node N[MAXN];
static int nn;
static pkt Q[256];
static int qh, qt;
static uint64_t T;

static axis_endpoint ep_of(int i) {
    axis_endpoint e = {6, {10, 0, 0, (uint8_t)(i + 1), 0x13, 0x88}};
    return e;
}
static axis_endpoint ep2_of(int i) {
    axis_endpoint e = {6, {10, 0, 1, (uint8_t)(i + 1), 0x13, 0x88}};
    return e;
}
static int eq(const axis_endpoint *a, const axis_endpoint *b) { return a->len == b->len && !memcmp(a->b, b->b, a->len); }
static int node_of(const axis_endpoint *e, int *path) {
    for (int i = 0; i < nn; i++) {
        if (eq(e, &N[i].ep)) return *path = 0, i;
        if (eq(e, &N[i].ep2)) return *path = 1, i;
    }
    return -1;
}
// a datagram to `to` leaves by the path that address belongs to, from the sender's address on it
static void enqueue(int from, const axis_endpoint *to, const uint8_t *m, size_t len) {
    int path, dst = node_of(to, &path);
    if (dst < 0 || len > sizeof Q[0].m || cut[path]) return;
    pkt *p = &Q[qt++ % 256];
    p->to = dst, p->from = path ? N[from].ep2 : N[from].ep, p->len = len;
    memcpy(p->m, m, len);
}
static void emit(int from, const axis_out *o) {
    if (o->len) enqueue(from, &o->to, o->msg, o->len);
}

static void add_node(void) {
    memset(&N[nn], 0, sizeof N[nn]);
    axis_randombytes(N[nn].priv, 32);
    axis_device_init(&N[nn].d, N[nn].priv, 8);
    N[nn].ep = ep_of(nn), N[nn].ep2 = ep2_of(nn);
    nn++;
}
// a knows b (with b's endpoint if with_ep)
static axis_dpeer *know(int a, int b, int with_ep) {
    axis_endpoint e = ep_of(b);
    uint8_t pair[32] = {1, a < b ? a : b, a < b ? b : a};
    return axis_device_add_peer(&N[a].d, N[b].d.id.pub, pair, with_ep ? &e : NULL);
}
static axis_dpeer *peer_of(int a, int b) {
    for (size_t i = 0; i < N[a].d.npeers; i++)
        if (!memcmp(N[a].d.peers[i].hs.pub, N[b].d.id.pub, 32)) return &N[a].d.peers[i];
    return NULL;
}

// a sends one data packet to peer b; returns 1 if it had a key
static int send_data(int a, int b) {
    axis_dpeer *p = peer_of(a, b);
    axis_out o;
    axis_keypair *kp = axis_device_tx(&N[a].d, p, T, &o);
    emit(a, &o);
    axis_endpoint to, sec;
    int where = axis_device_paths(&N[a].d, p, 0, &to, &sec);
    if (kp && !where) axis_keypair_put(kp);
    if (!kp || !where) return 0;
    uint8_t m[64] = {0};
    axis_buf bf = {m, 4, sizeof m};
    memcpy(m + AXIS_HDR_LEN, "data", 4);
    axis_seal_batch(kp, &bf, 1);
    axis_keypair_put(kp);
    enqueue(a, &to, m, bf.len);
    return 1;
}

static void deliver(void) {
    while (qh != qt) {
        pkt p = Q[qh++ % 256];
        node *n = &N[p.to];
        if (n->drop_in) continue;
        int t = axis_msg_type(p.m, p.len);
        if (n->drop_type && t == n->drop_type) { n->drop_type = 0; continue; }
        if (t == AXIS_MSG_DATA) {
            uint32_t idx;
            axis_dpeer *peer;
            axis_peek_index(p.m, p.len, &idx);
            axis_keypair *kp = axis_device_rx(&n->d, idx, T, &peer);
            uint8_t st;
            axis_buf bf = {p.m, (uint32_t)p.len, sizeof p.m};
            int ok = kp && axis_open_batch(kp, &bf, 1, &st) == 1;
            if (!kp) { // unknown index: maybe a RESET
                axis_out o;
                axis_device_unknown(&n->d, idx, &p.from, T, &o);
                emit(p.to, &o);
            }
            if (ok) {
                int frame = axis_is_frame(p.m + AXIS_HDR_LEN, bf.len);
                axis_device_rx_ok(&n->d, peer, kp, frame ? NULL : &p.from, T, bf.len > 0 && !frame); // frames do not roam
                if (frame) {
                    axis_out o;
                    axis_device_frame(&n->d, peer, kp, p.m + AXIS_HDR_LEN, bf.len, &p.from, T, &o);
                    emit(p.to, &o);
                }
                if (!bf.len || frame) n->got_keepalive++;
                if (bf.len && !frame) {
                    n->got_data++;
                    for (int i = 0; i < nn; i++)
                        if (!memcmp(peer->hs.pub, N[i].d.id.pub, 32)) n->got_from[i]++;
                }
            }
            if (kp) axis_keypair_put(kp);
            continue;
        }
        axis_out o;
        int rc;
        if (t == AXIS_MSG_RESET) n->got_reset++;
        axis_device_control(&n->d, T, n->under_load, p.m, p.len, &p.from, &o, &rc);
        emit(p.to, &o); // msg2, msg3, cookie, or the responder's confirmation
    }
}

// one device tick; o = the last message it wants sent (every test node has one peer here)
static axis_out cap_o, spare;
static int cap_q; // also queue every message the tick emits
static void cap(void *ctx, const axis_out *o) {
    if (cap_q && o->len) emit((int)(intptr_t)ctx, o);
    if (o->len) cap_o = *o;
}
static void tick(int a, axis_out *o) {
    cap_o.len = 0;
    axis_device_tick(&N[a].d, T, cap, (void *)(intptr_t)a);
    *o = cap_o;
}

// every node ticks once at the current time and the network settles (new keys send their
// reset tokens, D008)
static void tick(int a, axis_out *o);
static void settle(void) {
    axis_out o;
    cap_q = 1;
    for (int i = 0; i < nn; i++) tick(i, &o);
    cap_q = 0;
    deliver();
}

static void reset(int nodes) {
    for (int i = 0; i < nn; i++) axis_device_free(&N[i].d);
    nn = 0, qh = qt = 0, cut[0] = cut[1] = 0, cap_q = 0;
    T = 1765000000ULL * S;
    for (int i = 0; i < nodes; i++) add_node();
}

// review fix #3: a caller thread sealing with kp->tx while the device seals confirmations and
// keepalives must not share one AEAD context
#define RACE_N 20000
static uint8_t race_pk[2][RACE_N][64];
static axis_keypair *race_kp;
static void *race_sealer(void *arg) {
    (void)arg;
    for (int i = 0; i < RACE_N; i++) {
        axis_buf b = {race_pk[0][i], 18, 64};
        axis_seal_batch(race_kp, &b, 1);
    }
    return NULL;
}
static int opens(axis_keypair *rx, const uint8_t *pk) { // an 18-byte payload (a token frame)
    uint64_t c = 0;
    for (int b = 7; b >= 0; b--) c = c << 8 | pk[8 + b];
    uint8_t out[18];
    return axis_aead_open(&rx->rx, c, pk, AXIS_HDR_LEN, out, pk + AXIS_HDR_LEN, 18, pk + AXIS_HDR_LEN + 18) == 0;
}

int main(void) {
    // Keep multiple allocations live so allocator reuse cannot mask misalignment.
    axis_device devices[16];
    for (size_t i = 0; i < 16; i++) {
        CHECK(!axis_device_init(&devices[i], (uint8_t[32]){17}, i % 3));
        CHECK((uintptr_t)devices[i].peers % _Alignof(axis_dpeer) == 0);
    }
    for (size_t i = 0; i < 16; i++) axis_device_free(&devices[i]);
    CHECK(axis_device_init(devices, (uint8_t[32]){17}, SIZE_MAX) != 0);
    CHECK(axis_device_init(devices, (uint8_t[32]){17}, SIZE_MAX / sizeof(axis_dpeer)) != 0);
    // A new signed roster changes future handshakes, not the active traffic key.
    {
        reset(3);
        axis_dpeer *a = know(0, 1, 1), *b = know(1, 0, 0), *other = know(0, 2, 1);
        send_data(0, 1), deliver();
        axis_slot *old = a->cur;
        uint8_t fresh[32] = {7};
        CHECK(!axis_device_configure(&N[0].d, N[1].d.id.pub, other->hs.psk, NULL, 1));
        CHECK(!axis_device_configure(&N[0].d, N[1].d.id.pub, fresh, &N[2].ep, 1));
        CHECK(!axis_device_configure(&N[0].d, N[1].d.id.pub, (uint8_t[32]){0}, NULL, 1));
        CHECK(axis_device_configure(&N[0].d, N[1].d.id.pub, fresh, NULL, 1) == a);
        CHECK(axis_device_configure(&N[1].d, N[0].d.id.pub, fresh, NULL, 1) == b);
        CHECK(old && a->cur == old && send_data(0, 1));
        deliver();
        CHECK(N[1].got_data == 1);
        T += 125 * S;
        CHECK(send_data(0, 1));
        deliver();
        CHECK(a->cur && a->cur != old && send_data(1, 0));
        deliver();
        CHECK(N[0].got_data == 1);
    }
    // Removing a non-tail peer must not invalidate unrelated keys or leave
    // a receiver index attached to the next occupant of the slot.
    {
        reset(4);
        axis_device *d = &N[0].d;
        axis_dpeer *a = know(0, 1, 1), *b = know(0, 2, 1);
        know(1, 0, 0), know(2, 0, 0);
        send_data(0, 1), send_data(0, 2), deliver();
        CHECK(a->cur && b->cur);
        uint32_t idx = a->cur->kp.local_index;
        axis_dpeer *owner = NULL;
        axis_keypair *held = axis_device_rx(d, idx, T, &owner);
        CHECK(held && owner == a && axis_device_remove_peer(d, 0) != 0);
        axis_keypair_put(held);
        axis_slot *unchanged = b->cur;
        CHECK(!axis_device_remove_peer(d, 0) && axis_device_remove_peer(d, 0) != 0);
        CHECK(!axis_device_rx(d, idx, T, &owner) && !know(0, 2, 1));
        CHECK(know(0, 3, 1) == a && !a->cur && !axis_device_rx(d, idx, T, &owner));
        CHECK(b->cur == unchanged && send_data(0, 2) == 1);
        deliver();
        CHECK(N[2].got_data == 1);
        send_data(0, 3);
        CHECK(a->hs.stage && !axis_device_remove_peer(d, 0));
        deliver();
        CHECK(a->removed && !a->cur);
    }

    // 1. on demand: A knows B's address, B only A's key
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    CHECK(send_data(0, 1) == 0); // no key yet: initiation goes out, data is dropped
    deliver();
    CHECK(send_data(0, 1) == 1 && send_data(1, 0) == 1); // B learned A's address from the handshake
    deliver();
    CHECK(N[1].got_data == 1 && N[0].got_data == 1);
    CHECK(peer_of(1, 0)->cur && !peer_of(1, 0)->next); // B made the key current on msg3

    // 2. concurrent initiation: both send first; both directions work afterwards
    reset(2);
    know(0, 1, 1), know(1, 0, 1);
    send_data(0, 1), send_data(1, 0);
    deliver();
    CHECK(peer_of(0, 1)->handshakes == 2 && peer_of(1, 0)->handshakes == 2);
    for (int i = 0; i < 5; i++) send_data(0, 1), send_data(1, 0), deliver();
    CHECK(N[0].got_data == 5 && N[1].got_data == 5);

    // 3. many peers: A with B and C; attribution by authenticated key, no cross-opening
    reset(3);
    know(0, 1, 1), know(0, 2, 1), know(1, 0, 0), know(2, 0, 0);
    send_data(0, 1), send_data(0, 2), deliver();
    send_data(0, 1), send_data(0, 2), send_data(1, 0), send_data(2, 0), send_data(2, 0), deliver();
    CHECK(N[1].got_from[0] == 1 && N[2].got_from[0] == 1 && N[0].got_from[1] == 1 && N[0].got_from[2] == 2);
    { // a packet for C fed to B does not open
        axis_out o;
        axis_keypair *kp = axis_device_tx(&N[0].d, peer_of(0, 2), T, &o);
        uint8_t m[64] = {0};
        axis_buf bf = {m, 4, sizeof m};
        axis_seal_batch(kp, &bf, 1);
        uint32_t idx;
        axis_dpeer *peer;
        axis_peek_index(m, bf.len, &idx);
        CHECK(axis_device_rx(&N[1].d, idx, T, &peer) == NULL);
    }

    // 4. rekey: the initiator of the current key rekeys after 120 s; old packets still open
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver(), send_data(0, 1), deliver();
    T += 125 * S;
    axis_out o, oa;
    axis_keypair *old = axis_device_tx(&N[0].d, peer_of(0, 1), T, &oa);
    CHECK(oa.len == AXIS_HS1_LEN); // A was the initiator: it rekeys
    uint8_t m[64] = {0};
    axis_buf bf = {m, 4, sizeof m};
    axis_seal_batch(old, &bf, 1);
    axis_keypair *k1 = axis_device_tx(&N[1].d, peer_of(1, 0), T, &o);
    CHECK(k1 && o.len == 0); // B was the responder: no rekey at 120 s
    emit(0, &oa), deliver();
    CHECK(axis_device_tx(&N[0].d, peer_of(0, 1), T, &o) != old);
    {
        uint32_t idx;
        axis_dpeer *peer;
        uint8_t st;
        axis_peek_index(m, bf.len, &idx);
        axis_keypair *kp = axis_device_rx(&N[1].d, idx, T, &peer);
        CHECK(kp && axis_open_batch(kp, &bf, 1, &st) == 1);
    }

    // 5. takeover: A goes silent; B rekeys once the key is 165 s old even as responder
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    T += 166 * S;
    CHECK(axis_device_tx(&N[1].d, peer_of(1, 0), T, &o) && o.len == AXIS_HS1_LEN);
    emit(1, &o), deliver();
    CHECK(peer_of(1, 0)->cur->we_initiated == 1);

    // 6. expiry: after 180 s nothing is sent with the old key
    T += 181 * S;
    N[0].drop_in = 1;
    CHECK(axis_device_tx(&N[1].d, peer_of(1, 0), T, &o) == NULL && o.len == AXIS_HS1_LEN);

    // 9. retry every 5 s, give up after 90 s (A drops everything)
    deliver();
    int sent = 0;
    for (int s = 1; s <= 100; s++) {
        T += S;
        tick(1, &o);
        sent += o.len != 0;
    }
    CHECK(sent >= 16 && sent <= 18 && !peer_of(1, 0)->hs.stage && !peer_of(1, 0)->conf_pending);
    N[0].drop_in = 0;

    // 10. msg3 lost: the initiator resends it after 5 s
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    N[1].drop_type = AXIS_MSG_CONF;
    send_data(0, 1), deliver();
    CHECK(!peer_of(1, 0)->cur && peer_of(0, 1)->conf_pending);
    T += 6 * S;
    tick(0, &o), emit(0, &o), deliver();
    CHECK(peer_of(1, 0)->cur && peer_of(0, 1)->cur && !peer_of(0, 1)->conf_pending);

    // 11. confirmation lost: the resent msg3 is recognised, confirmed again, no second handshake
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    N[0].drop_type = AXIS_MSG_DATA;
    send_data(0, 1), deliver();
    CHECK(peer_of(1, 0)->handshakes == 1 && peer_of(0, 1)->conf_pending);
    T += 6 * S;
    tick(0, &o), emit(0, &o), deliver();
    CHECK(peer_of(1, 0)->handshakes == 1 && !peer_of(0, 1)->conf_pending && peer_of(0, 1)->cur);

    // 12. a recorded msg3 replayed later makes no new session
    {
        uint8_t m3[AXIS_HS3_LEN];
        memcpy(m3, peer_of(0, 1)->last_msg, AXIS_HS3_LEN);
        T += 60 * S;
        enqueue(0, &N[1].ep, m3, sizeof m3), deliver();
        CHECK(peer_of(1, 0)->handshakes == 1);
    }

    // 7. cookies: B under load answers the first initiation with a cookie (no DH), A resends
    //    with mac2 at once, B accepts. A spoofed source cannot reuse A's mac2.
    reset(3);
    know(0, 1, 1), know(1, 0, 0);
    N[1].under_load = 1;
    send_data(0, 1);
    pkt init = Q[qh % 256];
    deliver();
    CHECK(N[1].d.stat_cookies_sent == 1 && peer_of(0, 1)->cur); // handshake completed after one cookie
    CHECK(AXIS_COOKIE_LEN < AXIS_HS1_LEN);                   // no amplification
    {
        uint64_t before = N[1].d.stat_cookies_sent;
        // node 2 replays A's (mac2-less) first initiation from its own address
        enqueue(2, &N[1].ep, init.m, init.len);
        Q[(qt - 1) % 256].from = N[2].ep;
        deliver();
        CHECK(N[1].d.stat_cookies_sent == before + 1); // only a cookie, no handshake work
        // a tampered cookie reply changes nothing
        axis_dpeer *pa = peer_of(0, 1);
        uint8_t saved[16];
        memcpy(saved, pa->cookie, 16);
        uint8_t fake[AXIS_COOKIE_LEN] = {AXIS_MSG_COOKIE, AXIS_PROTOCOL_VERSION};
        memcpy(fake + 4, &pa->cur->kp.local_index, 4);
        axis_out o2;
        int rc;
        axis_device_control(&N[0].d, T, 0, fake, sizeof fake, &N[1].ep, &o2, &rc);
        CHECK(rc != 0 && !memcmp(saved, pa->cookie, 16) && o2.len == 0);
    }

    // 13. passive keepalive: B only receives; 10 s after A's last data B answers with an empty
    // packet, and A does not answer that keepalive (no ping-pong)
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver(); // keyed data
    settle();  // tokens exchanged (a packet from B, so no keepalive is owed yet)
    T += S, send_data(0, 1), deliver();
    {
        axis_out o;
        uint64_t ka0 = N[0].got_keepalive;
        T += 5 * S, tick(1, &o);
        CHECK(o.len == 0); // too early
        T += 6 * S, tick(1, &o), emit(1, &o), deliver();
        CHECK(N[0].got_keepalive == ka0 + 1);
        uint64_t ka1 = N[1].got_keepalive;
        for (int k = 0; k < 30; k++) {
            T += S;
            tick(0, &o), emit(0, &o);
            tick(1, &o), emit(1, &o);
            deliver();
        }
        CHECK(N[1].got_keepalive == ka1 && N[0].got_keepalive == ka0 + 1); // quiet afterwards
    }

    // 14. dead peer: A sends, B has vanished; 15 s later A starts a new handshake
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    settle();
    {
        axis_out o;
        uint64_t hs = N[1].d.peers[0].handshakes;
        N[1].drop_in = 1;
        T += S, send_data(0, 1), deliver();
        T += 10 * S, tick(0, &o);
        CHECK(o.len == 0); // 11 s: still waiting
        T += 5 * S, tick(0, &o);
        CHECK(o.len == AXIS_HS1_LEN); // 16 s: new initiation
        N[1].drop_in = 0, emit(0, &o), deliver(), deliver();
        CHECK(N[1].d.peers[0].handshakes == hs + 1);
        // a peer that answers is not declared dead
        CHECK(send_data(0, 1));
    deliver();
        T += 2 * S, send_data(1, 0), deliver();
        T += 14 * S, tick(0, &o);
        CHECK(o.len != AXIS_HS1_LEN);
    }

    // 15. persistent keepalive every 25 s even with no traffic at all
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    settle();
    peer_of(0, 1)->keepalive_ns = 25 * S;
    {
        axis_out o;
        uint64_t ka = N[1].got_keepalive;
        for (int k = 0; k < 60; k++) T += S, tick(0, &o), emit(0, &o), deliver();
        CHECK(N[1].got_keepalive == ka + 2);
    }

    // 16. idle node (review #1): biscuit keys rotate and are erased without any handshake
    // traffic; expired keypairs are wiped
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    {
        uint8_t k0[32];
        memcpy(k0, N[1].d.biscuits.key[0], 32);
        T += 121 * S, tick(1, &spare);
        CHECK(!memcmp(N[1].d.biscuits.key[1], k0, 32) && memcmp(N[1].d.biscuits.key[0], k0, 32));
        T += 121 * S, tick(1, &spare);
        CHECK(memcmp(N[1].d.biscuits.key[0], k0, 32) && memcmp(N[1].d.biscuits.key[1], k0, 32)); // gone after <= 240 s
        tick(0, &spare); // 242 s: the session key is past REJECT_AFTER_TIME
        axis_dpeer *p = peer_of(0, 1);
        int used = 0;
        for (int k = 0; k < AXIS_PEER_SLOTS; k++) used += p->slots[k].in_use;
        CHECK(!p->cur && !p->prev && used == 0);
    }

    // 17. a keypair held by a caller survives later handshakes (review #2)
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    {
        axis_out o;
        axis_keypair *held_kp = axis_device_tx(&N[0].d, peer_of(0, 1), T, &o);
        CHECK(held_kp != NULL);
        uint32_t idx = held_kp->local_index;
        for (int r = 0; r < 8; r++) { // 8 rekeys, no maintenance: all slots fill up, so without
            T += 121 * S;             // the hold the oldest one (ours) is recycled after 3
            send_data(0, 1), deliver(), send_data(0, 1), deliver();
        }
        tick(0, &spare); // maintenance must not wipe it either
        CHECK(peer_of(0, 1)->handshakes >= 8);
        CHECK(held_kp->local_index == idx); // not wiped, not reused
        uint8_t m[48] = {0};
        axis_buf b = {m, 0, sizeof m};
        CHECK(axis_seal_batch(held_kp, &b, 1) == 1); // still a usable keypair
        axis_keypair_put(held_kp);
        tick(0, &spare);
        CHECK(held_kp->local_index != idx || !((axis_slot *)held_kp)->in_use); // released: now reclaimable
    }

    // 18. persistent keepalive keeps going past the key lifetime (review #5)
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    settle();
    peer_of(0, 1)->keepalive_ns = 25 * S;
    {
        axis_out o;
        uint64_t hs = N[1].d.peers[0].handshakes, ka = 0;
        for (int k = 0; k < 600; k++) {
            T += S;
            tick(0, &o), emit(0, &o);
            tick(1, &o), emit(1, &o);
            deliver();
            if (k == 500) ka = N[1].got_keepalive;
        }
        CHECK(N[1].d.peers[0].handshakes > hs); // new keys were made while idle
        CHECK(N[1].got_keepalive >= ka + 3);    // still keeping alive at 500..600 s
    }

    // 19. device confirmations / keepalives vs a caller thread sealing with kp->tx (review #3)
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    {
        axis_out o;
        axis_dpeer *p = peer_of(0, 1);
        race_kp = axis_device_tx(&N[0].d, p, T, &o);
        axis_dpeer *pb;
        axis_keypair *rx = axis_device_rx(&N[1].d, race_kp->remote_index, T, &pb);
        CHECK(race_kp && rx);
        p->keepalive_ns = 1; // a keepalive on every tick
        pthread_t th;
        pthread_create(&th, NULL, race_sealer, NULL);
        int n = 0;
        for (int i = 0; i < RACE_N; i++) {
            T += 1;
            tick(0, &o);
            if (o.len == AXIS_OVERHEAD + 18) memcpy(race_pk[1][n++], o.msg, o.len); // keepalives carry the token
        }
        pthread_join(th, NULL);
        int bad = 0;
        for (int i = 0; i < RACE_N; i++) bad += !opens(rx, race_pk[0][i]);
        for (int i = 0; i < n; i++) bad += !opens(rx, race_pk[1][i]);
        CHECK(n > RACE_N / 2 && bad == 0);
        if (bad) fprintf(stderr, "  19: %d of %d packets fail authentication\n", bad, RACE_N + n);
        axis_keypair_put(race_kp), axis_keypair_put(rx);
    }

    // 20. restart (D008): B loses all state. A's next packet under the old key draws a RESET with
    // the token B gave under that session; A starts over at once instead of after 15 s
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    settle();
    CHECK(peer_of(0, 1)->cur && peer_of(0, 1)->cur->have_token);
    {
        uint8_t forged[AXIS_RESET_LEN] = {AXIS_MSG_RESET, AXIS_PROTOCOL_VERSION};
        uint32_t ri = peer_of(0, 1)->cur->kp.remote_index;
        memcpy(forged + 4, &ri, 4);
        axis_out o;
        int rc;
        axis_endpoint from = ep_of(1);
        axis_device_control(&N[0].d, T, 0, forged, sizeof forged, &from, &o, &rc);
        CHECK(rc == AXIS_HS_ESTATE && o.len == 0 && peer_of(0, 1)->cur); // a wrong token changes nothing

        axis_device_free(&N[1].d);
        axis_device_init(&N[1].d, N[1].priv, 8);
        know(1, 0, 0);
        uint64_t hs = peer_of(0, 1)->handshakes, got = N[1].got_data;
        T += S;
        send_data(0, 1), deliver(); // RESET, msg1, msg2, msg3, confirmation
        CHECK(N[0].got_reset == 1 && peer_of(0, 1)->handshakes == hs + 1);
        CHECK(send_data(0, 1));
        deliver();
        CHECK(N[1].got_data == got + 1); // the same second
        axis_endpoint a = ep_of(0);
        axis_device_unknown(&N[1].d, 12345, &a, T + 179 * S, &o);
        CHECK(o.len == AXIS_RESET_LEN);
        axis_device_unknown(&N[1].d, 12345, &a, T + 181 * S, &o);
        CHECK(o.len == 0); // later than any old session can live: silent again
    }

    // 21. path set (D008): B has two addresses. Probes validate both; with path 0 cut A moves
    // to path 1 within about 1 s, with no handshake; both ends follow; path 0 comes back
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    {
        axis_endpoint e2 = ep2_of(1);
        CHECK(axis_device_add_path(&N[0].d, peer_of(0, 1), &e2) == 0);
    }
    send_data(0, 1), deliver();
    CHECK(send_data(0, 1));
    deliver();
    for (int k = 0; k < 20; k++) T += S / 10, settle();
    {
        axis_dpeer *p = peer_of(0, 1);
        axis_endpoint pri, sec, e1 = ep_of(1), e2 = ep2_of(1);
        CHECK(axis_device_paths(&N[0].d, p, 1, &pri, &sec) == 2 && eq(&pri, &e1) && eq(&sec, &e2));
        uint64_t hs = p->handshakes;
        cut[0] = 1;
        int k = 0;
        for (; k < 20; k++) {
            T += S / 10, settle();
            if (axis_device_paths(&N[0].d, p, 0, &pri, &sec) && eq(&pri, &e2)) break;
        }
        CHECK(k < 12); // moved within 1.2 s
        CHECK(p->handshakes == hs && p->switches == 1);
        uint64_t got = N[1].got_data;
        CHECK(send_data(0, 1));
        deliver();
        CHECK(N[1].got_data == got + 1);
        got = N[0].got_data;
        CHECK(send_data(1, 0)); // B answers by path 1 too: it heard A from there
        deliver();
        CHECK(N[0].got_data == got + 1);
        cut[0] = 0;
        for (int i = 0; i < 10; i++) T += S / 10, settle();
        CHECK(axis_device_paths(&N[0].d, p, 1, &pri, &sec) == 2); // probes revived path 0
    }

    // A failed learned endpoint must not become primary again when forgotten.
    reset(2);
    know(0, 1, 1), know(1, 0, 0);
    {
        axis_dpeer *p = peer_of(0, 1);
        axis_endpoint primary = ep_of(1), backup = ep2_of(1), pri, sec;
        CHECK(!axis_device_add_path(&N[0].d, p, &backup));
        send_data(0, 1), deliver();
        for (int i = 0; i < 20; i++) T += S / 10, settle();
        cut[0] = 1;
        for (int i = 0; i < 300; i++) T += S / 10, settle();
        for (int i = 0; i < AXIS_PATHS; i++)
            CHECK(!p->path[i].state || !eq(&p->path[i].ep, &primary));
        CHECK(eq(&p->ep, &primary)); // probes are not roaming
        CHECK(axis_device_paths(&N[0].d, p, 0, &pri, &sec) == 1 && eq(&pri, &backup));
        CHECK(axis_device_paths(&N[0].d, p, 1, &pri, &sec) == 1 && eq(&pri, &backup));
        CHECK(send_data(0, 1));
        deliver();
        CHECK(N[1].got_data == 1);
        cut[0] = 0;
        axis_device_rx_ok(&N[0].d, p, &p->cur->kp, &primary, T, 1);
        CHECK(axis_device_paths(&N[0].d, p, 0, &pri, &sec) && eq(&pri, &primary));
    }

    // 8. unknown identity: a node B never heard of is refused
    reset(3);
    know(2, 1, 1); // C knows B, B does not know C
    send_data(2, 1), deliver();
    CHECK(N[1].d.stat_rejected == 1 && !peer_of(2, 1)->cur);

    reset(0);
    if (fails) { printf("device: %d FAILED\n", fails); return 1; }
    printf("device: all passed\n");
    return 0;
}
