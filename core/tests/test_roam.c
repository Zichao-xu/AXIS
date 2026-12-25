// A real E047 handshake, host-compiled kernel receive path and service event handler.
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include "../tools/kmode_core.h"
#include "axis/crypto.h"
#include "../../platform/kernel/kcore.c"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "roam failed at %d\n", __LINE__); exit(1); } } while (0)

static axis_kif_event event;
static void record(int kind, uint32_t ix, uint32_t src, uint16_t port, const void *data, uint32_t len) {
    if (kind != AXIS_KIF_EV_FRAME) return;
    event.kind = kind;
    event.local_index = ix;
    event.from.family = 4;
    event.from.port = port;
    memcpy(event.from.addr, &src, 4);
    event.len = len;
    if (len) memcpy(event.data, data, len);
}

static int command(km *service, int cmd, const void *body, int n, void *reply, int size) {
    CHECK(cmd == AXIS_KIF_SEND);
    return 0;
}

static void check(unsigned lane, int kind) {
    uint8_t seed[32] = {1}, remote[32] = {2}, pair[32] = {3};
    axis_device d, a;
    CHECK(!axis_device_init(&d, seed, 1) && !axis_device_init(&a, remote, 1));
    d.export_keys = 1;
    axis_kif_ep first = {.family = 4, .port = htons(1), .addr = {192,0,2,1}};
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
    k.peer[0].ep = kc_ep(1, first.port);
    uint8_t data[64] = {0};
    data[AXIS_HDR_LEN+1] = kind;
    axis_buf b = {data, kind == 1 ? 18u : kind ? 10u : 0u, sizeof data};
    axis_keypair *tx = &sender->cur->kp;
    CHECK(axis_seal_batch_on(tx, &tx->tx, lane, &b, 1) == 1);
    kc_rx r = {.src=1, .sport=htons(2), .w=data, .len=b.len};
    event.kind = 0;
    test_event = record;
    kc_open(&k, 0, &r, 1);
    CHECK(r.verdict == KC_RX_TAKEN);
    int roam = !kind && !lane;
    CHECK(k.peer[0].ep == kc_ep(1, roam ? r.sport : first.port));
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
    axis_kif_event e = {.kind = AXIS_KIF_EV_RAW, .from = {.family = 4, .port = htons(1), .addr = {192,0,2,1}}};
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
static void source(kc *k, axis_keypair *from, unsigned owner, uint32_t host, int deliver) {
    uint8_t buf[AXIS_OVERHEAD + 20] = {0};
    uint32_t addr = htonl(host);
    buf[AXIS_HDR_LEN] = 0x45, buf[AXIS_HDR_LEN + 3] = 20;
    memcpy(buf + AXIS_HDR_LEN + 12, &addr, 4);
    axis_buf b = {buf, 20, sizeof buf};
    CHECK(axis_seal_batch(from, &b, 1) == 1);
    kc_rx r = {.w = buf, .len = b.len};
    kc_open(k, 0, &r, 1);
    CHECK((r.verdict == KC_RX_DELIVER) == deliver && k->peer[owner].rx_data);
}
static void ownership(void) {
    static kc k;
    static axis_keypair remote[2];
    const char *aips[2][3] = {{"0.0.0.0/1", "128.0.0.0/1", "10.0.0.4/32"}, {"10.0.0.2/32"}};
    for (unsigned i = 0; i < 2; i++) {
        axis_kif_peer p = {.peer = i, .naip = i ? 1 : 3};
        for (unsigned j = 0; j < p.naip; j++) {
            unsigned a, b, c, d, n;
            CHECK(sscanf(aips[i][j], "%u.%u.%u.%u/%u", &a, &b, &c, &d, &n) == 5);
            p.aip[j].family = 4, p.aip[j].cidr = n;
            p.aip[j].addr[0] = a, p.aip[j].addr[1] = b, p.aip[j].addr[2] = c, p.aip[j].addr[3] = d;
        }
        CHECK(!set_peer(&k, &p));
        axis_kif_key key = {.peer = i, .local_index = i + 1, .remote_index = i + 1};
        CHECK(!axis_randombytes(key.tx, 32) && !axis_randombytes(key.rx, 32));
        CHECK(!axis_keypair_init(remote + i, key.rx, key.tx, i + 1, i + 1, 0) && !add_key(&k, &key));
    }
    source(&k, remote + 0, 0, 0x08080808, 1); // the exit forwards the Internet
    source(&k, remote + 0, 0, 0x0a000004, 1); // and its own address
    source(&k, remote + 0, 0, 0x0a000002, 0); // never a member's
    source(&k, remote + 1, 1, 0x0a000002, 1); // a member sends as itself
    source(&k, remote + 1, 1, 0x08080808, 0); // never as the exit
    for (int i = 0; i < 2; i++) axis_keypair_wipe(remote + i);
    kc_reset(&k);
}
// Both peers rekey at once, again and again, each in kernel mode (issue 20): whatever key one
// kernel seals under, the other kernel still holds.
typedef struct { axis_device d; km m; kc k; uint8_t ip; } side;
static side two[2];
static struct { int to; uint32_t len; uint8_t b[AXIS_KIF_DATA_MAX]; } wire[64];
static int queued;
static axis_kif_event got[8];
static int ngot;
static void collect(int kind, uint32_t ix, uint32_t src, uint16_t port, const void *data, uint32_t len) {
    axis_kif_event *e = &got[ngot++];
    memset(e, 0, sizeof *e);
    e->kind = kind, e->local_index = ix, e->from.family = 4, e->from.port = port, e->len = len;
    memcpy(e->from.addr, &src, 4);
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
    uint32_t src = htonl(0xc0000200u | (r == &two[0] ? 2 : 1));
    kc_rx x = {.src = src, .sport = htons(1), .w = b, .len = len};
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
        axis_kif_ep at = {.family = 4, .port = htons(1), .addr = {192, 0, 2, (uint8_t)(2 - i)}};
        axis_endpoint ep;
        uint8_t pair[32] = {9};
        km_ep_from(&ep, &at);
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
    axis_kif_ep ep = {.family = 4, .port = htons(1), .addr = {192,0,2,1}};
    axis_endpoint e;
    km_ep_from(&e, &ep);
    CHECK(!axis_device_init(&d, seed[0], 2));
    const char *aips[2][2] = {{"10.0.0.2/32", "10.1.0.0/16"}, {"10.0.0.2"}};
    for (int i = 0; i < 2; i++) {
        CHECK(!axis_device_init(&r[i], seed[i + 1], 1) && axis_device_add_peer(&d, r[i].id.pub, pair[i], &e));
        for (int j = 0; j < 2 && aips[i][j]; j++) CHECK(!axis_aip_add(&table, aips[i][j], &d.peers[i]));
    }
    km service = {.dev = &d, .cmd = forward, .aip = &table};
    km_sync(&service, 0, 1), km_sync(&service, 1, 1);
    uint8_t ip[20] = {0x45};
    for (uint32_t host = 0x0a000002; host <= 0x0a010005; host += 0x10003) {
        uint32_t a = htonl(host);
        memcpy(ip + 16, &a, 4);
        axis_dpeer *want = axis_aip_lookup(&table, ip, sizeof ip, 0);
        CHECK(want && kc_peer_of(&dup_k, a) == want - d.peers);
    }
    CHECK(dup_k.peer[0].naip == 1 && dup_k.peer[1].naip == 1 && !service.failed);
    kc_reset(&dup_k);
    axis_aip_free(&table);
    for (int i = 0; i < 2; i++) axis_device_free(&r[i]);
    axis_device_free(&d);
}
int main(void) {
    ownership();
    duplicate();
    (void)km_start;
    (void)km_tick;
    for (int i = 0; i <= 3; i++) check(0, i);
    check(1, 0);
    cookie(0);
    cookie(100);
    simultaneous(0);
    simultaneous(1);
    old_driver = 1, simultaneous(0), simultaneous(1);
    puts("roaming, source ownership, duplicate prefixes and cookies: all passed");
}
