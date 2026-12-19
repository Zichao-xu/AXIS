// A real E047 handshake, host-compiled kernel receive path and service event handler.
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include "../tools/kmode_core.h"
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
int main(void) {
    (void)km_start;
    (void)km_tick;
    for (int i = 0; i <= 3; i++) check(0, i);
    check(1, 0);
    cookie(0);
    cookie(100);
    puts("roaming: all passed");
}
