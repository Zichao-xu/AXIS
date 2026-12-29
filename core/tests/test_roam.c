// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// A real E047 handshake, host-compiled kernel receive path and service event handler.
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include "../tools/kmode_core.h"
#include "axis/crypto.h"
#include "../../platform/kernel/kcore.c"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "roam failed at %d\n", __LINE__); exit(1); } } while (0)

// TEST-NET-1 or documentation IPv6: every case runs over both outer families.
static int outer6;
static axis_kif_ep host_at(uint8_t host, uint16_t port) {
    axis_kif_ep e = {.addr = {0x20, 1, 0xd, 0xb8, [15] = host}, .port = htons(port)};
    if (!outer6) memcpy(e.addr, (uint8_t[16]){[10] = 0xff, 0xff, 192, 0, 2, host}, 16);
    return e;
}
static int is_at(kc *k, axis_kif_ep want) {
    axis_kif_ep e;
    return kc_peer_ep(k, 0, &e) && !memcmp(&e, &want, sizeof e);
}

static axis_kif_event event;
static void record(int kind, uint32_t ix, const axis_kif_ep *from, const void *data, uint32_t len) {
    if (kind != AXIS_KIF_EV_FRAME) return;
    event.kind = kind;
    event.local_index = ix;
    event.from = *from;
    event.len = len;
    if (len) memcpy(event.data, data, len);
}

static int command(km *service, int cmd, const void *body, int n, void *reply, int size) {
    CHECK(cmd == AXIS_KIF_SEND);
    return 0;
}

static void check(unsigned lane, int kind, int change) { // change: the move crosses families
    uint8_t seed[32] = {1}, remote[32] = {2}, pair[32] = {3};
    axis_device d, a;
    CHECK(!axis_device_init(&d, seed, 1) && !axis_device_init(&a, remote, 1));
    d.export_keys = 1;
    axis_kif_ep first = host_at(1, 1), moved;
    outer6 ^= change, moved = host_at(1, 2), outer6 ^= change;
    axis_endpoint old;
    km_ep_from(&old, &first);
    axis_dpeer *p = axis_device_add_peer(&d, a.id.pub, pair, &old);
    axis_dpeer *sender = axis_device_add_peer(&a, d.id.pub, pair, &old);
    CHECK(p && sender);
    axis_out x, y;
    int rc;
    CHECK(!axis_device_tx(&a, sender, 1, &x));
    axis_device_control(&d, 1, 0, x.msg, x.len, &old, &y, &rc);
    axis_device_control(&a, 1, 0, y.msg, y.len, &old, &x, &rc);
    CHECK(axis_device_control(&d, 1, 0, x.msg, x.len, &old, &y, &rc) == p);
    axis_slot *s = p->cur;
    axis_buf confirmation = {y.msg, (uint32_t)y.len, sizeof y.msg};
    uint8_t status;
    CHECK(axis_open_batch(&sender->next->kp, &confirmation, 1, &status) == 1);
    axis_device_rx_ok(&a, sender, &sender->next->kp, &old, 2, 0);

    kc k = {0};
    k.peer[0].key[0] = kp_new(s->key_tx, s->key_rx, s->kp.local_index, s->kp.remote_index);
    CHECK(k.peer[0].key[0]);
    CHECK(ep_put(&k.peer[0].ep, &first));
    uint8_t data[64] = {0};
    data[AXIS_HDR_LEN+1] = kind;
    axis_buf b = {data, kind == 1 ? 18u : kind ? 10u : 0u, sizeof data};
    axis_keypair *tx = &sender->cur->kp;
    CHECK(axis_seal_batch_on(tx, &tx->tx, lane, &b, 1) == 1);
    kc_rx r = {.from=moved, .w=data, .len=b.len};
    event.kind = 0;
    test_event = record;
    kc_open(&k, 0, &r, 1);
    CHECK(r.verdict == KC_RX_TAKEN);
    int roam = !kind && !lane;
    CHECK(is_at(&k, roam ? moved : first));
    CHECK(!!event.kind == !lane);
    km service = {.dev=&d, .cmd=command};
    if (event.kind) km_event(&service, &event, 3);
    CHECK((memcmp(&p->ep, &old, sizeof old) != 0) == roam);
    CHECK(s->have_token == (kind == 1));
    kc_reset(&k);
    axis_device_free(&a);
    axis_device_free(&d);
}
// Kernel mode answers handshake work with cookies under load, like the userspace path (spec 5).
static uint8_t replied;
static int capture(km *service, int cmd, const void *body, int n, void *reply, int size) {
    if (cmd == AXIS_KIF_SEND) replied = ((const axis_kif_send *)body)->data[0];
    return 0;
}
static void cookie(uint64_t limit) {
    uint8_t seed[32] = {4}, remote[32] = {5}, pair[32] = {6};
    axis_device d, a;
    CHECK(!axis_device_init(&d, seed, 1) && !axis_device_init(&a, remote, 1));
    axis_kif_event e = {.kind = AXIS_KIF_EV_RAW, .from = host_at(1, 1)};
    axis_endpoint from;
    km_ep_from(&from, &e.from);
    axis_dpeer *sender = axis_device_add_peer(&a, d.id.pub, pair, &from);
    CHECK(axis_device_add_peer(&d, a.id.pub, pair, NULL) && sender);
    axis_out x;
    CHECK(!axis_device_tx(&a, sender, 1, &x) && x.len == AXIS_HS1_LEN);
    e.len = (uint32_t)x.len;
    memcpy(e.data, x.msg, x.len);
    km service = {.dev = &d, .load = {.limit = limit}, .cmd = capture};
    replied = 0;
    km_event(&service, &e, 1);
    CHECK(replied == (limit ? AXIS_MSG_RESP : AXIS_MSG_COOKIE));
    axis_device_free(&a);
    axis_device_free(&d);
}
// Spec 8 on the kernel path: an inner source belongs to the peer with its longest prefix,
// so an exit cannot use a member's address and a member cannot use the exit's.
static size_t packet(uint8_t *ip, const char *src, const char *dst) { // headers only; the IP packet's length
    int v6 = !!strchr(src, ':'), af = v6 ? AF_INET6 : AF_INET;
    memset(ip, 0, 40);
    ip[0] = v6 ? 0x60 : 0x45, ip[3] = v6 ? 0 : 20;
    CHECK(inet_pton(af, src, ip + (v6 ? 8 : 12)) == 1 && inet_pton(af, dst, ip + (v6 ? 24 : 16)) == 1);
    return v6 ? 40 : 20;
}
static void source(kc *k, axis_keypair *from, unsigned owner, const char *host, int deliver) {
    uint8_t buf[AXIS_OVERHEAD + 40];
    size_t n = packet(buf + AXIS_HDR_LEN, host, strchr(host, ':') ? "fd00::9" : "10.0.0.9");
    axis_buf b = {buf, (uint32_t)n, sizeof buf};
    CHECK(axis_seal_batch(from, &b, 1) == 1);
    kc_rx r = {.w = buf, .len = b.len, .from = host_at(1, 1)};
    kc_open(k, 0, &r, 1);
    CHECK((r.verdict == KC_RX_DELIVER) == deliver && k->peer[owner].rx_data && (!deliver || r.pl == n));
}
static void send_to(kc *k, const char *dst, int want) {
    uint8_t ip[40];
    size_t n = packet(ip, strchr(dst, ':') ? "fd00::9" : "10.0.0.9", dst);
    CHECK(kc_peer_of(k, ip, (uint32_t)n) == want && kc_peer_of(k, ip, (uint32_t)n - 1) == -1);
}
static void allow(kc *k, unsigned peer, const char *const *aips) {
    axis_kif_peer p = {.peer = peer};
    for (; *aips; aips++, p.naip++) {
        char a[64];
        int v6 = !!strchr(*aips, ':');
        CHECK(sscanf(*aips, "%63[^/]/%u", a, &p.aip[p.naip].cidr) == 2);
        CHECK(inet_pton(v6 ? AF_INET6 : AF_INET, a, p.aip[p.naip].addr) == 1);
        p.aip[p.naip].family = v6 ? 6 : 4;
    }
    CHECK(!set_peer(k, &p));
}
static void ownership(void) {
    static kc k;
    static axis_keypair remote[2];
    allow(&k, 0, (const char *[]){"0.0.0.0/1", "128.0.0.0/1", "10.0.0.4/32", "::/0", "fd00::4/128", "fd00:0:0:1:8000::/65", NULL});
    allow(&k, 1, (const char *[]){"10.0.0.2/32", "fd00::2/128", "fd00:0:0:1::/64", NULL});
    for (unsigned i = 0; i < 2; i++) {
        axis_kif_key key = {.peer = i, .local_index = i + 1, .remote_index = i + 1};
        CHECK(!axis_randombytes(key.tx, 32) && !axis_randombytes(key.rx, 32));
        CHECK(!axis_keypair_init(remote + i, key.rx, key.tx, i + 1, i + 1, 0) && !add_key(&k, &key));
    }
    source(&k, remote + 0, 0, "8.8.8.8", 1);  // the exit forwards the Internet
    source(&k, remote + 0, 0, "10.0.0.4", 1); // and its own address
    source(&k, remote + 0, 0, "10.0.0.2", 0); // never a member's
    source(&k, remote + 1, 1, "10.0.0.2", 1); // a member sends as itself
    source(&k, remote + 1, 1, "8.8.8.8", 0);  // never as the exit
    source(&k, remote + 0, 0, "2001:db8::8", 1);
    source(&k, remote + 0, 0, "fd00::4", 1);
    source(&k, remote + 0, 0, "fd00::2", 0);
    source(&k, remote + 1, 1, "fd00::2", 1);
    source(&k, remote + 1, 1, "2001:db8::8", 0);
    source(&k, remote + 1, 1, "fd00:0:0:1::7", 1);
    source(&k, remote + 1, 1, "fd00:0:0:1:8000::7", 0); // longest match beyond the first 64 bits
    send_to(&k, "10.0.0.2", 1), send_to(&k, "8.8.8.8", 0);
    send_to(&k, "fd00::2", 1), send_to(&k, "2001:db8::8", 0);
    send_to(&k, "fd00:0:0:1::7", 1), send_to(&k, "fd00:0:0:1:8000::7", 0);
    // One family's default route never carries the other, not even through a mapped address.
    allow(&k, 0, (const char *[]){"::/0", NULL}), send_to(&k, "8.8.8.8", -1), send_to(&k, "::ffff:8.8.8.8", 0);
    allow(&k, 0, (const char *[]){"0.0.0.0/0", NULL}), send_to(&k, "2001:db8::8", -1), send_to(&k, "::ffff:8.8.8.8", -1);
    for (int i = 0; i < 2; i++) axis_keypair_wipe(remote + i);
    kc_reset(&k);
}
static void lengths(void) {
    uint8_t ip[1500] = {0x60, [5] = 100, [6] = 17};
    CHECK(kc_ip_len(ip, 140) == 140 && kc_ip_len(ip, 1500) == 140 && !kc_ip_len(ip, 139) && !kc_ip_len(ip, 39));
    ip[0] = 0x45, ip[2] = 0, ip[3] = 60;
    CHECK(kc_ip_len(ip, 60) == 60 && !kc_ip_len(ip, 59) && !kc_ip_len(ip, 19));
    ip[3] = 19;
    CHECK(!kc_ip_len(ip, 60));
    ip[0] = 0x50;
    CHECK(!kc_ip_len(ip, 1500) && !kc_ip_len(ip, 0));
    // A flow keeps its lane; its ports and its neighbours' addresses spread over every lane.
    for (int v6 = 0; v6 < 2; v6++) {
        unsigned ports = 0, hosts = 0;
        int l4 = v6 ? 40 : 20;
        memset(ip, 0, 60), ip[0] = v6 ? 0x60 : 0x45, ip[v6 ? 6 : 9] = 17;
        for (int i = 0; i < 256; i++) {
            ip[l4 + 1] = (uint8_t)i, ports |= 1u << kc_flow_lane(ip, 44);
            CHECK(kc_flow_lane(ip, 44) == kc_flow_lane(ip, 1500));
            ip[l4 + 1] = 0, ip[l4 - 1] = (uint8_t)i, hosts |= 1u << kc_flow_lane(ip, 44), ip[l4 - 1] = 0;
        }
        CHECK(ports == 0xfffe && hosts == 0xfffe);
    }
}
// Readers of an endpoint that two writers keep changing between the families see one or the
// other whole, never a mix, and a writer that finds the other at work changes nothing.
#include <pthread.h>
static kc_ep shared_ep;
static _Atomic int moving;
static void *mover(void *arg) {
    axis_kif_ep v;
    memset(&v, *(uint8_t *)arg, sizeof v);
    for (int i = 0; i < 2000000; i++) ep_put(&shared_ep, &v);
    moving--;
    return NULL;
}
static void torn(void) {
    pthread_t t[2];
    uint8_t fill[2] = {0x11, 0x22};
    unsigned seen = 0;
    moving = 2;
    for (int i = 0; i < 2; i++) CHECK(!pthread_create(&t[i], NULL, mover, &fill[i]));
    while (moving) {
        uint8_t b[sizeof(axis_kif_ep)];
        if (!ep_get(&shared_ep, (axis_kif_ep *)(void *)b)) continue;
        for (size_t i = 1; i < sizeof b; i++) CHECK(b[i] == b[0]);
        seen++;
    }
    for (int i = 0; i < 2; i++) pthread_join(t[i], NULL);
    CHECK(seen && !shared_ep.busy && !(shared_ep.seq & 1));
}
// Both peers rekey at once, again and again, each in kernel mode (issue 20): whatever key one
// kernel seals under, the other kernel still holds.
typedef struct { axis_device d; km m; kc k; uint8_t ip; } side;
static side two[2];
static struct { int to; uint32_t len; uint8_t b[AXIS_KIF_DATA_MAX]; } wire[64];
static int queued;
static axis_kif_event got[8];
static int ngot;
static void collect(int kind, uint32_t ix, const axis_kif_ep *from, const void *data, uint32_t len) {
    axis_kif_event *e = &got[ngot++];
    memset(e, 0, sizeof *e);
    e->kind = kind, e->local_index = ix, e->from = *from, e->len = len;
    if (len) memcpy(e->data, data, len);
}
static int old_driver; // holds three keys per peer and does not say so
static int kernel(km *m, int cmd, const void *body, int n, void *reply, int size) {
    side *s = m->tp;
    if (cmd == AXIS_KIF_SEND) {
        const axis_kif_send *o = body;
        CHECK(queued < 64);
        wire[queued].to = s == &two[0], wire[queued].len = o->len;
        memcpy(wire[queued++].b, o->data, o->len);
        return 0;
    }
    uint8_t copy[sizeof(axis_kif_peer)];
    uint32_t rlen = (uint32_t)size;
    memcpy(copy, body, (size_t)n);
    int err = kc_cmd(&s->k, cmd, copy, (uint32_t)n, reply, &rlen);
    if (cmd == AXIS_KIF_GET_PEER && old_driver) ((axis_kif_stats *)reply)->keys = 0;
    return err;
}
static void holds_sender_keys(void) {
    for (int i = 0; i < 2; i++) {
        int n = 0;
        for (int j = 0; j < KC_KEYS; j++) n += !!two[i].k.peer[0].key[j];
        CHECK(!two[i].m.failed && (!old_driver || n <= 3));
        if (old_driver) continue; // it may lose packets here, never the session
        kc_kp *tx = two[i].k.peer[0].tx;
        CHECK(!tx || find_key(&two[!i].k.peer[0], tx->kp.remote_index));
    }
}
static void deliver(int first, uint64_t now) { // the oldest datagram, or the newest
    int at = first ? 0 : queued - 1;
    side *r = &two[wire[at].to];
    uint8_t b[AXIS_KIF_DATA_MAX];
    uint32_t len = wire[at].len;
    memcpy(b, wire[at].b, len);
    memmove(wire + at, wire + at + 1, (size_t)(queued - at - 1) * sizeof wire[0]);
    queued--;
    kc_rx x = {.from = host_at(r == &two[0] ? 2 : 1, 1), .w = b, .len = len};
    ngot = 0;
    kc_open(&r->k, 0, &x, 1);
    for (int i = 0; i < ngot; i++) km_event(&r->m, &got[i], now);
    holds_sender_keys();
}
static void simultaneous(int order) {
    test_event = collect;
    for (int i = 0; i < 2; i++) {
        uint8_t seed[32] = {(uint8_t)(7 + i)};
        CHECK(!axis_device_init(&two[i].d, seed, 1));
        two[i].d.export_keys = 1;
    }
    for (int i = 0; i < 2; i++) {
        axis_kif_ep to = host_at((uint8_t)(2 - i), 1);
        axis_endpoint ep;
        uint8_t pair[32] = {9};
        km_ep_from(&ep, &to);
        CHECK(axis_device_add_peer(&two[i].d, two[!i].d.id.pub, pair, &ep));
        memset(&two[i].k, 0, sizeof two[i].k);
        two[i].m = (km){.dev = &two[i].d, .cmd = kernel, .tp = &two[i], .npeers = 1};
    }
    uint64_t now = 1;
    for (int round = 0; round < 6; round++, now += AXIS_REKEY_AFTER_TIME_NS + 1) {
        for (int i = 0; i < 2; i++) { // data waits on both sides at the same moment
            axis_out out;
            axis_keypair *kp = axis_device_tx(&two[i].d, &two[i].d.peers[0], now, &out);
            if (kp) axis_keypair_put(kp);
            km_send(&two[i].m, &out);
            km_tick(&two[i].m, now);
            CHECK(two[i].m.all_keys == !old_driver);
        }
        for (int step = 0; queued; step++) deliver(order ? step & 1 : 1, now);
        CHECK(two[0].k.peer[0].tx && two[1].k.peer[0].tx);
    }
    for (int i = 0; i < 2; i++) kc_reset(&two[i].k), axis_device_free(&two[i].d);
}
// Spec 7.6 on the kernel path: an exact duplicate belongs to the later peer, as in userspace.
static kc dup_k;
static int forward(km *service, int cmd, const void *body, int n, void *reply, int size) {
    CHECK(cmd == AXIS_KIF_SET_PEER);
    return set_peer(&dup_k, body);
}
static void duplicate(void) {
    uint8_t seed[3][32] = {{7}, {8}, {9}}, pair[2][32] = {{10}, {11}};
    axis_device d, r[2];
    axis_aip table = {0};
    axis_kif_ep ep = host_at(1, 1);
    axis_endpoint e;
    km_ep_from(&e, &ep);
    CHECK(!axis_device_init(&d, seed[0], 2));
    const char *aips[2][2] = {{"10.0.0.2/32", "fd00:1::/32"}, {"10.0.0.2", "fd00::2"}};
    for (int i = 0; i < 2; i++) {
        CHECK(!axis_device_init(&r[i], seed[i + 1], 1) && axis_device_add_peer(&d, r[i].id.pub, pair[i], &e));
        for (int j = 0; j < 2 && aips[i][j]; j++) CHECK(!axis_aip_add(&table, aips[i][j], &d.peers[i]));
    }
    km service = {.dev = &d, .cmd = forward, .aip = &table};
    km_sync(&service, 0, 1), km_sync(&service, 1, 1);
    for (int i = 0; i < 3; i++) { // both tables agree
        uint8_t ip[40];
        size_t n = packet(ip, i ? "fd00::9" : "10.0.0.9", (const char *[]){"10.0.0.2", "fd00::2", "fd00:1::5"}[i]);
        axis_dpeer *want = axis_aip_lookup(&table, ip, n, 0);
        CHECK(want == &d.peers[i < 2] && kc_peer_of(&dup_k, ip, (uint32_t)n) == want - d.peers);
    }
    CHECK(dup_k.peer[0].naip == 1 && dup_k.peer[1].naip == 2 && !service.failed);
    kc_reset(&dup_k);
    axis_aip_free(&table);
    for (int i = 0; i < 2; i++) axis_device_free(&r[i]);
    axis_device_free(&d);
}
int main(void) {
    (void)km_start;
    (void)km_tick;
    lengths();
    torn();
    for (outer6 = 0; outer6 < 2; outer6++) {
        ownership();
        duplicate();
        for (int i = 0; i < 10; i++) i % 5 == 4 ? check(1, 0, i / 5) : check(0, i % 5, i / 5);
        cookie(0);
        cookie(100);
        old_driver = 0, simultaneous(0), simultaneous(1);
        old_driver = 1, simultaneous(0), simultaneous(1);
    }
    puts("roaming, source ownership, duplicate prefixes and cookies: all passed");
}
