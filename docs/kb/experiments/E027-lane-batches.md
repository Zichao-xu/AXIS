# E027 Dequeue existing lane work in groups

2026-12-16. [E026](E026-vpp.md) showed how many packets VPP processes per ESP node call. Can AXIS reduce queue lock traffic without waiting for more packets or increasing the existing UDP burst limit?

## One change in a disposable Linux module

Use the same four-vCPU ARM64 VM, IPv4 underlay, MTU 1420 and RPS on CPUs 2–3. Both arms run in a single instrumented build from `c9b11f0`. In the reference arm, take one queued item per lock acquisition. In the trial arm, take up to the remaining worker budget under one lock, release it and run the same sealing code in order. Recheck the queue until empty or out of budget. No intentional delay. Both arms process at most 16 queue items per worker invocation and at most 16 datagrams per GSO item. This measures dequeue grouping. It does not implement VPP's graph or change the cipher.

Keep four TCP connections open for seven seconds and switch both endpoints at 3.35 seconds. Alternate order across six pairs per load. Pin clients to CPU 0 and servers to CPU 1. Measure receiver intervals 1–3 and 4–6 seconds, with 1,000 scheduled 64-byte echoes per window over 64 source ports. Counters span each probe plus its drain period. CPU is whole-VM busy time. Counts include both ends and exclude empty dequeues. A change in queue visibility may also affect scheduling. TCP state carries over across the switch.

The first attempt reused client ports between loads. Discarded that attempt and restarted the complete series with separate port ranges.

## Results

All 24 windows completed. Medians except counts and the pooled items per nonempty lock acquisition. Probe P99 excludes lost echoes and missed sends.

| TCP load | Dequeue | Items/lock | Gb/s | Slowest Gb/s | P99 ms | VM busy | Lost / missed |
|---|---|---:|---:|---:|---:|---:|---:|
| 5 Gb/s | one | 1.00 | 5.001 | 1.250 | 0.932 | 28.4% | 0 / 47 |
| 5 Gb/s | group | 2.51 | 5.000 | 1.250 | 1.174 | 30.5% | 0 / 34 |
| Unpaced | one | 1.00 | 12.887 | 1.782 | 2.392 | 61.5% | 6 / 43 |
| Unpaced | group | 4.09 | 14.919 | 2.451 | 2.798 | 59.0% | 3 / 10 |

The median **within-pair** unpaced gain was 1.01 Gb/s. Four of six gains were positive, one just 0.02 Gb/s. Differences ranged from −3.19 to +4.98 Gb/s. The slowest stream improved in only three pairs. P99 fell in three unpaced pairs and rose in three. The difference between the two P99 column medians and the median paired change (−0.30 ms) even have different signs.

At 5 Gb/s the grouped arm had higher P99 in four pairs and used more VM CPU in five. One grouped window delivered 4.929 Gb/s. One reference window had P99 of 12.10 ms and accounted for all 47 of its missed slots at that load. Keep the reference behavior. No production change.

Across both arms the receiving interface recorded 14,031 drops against 78.19 million received packets and each endpoint recorded five TX drops. These cumulative counters include startup and transitions. They cannot assign drops to an arm. All 20 post-test pings returned. Follow up with per-window queue depth, time from enqueue to seal, drops, retransmissions and independently scheduled endpoints before changing queue policy.

## Reproduction

The [instrumentation](scripts/E027/vector.py) and [pair runner](scripts/E027/paired.py) are for a disposable four-vCPU VM only. Use a scratch copy of `core`, `platform` and `third_party`. Build `core/build/axis-tun` in that copy. Place both scripts and [paired.sh](scripts/E027/paired.sh) at its root. With kernel headers, Python 3, iperf3, iproute2 and no active AXIS module or lab namespaces, run from the scratch root:

```sh
python3 vector.py platform/linux/kmod/main.c
make -C platform/linux/kmod
sudo bash paired.sh
```

[All windows](data/E026/paired.csv) · [Check the recorded results](scripts/E026-check.py)
