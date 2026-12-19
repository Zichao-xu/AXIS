#!/bin/sh
# Exhaust the 12-bit masks in a host test. The driver has no such CPU limit.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -f "$out/test" "$out/test.c"; rmdir "$out"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stddef.h>
#include <stdio.h>

enum { nr_cpu_ids = 12 };
static unsigned cpu_online_mask, sender, selected;
struct work_struct { int unused; };
struct sk_buff { int segs; };
struct axis_txq {
    unsigned lane, pending, q;
    struct work_struct work;
    void *ad;
};
static unsigned calls, sent, scheduled;
static struct axis_txq lane;
static struct sk_buff bulk = {1}, small;
static void lane_submit(struct axis_txq *, struct sk_buff *);
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define ACB(skb) (skb)
#define atomic_read(p) (*(p))
#define atomic_inc_return(p) (++*(p))
#define skb_queue_len(p) (*(p))
#define skb_queue_tail(p, skb) (++*(p))
#define rcu_read_lock_bh() ((void)0)
#define rcu_read_unlock_bh() ((void)0)
#define cond_resched() ((void)0)

static struct sk_buff *skb_dequeue(unsigned *p) {
    assert(*p);
    --*p;
    return &bulk;
}

static void seal_send(void *ad, struct sk_buff *skb, unsigned id) {
    assert(id == lane.lane);
    if (++sent == 1) {
        // The first batch has left the FIFO but has not finished sealing.
        assert(!lane.q && lane.pending == 1);
        lane_submit(&lane, &small);
        lane_submit(&lane, &bulk);
        assert(sent == 1 && lane.pending == 3 && calls == 1);
    }
}

static int atomic_dec_and_test(unsigned *p) {
    assert(*p);
    int idle = --*p == 0;
    if (idle && sent == 3) {
        // Restart after releasing ownership, before the old callback returns.
        lane_submit(&lane, &bulk);
        assert(*p == 1 && scheduled);
    }
    return idle;
}
#define num_online_cpus() __builtin_popcount(cpu_online_mask)
#define smp_processor_id() sender
#define queue_work_on(c, w, q) do { selected = (c); calls++; scheduled = 1; } while (0)

static unsigned online(unsigned cpu) { return (cpu_online_mask >> cpu) & 1; }

static unsigned cpumask_nth(unsigned slot, unsigned mask) {
    for (unsigned i = 0; i < nr_cpu_ids; i++)
        if (((mask >> i) & 1) && !slot--) return i;
    return nr_cpu_ids;
}
C
sed -n '/^#define AXIS_TXQ_MAX /p; /^static void lane_kick/,/^}/p; /^static void lane_submit/,/^}/p; /^static void lane_work/,/^}/p' ../main.c
cat <<'C'
int main(void) {
    unsigned cases = 0;
    for (cpu_online_mask = 1; cpu_online_mask < 1u << nr_cpu_ids; cpu_online_mask++) {
        for (sender = 0; sender < nr_cpu_ids; sender++) {
            if (!online(sender)) continue;
            unsigned hits[nr_cpu_ids] = {0}, min = 16, max = 0;
            for (unsigned lane = 1; lane < 16; lane++) {
                struct axis_txq q = { .lane = lane };
                selected = nr_cpu_ids;
                lane_kick(&q);
                assert(selected < nr_cpu_ids && online(selected));
                assert(num_online_cpus() == 1 || selected != sender);
                hits[selected]++;
                cases++;
            }
            if (num_online_cpus() == 1) continue;
            for (unsigned i = 0; i < nr_cpu_ids; i++) {
                if (i == sender || !online(i)) continue;
                if (hits[i] < min) min = hits[i];
                if (hits[i] > max) max = hits[i];
            }
            assert(max - min <= 1);
        }
    }
    cpu_online_mask = 15;
    sender = scheduled = calls = 0;
    lane.lane = 1;
    lane_submit(&lane, &bulk);
    while (scheduled) {
        scheduled = 0;
        lane_work(&lane.work);
    }
    assert(calls == 2 && sent == 4 && !lane.pending && !lane.q);
    lane_submit(&lane, &small);
    assert(sent == 5 && calls == 2);
    printf("%u lane placements and queue restarts passed\n", cases);
}
C
} >"$out/test.c"
"${CC:-cc}" -O2 -Wall -Werror "$out/test.c" -o "$out/test"
"$out/test"
