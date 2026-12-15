# E030 — Closing the Linux TX scheduling comparison

One bounded comparison before Mesh. Retain the existing worker, lane
mapping, queue ordering rules, budget, full-queue fallback and small
packet path. Do not change key handling, counters or the wire protocol.
Use the [E029](E029-same-cpu.md) instrumentation and methodology at
`9d75c58` with a [second patch](scripts/E030/balance.patch) applied to
the disposable build only. This experiment reassigns the mode numbers.

| Mode | Requested CPU when scheduling a lane worker |
|---|---|
| 0 | Existing policy, prefer another CPU. |
| 1 | Prefer local if exactly one item is visible after enqueue. Otherwise use mode 0. |
| 2 | Prefer local outside softirq processing. During softirq processing use mode 0. |

Neither queue length nor execution context measures spare capacity.
Queue length can change concurrently and scheduling does not necessarily
move a pending work item. Measure actual changes between group preparation
and sealing. No mode introduces a new inline bypass.

Use six orders on the same connections, plus three fresh connections or
connection sets per load and mode without switching. CPU covers the
entire four-vCPU ARM64 VM. Both ends use kernel AXIS over veth. Probe
clients share CPU 0 with TCP senders. Report missed sends separately from
lost replies, since P99 only includes completed requests. TCP retransmits
and receiver out-of-order queue entries have different sampling intervals
and cannot establish the cause of loss. Do not infer a hardware result.

## Reproduction

Use the [guest setup](E028-tcp-copies.md#reproduction) and the shared
runner. Each invocation checks its own output. To validate the combined
[saved records](data/E030), use the third command.

```sh
bash docs/kb/experiments/scripts/E028/lab.sh --placement --balance
bash docs/kb/experiments/scripts/E028/lab.sh --fixed --balance
python3 docs/kb/experiments/scripts/E029/report.py docs/kb/experiments/data/E030
```

## On the same connections

Medians across six windows per mode in reference / queue / context
order. Missed sends, lost replies and retransmitted segments are totals.

| Workload | Receiver Gb/s | P99 ms | VM busy % | Missed | Lost | Retransmits |
|---|---|---|---|---|---|---|
| One TCP | 12.092 / 10.593 / 12.007 | 1.390 / 1.268 / 1.382 | 46.7 / 39.5 / 45.3 | 13 / 3 / 2 | 2 / 0 / 3 | 10,397 / 118,201 / 10,940 |
| Four TCP | 11.210 / 11.982 / 12.304 | 2.119 / 2.455 / 2.201 | 49.7 / 47.6 / 51.3 | 44 / 9 / 20 | 4 / 1 / 5 | 13,998 / 1,710 / 21,668 |
| Paced TCP | 5.002 / 5.001 / 5.000 | 1.285 / 1.320 / 2.234 | 33.3 / 21.4 / 22.6 | 63 / 41 / 62 | 0 / 0 / 2 | 2,040 / 360 / 2,432 |

The queue rule cut paired single-stream throughput by 19.4%. One
window accounted for 116,824 retransmissions. Retain that sample and
reject this rule. Context scheduling changed paired throughput by
+0.2% on one stream and +1.3% on four. The slowest of four improved
by a paired 0.8%. At 5 Gb/s all six pairs used less CPU (median change
−29.8%). One reference window reached 5.091 Gb/s. The context P99
improved in four pairs, yet its absolute median was higher. The paired
statistic compares each connection against itself before taking the
median. It does not guarantee a better tail across connections.

## Fixed mode and controls

Three independent runs per cell. Column order as above. Different ports
can give different lane placements. These are not paired improvements.

| Workload | Receiver Gb/s | P99 ms | VM busy % | Missed | Lost |
|---|---|---|---|---|---|
| One TCP | 11.142 / 9.627 / 12.610 | 1.541 / 1.612 / 2.313 | 44.3 / 38.9 / 44.7 | 9 / 3 / 13 | 0 / 0 / 0 |
| Four TCP | 15.256 / 10.964 / 18.223 | 2.649 / 3.787 / 2.369 | 61.7 / 53.5 / 69.1 | 6 / 35 / 0 | 0 / 0 / 0 |
| Paced TCP | 5.000 / 5.005 / 5.001 | 1.731 / 0.490 / 0.494 | 29.0 / 22.7 / 22.3 | 8 / 41 / 45 | 0 / 0 / 0 |

The context rule retained cross-CPU handoff for 87.39% of single-stream
groups and 89.41% of four-stream groups. At 5 Gb/s it crossed CPUs on
1.73%. All 45 missed paced slots in that mode were in one run. Fixed
single-stream TCP recorded 3,011 retransmissions against 23 in the
reference. Placement and loss remain confounders.

The 36 UDP controls used no grouped path. Every sent echo returned,
but 75 slots were missed. UDP background loss was 5,210 / 2,384 / 2,376
packets. Across 117 windows, 492 of 117,000 probe slots were missed and
17 sent probes went unanswered. The client interface recorded seven TX
drops. All 720 TCP byte comparisons passed across IPv4, IPv6 and peer
restart. One of 27 paced windows missed the target by over 1%.

## Decision

Keep the [context-only patch](scripts/E030/context-only.patch) as the
compromise for evaluation. It changes one scheduling condition without
adding a tuning knob, an inline bypass or a new queue. Leave the current
default in place because of the single-stream tail and missed probes.
Close performance work here for Mesh. To exercise this candidate without
instrumentation, use `bash docs/kb/experiments/scripts/E030/check-context.sh`
in the disposable guest. No production configuration or deployment changes.

The [uninstrumented run](data/E030/clean.txt) completed all 14 TCP
transfers, source checks and both peer restarts. IPv4 and IPv6 underlay
medians with inner IPv4 were 12.637 and 12.235 Gb/s for one flow,
15.299 and 15.163 Gb/s for four. This smoke test had no paired reference.
