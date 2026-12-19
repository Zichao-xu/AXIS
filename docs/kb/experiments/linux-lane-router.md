# E047 Linux lane selection on an ARM64 router

The baseline is e7bc098. The candidate adds only the lane selection from
a726dad. Both use the same aligned userspace service, E047 wire and KIF 247.
The board ran OpenWrt on Linux 6.12.74. The existing build tree had additional
modules enabled. An isolated copy was prepared with the running configuration
(identical to the vendor reference) and the original symbol table. Both modules
passed the export check. Both needed the same lab-only API adaptations for
NEON, timers, link creation and tunnel transmission. Stock sources did not
build for that kernel. No loader checks were disabled.

Two isolated network namespaces on one board exchanged traffic through
kernel peers using signed profiles, linked by macvlan on a dummy device.
Each run restarted both peers and loaded one driver. The board also ran
the traffic generators. The test excludes physical ports, Wi-Fi and WAN
effects. System CPU includes both ends, the tools and other router activity.

For each version and load, four runs each measured one then four TCP streams
for five seconds with iperf3. Maximum rate order was ABBA BAAB, paced order
BAAB ABBA (A baseline). Pacing targeted 800 Mbit/s total, below the slowest
maximum run. A separate 64-byte UDP echo ran every 10 ms, 100 idle probes
before the transfers and 480 during each transfer. RTT includes scheduling.
CPU is the busy fraction of aggregate CPU ticks excluding idle and I/O wait.
Report medians across runs, including the median of per-run p95 values.

## Results and decision

All [32 transfers](data/linux-lane-router.csv) ran on the kernel path.
All 16,960 echo probes returned. Idle median RTT was 85 vs 95 microseconds.

| TCP load | Mbit/s old / new | CPU % old / new | RTT p95 ms old / new |
|---|---:|---:|---:|
| Max, one stream | 1334 / 1323 | 63.34 / 63.45 | 1.069 / 1.062 |
| Max, four streams | 1538 / 1759 | 85.38 / 93.18 | 5.349 / 10.092 |
| Paced, one stream | 800 / 800 | 45.38 / 42.29 | 0.802 / 0.779 |
| Paced, four streams | 800 / 800 | 53.12 / 52.86 | 0.844 / 0.766 |

Hold the candidate. With four unpaced streams, p95 rose in three of four
pairs and p99 rose from 13.18 to 19.06 ms across runs. The candidate also
moved more traffic at the median. At equal offered load, median p95 and
CPU improved, but one paced single-stream candidate run reached 10.06 ms
p95. These short trials cannot separate the hash cost from CPU placement,
queueing and background load. They do not establish a regression-free change.
A follow-up should fix CPU placement and compare equal loads near saturation
on separate endpoints. No change to the running router was retained.
