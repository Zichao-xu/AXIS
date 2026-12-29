// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E025: A's local route event versus B's restart. A never receives a restart
// notification. All inputs are local fixtures and the original v3 state machine.
#include "timed.h"

enum mode { NORMAL_RESET, NONE, EARLY, IMMEDIATE, ONE_RTT, TWO_RTT, BOTH_MOVED, B_KNOWS, A_KNOWS };
static const char *names[] = {"D008","no-event","early","immediate","one-rtt","two-rtt",
                              "both-stale","B-has-route","A-has-route"};
static int run(enum mode m, int rtt, int load, int retire) {
    reset(2);
    head = tail = unknown = resets = dropped = drop = 0;
    delay = rtt/2;
    mute = m != NORMAL_RESET;
    axis_dpeer *a = know(0,1,1);
    know(1,0,0);
    send_data(0,1);
    deliver();
    settle();
    CHECK(a->cur && a->cur->have_token);
    T += S;
    N[0].ep = ep_of(2);
    if (m == EARLY) {
        // The change already completed before B lost its volatile state.
        axis_out o = {0};
        initiate(&N[0].d, a, T, &o);
        emit(0,&o);
        deliver();
        settle();
        CHECK(a->cur && a->cur->have_token && eq(&peer_of(1,0)->ep, &N[0].ep));
        T += S;
    }
    if (m >= BOTH_MOVED) N[1].ep = ep_of(3);
    restart_node(1, 1); // configuration still points at A's former address
    axis_dpeer *b = peer_of(1,0);
    if (m == A_KNOWS) set_ep(a, &N[1].ep);
    if (m == B_KNOWS) set_ep(b, &N[0].ep);
    N[0].under_load = N[1].under_load = load;
    int event = m == IMMEDIATE || m >= BOTH_MOVED ? 0 : m == ONE_RTT ? rtt : m == TWO_RTT ? 2*rtt : -1;
    if (mute) {
        axis_out out = {0};
        initiate(&N[1].d, b, T, &out);
        emit(1,&out);
    }
    int first = -1, reverse = -1;
    axis_slot *previous = a->cur;
    for (int t = 0; t <= 22000; t++, T += S/1000) {
        receive(t);
        // Isolated policy: retire only an unanswered local HELLO after
        // authenticated business data on the newly established session.
        if (retire && N[1].got_data && b->cur && b->hs.stage && !b->conf_pending) {
            cancel_pending(&N[1].d,b);
            b->attempt_start_ns = 0;
        }
        if (retire && N[0].got_data && a->cur != previous && a->hs.stage && !a->conf_pending) {
            cancel_pending(&N[0].d,a);
            a->attempt_start_ns = 0;
        }
        if (t == event) {
            axis_out out = {0};
            axis_slot *old = a->cur;
            initiate(&N[0].d, a, T, &out);
            CHECK(out.len == AXIS_HS1_LEN && old == a->cur);
            emit(0,&out);
        }
        if (!(t % 10)) {
            cap_q = 1;
            tick(0,&spare);
            tick(1,&spare);
            cap_q = 0;
            send_data(0,1);
            if (N[1].got_data) send_data(1,0);
        }
        flush(t);
        if (N[1].got_data && first < 0) first = t;
        if (N[0].got_data && reverse < 0) reverse = t;
        // Keep traffic active past the first retry. Check for delayed churn.
        if (reverse >= 0 && t > reverse + 5500) break;
    }
    if (mute) CHECK(!resets);
    if (retire && m != BOTH_MOVED) CHECK(b->handshakes == 1);
    if (m == BOTH_MOVED) CHECK(first == -1 && reverse == -1);
    else {
        CHECK(first >= 0 && reverse > first && N[1].got_data > 500 && N[0].got_data > 500);
        CHECK(eq(&a->ep, &N[1].ep) && eq(&b->ep, &N[0].ep));
    }
    printf(" %s=%d/%d/%llu", names[m], first, reverse, (unsigned long long)b->handshakes);
    return first;
}
int main(void) {
    for (int rtt = 10; rtt <= 100; rtt *= 10) {
        for (int load = 0; load <= 1; load++) {
            int times[9];
            printf("rtt=%d load=%d",rtt,load);
            for (int m = 0; m <= A_KNOWS; m++) times[m] = run(m,rtt,load,0);
            puts("");
            printf("retire");
            for (int m = 1; m <= A_KNOWS; m++) CHECK(times[m] == run(m,rtt,load,1));
            puts("");
            CHECK(times[IMMEDIATE] == times[NORMAL_RESET] - rtt);
            CHECK(times[ONE_RTT] == times[NORMAL_RESET]);
            CHECK(times[TWO_RTT] == times[NORMAL_RESET] + rtt);
            CHECK(times[EARLY] == times[NONE]);
        }
    }
    reset(0);
    return fails != 0;
}
