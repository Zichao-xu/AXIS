# Linux lane selection and CPU contention

The [first comparison](linux-lane-router.md) ran both ends on one board.
That design ties together throughput, CPU placement, the echo server and
the latency observer. A second experiment separated these effects on the
same four-core ARM64 router with the same E047 binaries and lab-only 6.12
adaptations. No CPU governor, IRQ, firewall or Wi-Fi settings were changed.

## Where the delay occurred

In an isolated board test, four TCP senders ran on CPU 0, the receiver on
CPU 2 and both UDP echo servers on CPU 3. The TCP source ports were consecutive.
A temporary diagnostic module assigned the four bulk flows to lanes 1, 5,
9 and 13. These lanes all select CPU 1 for work queued from CPU 0. UDP used
lane 6. The only intended change within a comparison was the probe clients'
affinity. They sampled a direct path and a tunnel path at the same time.

Two runs per version and placement, medians of per-run p95 in milliseconds:

| Probe CPU | Old RTT | New RTT | Old after RX | New after RX | Old direct | New direct |
|---|---:|---:|---:|---:|---:|---:|
| 1, shares bulk worker | 21.14 | 34.75 | 21.00 | 34.75 | 15.70 | 26.19 |
| 0, shares TCP sender | 1.15 | 1.78 | 0.27 | 0.36 | 0.94 | 1.09 |

The kernel receive timestamp (SO_TIMESTAMPNS) splits time before the RX
timestamp from time until recvmsg returns. The latter includes delivery
and scheduling. In the shared-worker case 259 of 267 replies taking at
least 9 ms spent at least 9 ms after RX. Moving the clients off that CPU
removed all such tails in 1,920 replies. No probe in either placement
waited even 1 ms from the driver enqueue point to sealing. Throughput
stayed within 4% across these placements. The effect also appeared on
direct traffic. This identifies CPU contention delaying the observer.

With the four TCP flows spread over lanes 1–4 and the client on CPU 1,
putting the probes on the same lane as a bulk flow added measurable queue
delay. Of the two directions combined, 507 probe transmissions waited at
least 1 ms and four waited at least 9 ms. With probes on lane 6, none
waited 1 ms. Long RTTs persisted even with separate queues. Both versions
showed this behavior. The 100 Hz non-preemptible kernel and high-priority
lane workers are consistent with scheduling stalls. The test does not
isolate any one kernel setting or reconstruct the CPU of an earlier run.

The [board data](data/lane-affinity-board.csv) covers 20 diagnostic transfers.
Run IDs give version (x old, y new), repeat, layout and probe CPU. Layout 0
uses the real hash, 1 spreads TCP and separates probes, 2 spreads TCP and
shares lane 2, 3 concentrates TCP workers and separates probes. Forced
layouts test causality only. They override the two hash outputs. Counters
are sampled at the driver before sealing and are diagnostic. Percentiles
are per run and cannot be added. Scheduling delays can bunch later probes.

## Independent peer

A first series of 24 transfers used a separate ARM64 VM on a wired host
with both ends on the kernel path. The host became heavily loaded. During
the slowdown even direct pings without AXIS took 18–24 ms to the guest
against about 0.4 ms to its host. Exclude the [whole VM series](data/lane-affinity-vm.csv)
from the decision.

The [second series](data/lane-affinity-peer.csv) used an independent x86-64
WSL2 receiver with low background load. The router ran the kernel path.
The peer explicitly ran the userspace reference with one lane and no crypto
workers. TCP, UDP echo and tunnel service were restricted to logical CPUs
2, 4 and a set of 6/8/10/12 respectively on the peer. The router pinned
TCP to 0, the UDP probe client to 1 and the control service to 3. The kernel
still placed work by lane. Each run used the original driver builds from
the first comparison. Order ABBA BAAB, A old and B new. Each run had three
five-second transfers with 480 scheduled UDP probes each. The paced target
was below the initial four-stream pilot. Report medians of four runs per
version and the total number of missing replies per 1,920 probes per cell.

| Load | Mbit/s old / new | Router CPU % | p95 ms | p99 ms | Missing |
|---|---:|---:|---:|---:|---:|
| Four streams (m) | 1665 / 1805 | 74.74 / 76.18 | 11.76 / 12.72 | 22.83 / 17.50 | 143 / 139 |
| Four at 1.4 Gbit/s (p) | 1398 / 1402 | 60.44 / 64.49 | 10.09 / 9.87 | 11.81 / 11.47 | 44 / 26 |
| One stream (s) | 1528 / 1810 | 71.19 / 68.17 | 10.10 / 11.96 | 10.63 / 31.98 | 45 / 29 |

RTTs include only replies received within the observation window. In the
four-stream maximum test over 5% were missing for both builds. Received
p95 alone understates the experience. Retransmissions and achieved rates
varied widely. These data do not establish that hash computation itself
increases latency.

## Independent CPU control

In [16 additional transfers](data/lane-affinity-control.csv) on the second
peer, repeat the timestamped test with the same four modes per version,
twice each. The direct echo was omitted. Layout 3 kept CPU 1 at 99.6–100%.
Moving the probe from CPU 1 to CPU 0 changed median p95 from 44.35 to
1.27 ms for old and 44.14 to 1.21 ms for new. Throughput stayed between
1.49 and 1.54 Gbit/s. With the client on CPU 1 only 1,381 of 1,920 scheduled
probes reached the driver before the measurement ended. All 1,381 came back.
Of 1,169 RTTs at least 9 ms, 1,082 spent at least 9 ms after kernel RX.
With the client on CPU 0 all 1,920 came back and none took 9 ms. No probe
in either case spent 1 ms in the measured transmit queue. Distinguish
missed sends from network loss. In the spread layout 1 only 1,631 of 1,920
returned, so the favorable received RTTs alone cannot establish safety.

## Interpretation

Pinning the application alone does not pin the driver's work. The selected
lane determines which CPU gets a batch, and competing work can delay a
probe even when its own lane is empty. The temporary module counted elapsed
time from just before the queue decision for each small UDP probe until
the start of sealing, including inline sends. Only received probes have
socket timestamps. Neither direction was instrumented in the original run,
so its old/new difference cannot be attributed to a single cause retroactively.

Keep the candidate separate. The fixed-worker controls explain a large
source of variance but suppress the hash's choice of worker. They cannot
clear the production path. The candidate improves median throughput in
this sample, while single-stream p99, four-stream p95 and CPU at the paced
target do not all hold. A release comparison needs a low-loss independent
receiver, a separate latency observer and repeated real-hash trials with
worker placement recorded.
