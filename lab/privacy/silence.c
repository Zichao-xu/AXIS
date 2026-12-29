// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
#include "timed.h"
enum scenario { KNOWN, MISSING, STALE, LOST_HELLO, LOST_RESP, LOST_CONF, LOAD, BOTH, LATE, NO_TOKEN, COUNT };
static const char *names[] = {"known","missing","stale","lost-hello","lost-resp","lost-conf","load","both","late","no-token"};
static int run(int scenario, int candidate, int one_way, int hint_ms) {
    reset(2);
    mute = candidate;
    delay = one_way;
    head = tail = unknown = resets = dropped = 0;
    know(0, 1, 1);
    know(1, 0, 0);
    send_data(0, 1);
    deliver();
    if (scenario != NO_TOKEN) settle();
    CHECK(peer_of(0, 1)->cur && peer_of(0, 1)->cur->have_token == (scenario != NO_TOKEN));
    T += S;
    restart_node(1, scenario != MISSING);
    if (scenario == BOTH) restart_node(0, 1);
    if (scenario == STALE) peer_of(1, 0)->ep = ep_of(2); // unreachable fixture
    if (scenario == LOAD) N[0].under_load = N[1].under_load = 1;
    drop = scenario == LOST_HELLO ? AXIS_MSG_HELLO : scenario == LOST_RESP ? AXIS_MSG_RESP :
           scenario == LOST_CONF ? AXIS_MSG_CONF : 0;
    int first = -1, reverse = -1;
    for (int ms = 0; ms <= 21000; ms++, T += S / 1000) {
        receive(ms);
        if (ms == hint_ms) {
            // Ideal local event, independent of received packets. Preserve the old key.
            axis_out o = {0};
            initiate(&N[0].d, peer_of(0, 1), T, &o);
            CHECK(o.len == AXIS_HS1_LEN);
            emit(0, &o);
        }
        if (candidate && hint_ms < 0 && ms == (scenario == LATE ? 500 : 0) && scenario != MISSING) {
            // Local startup policy. Do not manufacture a business payload.
            axis_out o;
            axis_keypair *kp = axis_device_tx(&N[1].d, peer_of(1, 0), T, &o);
            if (kp) axis_keypair_put(kp);
            emit(1, &o);
        }
        if (ms % 10 == 0) {
            cap_q = 1;
            tick(0, &spare);
            tick(1, &spare);
            cap_q = 0;
            send_data(0, 1);
            if (N[1].got_data) send_data(1, 0);
        }
        flush(ms);
        if (N[1].got_data && first < 0) first = ms;
        if (N[0].got_data && reverse < 0) reverse = ms;
        if (reverse >= 0 && ms >= reverse + 4 * delay + 100) break;
    }
    CHECK(first >= 0 && reverse >= first && N[0].got_data >= 2 && N[1].got_data >= 2);
    if (scenario != BOTH) CHECK(unknown > 0);
    CHECK(dropped == (scenario == LOST_HELLO || scenario == LOST_RESP || scenario == LOST_CONF));
    if (candidate) CHECK(!resets);
    else if (scenario != BOTH) CHECK(resets > 0);
    printf(" %d/%d[%d]", first, reverse, resets);
    return first;
}

static void admission_cases(void) {
    for (int load = 0; load <= 1; load++) {
        reset(2);
        know(0, 1, 1);
        know(1, 0, 0);
        peer_of(0, 1)->hs.psk[0] ^= 1;
        N[1].under_load = load;
        send_data(0, 1);
        pkt first = Q[0];
        deliver();
        CHECK(!peer_of(1, 0)->cur && !peer_of(0, 1)->cur);
        CHECK(N[1].d.stat_rejected > 0);
        axis_out o;
        int rc;
        axis_device_control(&N[1].d, T, load, first.m, first.len, &first.from, &o, &rc);
        CHECK(o.len == (load ? AXIS_COOKIE_LEN : AXIS_HS2_LEN));
        printf("wrong pair rejected, repeated HELLO load=%d reply=%zu\n", load, (size_t)o.len);
    }
    // A duplicate CONF can be a legitimate retry after a lost confirmation.
    reset(2);
    know(0, 1, 1);
    know(1, 0, 0);
    send_data(0, 1);
    deliver();
    CHECK(qt == 4 && axis_msg_type(Q[2].m, Q[2].len) == AXIS_MSG_CONF);
    axis_out o;
    int rc;
    uint64_t before = peer_of(1, 0)->handshakes;
    axis_device_control(&N[1].d, T, 0, Q[2].m, Q[2].len, &Q[2].from, &o, &rc);
    CHECK(rc == AXIS_HS_EREPLAY && o.len == AXIS_OVERHEAD);
    CHECK(peer_of(1, 0)->handshakes == before);
    printf("duplicate CONF reply=%zu, no additional session\n", (size_t)o.len);
}

int main(void) {
    admission_cases();
    int faster = 0, equal = 0, slower = 0;
    for (int d = 5; d <= 50; d *= 10) {
        for (int s = 0; s < COUNT; s++) {
            printf("rtt=%d %-12s", 2*d, names[s]);
            int base = run(s, 0, d, -1);
            int alt = run(s, 1, d, -1);
            if (alt < base) faster++;
            else if (alt == base) equal++;
            else slower++;
            CHECK((alt > base) == (s == MISSING || s == STALE || s == LATE));
            printf(" delta=%d ms\n", alt - base);
            if (s == MISSING || s == STALE) {
                printf("  ideal event at 0/1/2 RTT:");
                for (int n = 0; n <= 2; n++) {
                    int hinted = run(s, 1, d, n * 2 * d);
                    CHECK(hinted == base + (n - 1) * 2 * d);
                }
                puts("");
            }
        }
    }
    printf("faster=%d equal=%d slower=%d\n", faster, equal, slower);
    reset(0);
    return fails != 0;
}
