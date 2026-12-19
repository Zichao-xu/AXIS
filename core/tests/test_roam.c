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

static int command(km *service, int cmd, const void *body, int n, void *unused, int size) {
    CHECK(cmd == AXIS_KIF_SEND);
    if (service->tp) {
        axis_kif_send *reply = service->tp;
        CHECK(n > 0 && (size_t)n <= sizeof *reply && !reply->len);
        memcpy(reply, body, n);
    }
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

// Host equivalent of one inbound raw datagram and its optional kernel SEND.
static void raw(km *service, axis_kif_event *e, uint64_t now, int expected) {
    axis_kif_send *reply = service->tp;
    reply->len = 0;
    km_event(service, e, now);
    if (!expected) CHECK(!reply->len);
    else {
        CHECK(axis_msg_type(reply->data, reply->len) == expected);
        CHECK(!memcmp(&reply->to, &e->from, sizeof e->from));
    }
}

static void cookies(int challenge_conf) {
    uint8_t seed[32] = {1}, remote[32] = {2}, pair[32] = {3};
    axis_device d, a;
    CHECK(!axis_device_init(&d, seed, 1) && !axis_device_init(&a, remote, 1));
    axis_kif_event e = {.kind = AXIS_KIF_EV_RAW, .from = {.family = 4, .port = htons(1), .addr = {192,0,2,1}}};
    axis_endpoint from;
    km_ep_from(&from, &e.from);
    axis_dpeer *sender = axis_device_add_peer(&a, d.id.pub, pair, &from);
    axis_dpeer *peer = axis_device_add_peer(&d, a.id.pub, pair, NULL);
    CHECK(sender && peer);
    axis_kif_send reply;
    km service = {.dev = &d, .cmd = command, .tp = &reply, .load = {.limit = 1}};
    const uint64_t second = 1000000000ULL;
    uint64_t now = second;
    raw(&service, &e, now, 0); // malformed
    e.len = AXIS_RESET_LEN;
    e.data[0] = AXIS_MSG_RESET;
    e.data[1] = AXIS_PROTOCOL_VERSION;
    raw(&service, &e, now, 0);
    CHECK(!service.load.count);
    axis_out x;
    int rc;
    CHECK(!axis_device_tx(&a, sender, now, &x) && x.len == AXIS_HS1_LEN);
    e.len = (uint32_t)x.len;
    memcpy(e.data, x.msg, e.len);
    raw(&service, &e, now, AXIS_MSG_RESP); // exactly at the limit
    if (challenge_conf) {
        axis_device_control(&a, now, 0, reply.data, reply.len, &from, &x, &rc);
        CHECK(!rc && x.len == AXIS_HS3_LEN);
        e.len = (uint32_t)x.len;
        memcpy(e.data, x.msg, e.len);
    }
    now += second - 1;
    raw(&service, &e, now, AXIS_MSG_COOKIE);
    CHECK(!peer->cur && service.load.count == 2);
    axis_device_control(&a, now, 0, reply.data, reply.len, &from, &x, &rc);
    CHECK(!rc && x.len == e.len);
    e.data[challenge_conf ? AXIS_HS3_MAC1 : AXIS_HS1_MAC1] ^= 1;
    raw(&service, &e, now, 0); // no reply without admission
    CHECK(!peer->cur && d.stat_cookies_sent == 1);
    e.data[challenge_conf ? AXIS_HS3_MAC1 : AXIS_HS1_MAC1] ^= 1;
    axis_kif_event retry = e;
    memcpy(retry.data, x.msg, x.len);
    raw(&service, &retry, now, challenge_conf ? AXIS_MSG_DATA : AXIS_MSG_RESP);
    if (challenge_conf) CHECK(peer->cur && reply.len == AXIS_OVERHEAD);
    else {
        raw(&service, &e, now + 1, AXIS_MSG_RESP); // exact window boundary
        CHECK(service.load.count == 1);
    }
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
int main(void) {
    ownership();
    (void)km_start;
    (void)km_tick;
    for (int i = 0; i <= 3; i++) check(0, i);
    check(1, 0);
    cookies(0);
    cookies(1);
    puts("roaming, source ownership and cookies: all passed");
}
