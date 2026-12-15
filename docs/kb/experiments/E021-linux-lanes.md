# E021 Linux flow stability and loaded latency

2026-12-16. Local branch `codex/dual-stack`, baseline `e5c08fa`. Linux 7.0
ARM64, four virtual CPUs. Two kernel peers in network namespaces linked by
veth. Inner IPv4, MTU 1420. RPS on CPUs 2 and 3, iperf3 server pinned to CPU 1.
Both endpoints and the traffic generators share the VM. No physical NIC.

## Should the sender also seal bulk traffic?

Switch only the handling of gathered GSO batches between the lane worker and
inline sealing. Six eight-second four-stream connections per outer family,
alternating which mode runs first. Switch at four seconds. Exclude the first
second of each half. Compare sender interval rates because iperf3 reports
per-stream receiver totals only for the complete run. Temporary counters
sampled the CPU at gather, seal and delivery. No changes to the wire format.

| Outer | Mode | Median aggregate Gb/s | Median slowest Gb/s | Median Jain index |
|---|---|---:|---:|---:|
| IPv4 | worker | 17.32 | 3.04 | 0.897 |
| IPv4 | inline | 10.14 | 0.62 | 0.738 |
| IPv6 | worker | 14.19 | 1.70 | 0.830 |
| IPv6 | inline | 13.09 | 1.78 | 0.905 |

Keep the worker. These are sequential halves on live TCP flows, so congestion
state can carry over. CPU placement and queue sharing still need separate tests.

## Does one flow stay on one lane?

The transmit code trusted the cached skb hash. A single connection can acquire
a different hash on a retry. Spec 9.1 requires a stable lane. Compare the
cached hash with recomputing the symmetric flow hash in the Linux driver.
Record a lane bitmask per TCP source port separately at transmit and delivery.
Each run has four flows for four seconds. Alternate builds logically in ABBA
order using a test-only switch. The two arms use different source ports.
The throughput figures are descriptive and cannot isolate the cost of hashing.

| Outer | Hash | Flows changing lane | Median RX Gb/s | Median Jain index |
|---|---|---:|---:|---:|
| IPv4 | cached | 3/16 | 11.72 | 0.875 |
| IPv4 | symmetric | 0/16 | 15.52 | 0.871 |
| IPv6 | cached | 1/16 | 17.56 | 0.830 |
| IPv6 | symmetric | 0/16 | 14.64 | 0.905 |

Both observation points agreed. In a second test, drop reverse traffic for
one second on an established TCP connection, then check echo delivery and
read the lane directly from outgoing DATA headers. The cached hash changed
lanes in all six trials (three per outer family). The symmetric hash stayed
on one lane in all six. Keep this change for correctness. Even with stable
lanes the slowest flow reached only 0.57 Gb/s in one IPv4 run. Parallel
throughput and fairness remain open.

## Reproduction

See the [Linux test commands](../../../platform/linux/kmod/README.md).
The permanent tests require no instrumentation. Temporary counters and the
inline experiment are excluded from production. Compare the same port sets
in both arms before drawing throughput conclusions. Avoid concurrent tests
sharing CPUs or namespaces.

## Loaded response

One uninstrumented run per cell, baseline first. The echo sent 64 bytes
every 2 ms over a separate UDP flow for three seconds. Background load ran
for five seconds. UDP load targeted 100,000 datagrams/s, with actual offered
rates within 0.01%. Sizes below are UDP payload bytes, unlike E015's inner IP
sizes. P99 is application RTT in milliseconds for received replies only.

| Background | IPv4 before | IPv4 after | IPv6 before | IPv6 after |
|---|---:|---:|---:|---:|
| Idle | 0.519 | 0.497 | 0.626 | 0.444 |
| TCP one stream | 0.157 | 1.275 | 0.509 | 2.306 |
| TCP four streams | 4.012 | 2.728 | 6.017 | 4.545 |
| UDP 64 B | 0.175 | 0.107 | 0.326 | 0.096 |
| UDP 128 B | 0.278 | 0.157 | 0.510 | 0.164 |
| UDP 256 B | 0.099 | 0.110 | 0.165 | 0.096 |

The new build missed 11/35 send slots and lost 1/3 echo replies under
four-stream TCP (IPv4/IPv6 respectively). Under one stream it missed 4/9
slots and lost 0/1 replies. No baseline echo loss. The highest background
loss on the new build was 0.125% (IPv4, 128 B). The worse single-stream
tail needs repeated matched-load measurements with CPU and flow placement
controlled. These short runs establish neither a latency improvement nor
a stable regression. A missed send slot is local scheduling delay, not
a packet loss. No claim of lossless throughput.

## Receiver CPU control

On the uninstrumented fixed build, alternately restrict the iperf3 receiver
to CPU 1 and allow CPUs 0–3 on the same live four streams. Four eight-second
runs per family, switching all receiver threads at four seconds and reversing
the order each run. Exclude the first second of each half. Receiver medians:

| Outer | CPU mask | Aggregate Gb/s | Slowest Gb/s | Jain index |
|---|---|---:|---:|---:|
| IPv4 | 1 | 14.55 | 2.45 | 0.848 |
| IPv4 | 0–3 | 13.20 | 2.05 | 0.871 |
| IPv6 | 1 | 16.76 | 3.03 | 0.907 |
| IPv6 | 0–3 | 15.88 | 2.50 | 0.902 |

Relaxing the receiver affinity alone did not improve the slowest flow.
This does not rule out contention with encryption workers or RPS.
