// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
// E023. No external event or Mesh. Only the fixture knows when B restarts.
#include "timed.h"

enum policy { BASE, CACHE, WATCH, COMBINED };
enum trial { STABLE, EMPTY, MOVED_A, BOTH_DOWN, IN_FLIGHT, COLD, SHORTER,
             LOST_FIRST, FORCED, HEALTHY, JITTER, ACK_LOSS, MOVED_B, ISOLATED,
             EMPTY_COLD, EMPTY_SHORT, EMPTY_FLIGHT, END };
static const char *label[] = {"stable","empty","A-moved","both-reboot","in-flight","cold",
    "shorter","lost-hello","load","healthy","jitter","ack-loss","B-moved","both-moved",
    "empty-cold","empty-short","empty-flight"};
static const uint64_t ms = S / 1000;

static void check_path(axis_dpeer *a, axis_path *q) {
    axis_out out;
    axis_randombytes((uint8_t *)&q->probe_id, 8);
    frame_out(a->cur, &q->ep, FR_PROBE, (uint8_t *)&q->probe_id, 8, &out);
    CHECK(out.len == AXIS_OVERHEAD + 10);
    q->probe_ns = T;
    emit(0, &out);
}

// One demand interval. Compare the first silence timeout only, with no retries
// beyond the existing v3 handshake machinery.
static int run_case(int test, int policy, int rtt) {
    reset(2);
    mute = policy != BASE;
    head = tail = unknown = resets = drop = dropped = lose_ack = 0;
    int watching = (policy & WATCH) && test != BOTH_DOWN;
    int reboot = test < HEALTHY || test >= MOVED_B;
    int empty = test == EMPTY || test >= EMPTY_COLD;
    int previous = (test == SHORTER || test == EMPTY_SHORT) ? 2*rtt : rtt;
    delay = previous/2;
    axis_dpeer *a = know(0, 1, 1);
    axis_dpeer *b = know(1, 0, 0);
    send_data(0, 1);
    deliver();
    settle();
    CHECK(a->cur && a->cur->have_token && b->cur && b->have_ep);
    // Synthetic address only. tmpfile models a surviving record, not crash durability.
    FILE *record = tmpfile();
    if (!record) abort();
    if (!empty && fwrite(&b->ep, sizeof b->ep, 1, record) != 1) abort();
    rewind(record);
    axis_path *q = path_find(a, &a->ep);
    if (!q) abort();
    if (test != COLD && test != EMPTY_COLD) {
        check_path(a, q);
        flush(0);
        T += delay * ms;
        receive(delay);
        T += delay * ms;
        receive(previous);
        CHECK(q->srtt_ns == previous*ms && !q->probe_ns && head == tail);
    }
    T += S;
    if ((test == IN_FLIGHT || test == EMPTY_FLIGHT) && watching) {
        // Old ACK already on its way when B restarts.
        check_path(a, q);
        flush(-delay-1);
        T += delay*ms;
        receive(-1);
        T += ms;
    }
    delay = rtt/2 + (test == JITTER);
    if (test == MOVED_A || test == ISOLATED) N[0].ep = ep_of(2);
    if (test == MOVED_B || test == ISOLATED) N[1].ep = ep_of(3);
    if (test == BOTH_DOWN) {
        restart_node(0, 1);
        a = peer_of(0, 1);
        q = NULL;
    }
    if (reboot) {
        restart_node(1, 0);
        b = peer_of(1, 0);
        if (policy & CACHE) {
            axis_endpoint ep;
            if (fread(&ep, sizeof ep, 1, record) == 1) set_ep(b, &ep);
            else CHECK(empty && feof(record));
        }
    }
    fclose(record);
    if (test == FORCED) N[0].under_load = N[1].under_load = 1;
    if (test == LOST_FIRST) drop = AXIS_MSG_HELLO;
    if (test == ACK_LOSS && watching) lose_ack = 1;
    if (reboot && b->have_ep) {
        axis_out o = {0};
        initiate(&N[1].d, b, T, &o);
        emit(1, &o);
    }
    int first = -1, back = -1, attempts = 0;
    int sent = 0;
    axis_slot *observed = a->cur;
    for (int t = 0; t <= 22000; t++, T += ms) {
        receive(t);
        if (a->cur != observed) watching = 0;
        if (watching) {
            if (!q->probe_ns) {
                if (!sent) { check_path(a, q); sent = 1; }
                else watching = 0;
            }
            uint64_t wait = q->srtt_ns ? q->srtt_ns : AXIS_PROBE_TIMEOUT_NEW_NS;
            if (q->probe_ns && T - q->probe_ns >= wait) {
                axis_out o = {0};
                initiate(&N[0].d, a, T, &o);
                CHECK(o.len == AXIS_HS1_LEN);
                emit(0, &o);
                attempts++;
                watching = 0;
            }
        }
        if (t % 10 == 0) {
            cap_q = 1;
            tick(0, &spare);
            tick(1, &spare);
            cap_q = 0;
            send_data(0, 1);
            if (N[1].got_data) send_data(1, 0);
        }
        flush(t);
        if (N[1].got_data && first < 0) first = t;
        if (N[0].got_data && back < 0) back = t;
        if (back >= 0 && t >= back + 6*rtt + 200 && !watching) break;
    }
    if (mute) CHECK(!resets);
    if (test == ISOLATED || (test == MOVED_B && !(policy & CACHE))) {
        CHECK(first == -1 && back == -1);
    } else {
        CHECK(first >= 0 && back >= first && N[1].got_data >= 2 && N[0].got_data >= 2);
    }
    if (!reboot) CHECK(attempts == ((policy & WATCH) && test != HEALTHY));
    if (test == LOST_FIRST) CHECK(dropped == 1);
    CHECK(!lose_ack);
    printf(" %d/%d:%d", first, back, attempts);
    return first;
}

// The dense control needs up to 100 ms / 10 ms concurrent checks. This
// simulated FIFO assumes ordered replies and has no production equivalent.
static struct { uint64_t id, at; } pending[10];
static unsigned sent_count, seen_count;
static uint64_t sample;
static void ack(const uint8_t *id) {
    if (seen_count >= sent_count || memcmp(id, &pending[seen_count % 10].id, 8)) abort();
    sample = T - pending[seen_count++ % 10].at;
}

// Continuous one-way business traffic. Only the receiver knows the reboot time.
// Compare one outstanding check with one check per business send.
static int stream(int rtt, int phase, int watch) {
    reset(2);
    head = tail = unknown = resets = drop = dropped = lose_ack = 0;
    mute = watch;
    delay = rtt/2;
    axis_dpeer *a = know(0, 1, 1);
    know(1, 0, 0);
    send_data(0, 1);
    deliver();
    settle();
    CHECK(a->cur && a->cur->have_token);
    axis_path *q = path_find(a, &a->ep);
    if (!q) abort();
    T += S;
    sent_count = seen_count = 0;
    sample = 0;
    observe_ack = watch == 2 ? ack : NULL;
    int reboot_at = 3*rtt + phase, first = -1, initiated = 0;
    for (int t = 0; t <= reboot_at + 10*rtt + 100; t++, T += ms) {
        if (t == reboot_at) {
            restart_node(1, 0);
            N[1].got_data = 0;
        }
        receive(t);
        if (watch && !initiated) {
            if (watch == 2 ? (sample && sent_count > seen_count && T - pending[seen_count % 10].at >= sample)
                           : (q->probe_ns && q->srtt_ns && T - q->probe_ns >= q->srtt_ns)) {
                axis_out o = {0};
                initiate(&N[0].d, a, T, &o);
                CHECK(t >= reboot_at && o.len == AXIS_HS1_LEN);
                emit(0, &o);
                initiated = 1;
            } else if (watch == 2 && t % 10 == 0) {
                if (sent_count - seen_count >= 10) abort();
                check_path(a, q);
                pending[sent_count % 10].id = q->probe_id;
                pending[sent_count++ % 10].at = T;
            } else if (watch == 1 && !q->probe_ns) {
                check_path(a, q);
            }
        }
        if (t % 10 == 0) {
            cap_q = 1;
            tick(0, &spare);
            tick(1, &spare);
            cap_q = 0;
            send_data(0, 1);
            if (first >= 0) send_data(1, 0);
        }
        flush(t);
        if (t >= reboot_at && N[1].got_data && first < 0) first = t - reboot_at;
        if (N[0].got_data >= 2) break;
    }
    CHECK(first >= 0 && N[0].got_data >= 2 && N[1].got_data >= 2);
    CHECK(watch ? (initiated && !resets) : resets > 0);
    observe_ack = NULL;
    return first;
}

int main(void) {
    for (int rtt = 10; rtt <= 100; rtt *= 10) {
        for (int s = 0; s < END; s++) {
            printf("%3d %-12s", rtt, label[s]);
            int times[4];
            for (int p = BASE; p <= COMBINED; p++) times[p] = run_case(s, p, rtt);
            if (s == EMPTY || s == MOVED_A) CHECK(times[WATCH] == times[BASE]);
            if (s >= EMPTY_COLD) CHECK(times[COMBINED] > times[BASE]);
            puts("");
        }
        int faster = 0, equal = 0, slower = 0, best = 0, worst = 0, dense_equal = 0;
        for (int phase = 0; phase < rtt; phase++) {
            int base = stream(rtt, phase, 0);
            int diff = stream(rtt, phase, 1) - base;
            if (stream(rtt, phase, 2) == base) dense_equal++;
            if (diff > 0) slower++;
            else if (diff == 0) equal++;
            else faster++;
            if (diff > worst) worst = diff;
            if (diff < best) best = diff;
        }
        printf("stream RTT=%d faster=%d equal=%d slower=%d delta=[%d,%d] ms\n",
               rtt, faster, equal, slower, best, worst);
        printf("dense RTT=%d equal=%d/%d\n", rtt, dense_equal, rtt);
        CHECK(dense_equal == rtt);
    }
    reset(0);
    return fails != 0;
}
