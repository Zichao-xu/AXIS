# E029 — Does keeping TX work on the same CPU help?

## Scope

Test the Linux scheduling decision between preparing a group and sealing it.
The [lab patch](scripts/E029/lab.patch) applies only to the kernel module's
build directory at `2a4544a`. Both peers share one instrumented module.
No change to segmentation, copies, keys, nonces, replay windows, flow
hash, receiver placement, packet format or production sources.

| Mode | Scheduling rule |
|---|---|
| 0, reference | Prefer another online CPU for the lane worker. |
| 1, local worker | Request the current CPU for the same work item. |
| 2, inline | Seal a group immediately if the queue looks empty and work is idle. Otherwise retain the reference path. |

A pending worker can drain groups from many producers. Requesting a CPU
does not move work already running. The inline eligibility test is advisory,
not a serialization guarantee. It cannot establish ordering under concurrent
enqueue. The existing full-queue fallback and single-packet rules remain.
None of these modes gives a CPU exclusive ownership of a lane.

Measure the CPU at group preparation and at entry to sealing, irrespective
of the requested target. A group contains at least two inner packets.
Remote share counts groups whose observations differ. It excludes earlier
and later CPU changes. Queue time starts immediately before enqueue and
ends at entry to sealing. Report total time divided by **all** groups,
including zero for inline work. Single packets have separate counters
including ACKs and probes. They cannot identify individual echo delays.
Per-CPU counts span both peers and include the 200 ms probe drain.
Clock reads add overhead to queued traffic.

## Workloads

Repeat the [E028](E028-tcp-copies.md) four-vCPU ARM64 VM setup on Linux
7.0.0-48. Kernel peers on veth, IPv4, MTU 1420, application CPUs 0 and 1,
receive steering to CPUs 2 and 3. Compare one TCP flow, four TCP flows
and four flows paced at 5 Gb/s total. Hold sockets open for ten seconds,
use all six mode permutations, and compare receiver intervals 1–3, 4–6
and 7–9 seconds. A change takes effect 0.65 s before the measured interval.
Also run echoes alone and with 64-byte UDP targeting 200 kpps. Each probe
window schedules 1,000 echoes on 64 ports. Missed slots were never sent.
Only received echoes enter latency percentiles. CPU is whole-VM busy time.
Client TCP RetransSegs deltas include the probe drain. They do not explain
the cause of retransmission.

## Same connections

Values in each cell follow reference / local worker / inline order.
Rates, busy time and P99 are medians of six windows. Group counts are
pooled. Misses and losses are totals.

| Load | Receiver Gb/s | Slowest Gb/s | Echo P99 ms | Missed | Lost |
|---|---|---|---|---|---|
| One TCP | 9.903 / 9.889 / 10.073 | same | 1.684 / 1.761 / 2.615 | 3 / 9 / 179 | 0 / 1 / 1 |
| Four TCP | 11.283 / 11.157 / 9.546 | 1.957 / 2.156 / 1.123 | 2.570 / 2.172 / 1.702 | 9 / 3 / 2 | 3 / 0 / 1 |
| Paced TCP | 5.000 / 5.000 / 5.000 | 1.250 / 1.250 / 1.250 | 0.766 / 0.483 / 1.541 | 6 / 12 / 43 | 0 / 0 / 0 |

| Load | Remote groups % | Queue µs/group | VM busy % | Retransmitted segments |
|---|---|---|---|---|
| One TCP | 56.87 / 22.82 / 5.40 | 516 / 594 / 265 | 39.4 / 39.4 / 39.5 | 1,573 / 435 / 3,696 |
| Four TCP | 58.52 / 4.70 / 0.01 | 502 / 834 / 144 | 50.1 / 46.3 / 40.9 | 26,453 / 20,473 / 22,422 |
| Paced TCP | 85.90 / 0.08 / 0.00 | 38.7 / 21.5 / 0.0 | 30.0 / 20.0 / 21.0 | 800 / 1,442 / 2,865 |

At equal load, local workers reduced busy time in all six pairs and
improved P99 in five. The median of the six paired P99 changes was
−38.3%. They also missed twice as many slots. With no cap, paired
throughput changes were −7.5% on one stream (five declines) and −6.5%
on four (three declines). The slowest of four improved by a paired
17.2% with local workers and declined by 16.7% inline. These paired
changes can differ substantially from ratios of separate medians.

Inline eligibility was especially sensitive to existing backlog. In two
single-stream and one four-stream windows, nearly every group still
queued. In the paced case none did. Only 4,369 of 487,259 reference
single packets under TCP changed CPU between preparation and sealing.
Even a packet that stays local can wait behind other work.

## Small-packet controls

None of the 36 controls had a multi-packet group. They ran the same code,
so their differences show background variation. Echo-only median P99 was
0.545 / 0.492 / 0.620 ms with 6 / 17 / 25 missed sends. With UDP background
traffic it was 0.128 / 0.179 / 0.128 ms with 3 / 3 / 7 misses. Every sent
probe returned in both controls. The background streams lost 1,231 /
1,954 / 2,312 packets out of about 3.6 million per label. Client interface
counters recorded two TX drops under reference TCP and one under the
inline-labelled UDP background.

## Fixed mode from connection setup

To test carryover, select the mode before opening each connection and
keep it for all four seconds. Measure seconds 1–3 as before. Repeat
three times in cyclic order for each workload. Each run uses fresh ports
and can map to different lanes. These are independent controls, not
paired speedups. Receiver TCP extended counters cover the whole transfer.
TCPOFOQueue records entries to the out-of-order queue. It cannot distinguish
a gap due to loss from a packet arriving late or prove reordering by AXIS.

| Load | Receiver Gb/s | Echo P99 ms | Missed | Lost | TCPOFOQueue |
|---|---|---|---|---|---|
| One TCP | 12.647 / 10.400 / 12.360 | 1.096 / 1.371 / 1.981 | 2 / 2 / 90 | 0 / 0 / 0 | 2,313 / 758 / 14,733 |
| Four TCP | 13.511 / 13.161 / 14.098 | 2.553 / 2.264 / 2.610 | 35 / 10 / 1 | 4 / 1 / 3 | 16,405 / 4,960 / 11,633 |
| Paced TCP | 5.001 / 5.001 / 5.001 | 0.709 / 0.460 / 2.488 | 3 / 0 / 22 | 0 / 0 / 0 | 46 / 113 / 214 |

Inline recorded no queued groups here. The local worker still crossed
CPUs on 21.75% of single-stream groups. The slowest of four streams
reached 2.485 / 1.960 / 2.157 Gb/s. Paced VM busy time was 26.75 /
19.58 / 20.36%. Retain the first paced inline window at 5.061 Gb/s,
the only paced window outside 1% of target. One additional client TX
drop occurred. Receiver TCPOFODrop, TCPBacklogDrop and TCPRcvQDrop
were zero throughout these 27 runs. TCP retransmissions persisted.

## Decision and checks

Keep the existing default. Local scheduling reduced CPU and P99 at
5 Gb/s in both series but did not protect uncapped single-stream rate.
Inline increased missed sends on one stream even without a prior queue.
Neither test establishes a safe exclusive owner for sequence or replay
state. Next separate the probe CPU from the bulk sender and trace CPU
placement and backlog per lane on independent endpoints.

All 117 windows completed. Of 117,000 scheduled probes, 492 missed
their slots and 14 of 116,508 sent went unanswered. All 720 TCP byte
comparisons passed across inner and outer IPv4 and IPv6, ordinary and
file sends, and peer restart. Six core groups passed on Linux and macOS
ARM64, including parallel counter uniqueness, replay and simulated rekey.
Live rekey was not independently checked. The checker rejected missing,
duplicated and inconsistent records in negative tests.

Use the [E028 guest prerequisites](E028-tcp-copies.md#reproduction).
Each lab command creates its own output directory. The final command
checks the combined [saved records](data/E029) without privileges.

```sh
bash docs/kb/experiments/scripts/E028/lab.sh --placement
bash docs/kb/experiments/scripts/E028/lab.sh --fixed
python3 docs/kb/experiments/scripts/E029/report.py
```
