#!/bin/sh
# Exhaust the 12-bit masks in a host test. The driver has no such CPU limit.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -f "$out/test" "$out/test.c"; rmdir "$out"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stdio.h>

enum { nr_cpu_ids = 12 };
static unsigned cpu_online_mask, sender, selected;
struct axis_txq { unsigned lane; };
#define num_online_cpus() __builtin_popcount(cpu_online_mask)
#define smp_processor_id() sender
#define queue_work_on(c, w, q) (selected = (c))

static unsigned online(unsigned cpu) { return (cpu_online_mask >> cpu) & 1; }

static unsigned cpumask_nth(unsigned slot, unsigned mask) {
    for (unsigned i = 0; i < nr_cpu_ids; i++)
        if (((mask >> i) & 1) && !slot--) return i;
    return nr_cpu_ids;
}
C
sed -n '/^static void lane_kick/,/^}/p' ../main.c
cat <<'C'
int main(void) {
    unsigned cases = 0;
    for (cpu_online_mask = 1; cpu_online_mask < 1u << nr_cpu_ids; cpu_online_mask++) {
        for (sender = 0; sender < nr_cpu_ids; sender++) {
            if (!online(sender)) continue;
            unsigned hits[nr_cpu_ids] = {0}, min = 16, max = 0;
            for (unsigned lane = 1; lane < 16; lane++) {
                struct axis_txq q = { lane };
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
    printf("%u lane placements passed\n", cases);
}
C
} >"$out/test.c"
"${CC:-cc}" -O2 -Wall -Werror "$out/test.c" -o "$out/test"
"$out/test"
