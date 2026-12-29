/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
#pragma once
static uint64_t now_ns(void);

// Cookie gate (spec 5) for every service and path: per device, over limit handshake msgs/s, or forced.
typedef struct { uint64_t t0, n, limit; int force; } axis_load;
static int under_load(axis_load *l, uint64_t now) {
    if (now - l->t0 >= 1000000000ULL) l->t0 = now, l->n = 0;
    return l->force || ++l->n > l->limit;
}

// handshake messages per second this core can answer: time the responder's two steps
static uint64_t handshake_capacity(void) {
    axis_identity a = {0}, b = {0};
    axis_peer pa = {0}, pb = {0};
    axis_biscuits bis = {0};
    uint8_t m1[AXIS_HS1_LEN], m2[AXIS_HS2_LEN], m3[AXIS_HS3_LEN];
    axis_session_keys k;
    uint64_t rate = 0;
    if (axis_identity_generate(&a) || axis_identity_generate(&b)) goto cleanup;
    uint8_t pair[32];
    if (axis_randombytes(pair, sizeof pair) || axis_peer_init(&pa, &a, b.pub, pair) ||
        axis_peer_init(&pb, &b, a.pub, pair)) goto cleanup;
    axis_biscuits_rotate(&bis, 1);
    uint64_t best = UINT64_MAX;
    for (int i = 0; i < 5; i++) {
        axis_hs3 h;
        axis_hs1_create(&pa, (uint32_t)i + 1, m1);
        uint64_t t0 = now_ns();
        axis_hs2_create(&b, &bis, 0, 7, m1, sizeof m1, m2);
        uint64_t t1 = now_ns();
        axis_hs2_consume(&a, &pa, m2, sizeof m2, m3, &k);
        uint64_t t2 = now_ns();
        if (!axis_hs3_open(&b, &bis, m3, sizeof m3, &h)) axis_hs3_finish(&pb, &h, &k);
        axis_wipe(&h, sizeof h);
        uint64_t t = (t1 - t0) + (now_ns() - t2);
        if (t < best) best = t;
    }
    rate = 2 * 1000000000ULL / (best ? best : 1); // two messages per handshake
cleanup:
    axis_wipe(pair, sizeof pair);
    axis_wipe(&a, sizeof a), axis_wipe(&b, sizeof b), axis_wipe(&k, sizeof k), axis_wipe(&bis, sizeof bis);
    axis_peer_wipe(&pa), axis_peer_wipe(&pb);
    return rate;
}
