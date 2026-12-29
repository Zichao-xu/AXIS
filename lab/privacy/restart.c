// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// Offline only. Reuse the device simulation, including both real crypto endpoints.
#include "axis/device.h"
static int silent;
static unsigned replies;
static void on_unknown(axis_device *d, uint32_t i, const axis_endpoint *e, uint64_t now, axis_out *o) {
    o->len = 0;
    if (!silent) axis_device_unknown(d, i, e, now, o);
    if (o->len) replies++;
}
#define axis_device_unknown on_unknown
#define main device_suite_main
#include "../../core/tests/test_device.c"
#undef main
#undef axis_device_unknown

// No pair is configured at the receiver. Use a local fixture for the first flight.
static void admission(void) {
    reset(2);
    know(0, 1, 1);
    send_data(0, 1);
    CHECK(qt == 1 && Q[0].len == AXIS_HS1_LEN);
    for (int load = 0; load <= 1; load++) {
        for (int change = 0; change < 3; change++) {
            pkt p = Q[0];
            if (change == 1) p.m[AXIS_HS1_MAC1] ^= 1;
            if (change == 2) p.m[p.len - 1] ^= 1;
            int rc;
            axis_out o;
            axis_device_control(&N[1].d, T, load, p.m, p.len, &p.from, &o, &rc);
            CHECK(o.len == (change == 1 ? 0 : load ? AXIS_COOKIE_LEN : AXIS_HS2_LEN));
            CHECK(N[1].d.npeers == 0);
            printf("load=%d change=%d reply=%zu bytes\n", load, change, (size_t)o.len);
        }
    }
    deliver();
    CHECK(!peer_of(0, 1)->cur && !N[1].got_data);
}

enum scenario { NORMAL, SILENT, RESTART_TX, LOST_HELLO, NO_ADDRESS };
static int recovery(enum scenario mode) {
    silent = mode != NORMAL;
    replies = 0;
    reset(2);
    know(0, 1, 1);
    know(1, 0, 0);
    send_data(0, 1);
    deliver();
    send_data(0, 1);
    deliver();
    settle();
    CHECK(N[1].got_data == 1 && peer_of(0, 1)->cur->have_token);
    T += S;
    axis_device_free(&N[1].d);
    axis_device_init(&N[1].d, N[1].priv, 8);
    know(1, 0, mode == RESTART_TX || mode == LOST_HELLO);
    if (mode >= RESTART_TX) {
        if (mode == LOST_HELLO) N[0].drop_type = AXIS_MSG_HELLO;
        send_data(1, 0); // local demand on the restarted node, before any inbound traffic
        deliver();
    }
    for (int elapsed = 0; elapsed <= 20; elapsed++, T += S) {
        settle();
        send_data(0, 1);
        deliver();
        if (N[1].got_data > 1) {
            uint64_t before = N[0].got_data;
            send_data(1, 0);
            deliver();
            CHECK(N[0].got_data == before + 1);
            CHECK(N[0].got_reset == (mode == NORMAL));
            CHECK(replies == (mode == NORMAL));
            return elapsed;
        }
    }
    return -1;
}

int main(void) {
    admission();
    const int expected[] = {1, 15, 0, 5, 15};
    for (int mode = NORMAL; mode <= NO_ADDRESS; mode++) {
        int elapsed = recovery(mode);
        printf("scenario=%d first delivery=%d s\n", mode, elapsed);
        CHECK(elapsed == expected[mode]);
    }
    reset(0);
    return fails != 0;
}
