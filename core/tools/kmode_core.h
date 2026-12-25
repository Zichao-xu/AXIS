// Kernel mode of the AXIS service (D011), platform-independent part: the device layer stays in
// userspace and keeps the kernel data path's keys, send key and data endpoint in step with it.
// The platform gives a command function (Linux: generic netlink, Windows: IOCTL) and feeds
// kernel events to km_event; km_tick runs at 10 Hz. Callers hold their device lock.
// Endpoints are sockaddr_in6 (IPv4 mapped), as axis keeps them; the platform includes the
// socket headers first.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "axis/allowedips.h"
#include "axis/device.h"
#include "axis/crypto.h"
#include "axis_kif.h"
#include "capacity.h"

typedef struct km km;
// a command to the kernel: body of len bytes; reply (if any) copied into reply, up to rlen; 0 or -errno
typedef int (*km_cmd_fn)(km *k, int cmd, const void *body, int len, void *reply, int rlen);
struct km {
    _Atomic int failed;
    km_cmd_fn cmd;       // NULL in userspace, where km only describes the peers
    axis_aip *aip;       // the peers' allowed IPs
    int controlled;      // peers come over the UAPI (edit.h)
    void *tp;            // the transport's state
    axis_device *dev;
    axis_load load;      // cookie gate counter for dev
    int npeers;
    int all_keys;        // the driver holds every slot; an older one only cur, prev and next
    char **aips;         // per peer: allowed IPs as configured ("a.b.c.d/n, ...")
    uint64_t *ptx, *prx; // per peer: bytes sent / received, for the status interface
    uint32_t keys[AXIS_KIF_PEERS][AXIS_KIF_KEYS], tx[AXIS_KIF_PEERS];     // local indices installed per peer, and the send key
    axis_kif_ep ep[AXIS_KIF_PEERS];               // data endpoint last given per peer
    uint64_t rx_data[AXIS_KIF_PEERS], tx_pk[AXIS_KIF_PEERS], nokey[AXIS_KIF_PEERS];
};

static int km_ep_of(axis_kif_ep *o, const axis_endpoint *e) {
    struct sockaddr_in6 sa;
    memset(o, 0, sizeof *o);
    if (e->len != sizeof sa) return -1;
    memcpy(&sa, e->b, sizeof sa);
    if (!IN6_IS_ADDR_V4MAPPED(&sa.sin6_addr)) return -1; // IPv4 in this phase
    o->family = 4, o->port = sa.sin6_port;
    memcpy(o->addr, (const uint8_t *)&sa.sin6_addr + 12, 4);
    return 0;
}
static void km_ep_from(axis_endpoint *e, const axis_kif_ep *o) {
    struct sockaddr_in6 sa;
    memset(&sa, 0, sizeof sa);
    sa.sin6_family = AF_INET6, sa.sin6_port = o->port;
    ((uint8_t *)&sa.sin6_addr)[10] = ((uint8_t *)&sa.sin6_addr)[11] = 0xff;
    memcpy((uint8_t *)&sa.sin6_addr + 12, o->addr, 4);
    memset(e, 0, sizeof *e);
    e->len = sizeof sa;
    memcpy(e->b, &sa, sizeof sa);
}

static void km_send(km *k, const axis_out *o) { // a datagram the device built, as is, from the listening port
    static axis_kif_send s;
    if (!o->len || km_ep_of(&s.to, &o->to)) return;
    s.len = (uint32_t)o->len;
    memcpy(s.data, o->msg, o->len);
    k->cmd(k, AXIS_KIF_SEND, &s, (int)(offsetof(axis_kif_send, data) + o->len), NULL, 0);
}
static void km_emit(void *ctx, const axis_out *o) { km_send((km *)ctx, o); }

static int km_holds(const km *k, const axis_dpeer *p, const axis_slot *s) {
    return s->in_use && (k->all_keys || s == p->cur || s == p->prev || s == p->next);
}
// keys, send key and data endpoint of peer i made equal to the device's view
static void km_sync(km *k, int i, uint64_t now) {
    axis_dpeer *p = &k->dev->peers[i];
    _Static_assert(AXIS_KIF_KEYS >= AXIS_PEER_SLOTS, "every slot: the peer may send under an inactive one");
    for (int j = 0; j < AXIS_KIF_KEYS; j++) { // keys the device dropped
        int keep = 0;
        for (int w = 0; w < AXIS_PEER_SLOTS; w++) keep |= km_holds(k, p, &p->slots[w]) && p->slots[w].kp.local_index == k->keys[i][j];
        if (!k->keys[i][j] || keep) continue;
        axis_kif_txkey d = { .peer = (uint32_t)i, .local_index = k->keys[i][j] };
        if (k->cmd(k, AXIS_KIF_DEL_KEY, &d, sizeof d, NULL, 0)) k->failed = 1;
        if (k->tx[i] == k->keys[i][j]) k->tx[i] = 0;
        k->keys[i][j] = 0;
    }
    for (int w = 0; w < AXIS_PEER_SLOTS; w++) { // keys the device has and the kernel not yet
        axis_slot *s = &p->slots[w];
        if (!km_holds(k, p, s)) continue;
        int have = 0, free_at = -1;
        for (int j = 0; j < AXIS_KIF_KEYS; j++) {
            have |= k->keys[i][j] == s->kp.local_index;
            if (!k->keys[i][j] && free_at < 0) free_at = j;
        }
        if (have || free_at < 0) continue;
        axis_kif_key a = { .peer = (uint32_t)i, .local_index = s->kp.local_index, .remote_index = s->kp.remote_index };
        memcpy(a.tx, s->key_tx, 32), memcpy(a.rx, s->key_rx, 32);
        if (!k->cmd(k, AXIS_KIF_ADD_KEY, &a, sizeof a, NULL, 0)) k->keys[i][free_at] = s->kp.local_index;
        else k->failed = 1;
        axis_wipe(&a, sizeof a);
    }
    // data goes under the current key while it lives (device.c axis_device_tx)
    uint32_t tx = p->cur && p->cur->in_use && now - p->cur->born_ns < AXIS_REJECT_AFTER_TIME_NS ? p->cur->kp.local_index : 0;
    if (tx != k->tx[i]) {
        axis_kif_txkey t = { .peer = (uint32_t)i, .local_index = tx };
        if (!k->cmd(k, AXIS_KIF_SET_TX, &t, sizeof t, NULL, 0)) k->tx[i] = tx;
        else k->failed = 1;
    }
    axis_endpoint pri, sec;
    axis_kif_peer pe = { .peer = (uint32_t)i };
    if (axis_device_paths(k->dev, p, 0, &pri, &sec) && !km_ep_of(&pe.ep[0], &pri) && memcmp(&k->ep[i], &pe.ep[0], sizeof pe.ep[0])) {
        // what this peer owns in the userspace table, where the later configuration wins (spec §7.6)
        for (size_t j = 0; k->aip && j < k->aip->n && pe.naip < AXIS_KIF_AIPS; j++) {
            const axis_aip_entry *e = &k->aip->e[j];
            if (e->peer != p || e->v6) continue; // IPv4 in this phase
            memcpy(pe.aip[pe.naip].addr, e->addr, 4), pe.aip[pe.naip].cidr = e->bits, pe.aip[pe.naip++].family = 4;
        }
        if (!k->cmd(k, AXIS_KIF_SET_PEER, &pe, sizeof pe, NULL, 0)) k->ep[i] = pe.ep[0];
        else k->failed = 1;
    }
}

// an event from the kernel, under the device lock
static void km_event(km *k, const axis_kif_event *e, uint64_t now) {
    axis_endpoint from;
    axis_out out = { .len = 0 };
    axis_dpeer *p = NULL;
    km_ep_from(&from, &e->from);
    if (e->kind == AXIS_KIF_EV_RAW) {
        if (e->len >= 8 && e->data[0] == AXIS_MSG_DATA) { // data under an index we do not hold: maybe a RESET
            uint32_t idx;
            memcpy(&idx, e->data + 4, 4);
            axis_device_unknown(k->dev, idx, &from, now, &out);
        } else {
            int rc;
            axis_device_control(k->dev, now, under_load(&k->load, now), e->data, e->len, &from, &out, &rc);
        }
    } else { // FRAME, KEY_USED: authenticated by the kernel under local_index
        axis_keypair *kp = axis_device_rx(k->dev, e->local_index, now, &p);
        if (kp) {
            if (e->kind == AXIS_KIF_EV_FRAME && axis_is_frame(e->data, e->len))
                axis_device_frame(k->dev, p, kp, e->data, e->len, &from, now, &out);
            // Only empty DATA may roam here. Control frames can travel on alternate paths.
            axis_device_rx_ok(k->dev, p, kp, e->kind == AXIS_KIF_EV_FRAME && !e->len ? &from : NULL, now, 0);
            axis_keypair_put(kp);
        }
    }
    // A local peer can return confirmation before SEND completes. Publish RX keys first.
    for (int i = 0; i < k->npeers; i++) km_sync(k, i, now);
    km_send(k, &out);
}

// 10 Hz: counters, device timers, sync
static void km_tick(km *k, uint64_t now) {
    for (int i = 0; i < k->npeers; i++) {
        axis_dpeer *p = &k->dev->peers[i];
        axis_kif_txkey q = { .peer = (uint32_t)i };
        axis_kif_stats st, *s = &st;
        if (k->cmd(k, AXIS_KIF_GET_PEER, &q, sizeof q, &st, sizeof st)) {
            k->failed = 1;
            return;
        }
        k->all_keys = s->keys >= AXIS_PEER_SLOTS;
        if (k->ptx) k->ptx[i] = s->tx_bytes, k->prx[i] = s->rx_bytes;
        if (s->rx_data > k->rx_data[i] && p->cur) axis_device_rx_ok(k->dev, p, &p->cur->kp, NULL, now, 1); // liveness
        if (s->tx_packets > k->tx_pk[i] || s->tx_nokey > k->nokey[i]) { // data went out, or waited for a key
            axis_out out;
            axis_keypair *kp = axis_device_tx(k->dev, p, now, &out);
            if (kp) axis_keypair_put(kp);
            km_send(k, &out);
        }
        k->rx_data[i] = s->rx_data, k->tx_pk[i] = s->tx_packets, k->nokey[i] = s->tx_nokey;
    }
    axis_device_tick(k->dev, now, km_emit, k);
    for (int i = 0; i < k->npeers; i++) km_sync(k, i, now);
}

// at start: a handshake with every peer we can reach, and the kernel told about each peer
static void km_start(km *k, uint64_t now) {
    for (int i = 0; i < k->npeers; i++) {
        axis_out out;
        axis_keypair *kp = axis_device_tx(k->dev, &k->dev->peers[i], now, &out);
        if (kp) axis_keypair_put(kp);
        km_send(k, &out);
        km_sync(k, i, now);
    }
}
