/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
// E022: two simulated endpoints, real v3 messages, constant one-way delay.
// Only the simulator suppresses unknown-index replies. No sockets or saved keys.
#include "axis/device.h"
// Access the existing internal initiation path without exporting a production API.
#include "../../core/src/device.c"
static int mute, unknown, resets;
static void lost_index(axis_device *d, uint32_t i, const axis_endpoint *e, uint64_t now, axis_out *o) {
    unknown++;
    o->len = 0;
    if (!mute) axis_device_unknown(d, i, e, now, o);
    if (o->len) resets++;
}
#define main device_suite_main
#include "../../core/tests/test_device.c"
#undef main

// Stage just one flight at a time. The existing deliver() drains all replies
// immediately, so dispatch control messages separately and delay each response.
static struct { int due; pkt p; } wire[256];
static int head, tail, delay, drop, dropped;
static int lose_ack;
static void (*observe_ack)(const uint8_t *);
static void (*observe_empty)(void);
static int (*unwrap_request)(pkt *, int);
static void (*wrap_control)(pkt *);
static int (*unwrap_control)(pkt *);
static void flush(int ms) {
    while (qh < qt) {
        pkt p = Q[qh++ % 256];
        if (wrap_control) wrap_control(&p);
        if (lose_ack && p.to == 0 && p.len == AXIS_OVERHEAD + 10 &&
            axis_msg_type(p.m, p.len) == AXIS_MSG_DATA) {
            lose_ack = 0;
            continue;
        }
        if (drop && axis_msg_type(p.m, p.len) == drop) {
            drop = 0;
            dropped++;
            continue;
        }
        if (tail - head >= 256) abort();
        wire[tail % 256].due = ms + delay;
        wire[tail++ % 256].p = p;
    }
}
static void receive(int ms) {
    while (head < tail && wire[head % 256].due <= ms) {
        pkt p = wire[head++ % 256].p;
        int type = axis_msg_type(p.m, p.len);
        if (type == AXIS_MSG_DATA) {
            // Route RESET and encrypted probe responses through the timed FIFO.
            uint32_t idx;
            axis_dpeer *peer = NULL;
            CHECK(!axis_peek_index(p.m, p.len, &idx));
            axis_device *d = &N[p.to].d;
            axis_keypair *k = axis_device_rx(d, idx, T, &peer);
            if (unwrap_request && !unwrap_request(&p, k != NULL)) {
                if (k) axis_keypair_put(k);
                continue;
            }
            if (!k) {
                axis_out out;
                lost_index(d, idx, &p.from, T, &out);
                emit(p.to, &out);
            } else if (p.len == AXIS_OVERHEAD + 10) {
                // Only E023 probes and their acknowledgments have ten-byte payloads here.
                axis_buf buf = {p.m, (uint32_t)p.len, sizeof p.m};
                uint8_t st;
                if (axis_open_batch(k, &buf, 1, &st) == 1) {
                    axis_out o;
                    if (observe_ack && p.to == 0 && p.m[AXIS_HDR_LEN+1] == FR_PROBE_ACK)
                        observe_ack(p.m + AXIS_HDR_LEN + 2);
                    axis_device_rx_ok(d, peer, k, NULL, T, 0);
                    axis_device_frame(d, peer, k, p.m + AXIS_HDR_LEN, buf.len, &p.from, T, &o);
                    emit(p.to, &o);
                } else CHECK(0);
                axis_keypair_put(k);
            } else {
                axis_keypair_put(k);
                CHECK(qh == qt);
                Q[qt++ % 256] = p;
                uint64_t before = N[p.to].got_keepalive;
                deliver();
                if (observe_empty && !p.to && p.len == AXIS_OVERHEAD && N[0].got_keepalive > before) observe_empty();
            }
        } else {
            axis_out out;
            int rc;
            if (unwrap_control && !unwrap_control(&p)) continue;
            axis_device_control(&N[p.to].d, T, N[p.to].under_load, p.m, p.len, &p.from, &out, &rc);
            emit(p.to, &out);
        }
        flush(ms);
    }
}

static void restart_node(int i, int address) {
    axis_device_free(&N[i].d);
    CHECK(!axis_device_init(&N[i].d, N[i].priv, 8));
    CHECK(know(i, 1-i, address));
}
