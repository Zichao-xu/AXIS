#pragma once
#include "axis/device.h"
#include <time.h>

typedef struct { uint64_t start, count, limit; } axis_load;

// Spec 5: one window per service, serialized with its control messages.
static axis_dpeer *service_control(axis_device *dev, axis_load *load, uint64_t now, const uint8_t *msg, size_t len,
                                   const axis_endpoint *from, axis_out *out, int *rc) {
    int type = axis_msg_type(msg, len);
    if (type == AXIS_MSG_HELLO || type == AXIS_MSG_RESP || type == AXIS_MSG_CONF || type == AXIS_MSG_COOKIE) {
        if (now - load->start >= 1000000000ULL) load->start = now, load->count = 0;
        load->count++;
    }
    return axis_device_control(dev, now, load->count > load->limit, msg, len, from, out, rc);
}

static inline uint64_t clock_ns(clockid_t clock) {
    struct timespec ts;
    clock_gettime(clock, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

// Two messages per handshake: half capacity is one second divided by both responder steps.
static inline axis_load cookie_load(void) {
    axis_identity a = {0}, b = {0};
    axis_peer pa = {0}, pb = {0};
    axis_biscuits bis = {0};
    uint8_t m1[AXIS_HS1_LEN], m2[AXIS_HS2_LEN], m3[AXIS_HS3_LEN];
    axis_session_keys k;
    axis_load load = {0};
    if (axis_identity_generate(&a) || axis_identity_generate(&b)) goto cleanup;
    uint8_t pair[32];
    if (axis_randombytes(pair, sizeof pair) || axis_peer_init(&pa, &a, b.pub, pair) ||
        axis_peer_init(&pb, &b, a.pub, pair)) goto cleanup;
    axis_biscuits_rotate(&bis, 1);
    uint64_t best = UINT64_MAX;
    for (int i = 0; i < 5; i++) {
        axis_hs3 h;
        axis_hs1_create(&pa, (uint32_t)i + 1, m1);
        uint64_t t0 = clock_ns(CLOCK_MONOTONIC);
        axis_hs2_create(&b, &bis, 0, 7, m1, sizeof m1, m2);
        uint64_t t1 = clock_ns(CLOCK_MONOTONIC);
        axis_hs2_consume(&a, &pa, m2, sizeof m2, m3, &k);
        uint64_t t2 = clock_ns(CLOCK_MONOTONIC);
        if (!axis_hs3_open(&b, &bis, m3, sizeof m3, &h)) axis_hs3_finish(&pb, &h, &k);
        axis_wipe(&h, sizeof h);
        uint64_t t = (t1 - t0) + (clock_ns(CLOCK_MONOTONIC) - t2);
        if (t < best) best = t;
    }
    load.limit = 1000000000ULL / (best ? best : 1);
cleanup:
    axis_wipe(pair, sizeof pair);
    axis_wipe(&a, sizeof a), axis_wipe(&b, sizeof b), axis_wipe(&k, sizeof k), axis_wipe(&bis, sizeof bis);
    axis_peer_wipe(&pa), axis_peer_wipe(&pb);
    return load;
}
