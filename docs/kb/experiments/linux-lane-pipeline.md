# Linux transmit pipeline and CPU placement

2026-12-20. Experimental branch only. E047 baseline d9c4b3b. The original
[affinity controls](linux-lane-affinity.md) found reader starvation.
This experiment keeps the per-lane work item and sender/worker pipeline.

## What the mapping controls

Given a four-core sender submitting on CPU 0, the old modulo rule sends
seven data lanes to CPU 1 and four each to CPUs 2 and 3. The trial selects
a rank among the other online CPUs and skips the sender in the sorted mask.
This gives five targets per CPU for any one sender. One CPU falls back to
itself. A CPU coming offline can invalidate a snapshot. Assignment remains
a hint to the bound workqueue. It cannot force an already running work item
to migrate or make four flows occupy different lanes.

Keep the existing 16-batch turn limit, use normal priority and allow
rescheduling after each batch. Use the symmetric flow hash to keep TCP
retransmissions on their original lane (E047 section 8). No protocol,
session or Mesh changes. No CPU IDs or instrumentation in the driver.

Run `sh platform/linux/kmod/test/placement.sh` for an exhaustive host
check of the actual selection function with synthetic online masks.
All 368,640 placements passed across nonempty 12-bit masks. This covers
sparse numbering and one CPU, not live hotplug. In an ARM64 Linux 7.0 VM,
a kernel pair completed five pings and five independent forced TCP
retransmission tests with one lane per flow (test/lane.py in kma).

## Reading the measurements

[Transfers](data/lane-pipeline.csv) and [queue summaries](data/lane-pipeline-tasks.csv)
share run IDs. Sender is a four-core OpenWrt ARM64 board on 6.12.74 with
lab-only NEON, UDP, link and timer API adaptations. Pin traffic generation
to CPU 0, two echo clients to CPU 1 and control to CPU 3. Each transfer
lasts five seconds. Report receiver goodput, whole-board busy percentage
excluding idle and iowait, sender TCP retransmissions and nearest-rank
echo percentiles. The remote CPU column is iperf3 only. Direct and
tunneled echoes each send 64 bytes every 10 ms for 480 attempts with a
400 ms drain. Split the RTT at the kernel receive timestamp. Count missed
replies separately. The numeric ID is repetition, m is four TCP flows,
s one flow, p four paced flows with 8192-byte writes and 50 us pacing.

Temporary builds sampled every outgoing batch at the transmit queue
decision and at entry to sealing. Record monotonic time, submitting and
executing CPU, lane, segment count and whether queued. One batch holds
up to 16 segments. Wait includes queueing and dispatch, not just runnable
time. Capture starts at module load, including warmup, and stops after
the probes. A 24 MiB debugfs buffer holds 1,048,576 records per run.
An atomic record index and timestamps add overhead. Summary percentiles
and CPU counts cover queued batches only. Top CPU is the largest fraction
of those batches on one CPU. Same CPU means submission and sealing
occurred there, even if they used different contexts.

## Receiver controls

On a wired Linux x86-64 peer, a/b/c compare the baseline, a temporary
busy-worker avoidance policy and the original mapping at normal priority
with per-batch breaks. In f/g the baseline and balanced mapping ran ABBA
with all three loads (paced target 1200 Mbit/s). The lab used the older
kernel's nth-excluding-mask helper for g. The branch uses two rank lookups
because the helper was unavailable on Linux 7.0. The peak share in c1m
was 98.15% despite four active lanes. In g1s, 30,479 of 37,790 queued
batches ran on their submitting CPU. Pinning the application does not
pin all submissions. Background Mesh workloads resumed and NIC missed
receives increased. Exclude this entire peer from acceptance.

On a separate Windows x64 receiver use the native userspace service
with Wintun on 2.5 GbE. Fix iperf3 to CPU 2, both echo servers to 6,
and the service to 8/10/12/14. No service install or firewall change.
Use dedicated processes on an otherwise shared machine. A CPU affinity
mask does not reserve cores. The initial Windows UDP iperf3 multi-stream
test stalled and four independent Cygwin receivers reported inconsistent
counts. Instead, four native UDP receivers counted distinct sequence
numbers in 1400-byte datagrams sent for five seconds. They received
400,000/400,000 near 896 Mbit/s and 794,907/800,000 near 1.78 Gbit/s.
The upper rate therefore fails the low-loss control. No inference about
where those missing packets were dropped.

The Windows pilot is w. For each load run h/i/j/j/i/h, comparing
baseline, this branch and a variant that allows rescheduling only at
the end of the turn. Use a new module load for every traced transfer.
Paced target is 600 Mbit/s here. Two-run medians are descriptive only.
All 37 buffers across both peers had an unused zero tail. They contained
2,080,726 batch records, of which 1,630,944 were queued.

| Four streams, traced | Baseline | This branch | Break after turn |
|---|---:|---:|---:|
| Mbit/s | 862 | 893 | 774 |
| Board CPU % | 62.5 | 58.1 | 53.4 |
| Echo p95 ms | 9.86 | 4.99 | 9.26 |
| Queue wait p99 ms | 11.60 | 59.11 | 22.36 |
| Peak worker share % | 64.3 | 76.8 | 54.5 |
| Tunnel replies of 960 | 944 | 935 | 951 |

A lower received echo percentile can coexist with longer bulk queue
waits and lost replies. In i2m the busiest CPU sealed 86.61% of queued
batches despite four active lanes. The rank calculation evens out target
counts for one submitting CPU. It does not balance bytes or prevent
self-requeue on the current CPU. The traces do not distinguish every
reason for a delayed dispatch.

## Check without logging

Repeat k/l/l/k (baseline/trial) with logging removed, all three loads
per module load. Two-run medians, baseline / trial. During the Windows
measurements 180 samples of peer CPU use peaked at 17%. Sampling started
after the first traced transfer and ended before the last untraced
transfer. This cannot rule out contention on individual CPUs.

| Load | Mbit/s | Board CPU % | RTT p95 ms | RTT p99 ms | Tunnel replies of 960 |
|---|---:|---:|---:|---:|---:|
| Four | 806 / 909 | 59.6 / 58.6 | 9.51 / 9.27 | 14.13 / 12.10 | 938 / 947 |
| One | 920 / 913 | 61.0 / 52.6 | 8.37 / 4.83 | 10.54 / 6.76 | 956 / 956 |
| Paced | 600 / 600 | 53.2 / 53.0 | 1.21 / 0.86 | 3.43 / 2.30 | 959 / 959 |

Hold. Single-stream goodput moved from 922 and 919 to 1063 and 763 Mbit/s.
The latter trial had 13,921 TCP retransmissions and p99 reached 11.78 ms.
The data cannot establish a systematic 0.8% loss or exclude a regression.
The receiver did not sustain the earlier Linux peer's full rate. Neither
receiver proved exclusive, low-loss full-rate operation. Keep the lane
test separate from acceptance. Next isolate worker requeues from initial
dispatches under a fixed flow layout on a reserved native Linux receiver.
