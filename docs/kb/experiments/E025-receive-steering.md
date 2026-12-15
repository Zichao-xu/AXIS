# E025 Receive steering at fixed application placement

2026-12-16. Local branch `codex/dual-stack` after `21d0001`.
[E024](E024-application-placement.md) changed application placement.
This experiment keeps clients on CPU 0 and servers on CPU 1 and changes
receive packet steering (RPS) only on the two veth endpoints in the test
namespaces. All kernel workers and virtual hardware remain shared.

## Design

Use [RPS mode](../../../platform/linux/kmod/README.md) in a four-vCPU
Linux 7.0 ARM64 VM. IPv4, MTU 1420. Three bulk paths, four transfers per
path, four TCP streams targeting 5 Gb/s aggregate. Keep the same connections
open during all four mask settings. Use balanced orders so each mask appears
once per position and follows each other mask once per path. Read back both
masks, allow a settling interval, then run simultaneous 64-byte probes over
direct veth, kernel WireGuard and kernel AXIS. Each two-second window
schedules 1,000 sends per probe path, rotating 64 source ports.

Report the median of four window P99 application RTTs per cell. Missed
slots and missing replies are excluded from RTT. TCP throughput uses
two corresponding receiver intervals. Whole-VM CPU and NET_RX counters
span probe startup and drain as well. The CPU percentages include all
traffic generators. Changing RPS also changes where receive work competes
with other activity. It does not isolate a specific cost such as cache
misses, interrupts or user process wakeups.

## Results

AXIS background, four runs per mask. Probe RTTs in ms. Last column counts
missed AXIS send slots out of 4,000. No unanswered probes under AXIS load.

| RPS CPUs | AXIS P99 | Direct P99 | WG P99 | VM busy | AXIS missed |
|---|---:|---:|---:|---:|---:|
| 2–3 (prior setup) | 0.647 | 0.499 | 1.790 | 35.9% | 0 |
| Off | 0.583 | 0.554 | 1.822 | 32.1% | 1 |
| 0–1 | 0.567 | 0.490 | 1.799 | 32.9% | 3 |
| 0–3 | 0.533 | 0.502 | 1.909 | 37.9% | 4 |

All four CPUs lowered AXIS probe P99 relative to CPUs 2–3 in four of
four paired runs but missed a slot in three runs. Disabling RPS lowered
VM busy time in four of four runs and AXIS P99 in three. The share of
NET_RX invocations on CPUs 0–1 moved from 29.4% with mask c to 92.0%
with mask 3. Counts include other paths and are not CPU time.

Across all backgrounds, 47/48 windows achieved 5 Gb/s within 1%. The
exception was round four with WG bulk and mask f at 4.898 Gb/s. CPU 1
accounted for 820,465 of 847,624 NET_RX invocations and all three probe
paths slowed. This correlation does not identify the cause. Retain this
window. Overall 184/144,000 slots were missed. Four unanswered packets
were WG probes under WG load. The original placement mode also completed
a four-window smoke test and both test masks were restored to c.

Do not impose a driver affinity policy from this shared VM. The original
benchmark mask was a workload choice. Repeat with hardware receive queues
and independent endpoints, reporting missed slots as well as reply P99.
